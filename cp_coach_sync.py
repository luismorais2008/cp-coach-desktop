"""Firebase Realtime Database sync for CP Coach (REST API, standard library only).

The local files stay the working copy and the backup; the database is the copy shared between computers.
"""
import hashlib
import json
import os
from pathlib import Path
import socket
import threading
import time
from urllib.error import HTTPError, URLError
from urllib.parse import quote, urlencode, urlsplit
from urllib.request import Request, urlopen
import uuid

AUTH_URL = 'https://identitytoolkit.googleapis.com/v1/accounts:signInWithPassword'
TOKEN_URL = 'https://securetoken.googleapis.com/v1/token'
CONFIG = Path(os.environ.get('XDG_CONFIG_HOME') or Path.home() / '.config') / 'cp-coach' / 'sync.json'
POLL_SECONDS = 30
BACKUPS_KEPT = 14
MISSING = object()


def write_private(path, text):
    """Atomic write of a file that is never readable by other users, whatever the umask."""
    path = Path(path)
    temporary = path.with_name(path.name + '.tmp')
    temporary.unlink(missing_ok=True)
    with os.fdopen(os.open(temporary, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600), 'w') as target:
        target.write(text)
        target.flush()
        os.fsync(target.fileno())
    os.replace(temporary, path)


def dumps(value):
    return json.dumps(value, ensure_ascii=False, separators=(',', ':'))


def new_rev():
    return uuid.uuid4().hex[:14]


def record_key(items):
    if not items or not all(isinstance(item, dict) for item in items):
        return None
    for key in ('id', 'ts', 'key'):
        if all(item.get(key) is not None for item in items):
            return key
    return None


def merge3(base, ours, theirs, conflicts):
    """Same rules as merge3 in cp-tools.html: objects key by key, record lists by id, ours wins a real conflict."""
    j_ours, j_theirs = dumps(ours), dumps(theirs)
    j_base = None if base is MISSING else dumps(base)
    if j_ours == j_theirs or j_theirs == j_base:
        return ours
    if j_ours == j_base:
        return theirs
    if isinstance(ours, dict) and isinstance(theirs, dict):
        old = base if isinstance(base, dict) else {}
        result = {}
        for key in list(ours) + [key for key in theirs if key not in ours]:
            if key in ours and key in theirs:
                result[key] = merge3(old.get(key, MISSING), ours[key], theirs[key], conflicts)
            else:
                value = ours[key] if key in ours else theirs[key]
                if key not in old or dumps(value) != dumps(old[key]):
                    result[key] = value
        return result
    if isinstance(ours, list) and isinstance(theirs, list):
        key = record_key(ours) or record_key(theirs)
        if key and (not ours or record_key(ours) == key) and (not theirs or record_key(theirs) == key):
            def index(items):
                if not isinstance(items, list):
                    return {}
                return {dumps(item[key]): item for item in items if isinstance(item, dict) and item.get(key) is not None}
            old, mine, other, result = index(base), index(ours), index(theirs), []
            for item in ours:
                ident = dumps(item[key])
                if ident in other:
                    result.append(merge3(old.get(ident, MISSING), item, other[ident], conflicts))
                elif ident not in old or dumps(item) != dumps(old[ident]):
                    result.append(item)
            for item in theirs:
                ident = dumps(item[key])
                if ident not in mine and (ident not in old or dumps(item) != dumps(old[ident])):
                    result.append(item)
            if key == 'ts':
                try:
                    result.sort(key=lambda item: -item['ts'])
                except TypeError:
                    pass
            return result
    conflicts[0] += 1
    return ours


def file_rev(text):
    try:
        return json.loads(text).get('rev') if text else None
    except (ValueError, AttributeError):
        return None


def merge_files(base_text, ours_text, theirs_text):
    """Three-way merge of two cp-tools-data.json texts. Returns (text, conflicts)."""
    def data(text):
        try:
            value = json.loads(text)['data'] if text else {}
            return value if isinstance(value, dict) else {}
        except (ValueError, KeyError, TypeError):
            return {}
    base, ours, theirs = data(base_text), data(ours_text), data(theirs_text)
    conflicts, merged = [0], {}
    for key in list(ours) + [key for key in theirs if key not in ours]:
        mine, other, old = ours.get(key), theirs.get(key), base.get(key)
        if mine is not None and other is not None:
            if mine == other or other == old:
                merged[key] = mine
            elif mine == old:
                merged[key] = other
            else:
                try:
                    merged[key] = dumps(merge3(json.loads(old) if old is not None else MISSING, json.loads(mine), json.loads(other), conflicts))
                except (ValueError, TypeError):
                    conflicts[0] += 1
                    merged[key] = mine
        else:
            value = mine if mine is not None else other
            if old is None or value != old:
                merged[key] = value
    text = dumps({'cptools': 1, 'rev': new_rev(), 'saved': time.strftime('%Y-%m-%dT%H:%M:%S.000Z', time.gmtime()), 'data': merged})
    return text, conflicts[0]


def merge_sessions(local, cloud, machine, machine_id):
    """Union by session id. The copy from the computer that ran the session wins."""
    cloud_ids = {session.get('id') for session in cloud}
    merged = {}
    for session in cloud:
        session = dict(session)
        if session.get('machine_id') != machine_id:
            session['history_rescans'] = []  # only the computer that ran it reads its browser history
        merged[session.get('id')] = session
    for session in local:
        ident = session.get('id')
        if ident not in cloud_ids and not session.get('machine_id'):
            session = dict(session, machine=session.get('machine') or machine, machine_id=machine_id)
        if ident not in merged or session.get('machine_id') == machine_id:
            merged[ident] = session
    return sorted(merged.values(), key=lambda session: session.get('start') or 0)


def validate_database_url(url):
    parts = urlsplit(url.strip() if isinstance(url, str) else '')
    host = parts.hostname or ''
    remote = parts.scheme == 'https' and (host.endswith('.firebaseio.com') or host.endswith('.firebasedatabase.app'))
    emulator = parts.scheme == 'http' and host in ('127.0.0.1', 'localhost')
    if not (remote or emulator) or parts.path not in ('', '/') or parts.query or parts.username:
        raise ValueError('URL da base de dados inválido. Exemplo: https://o-teu-projeto-default-rtdb.europe-west1.firebasedatabase.app')
    return '%s://%s' % (parts.scheme, parts.netloc)


class SyncError(Exception):
    pass


class Firebase:
    def __init__(self, config):
        self.config = config
        self.id_token = None
        self.expires = 0

    @staticmethod
    def call(method, url, body=None, headers=None):
        request = Request(url, data=body, method=method, headers=headers or {})
        try:
            with urlopen(request, timeout=10) as response:
                return response.status, response.headers, response.read()
        except HTTPError as error:
            return error.code, error.headers, error.read()
        except (URLError, OSError) as error:
            raise SyncError('Sem ligação à base de dados (%s).' % getattr(error, 'reason', error))

    @staticmethod
    def auth_error(raw):
        try:
            code = json.loads(raw)['error']['message']
        except (ValueError, KeyError, TypeError):
            code = 'resposta inesperada'
        return SyncError('Autenticação Firebase recusada: %s.' % code)

    def sign_in(self, password):
        body = json.dumps({'email': self.config['email'], 'password': password, 'returnSecureToken': True}).encode()
        status, _, raw = self.call('POST', AUTH_URL + '?key=' + quote(self.config['api_key']), body, {'Content-Type': 'application/json'})
        if status != 200:
            raise self.auth_error(raw)
        answer = json.loads(raw)
        self.config.update(uid=answer['localId'], refresh_token=answer['refreshToken'])
        self.id_token, self.expires = answer['idToken'], time.time() + int(answer.get('expiresIn', 3600))

    def token(self):
        if not self.id_token or time.time() > self.expires - 60:
            body = urlencode({'grant_type': 'refresh_token', 'refresh_token': self.config['refresh_token']}).encode()
            status, _, raw = self.call('POST', TOKEN_URL + '?key=' + quote(self.config['api_key']), body, {'Content-Type': 'application/x-www-form-urlencoded'})
            if status != 200:
                raise self.auth_error(raw)
            answer = json.loads(raw)
            self.config['refresh_token'] = answer['refresh_token']
            self.id_token, self.expires = answer['id_token'], time.time() + int(answer.get('expires_in', 3600))
        return self.id_token

    def url(self, name):
        return '%s/users/%s/cp-coach/%s.json?auth=%s' % (self.config['database_url'], quote(self.config['uid'], safe=''), name, quote(self.token(), safe=''))

    def failure(self, status, raw):
        if status in (401, 403):
            return SyncError('A base de dados recusou o acesso (%d). Confirma as regras e o login.' % status)
        return SyncError('Erro %d da base de dados.' % status)

    def get(self, name, etag=False):
        status, headers, raw = self.call('GET', self.url(name), headers={'X-Firebase-ETag': 'true'} if etag else {})
        if status != 200:
            raise self.failure(status, raw)
        value = json.loads(raw)
        return (value, headers.get('ETag')) if etag else value

    def put(self, name, value, etag):
        """Conditional write. False when the value changed on the server since `etag` was read."""
        status, _, raw = self.call('PUT', self.url(name), dumps(value).encode(), {'Content-Type': 'application/json', 'if-match': etag})
        if status == 412:
            return False
        if status != 200:
            raise self.failure(status, raw)
        return True


class Sync:
    def __init__(self, data_path, blocker, data_lock, config_path=None):
        self.data_path = Path(data_path)
        self.blocker = blocker
        self.data_lock = data_lock
        self.config_path = Path(config_path or CONFIG)
        self.base_path = self.config_path.with_name('sync-base.json')
        self.tick_lock = threading.Lock()
        self.wake = threading.Event()
        self.written = set()  # revisions this module wrote to the local file
        self.error = ''
        self.note = ''
        self.last_ok = 0
        self.config = {}
        try:
            self.config = json.loads(self.config_path.read_text())
        except (OSError, ValueError):
            pass
        self.machine = self.config.get('machine') or socket.gethostname() or 'computador'
        self.firebase = Firebase(self.config) if self.configured() else None
        # ownership of a session goes by this random id, not by the hostname, which two computers can share
        identity = self.config_path.with_name('machine-id')
        try:
            self.machine_id = identity.read_text().strip()
        except OSError:
            self.machine_id = ''
        if not self.machine_id:
            self.machine_id = uuid.uuid4().hex
            try:
                identity.parent.mkdir(parents=True, exist_ok=True, mode=0o700)
                write_private(identity, self.machine_id)
            except OSError:
                pass  # the app must still start; connecting reports the unwritable folder

    def configured(self):
        return all(self.config.get(key) for key in ('database_url', 'api_key', 'email', 'uid', 'refresh_token'))

    def save_config(self):
        self.config_path.parent.mkdir(parents=True, exist_ok=True, mode=0o700)
        write_private(self.config_path, json.dumps(self.config, indent=2))

    def paused(self):
        current = self.blocker.state.get('current') if self.blocker else None
        return bool(current and current.get('mode') != 'practice-ai' and current.get('strictness') == 'strict')

    def status(self):
        return dict(configured=self.configured(), email=self.config.get('email', ''), database=self.config.get('database_url', ''),
                    machine=self.machine, paused=self.paused(), last_ok=self.last_ok, error=self.error, note=self.note)

    def connect(self, database_url, api_key, email, password):
        if self.paused():
            raise ValueError('Termina a sessão Só sites permitidos antes de ligar a sincronização.')
        if not all(isinstance(value, str) and value.strip() for value in (api_key, email, password)):
            raise ValueError('Preenche o URL da base de dados, a chave Web API, o email e a palavra-passe.')
        config = dict(database_url=validate_database_url(database_url), api_key=api_key.strip(), email=email.strip(), machine=self.machine)
        firebase = Firebase(config)
        try:
            firebase.sign_in(password)
            firebase.get('data/rev')
        except SyncError as error:
            raise ValueError(str(error))
        with self.tick_lock:
            same = all(self.config.get(key) == config[key] for key in ('database_url', 'uid'))
            if not same:  # same account as before keeps the merge base, so deletions made meanwhile still merge as deletions
                self.base_path.unlink(missing_ok=True)
            previous = self.config
            self.config = config
            try:
                self.save_config()
            except OSError as error:
                self.config = previous
                raise ValueError('Não foi possível guardar a configuração: %s' % error)
            self.firebase = firebase
            self.error = self.note = ''
        self.tick()

    def disconnect(self):
        with self.tick_lock:
            # forget the login, keep which account and which version were last in sync
            self.config = {key: self.config[key] for key in ('database_url', 'uid', 'machine') if self.config.get(key)}
            self.firebase = None
            self.save_config()
            self.error = self.note = ''

    def trigger(self):
        self.wake.set()

    def run(self, shutdown):
        while not shutdown.is_set():
            self.tick()
            self.wake.wait(POLL_SECONDS)
            if self.wake.is_set():
                shutdown.wait(2)  # let a burst of saves settle into one upload
            self.wake.clear()

    def tick(self):
        if not self.firebase or self.paused():
            return
        with self.tick_lock:
            if not self.firebase:
                return
            before = dumps(self.config)
            errors = []
            for step in (self.sync_data, self.sync_sessions):
                try:
                    step()
                except SyncError as error:
                    errors.append(str(error))
                except (ValueError, KeyError, TypeError, AttributeError, OSError) as error:
                    errors.append('Erro de sincronização: %s' % error)
            self.error = ' '.join(dict.fromkeys(errors))
            if not errors:
                self.last_ok = time.time()
            if dumps(self.config) != before:
                try:
                    self.save_config()
                except OSError as error:
                    self.error = 'Não foi possível guardar a configuração: %s' % error

    # ---- training data (cp-tools-data.json) ----

    def read_local(self):
        try:
            return self.data_path.read_text()
        except OSError:
            return None

    def backup(self, text):
        if not text:
            return
        folder = self.data_path.parent / 'backups'
        folder.mkdir(exist_ok=True)
        write_private(folder / ('cp-tools-data-%s.json' % time.strftime('%Y%m%d-%H%M%S')), text)
        for old in sorted(folder.glob('cp-tools-data-*.json'))[:-BACKUPS_KEPT]:
            old.unlink(missing_ok=True)

    def write_local(self, text, expected):
        """Replace the local file unless it changed since `expected` was read."""
        with self.data_lock:
            if self.read_local() != expected:
                return False
            self.backup(expected)
            temporary = self.data_path.with_name(self.data_path.name + '.tmp')
            with open(temporary, 'w') as target:
                target.write(text)
                target.flush()
                os.fsync(target.fileno())
            os.replace(temporary, self.data_path)
            self.written.add(file_rev(text))
            return True

    def agreed(self, text):
        write_private(self.base_path, text)  # one atomic write: the base file alone says which version was last in sync

    def base(self):
        try:
            return self.base_path.read_text()
        except OSError:
            return None

    def sync_data(self):
        local = self.read_local()
        local_rev, synced = file_rev(local), file_rev(self.base())
        if local is not None and local_rev is None:
            raise SyncError('cp-tools-data.json não é um ficheiro de dados válido; não foi enviado.')
        cloud_rev = self.firebase.get('data/rev')
        if cloud_rev == local_rev:
            if synced != local_rev and local is not None:
                self.agreed(local)
            return
        if local is not None and cloud_rev == synced and cloud_rev is not None and self.config.get('data_etag'):
            etag = self.config['data_etag']  # only this computer changed: no need to download first
            cloud = MISSING
        else:
            cloud, etag = self.firebase.get('data', etag=True)
        if cloud is not MISSING:
            cloud_text = cloud.get('text') if isinstance(cloud, dict) else None
            cloud_rev = file_rev(cloud_text)
            if cloud is not None and cloud_rev is None:
                raise SyncError('Os dados na base de dados não são válidos; nada foi alterado.')
            if cloud_rev is not None and cloud_rev != local_rev and (local is None or local_rev == synced):
                if self.write_local(cloud_text, local):  # only the other computer changed
                    self.agreed(cloud_text)
                    self.config['data_etag'] = etag
                    self.note = 'Dados atualizados a partir da base de dados.'
                return
            if cloud_rev is not None and cloud_rev != local_rev and cloud_rev != synced:
                merged, conflicts = merge_files(self.base(), local, cloud_text)  # both changed
                if not self.write_local(merged, local):
                    return
                local = merged
                self.agreed(cloud_text)  # if the upload below fails, the next merge starts from what was already merged in
                self.note = 'Alterações dos dois computadores juntas' + ('; em %d campo(s) ficou o valor deste computador.' % conflicts if conflicts else '.')
        if local is None:
            return
        value = {'rev': file_rev(local), 'text': local, 'machine': self.machine, 'saved': time.time()}
        self.config.pop('data_etag', None)  # unknown for the value just written; the next upload reads it
        if self.firebase.put('data', value, etag):
            self.agreed(local)

    # ---- AI-control sessions (cp-coach-blocker.json) ----

    def sync_sessions(self):
        if not self.blocker:
            return
        with self.blocker.lock:
            local = json.loads(dumps(self.blocker.state['sessions']))
        signature = hashlib.sha256(dumps(local).encode()).hexdigest()
        cloud_rev = self.firebase.get('sessions/rev')
        if cloud_rev is not None and cloud_rev == self.config.get('sessions_rev') and signature == self.config.get('sessions_signature'):
            return
        cloud, etag = self.firebase.get('sessions', etag=True)
        cloud_list = json.loads(cloud['text']) if isinstance(cloud, dict) and cloud.get('text') else []
        if not isinstance(cloud_list, list):
            raise SyncError('O registo de sessões na base de dados não é válido; nada foi alterado.')
        merged = merge_sessions(local, cloud_list, self.machine, self.machine_id)
        if dumps(merged) != dumps(local):
            with self.blocker.lock:
                merged = merge_sessions(self.blocker.state['sessions'], cloud_list, self.machine, self.machine_id)
                self.blocker.state['sessions'] = merged
                self.blocker.save()
        if dumps(merged) != dumps(cloud_list) or cloud is None:
            cloud_rev = new_rev()
            if not self.firebase.put('sessions', {'rev': cloud_rev, 'text': dumps(merged), 'saved': time.time()}, etag):
                return
        self.config['sessions_rev'] = cloud_rev
        self.config['sessions_signature'] = hashlib.sha256(dumps(merged).encode()).hexdigest()

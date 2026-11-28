import http.server
import json
from pathlib import Path
import tempfile
import threading
import types
import unittest
from unittest.mock import patch

import cp_coach_sync as sync


class FakeFirebase(http.server.BaseHTTPRequestHandler):
    """Stand-in for Identity Toolkit, Secure Token and the Realtime Database REST API (ETag, if-match, auth)."""
    store = {}
    requests = []
    token = 'id-token-1'

    def log_message(self, *args):
        pass

    def reply(self, status, value, etag=None):
        body = json.dumps(value).encode()
        self.send_response(status)
        self.send_header('Content-Length', str(len(body)))
        if etag:
            self.send_header('ETag', etag)
        self.end_headers()
        self.wfile.write(body)

    def node(self, parts):
        value = self.store
        for part in parts:
            value = value.get(part) if isinstance(value, dict) else None
        return value

    def parse(self):
        path, _, query = self.path.partition('?')
        self.requests.append((self.command, path))
        if 'auth=' + self.token not in query:
            self.reply(401, {'error': 'Permission denied'})
            return None
        parts = path[:-len('.json')].strip('/').split('/')
        if parts[:2] != ['users', 'uid-1']:
            self.reply(401, {'error': 'Permission denied'})
            return None
        return parts

    def do_GET(self):
        parts = self.parse()
        if parts:
            value = self.node(parts)
            self.reply(200, value, sync.dumps(value) if self.headers.get('X-Firebase-ETag') else None)

    def do_PUT(self):
        parts = self.parse()
        if not parts:
            return
        value = json.loads(self.rfile.read(int(self.headers['Content-Length'])))
        current = sync.dumps(self.node(parts))
        if self.headers.get('if-match') != current:
            return self.reply(412, self.node(parts), current)
        target = self.store
        for part in parts[:-1]:
            target = target.setdefault(part, {})
        target[parts[-1]] = value
        self.reply(200, value)

    def do_POST(self):
        body = self.rfile.read(int(self.headers['Content-Length'])).decode()
        self.requests.append(('POST', self.path.partition('?')[0]))
        if 'signInWithPassword' in self.path:
            if json.loads(body)['password'] != 'right':
                return self.reply(400, {'error': {'message': 'INVALID_LOGIN_CREDENTIALS'}})
            return self.reply(200, {'localId': 'uid-1', 'refreshToken': 'refresh-1', 'idToken': self.token, 'expiresIn': '3600'})
        if 'refresh_token=refresh-1' not in body:
            return self.reply(400, {'error': {'message': 'INVALID_REFRESH_TOKEN'}})
        self.reply(200, {'refresh_token': 'refresh-1', 'id_token': self.token, 'expires_in': '3600'})


def data_file(rev, **keys):
    return sync.dumps({'cptools': 1, 'rev': rev, 'saved': 'x', 'data': {key: json.dumps(value) for key, value in keys.items()}})


def data_of(text):
    return {key: json.loads(value) for key, value in json.loads(text)['data'].items()}


class FakeBlocker:
    def __init__(self):
        self.lock = threading.RLock()
        self.state = {'current': None, 'sessions': []}
        self.saves = 0

    def save(self):
        self.saves += 1


class SyncTests(unittest.TestCase):
    def setUp(self):
        FakeFirebase.store = {}
        FakeFirebase.requests = []
        self.httpd = http.server.ThreadingHTTPServer(('127.0.0.1', 0), FakeFirebase)
        threading.Thread(target=self.httpd.serve_forever, daemon=True).start()
        self.addCleanup(self.httpd.server_close)
        self.addCleanup(self.httpd.shutdown)
        self.base = 'http://127.0.0.1:%d' % self.httpd.server_port
        for name in ('AUTH_URL', 'TOKEN_URL'):
            target = patch.object(sync, name, self.base + '/' + ('signInWithPassword' if name == 'AUTH_URL' else 'token'))
            target.start()
            self.addCleanup(target.stop)
        self.temporary = tempfile.TemporaryDirectory()
        self.addCleanup(self.temporary.cleanup)
        self.a = self.computer('a')
        self.b = self.computer('b')

    def computer(self, name, connect=True):
        root = Path(self.temporary.name) / name
        root.mkdir(exist_ok=True)
        blocker = FakeBlocker()
        machine = sync.Sync(root / 'cp-tools-data.json', blocker, threading.Lock(), root / 'config' / 'sync.json')
        machine.machine = name
        if connect and not machine.configured():
            machine.connect(self.base, 'key', 'me@example.com', 'right')
        return machine

    def cloud(self, name='data'):
        return FakeFirebase.store['users']['uid-1']['cp-coach'][name]

    def test_first_upload_then_other_computer_downloads(self):
        self.a.data_path.write_text(data_file('r1', cards=[{'id': 1, 'q': 'dp'}]))
        self.a.tick()
        self.assertEqual(self.a.error, '')
        self.assertEqual(self.cloud()['rev'], 'r1')
        self.b.tick()
        self.assertEqual(self.b.data_path.read_text(), self.a.data_path.read_text())
        self.assertIn('r1', self.b.written)
        before = len(FakeFirebase.requests)
        self.a.tick()
        self.b.tick()
        self.assertTrue(all(method == 'GET' for method, _ in FakeFirebase.requests[before:]))

    def test_changes_on_both_computers_are_merged_and_backed_up(self):
        self.a.data_path.write_text(data_file('r1', cards=[{'id': 1, 'q': 'dp'}], goal={'rating': 1600}))
        self.a.tick()
        self.b.tick()
        self.a.data_path.write_text(data_file('a2', cards=[{'id': 1, 'q': 'dp'}, {'id': 2, 'q': 'dsu'}], goal={'rating': 1600}))
        self.b.data_path.write_text(data_file('b2', cards=[{'id': 1, 'q': 'dp'}, {'id': 3, 'q': 'fft'}], goal={'rating': 1700}))
        self.a.tick()
        self.b.tick()
        self.a.tick()
        merged = data_of(self.b.data_path.read_text())
        self.assertEqual(sorted(card['id'] for card in merged['cards']), [1, 2, 3])
        self.assertEqual(merged['goal'], {'rating': 1700})
        self.assertEqual(data_of(self.a.data_path.read_text()), merged)
        self.assertIn('juntas', self.b.note)
        backups = [data_of(path.read_text()) for path in (self.b.data_path.parent / 'backups').iterdir()]
        self.assertIn([1, 3], [[card['id'] for card in backup['cards']] for backup in backups])

    def test_same_field_changed_on_both_keeps_this_computer_and_counts_conflict(self):
        self.a.data_path.write_text(data_file('r1', goal={'rating': 1600}))
        self.a.tick()
        self.b.tick()
        self.a.data_path.write_text(data_file('a2', goal={'rating': 1800}))
        self.b.data_path.write_text(data_file('b2', goal={'rating': 1700}))
        self.a.tick()
        self.b.tick()
        self.assertEqual(data_of(self.b.data_path.read_text())['goal'], {'rating': 1700})
        self.assertIn('1 campo', self.b.note)

    def test_deletion_on_one_computer_survives_merge(self):
        self.a.data_path.write_text(data_file('r1', cards=[{'id': 1}, {'id': 2}]))
        self.a.tick()
        self.b.tick()
        self.a.data_path.write_text(data_file('a2', cards=[{'id': 2}]))
        self.b.data_path.write_text(data_file('b2', cards=[{'id': 1}, {'id': 2}, {'id': 3}]))
        self.a.tick()
        self.b.tick()
        self.assertEqual([card['id'] for card in data_of(self.b.data_path.read_text())['cards']], [2, 3])

    def test_first_connection_with_data_on_both_sides_loses_nothing(self):
        self.a.data_path.write_text(data_file('a1', cards=[{'id': 1}]))
        self.a.tick()
        self.b.data_path.write_text(data_file('b1', cards=[{'id': 9}], journal=[{'ts': 5}]))
        self.b.tick()
        merged = data_of(self.b.data_path.read_text())
        self.assertEqual(sorted(card['id'] for card in merged['cards']), [1, 9])
        self.assertEqual(merged['journal'], [{'ts': 5}])

    def test_paused_in_strict_session_and_catches_up_after(self):
        self.a.data_path.write_text(data_file('r1', cards=[{'id': 1}]))
        self.a.blocker.state['current'] = {'mode': 'contest', 'strictness': 'strict'}
        before = len(FakeFirebase.requests)
        self.a.tick()
        self.assertEqual(len(FakeFirebase.requests), before)
        self.assertTrue(self.a.status()['paused'])
        with self.assertRaises(ValueError):
            self.a.connect(self.base, 'key', 'me@example.com', 'right')
        for current in ({'mode': 'contest', 'strictness': 'web'}, {'mode': 'practice-ai', 'strictness': 'strict'}):
            self.a.blocker.state['current'] = current
            self.assertFalse(self.a.paused())
        self.a.blocker.state['current'] = None
        self.a.tick()
        self.assertEqual(self.cloud()['rev'], 'r1')

    def test_offline_keeps_local_file_and_reports_error(self):
        self.a.data_path.write_text(data_file('r1', cards=[{'id': 1}]))
        with patch.object(sync, 'urlopen', side_effect=OSError('rede em baixo')):
            self.a.tick()
        self.assertIn('Sem ligação', self.a.error)
        self.assertEqual(file_rev(self.a), 'r1')
        self.a.tick()
        self.assertEqual(self.a.error, '')
        self.assertEqual(self.cloud()['rev'], 'r1')

    def test_concurrent_upload_is_rejected_by_etag_then_merged(self):
        self.a.data_path.write_text(data_file('r1', cards=[{'id': 1}]))
        self.a.tick()
        self.b.tick()
        self.a.data_path.write_text(data_file('a2', cards=[{'id': 1}, {'id': 2}]))
        self.b.data_path.write_text(data_file('b2', cards=[{'id': 1}, {'id': 3}]))
        real_put = sync.Firebase.put

        def racing_put(firebase, name, value, etag):
            if name == 'data' and firebase is self.b.firebase and self.cloud()['rev'] == 'r1':
                self.a.tick()  # the other computer uploads between b's read and b's write
            return real_put(firebase, name, value, etag)
        with patch.object(sync.Firebase, 'put', racing_put):
            self.b.tick()
        self.assertEqual(self.cloud()['rev'], 'a2')
        self.b.tick()
        self.assertEqual(sorted(card['id'] for card in data_of(self.cloud()['text'])['cards']), [1, 2, 3])

    def test_rejected_merge_upload_does_not_override_newer_cloud_value(self):
        self.a.data_path.write_text(data_file('r1', goal={'rating': 1600}, cards=[{'id': 1}]))
        self.a.tick()
        self.b.tick()
        self.a.data_path.write_text(data_file('a2', goal={'rating': 1700}, cards=[{'id': 1}]))
        self.a.tick()
        self.b.data_path.write_text(data_file('b2', goal={'rating': 1600}, cards=[{'id': 1}, {'id': 3}]))
        real_put = sync.Firebase.put

        def racing_put(firebase, name, value, etag):
            if name == 'data' and firebase is self.b.firebase and self.cloud()['rev'] == 'a2':
                self.a.data_path.write_text(data_file('a3', goal={'rating': 1800}, cards=[{'id': 1}]))
                self.a.tick()
            return real_put(firebase, name, value, etag)
        with patch.object(sync.Firebase, 'put', racing_put):
            self.b.tick()  # merges 1700 in, then loses the upload race to a3
        self.b.tick()
        merged = data_of(self.cloud()['text'])
        self.assertEqual(merged['goal'], {'rating': 1800})
        self.assertEqual([card['id'] for card in merged['cards']], [1, 3])

    def test_local_change_during_download_is_not_overwritten(self):
        self.a.data_path.write_text(data_file('r1', cards=[{'id': 1}]))
        self.a.tick()
        self.b.tick()
        self.a.data_path.write_text(data_file('a2', cards=[{'id': 1}, {'id': 2}]))
        self.a.tick()
        real_get = sync.Firebase.get

        def racing_get(firebase, name, etag=False):
            value = real_get(firebase, name, etag)
            if name == 'data':
                self.b.data_path.write_text(data_file('b2', cards=[{'id': 1}, {'id': 3}]))
            return value
        with patch.object(sync.Firebase, 'get', racing_get):
            self.b.tick()
        self.assertEqual(file_rev(self.b), 'b2')
        self.b.tick()
        self.assertEqual(sorted(card['id'] for card in data_of(self.b.data_path.read_text())['cards']), [1, 2, 3])

    def test_invalid_local_or_cloud_data_changes_nothing(self):
        self.a.data_path.write_text('{"broken"')
        self.a.tick()
        self.assertIn('não é um ficheiro', self.a.error)
        self.assertNotIn('data', FakeFirebase.store['users']['uid-1']['cp-coach'])
        self.a.data_path.write_text(data_file('r1', cards=[]))
        FakeFirebase.store = {'users': {'uid-1': {'cp-coach': {'data': {'rev': 'x', 'text': 'lixo'}}}}}
        self.a.tick()
        self.assertIn('não são válidos', self.a.error)
        self.assertEqual(file_rev(self.a), 'r1')

    def test_sessions_are_shared_and_owner_copy_wins(self):
        self.a.blocker.state['sessions'] = [{'id': 's1', 'mode': 'contest', 'start': 10, 'end': 20, 'violations': [], 'history_rescans': [35, 80]}]
        self.b.blocker.state['sessions'] = [{'id': 's2', 'mode': 'practice-ai', 'start': 5, 'end': 9, 'violations': [], 'history_rescans': []}]
        self.a.tick()
        self.b.tick()
        self.a.tick()
        for machine in (self.a, self.b):
            self.assertEqual([(s['id'], s['machine']) for s in machine.blocker.state['sessions']], [('s2', 'b'), ('s1', 'a')])
        self.assertEqual(self.b.blocker.state['sessions'][1]['history_rescans'], [])
        self.assertEqual(self.a.blocker.state['sessions'][1]['history_rescans'], [35, 80])
        self.a.blocker.state['sessions'][1].update(history_rescans=[], violations=[{'kind': 'histórico', 'key': 'k'}])
        self.a.tick()
        self.b.blocker.state['sessions'][1]['violations'] = []  # b cannot erase a's violation
        self.b.tick()
        self.a.tick()
        for machine in (self.a, self.b):
            self.assertEqual(len(machine.blocker.state['sessions'][1]['violations']), 1)
        self.b.machine = 'a'  # same hostname: ownership still goes by the random machine id
        self.b.blocker.state['sessions'][1]['violations'] = []
        self.b.tick()
        self.a.tick()
        self.assertEqual(len(self.a.blocker.state['sessions'][1]['violations']), 1)
        self.assertEqual(self.b.blocker.state['sessions'][1]['history_rescans'], [])
        before, saves = len(FakeFirebase.requests), self.a.blocker.saves
        self.a.tick()
        self.assertFalse([request for request in FakeFirebase.requests[before:] if request[0] == 'PUT'])
        self.assertEqual(self.a.blocker.saves, saves)

    def test_login_failure_and_bad_url_are_rejected_without_saving(self):
        fresh = self.computer('c', connect=False)
        with self.assertRaisesRegex(ValueError, 'INVALID_LOGIN_CREDENTIALS'):
            fresh.connect(self.base, 'key', 'me@example.com', 'wrong')
        for url in ('http://evil.example', 'https://x.firebaseio.com.evil.example', 'https://x.firebaseio.com/path', 'ftp://x.firebaseio.com', ''):
            with self.assertRaises(ValueError):
                fresh.connect(url, 'key', 'me@example.com', 'right')
        self.assertFalse(fresh.config_path.exists())
        self.assertEqual(sync.validate_database_url(' https://p-default-rtdb.europe-west1.firebasedatabase.app/ '), 'https://p-default-rtdb.europe-west1.firebasedatabase.app')

    def test_config_is_private_has_no_password_and_survives_restart(self):
        self.assertEqual(self.a.config_path.stat().st_mode & 0o777, 0o600)
        self.assertNotIn('right', self.a.config_path.read_text())
        self.a.data_path.write_text(data_file('r1', cards=[]))
        again = self.computer('a')
        self.assertTrue(again.configured())
        again.tick()  # signs in with the stored refresh token
        self.assertEqual(again.error, '')
        self.assertEqual(self.cloud()['rev'], 'r1')
        again.disconnect()
        stored = again.config_path.read_text()
        self.assertFalse(any(secret in stored for secret in ('refresh', 'api_key', 'me@example.com')))
        self.assertFalse(again.status()['configured'])
        self.assertTrue(again.data_path.exists())

    def test_reconnecting_same_account_keeps_deletions_made_meanwhile(self):
        self.a.data_path.write_text(data_file('r1', journal=[{'ts': 1}, {'ts': 2}]))
        self.a.tick()
        self.b.tick()
        self.b.disconnect()
        self.a.data_path.write_text(data_file('a2', journal=[{'ts': 2}]))
        self.a.tick()
        self.b.data_path.write_text(data_file('b2', journal=[{'ts': 1}, {'ts': 2}, {'ts': 3}]))
        self.b.connect(self.base, 'key', 'me@example.com', 'right')
        self.assertEqual(data_of(self.cloud()['text'])['journal'], [{'ts': 3}, {'ts': 2}])

    def test_unwritable_config_folder_does_not_stop_startup(self):
        with patch.object(sync, 'write_private', side_effect=PermissionError('só de leitura')):
            fresh = self.computer('d', connect=False)
            self.assertTrue(fresh.machine_id)
            with self.assertRaisesRegex(ValueError, 'guardar a configuração'):
                fresh.connect(self.base, 'key', 'me@example.com', 'right')
        self.assertFalse(fresh.configured())

    def test_expired_login_is_reported(self):
        self.a.config['refresh_token'] = 'revoked'
        self.a.firebase.id_token = None
        self.a.tick()
        self.assertIn('INVALID_REFRESH_TOKEN', self.a.error)


def file_rev(machine):
    return sync.file_rev(machine.data_path.read_text())


if __name__ == '__main__':
    unittest.main()

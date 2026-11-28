#!/usr/bin/env python3
"""Runs the Python monitor and the C++ monitor through the same HTTP requests and compares the answers.

    unshare -Ur --pid --fork --mount-proc python3 tests/monitor-parity.py build/cp-coach-monitor

Run it inside that namespace: the monitors then see no other process and cannot reach
sudo, so no real session, block or signal can come out of it. Each monitor gets its own
copy of the app folder and its own HOME.
"""
import json, os, shutil, subprocess, sys, tempfile, time
from pathlib import Path
from urllib.error import HTTPError
from urllib.request import Request, urlopen

REPO = Path(__file__).resolve().parent.parent
FILES = ['cp-coach.py', 'cp-tools-server.py', 'cp_coach_sync.py', 'cp-coach-hosts-helper', 'cp-tools.html', 'cp-coach-panel.html', 'cp-coach-downloads.js']
VOLATILE = {'id', 'start', 'heartbeat', 'deadline', 'now', 'time', 'end', 'history_rescans', 'machine_id', 'reason', 'gap_start', 'gap_end'}


def call(port, method, path, body=None, headers=None):
    request = Request('http://localhost:%d%s' % (port, path), data=body, method=method, headers=headers or {})
    try:
        with urlopen(request, timeout=20) as response:
            return response.status, dict(response.headers), response.read()
    except HTTPError as error:
        return error.code, dict(error.headers), error.read()


def shape(value):
    """The answer without what legitimately differs between two runs (times, random ids)."""
    if isinstance(value, dict):
        return {key: '*' if key in VOLATILE else shape(item) for key, item in value.items()}
    if isinstance(value, list):
        return [shape(item) for item in value]
    return value


def scenario(port, root):
    mark = {'X-CP-Tools': '1', 'Content-Type': 'application/json'}
    post = lambda path, body, headers=mark: call(port, 'POST', path, json.dumps(body).encode() if not isinstance(body, bytes) else body, headers)
    data = json.dumps({'cptools': 1, 'rev': 'abc', 'saved': 'x', 'data': {'k': 'é'}}, ensure_ascii=False).encode()
    steps = [
        ('page', lambda: call(port, 'GET', '/')),
        ('page desktop', lambda: call(port, 'GET', '/cp-tools.html?desktop=1')),
        ('no data', lambda: call(port, 'GET', '/data')),
        ('unknown', lambda: call(port, 'GET', '/nothing')),
        ('foreign host', lambda: call(port, 'GET', '/data', headers={'Host': 'evil.example'})),
        ('put unmarked', lambda: call(port, 'PUT', '/data', data)),
        ('put', lambda: call(port, 'PUT', '/data', data, mark)),
        ('get data', lambda: call(port, 'GET', '/data')),
        ('status', lambda: call(port, 'GET', '/blocker/status')),
        ('post unmarked', lambda: post('/blocker/stop', {}, {})),
        ('post list', lambda: post('/blocker/start', [1])),
        ('bad mode', lambda: post('/blocker/start', {'mode': 'x'})),
        ('bad minutes', lambda: post('/blocker/start', {'mode': 'contest', 'minutes': 0})),
        ('bad strictness', lambda: post('/blocker/start', {'mode': 'contest', 'strictness': 'x'})),
        ('preferences', lambda: post('/blocker/preferences', {'mode': 'contest', 'minutes': 45})),
        ('allowed', lambda: post('/blocker/allowed', {'allowed': 'Example.org\n*.codeforces.com'})),
        ('bad allowed', lambda: post('/blocker/allowed', {'allowed': ['not a host']})),
        ('reset allowed', lambda: post('/blocker/allowed', {'reset': True})),
        ('foreground', lambda: post('/blocker/foreground', {'pid': os.getpid()})),
        ('start free', lambda: post('/blocker/start', {'mode': 'practice-ai', 'minutes': 5})),
        ('start twice', lambda: post('/blocker/start', {'mode': 'practice-ai', 'minutes': 5})),
        ('background', lambda: post('/blocker/background', {})),
        ('stop free', lambda: post('/blocker/stop', {})),
        ('start contest', lambda: post('/blocker/start', {'mode': 'contest', 'minutes': 5, 'strictness': 'web'})),
        ('stop unconfirmed', lambda: post('/blocker/stop', {})),
        ('stop confirmed', lambda: post('/blocker/stop', {'confirmation': 'TERMINAR CONTEST'})),
        ('start strict', lambda: post('/blocker/start', {'mode': 'practice-no-ai', 'minutes': 5})),
        ('sync while strict', lambda: post('/sync/connect', {'database_url': 'http://localhost:9', 'api_key': 'k', 'email': 'e', 'password': 'p'})),
        ('stop strict', lambda: post('/blocker/stop', {})),
        ('sync bad url', lambda: post('/sync/connect', {'database_url': 'ftp://x', 'api_key': 'k', 'email': 'e', 'password': 'p'})),
        ('sync incomplete', lambda: post('/sync/connect', {'database_url': 'http://localhost:9'})),
        ('sync now', lambda: post('/sync/now', {})),
        ('sync disconnect', lambda: post('/sync/disconnect', {})),
        ('sync unknown', lambda: post('/sync/x', {})),
        ('post unknown', lambda: post('/blocker/x', {})),
    ]
    results = {}
    for name, step in steps:
        print('  ' + name, file=sys.stderr, flush=True)
        status, headers, body = step()
        kept = {key: headers.get(key) for key in ('X-CP-Tools', 'Cache-Control', 'Content-Type')}
        try:
            body = shape(json.loads(body)) if body else ''
        except ValueError:
            body = body.decode()
        results[name] = (status, kept, body)
    results['file'] = shape(json.loads((root / 'cp-coach-blocker.json').read_text()))
    results['file keys'] = list(json.loads((root / 'cp-coach-blocker.json').read_text())['sessions'][1])
    return results


def run(command, work, port):
    root, home = work / 'app', work / 'home'
    root.mkdir(parents=True), home.mkdir()
    for name in FILES:
        shutil.copy(REPO / name, root / name)
    env = dict(os.environ, HOME=str(home), XDG_CONFIG_HOME=str(home / '.config'))
    process = subprocess.Popen(command(root) + ['--port', str(port)], env=env, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
    try:
        for _ in range(100):
            try:
                call(port, 'GET', '/data')
                break
            except OSError:
                time.sleep(.1)
        return scenario(port, root)
    finally:
        process.terminate()  # the Python monitor finishes its history rescans first
        try:
            process.wait(5)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait()


def main():
    monitor = str(Path(sys.argv[1]).resolve())
    if os.path.exists('/proc/2') and len([name for name in os.listdir('/proc') if name.isdigit()]) > 20:
        sys.exit('Run this inside "unshare -Ur --pid --fork --mount-proc": see the top of the file.')
    with tempfile.TemporaryDirectory(prefix='cp-coach-parity-') as work:
        python = run(lambda root: [sys.executable, str(root / 'cp-coach.py'), '--monitor'], Path(work) / 'python', 18801)
        cpp = run(lambda root: [monitor, '--root', str(root)], Path(work) / 'cpp', 18802)
    different = [name for name in python if python[name] != cpp[name]]
    for name in different:
        print('DIFFERENT: %s\n  python: %s\n  c++:    %s' % (name, json.dumps(python[name], ensure_ascii=False)[:1500], json.dumps(cpp[name], ensure_ascii=False)[:1500]))
    print('%d steps compared, %d different' % (len(python), len(different)))
    sys.exit(1 if different else 0)


if __name__ == '__main__':
    main()

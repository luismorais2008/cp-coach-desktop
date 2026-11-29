#!/usr/bin/env python3
"""Feeds the same inputs to the Python implementation and to cpcoach-probe and compares the answers.

Temporary: it goes away together with the Python implementation.
"""
import importlib.machinery
import importlib.util
import itertools
import json
import random
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT))
sys.dont_write_bytecode = True


def load(name, filename):
    loader = importlib.machinery.SourceFileLoader(name, str(ROOT / filename))
    spec = importlib.util.spec_from_loader(name, loader)
    module = importlib.util.module_from_spec(spec)
    loader.exec_module(module)
    return module


coach = load('cp_coach_app', 'cp-coach.py')
helper = coach.helper
sync = coach.cp_coach_sync
rng = random.Random(2008)


def python_answer(fn, args):
    if fn == 'match_agent':
        return coach.agent_match(*args)
    if fn == 'is_ai_url':
        return coach.ai_url(args[0])
    if fn == 'history_domain':
        return coach.history_domain(args[0])
    if fn == 'browser_family':
        return coach.browser_family(args[0])
    if fn == 'dumps':
        return sync.dumps(args[0])
    if fn == 'file_revision':
        rev = sync.file_rev(args[0])
        return rev if isinstance(rev, str) else None
    if fn == 'merge3':
        conflicts = [0]
        merged = sync.merge3(sync.MISSING if args[0] is None else args[0][0], args[1], args[2], conflicts)
        return [merged, conflicts[0]]
    if fn == 'merge_files':
        text, conflicts = sync.merge_files(*args)
        return [json.loads(text)['data'], conflicts]
    if fn == 'merge_sessions':
        return sync.merge_sessions(*args)
    if fn == 'validate_database_url':
        try:
            return sync.validate_database_url(args[0])
        except ValueError:
            return None
    if fn == 'validate_allowed':
        try:
            return helper.validate_allowed(args[0])
        except ValueError as error:
            return dict(error=str(error))
    if fn == 'browser_policy':
        return json.dumps(helper.browser_policy(*args), ensure_ascii=False, indent=2)
    if fn == 'firewall_rules':
        return helper.nft_rules(*args)
    if fn == 'without_block':
        return helper.stripped(args[0])
    if fn == 'hosts_block':
        return helper.BLOCK
    if fn == 'domains':
        return dict(ai=helper.AI_DOMAINS, blocked=helper.DOMAINS, non_chat=sorted(helper.NON_CHAT_HOSTS),
                    google=helper.GOOGLE_SEARCH_DOMAINS, google_ai_paths=list(helper.GOOGLE_AI_PATHS),
                    duck_aliases=helper.DUCK_ALIASES, duck_search=helper.DUCK_SEARCH_HOSTS,
                    firefox_duck=list(helper.FIREFOX_DUCK_HOSTS), default_allowed=helper.DEFAULT_ALLOWED,
                    extra_ai_paths=[list(rule) for rule in helper.EXTRA_AI_PATHS])
    raise ValueError(fn)


def url_cases():
    hosts = list(helper.AI_DOMAINS) + sorted(helper.NON_CHAT_HOSTS) + rng.sample(helper.GOOGLE_SEARCH_DOMAINS, 25)
    hosts += ['codeforces.com', 'example.org', 'bing.com', 'www.bing.com', 'ya.ru', 'yandex.com', 'sub.yandex.ru',
              'www.google.co.uk', 'notgoogle.com', 'evilchatgpt.com', 'x.chatgpt.com', 'CHATGPT.COM', 'chatgpt.com.',
              'docs.anthropic.com', 'foo.openai.com', 'chat.openai.com', 'a.b.console.anthropic.com', 'bbc.co.uk',
              'a.b.com.br', 'localhost', '127.0.0.1', '[::1]', 'user:pw@claude.ai', 'claude.ai:8443', 'x@y@poe.com']
    paths = ['', '/', '/search', '/webhp', '/ai', '/ai/mode', '/async/folif', '/chat', '/copilotsearch', '/Chat/x',
             '/duckchat/v1', '/playground', '/playground/x', '/playgrounds', '/docs', '/docs/x', '/api-docs',
             '/documentation/', '/usage', '/alice', '/neuro', '/maps', '/a/b?c', '/x#frag?udm=50']
    queries = ['', '?udm=50', '?q=x&udm=50', '?udm=14', '?udm=50&udm=14', '?udm=', '?udm', '?ia=chat', '?ia=web',
               '?q=a+b&ia=chat-legacy', '?ia=ch%61t', '?u%64m=50', '?udm=5%30', '?x=1;udm=50', '?udm=50#f', '#udm=50',
               '?&&udm=50', '?udm=+50']
    schemes = ['https://', 'http://', 'HTTPS://', 'ftp://', 'file:///', 'chrome://', '', '//', 'https:', ' https://',
               'ht\ntps://']
    for host in hosts:
        yield 'https://' + host + '/'
        for _ in range(6):
            yield rng.choice(schemes) + host + rng.choice(paths) + rng.choice(queries)
    for host, path, query in itertools.product(hosts[-25:] + ['www.google.com', 'duckduckgo.com', 'platform.openai.com',
                                                             'platform.deepseek.com', 'html.duckduckgo.com'],
                                               paths, queries):
        yield 'https://' + host + path + query
    yield from ['', 'https://', 'https://[::1', 'https://::1]/', 'http://[v6]/x', 'not a url', 'https:///path',
                'https://é.com/', 'https://claude.ai\t/x', 'mailto:a@claude.ai', 'https://claude.ai?x', '\x00https://poe.com']


def agent_cases():
    names = sorted(coach.AGENT_NAMES) + ['claude-desktop', 'node', 'python3', 'python3.12', 'bash', 'sh', 'gh', 'g++',
                                         'vim', 'devin-remote', 'Claude', 'CODEX', 'claude-linux-x64', 'codex-linux-arm64-musl',
                                         'copilot-linux-x64-gnu', 'claude-linux', 'Jan_0.8.8_amd64.AppImage',
                                         'LM-Studio-0.3.9-x64.AppImage', 'lm studio-1.AppImage', 'GPT4All.AppImage',
                                         'TextEditor.AppImage', 'Jan.AppImage.cpp', 'cursor.AppImage', '', '.', '..']
    folders = ['', '/usr/bin/', '/home/u/.local/bin/', '/tmp/.mount_Jan123/', '/tmp/.mount_JanX6aB34/', '/tmp/.mount_lm-studioabc123/',
               '/tmp/.mount_EditorX6aB34/', '/home/u/.local/share/claude/versions/', '/x/@openai/codex/bin/',
               '/x/@anthropic-ai/claude-code/', '/x/@anthropic-ai/claude-code-notes/', '/x/@Google/Gemini-CLI/',
               './', '/a//b/./', '/x/@qwen-code/qwen-code/', '/claude/', '/x/claude/Versions/']
    arguments = [[], ['serve-web'], ['-m', 'aider'], ['-m', 'pip'], ['-m', 'llm', 'x'], ['-c', 'claude'], ['copilot', 'suggest'],
                 ['issue'], ['claude.cpp'], ['/tmp/claude'], ['/x/@github/copilot/index.js'], ['--flag', '/tmp/claude'],
                 ['/x/@sourcegraph/amp/index.js'], ['-m'], ['2.1.38']]
    for _ in range(6000):
        executable = rng.choice(folders) + rng.choice(names) if rng.random() < .8 else ''
        argv = [] if rng.random() < .05 else [rng.choice(folders) + rng.choice(names)] + rng.choice(arguments)
        appimage = '/home/u/' + rng.choice(names) if rng.random() < .2 else ''
        yield [executable, argv, appimage]


def random_value(depth=0):
    kind = rng.random()
    if depth > 2 or kind < .35:
        return rng.choice([0, 1, 2, 1.5, -3, True, False, None, '', 'a', 'b', 'é', 'x"y\\z\n', 1795891620.349, 2 ** 40])
    if kind < .6:
        return {rng.choice('abcde'): random_value(depth + 1) for _ in range(rng.randint(0, 4))}
    if kind < .85:
        key = rng.choice(['id', 'ts', 'key', 'other'])
        idents = rng.sample([1, 2, 3, 4, 5, 'a', 'b', 2.5], rng.randint(0, 5))
        return [{key: ident, 'v': random_value(depth + 1)} for ident in idents]
    return [random_value(depth + 1) for _ in range(rng.randint(0, 3))]


def mutate(value, depth=0):
    if rng.random() < .25:
        return random_value(depth)
    if isinstance(value, dict):
        result = {key: mutate(item, depth + 1) if rng.random() < .4 else item for key, item in value.items() if rng.random() > .15}
        if rng.random() < .3:
            result[rng.choice('abcdef')] = random_value(depth + 1)
        return result
    if isinstance(value, list):
        result = [mutate(item, depth + 1) if rng.random() < .4 else item for item in value if rng.random() > .15]
        if rng.random() < .3 and value and isinstance(value[0], dict):
            result.append(dict(value[0], v=random_value(depth + 1), **{key: rng.choice([7, 8, 'z']) for key in ('id', 'ts', 'key') if key in value[0]}))
        rng.random() < .2 and rng.shuffle(result)
        return result
    return value


def merge_cases():
    for _ in range(4000):
        base = random_value()
        yield 'merge3', [None if rng.random() < .15 else [base], mutate(base), mutate(base)]
    for _ in range(1500):
        def text(data):
            choice = rng.random()
            if choice < .05:
                return rng.choice(['', 'not json', '[]', '{"data": 3}', '{"rev": 5}'])
            return json.dumps({'cptools': 1, 'rev': 'r%d' % rng.randint(0, 9), 'data': data})
        base = {key: rng.choice([json.dumps(random_value()), 'plain text', None, 5]) for key in rng.sample('abcdef', rng.randint(0, 5))}
        def edit():
            result = {key: (json.dumps(mutate(json.loads(value))) if isinstance(value, str) and value != 'plain text' and rng.random() < .5 else value)
                      for key, value in base.items() if rng.random() > .15}
            if rng.random() < .3:
                result[rng.choice('abcdefg')] = rng.choice([json.dumps(random_value()), '{bad', None])
            return result
        yield 'merge_files', [text(base), text(edit()), text(edit())]
    for _ in range(1500):
        def sessions():
            return [{key: value for key, value in dict(id=rng.choice(['a', 'b', 'c', 'd', None, 7]), start=rng.choice([1, 2, 2, 3.5, None, 0]),
                                                        machine=rng.choice(['pc', '', None]), machine_id=rng.choice(['m1', 'm2', '', None]),
                                                        history_rescans=rng.choice([[], [5]]), n=rng.randint(0, 99)).items() if rng.random() > .2}
                    for _ in range(rng.randint(0, 5))]
        yield 'merge_sessions', [sessions(), sessions(), 'laptop', rng.choice(['m1', 'm2', 'm3'])]


def helper_cases():
    yield 'hosts_block', []
    hosts = ['codeforces.com', '*.codeforces.com', 'Example.ORG ', ' a.b-c.io', 'x', '', '1.2.3.4', '*.1.2.3.4', 'a..b', '-a.com', 'a-.com',
             'a.c0m', 'a.0com', 'a.b.c.d.e.f', 'http://a.com', 'a.com/x', '*.*.a.com', '*a.com', 'a_b.com', 'é.com', 'a.com:80', 'a' * 63 + '.com',
             'a' * 64 + '.com', '.'.join(['abcdefgh'] * 28) + '.com', '.'.join(['abcdefgh'] * 29) + '.com', 'a.b.', '*.com', 'xn--80ak6aa92e.com',
             'a.com\tb.com', 'A.COM', 'a.com', 'a.-', 'a.b-']
    for host in hosts:
        yield 'validate_allowed', [[host]]
    for _ in range(300):
        yield 'validate_allowed', [rng.sample(hosts, rng.randint(1, 4))]
        yield 'validate_allowed', ['\n'.join(rng.sample(hosts, rng.randint(1, 4)))]
    for value in ['', 'a.com\n', 'a.com\r\nb.org\n', '\n', [], ['a.com'] * 129, ['h%d.com' % i for i in range(128)], ['h%d.com' % i for i in range(129)],
                  None, 5, {}, {'a.com': 1}, [5], [['a.com']], [None], 'a.com\n\nb.com']:
        yield 'validate_allowed', [value]
    originals = [{}, {'HomepageLocation': 'https://example.org/', 'URLBlocklist': ['x'], 'QuicAllowed': True, 'é': 'ç€'},
                 {'policies': {'DisableTelemetry': True, 'Preferences': {'a.b': {'Value': 1}}, 'WebsiteFilter': {'Block': ['y']}}, 'other': [1, 2]},
                 {'policies': {'Preferences': {'network.http.http3.enable': {'Value': True}}, 'SearchEngines': {'Remove': ['Bing']}}}]
    for kind in ('chrome', 'firefox'):
        for original in originals:
            for allowed in (None, ['codeforces.com', '*.atcoder.jp', 'B.org'], helper.DEFAULT_ALLOWED):
                yield 'browser_policy', [kind, original, allowed]
    addresses = ['1.2.3.4', '10.0.0.1', '2606:4700::6810:84e5', '2606:4700:0:0:0:0:6810:84E5', '1.2.3.4', '::1', '255.255.255.255', '2001:db8::1']
    for _ in range(60):
        yield 'firewall_rules', [rng.choice([1000, 1, 4294967294]), rng.sample(addresses, rng.randint(0, len(addresses))), rng.random() < .5]
    lines = ['127.0.0.1 localhost\n', '# BEGIN cp-coach\n', '# END cp-coach\n', '  # BEGIN cp-coach  \n', '0.0.0.0 chatgpt.com\n', ':: www.claude.ai\n',
             '0.0.0.0  chatgpt.com\n', '0.0.0.0 example.org\n', '52.1.2.3 noai.duckduckgo.com\n', '2a00::1\tnoai.duckduckgo.com\n',
             'x noai.duckduckgo.com\n', '52.1.2.3 noai.duckduckgo.com extra\n', '\n', '# comment\n', '0.0.0.0 chatgpt.com', '\t:: chatgpt.com \r\n',
             '0.0.0.0 openai.com\n', '# END cp-coach']
    for _ in range(1500):
        yield 'without_block', [''.join(rng.choices(lines, k=rng.randint(0, 12)))]
    yield 'without_block', ['127.0.0.1 localhost\n' + helper.BLOCK + '# tail\n']


def cases():
    yield 'domains', []
    yield from helper_cases()
    for url in url_cases():
        yield 'is_ai_url', [url]
        try:  # Python raises on hosts with unbalanced or non-IP brackets; C++ reports no domain
            coach.history_domain(url)
        except ValueError:
            continue
        yield 'history_domain', [url]
    for label in ['Chromium: /home/u/.config/google-chrome/Default', 'Chromium: /home/u/.config/BraveSoftware/x', 'Firefox: abc.default',
                  'Chromium: /home/u/.config/chromium/Default', 'Chromium: /x/microsoft-edge', 'Other: thing', 'plain', 'Chromium: /x/opera',
                  'Chromium: /x/vivaldi/Chrome', '']:
        yield 'browser_family', [label]
    for case in agent_cases():
        yield 'match_agent', case
    yield from merge_cases()
    for value in [1, 1.0, 1.5, -0.0, 1e-7, 123456789.125, 1795891620.349, 2 ** 53, 'é€😀', '\x00\x1f\x7f"\\/', [], {}, {'b': 1, 'a': [None, True]},
                  0.1, 1 / 3, 5e-324]:
        yield 'dumps', [value]
    for text in ['', '{"rev":"abc"}', '{"rev":5}', '[1]', 'x', '{"rev":null}', '{"a":1}', '"s"']:
        yield 'file_revision', [text]
    for url in ['https://p-default-rtdb.firebaseio.com', ' https://p.europe-west1.firebasedatabase.app/ ', 'http://p.firebaseio.com',
                'https://firebaseio.com', 'https://evil.com/x.firebaseio.com', 'http://127.0.0.1:9000', 'http://localhost:9000/',
                'https://localhost', 'https://u@p.firebaseio.com', 'https://p.firebaseio.com/path', 'https://p.firebaseio.com?x=1',
                'https://P.FirebaseIO.com:443', '', 'p.firebaseio.com', 'https://p.firebaseio.com/#frag', 'https://:pw@p.firebaseio.com',
                '\u00a0https://p.firebaseio.com\u00a0 ', 'https://p.firebaseio.com/\u00a0x']:
        yield 'validate_database_url', [url]


def main():
    requests = [dict(fn=fn, args=args) for fn, args in cases()]
    lines = ''.join(json.dumps(request) + '\n' for request in requests)
    output = subprocess.run([sys.argv[1]], input=lines, capture_output=True, text=True, check=True).stdout.splitlines()
    if len(output) != len(requests):
        sys.exit('probe answered %d of %d requests' % (len(output), len(requests)))
    failures = 0
    for request, line in zip(requests, output):
        try:
            expected = json.loads(json.dumps(python_answer(request['fn'], json.loads(json.dumps(request['args'])))))
        except Exception as error:  # the Python side raising is reported, not hidden
            expected = 'raised ' + type(error).__name__
        actual = json.loads(line)
        same = json.dumps(expected) == json.dumps(actual)
        if not same:
            failures += 1
            if failures <= 15:
                print('MISMATCH %s\n  python: %s\n  c++:    %s' % (json.dumps(request)[:400], json.dumps(expected)[:300], json.dumps(actual)[:300]))
    print('%d cases, %d mismatches' % (len(requests), failures))
    sys.exit(1 if failures else 0)


if __name__ == '__main__':
    main()

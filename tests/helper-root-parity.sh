#!/bin/bash
# Runs the Python helper and the C++ helper as root through the same verbs and
# compares what each leaves behind. Everything happens inside private mount and
# network namespaces on copies of /etc, /run and /var/lib/cp-coach, so the real
# system is not changed. Needs sudo, unshare and nft.
#
#   tests/helper-root-parity.sh build/cp-coach-hosts-helper
set -euo pipefail
cpp=$(realpath "${1:?path to the built cp-coach-hosts-helper}")
repo=$(cd "$(dirname "$0")/.." && pwd)
work=$(mktemp -d)
[ -n "${KEEP:-}" ] && echo "kept in $work" || trap 'sudo rm -rf "$work"' EXIT

cat > "$work/inside.sh" <<'INSIDE'
set -uo pipefail
helper=$1 out=$2 scratch=$3 scenario=$4
mkdir -p "$scratch/var" "$out"
cp -a /etc "$scratch/etc"
cat /etc/resolv.conf > "$scratch/resolv.conf"; rm -f "$scratch/etc/resolv.conf"; mv "$scratch/resolv.conf" "$scratch/etc/resolv.conf"   # usually a link into /run
mount --bind "$scratch/etc" /etc
mount -t tmpfs -o mode=755 tmpfs /run
mount --bind "$scratch/var" /var/lib
mkdir -p /etc/firefox/policies && echo '{"policies": {"DisableTelemetry": true}}' > /etc/firefox/policies/policies.json
export SUDO_UID=4242
id=aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa
now=$6
restriction="{\"id\":\"$id\",\"start\":$now,\"deadline\":$((now + 3600)),\"mode\":\"contest\"}"
step=0
verb() {  # verb [request]
    step=$((step + 1))
    local name; name=$(printf '%02d-%s' "$step" "$1")
    printf '%s' "${2-}" | "$helper" "$1" > "$out/$name.out" 2> "$out/$name.err"; echo "exit $?" >> "$out/$name.out"
    mkdir -p "$out/$name"
    cp /etc/hosts "$out/$name/hosts"
    for file in /etc/opt/chrome/policies/managed/cp-coach.json /etc/chromium/policies/managed/cp-coach.json /etc/firefox/policies/policies.json \
                /run/cp-coach-strict.json /var/lib/cp-coach/restriction.json /var/lib/cp-coach/emergency-journal.json /var/lib/cp-coach/browser-policies.json; do
        [ -e "$file" ] && { stat -c '%a %u %g' "$file"; cat "$file"; } > "$out/$name/$(echo "$file" | tr / _)"
    done
    nft list table inet cp_coach > "$out/$name/nft" 2>/dev/null || true
}
verb status
if [ "$scenario" = plain ]; then
    verb apply "{\"restriction\":$restriction}"
    verb status
    verb journal
    verb apply "{\"restriction\":$restriction}"
    verb finish "{\"id\":\"bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb\"}"
    verb finish "{\"id\":\"$id\"}"
    verb apply
    verb remove
    verb journal
else
    verb apply-strict "{\"allowed\":[\"codeforces.com\",\"*.atcoder.jp\",\"example.org\"],\"restriction\":$restriction}"
    verb apply-strict "{\"allowed\":[\"codeforces.com\",\"*.atcoder.jp\",\"example.net\"],\"restriction\":$restriction}"
    verb strict-status
    verb status
    verb refresh
    nft add rule inet cp_coach output accept
    verb strict-status
    verb refresh
    verb interrupt "{\"id\":\"$id\"}"
    verb strict-status
    verb journal
    verb apply-strict '{"allowed":["1.2.3.4"]}'
    verb apply-strict '{bad'
    : > "$out/$(printf '%02d' $step)-apply-strict.err"   # only the wording of the JSON error differs
    verb remove
fi
verb nonsense
chown -R "$5" "$out"
INSIDE

now=$(date +%s)
for scenario in plain strict; do
    for kind in python cpp; do
        helper=$cpp; [ $kind = python ] && helper=$repo/cp-coach-hosts-helper
        network=; [ $scenario = strict ] && network=-n   # "plain" needs DNS for noai.duckduckgo.com
        sudo unshare -m $network bash "$work/inside.sh" "$helper" "$work/$scenario-$kind" "$work/copy/$scenario-$kind" $scenario "$(id -u)" "$now"
    done
done

# Session ids, times and the firewall fingerprint legitimately differ between runs.
python3 - "$work" <<'NORMALISE'
import json, re, sys
from pathlib import Path
for path in Path(sys.argv[1]).glob('[ps]*-[pc]*/**/*'):
    if not path.is_file():
        continue
    text = path.read_text()
    lines = text.split('\n')
    for index, line in enumerate(lines):
        try:
            value = json.loads(line)
        except ValueError:
            continue
        def scrub(item, key=''):
            if isinstance(item, dict):
                return {name: scrub(inner, name) for name, inner in sorted(item.items())}
            if isinstance(item, list):
                return [scrub(inner) for inner in item]
            random_id = isinstance(item, str) and re.fullmatch('[0-9a-f]{32}', item) and len(set(item)) > 1
            clock = isinstance(item, float) and not item.is_integer()
            return '<varies>' if random_id or clock or key in ('time', 'fingerprint') else item
        lines[index] = json.dumps(scrub(value), sort_keys=True, ensure_ascii=False)
    path.write_text('\n'.join(lines))
NORMALISE
status=0
# Guard against both helpers merely failing the same way.
grep -q '"active": true' "$work/plain-cpp/02-apply.out" && grep -q '"nft": true' "$work/strict-cpp/04-strict-status.out" \
    && grep -q '"nft": false' "$work/strict-cpp/07-strict-status.out" || { echo "the scenario did not run as intended"; cat "$work"/strict-cpp/*.err; status=1; }
for scenario in plain strict; do
    if diff -r "$work/$scenario-python" "$work/$scenario-cpp" > "$work/$scenario.diff"; then
        echo "$scenario: identical ($(find "$work/$scenario-cpp" -type f | wc -l) files compared)"
    else
        status=1; echo "$scenario: DIFFERENT"; head -c 6000 "$work/$scenario.diff"
    fi
done
exit $status

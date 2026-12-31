#!/usr/bin/env bash
# Regenerate the upstream issue/PR inventory used by upstream-sweep-2026-12.md and cross-reference
# it against this repository. It COUNTS; it does not decide. Dispositions are written by a human in
# upstream-sweep-2026-12.md / issue-triage-log.md / feature-backlog.md.
#
# Unauthenticated GitHub API budget: core 60/hour, search 10/minute. This makes 8 search calls and
# paces them 8s apart, so it is safe to run twice in an hour. If you have a token, export
# GITHUB_TOKEN and it will be sent (budget 5000/hour).
set -euo pipefail

API=https://api.github.com
REPO=fritzing/fritzing-app
OUT="${OUT:-/tmp/upstream-sweep}"
AUTH=()
if [ -n "${GITHUB_TOKEN:-}" ]; then AUTH=(-H "Authorization: Bearer $GITHUB_TOKEN"); fi

# Resolve where this script lives BEFORE anything changes directory: the repo root is needed
# below, and a relative $0 stops resolving the moment we cd -- the cwd-leak class of bug that
# this file's own guidance warns about (and that this script shipped with once).
SCRIPT_DIR=$(cd -- "$(dirname -- "$0")" && pwd)

mkdir -p "$OUT"
cd "$OUT"

fetch() { # fetch <outfile> <query>
  local o="$1" q="$2" code
  code=$(curl -sS -m 40 -H 'Accept: application/vnd.github+json' "${AUTH[@]+"${AUTH[@]}"}" \
                 -o "$o" -w '%{http_code}' "$API/search/issues?q=repo:$REPO+$q&per_page=100")
  printf '%s  %s  HTTP %s\n' "$(date +%H:%M:%S)" "$o" "$code"
  [ "$code" = "200" ] || { echo "FAILED: $q"; exit 1; }
  sleep 8
}

# SKIP_FETCH=1 re-analyse the JSON already in $OUT -- handy when you changed the analysis half and
# do not want to spend API budget (the unauthenticated search budget is 10 calls a minute).
if [ "${SKIP_FETCH:-0}" != "1" ]; then
# 5 pages of open issues (the total is printed from the payload, never hard-coded here), 1 of open
# PRs, 1 of recently closed issues. `sort=created` keeps the newest first, which is what the sweep
# cares about: anything opened since the last sweep has to be dispositioned.
for p in 1 2 3 4 5; do fetch "issues_p$p.json" "is:issue+is:open&sort=created&order=desc&page=$p"; done
fetch "prs_open.json"              "is:pr+is:open"
fetch "issues_closed_recent.json"  "is:issue+is:closed+closed:%3E2025-06-01&sort=updated&order=desc"
fi

REPO_ROOT="$(git -C "$SCRIPT_DIR/../.." rev-parse --show-toplevel)"
cd "$REPO_ROOT"
python3 - "$OUT" <<'PY'
import glob, io, json, os, re, subprocess, sys, collections

out = sys.argv[1]


def items(pat):
    got = []
    for f in sorted(glob.glob(os.path.join(out, pat))):
        got += json.load(io.open(f, encoding='utf-8')).get('items', [])
    return got


iss = {i['number']: i for i in items('issues_p*.json')}
prs = {i['number']: i for i in items('prs_open.json')}
closed = {i['number']: i for i in items('issues_closed_recent.json')}
print('open issues=%d  open PRs=%d  closed since 2025-06-01=%d' % (len(iss), len(prs), len(closed)))

# Numbers this repository already refers to -- docs and commit messages. NOTE: a hit here is a
# pointer to look at, NOT proof we fixed it (our own PR numbering collides with upstream issue
# numbers). Every disposition still needs the measurement behind it.
docs = subprocess.run(['git', 'grep', '-ho', r'#[0-9]\{3,4\}', '--', 'docs'],
                      capture_output=True, text=True).stdout
log = subprocess.run(['git', 'log', '--all', '--format=%s %b'], capture_output=True, text=True).stdout
ours = set(int(m) for m in re.findall(r'#(\d{3,4})', docs + log))

yb = collections.Counter(i['created_at'][:4] for i in iss.values())
print('open issues by creation year:', dict(sorted(yb.items())))

print('\nopen PRs with no #NNNN reference anywhere in this repo:')
for n in sorted(n for n in prs if n not in ours):
    p = prs[n]
    print('  #%d %s%s upd=%s c=%d' % (n, '[DRAFT] ' if p.get('draft') else '',
                                      p['title'][:74], p['updated_at'][:10], p['comments']))

fresh = sorted((i for i in iss.values() if i['created_at'][:10] >= '2026-10-01'),
               key=lambda i: -i['number'])
print('\nissues opened since 2026-10-01 (%d):' % len(fresh))
for i in fresh:
    print('  #%d %s c=%d %s' % (i['number'], i['created_at'][:10], i['comments'], i['title'][:74]))

KW = {
    'crash/freeze': r'crash|segfault|freeze|freez|hang|not responding|deadlock|abort',
    'build/package': r'build fail|cannot build|compile|cmake|installer|\.deb|rpm|homebrew|macos|snap|flatpak',
    'accessibility': r'accessib|screen ?reader|jaws|nvda|keyboard only|blind',
    'pcb/multi-layer': r'multi.?layer|4 layer|6 layer|more layers|inner layer|signal layer',
    'gerber/fab': r'gerber|excelon|drill|centroid|bom|pick.?and.?place|jlcpcb|fabricat',
    'parts editor': r'parts? editor|part editor|fzp|fzpz|schematic symbol',
    'routing/drc': r'route|routing|ratsnest|airwire|\bdrc\b|clearance|short',
    'simulation': r'simulat|ngspice|spice|oscilloscope|transient',
    'save/load': r'\.fzz|\bsave\b|\bload\b|corrupt|cannot open|recover|autosave',
    'performance': r'\bslow\b|\blag|unresponsive|perf|takes forever',
    '3d/print/export': r'3d ?print|\bstl\b|\bstep\b|export',
}
rows = collections.defaultdict(list)
for i in iss.values():
    txt = (i['title'] + ' ' + (i.get('body') or ''))[:4000].lower()
    for k, pat in KW.items():
        if re.search(pat, txt):
            rows[k].append(i)
print('\nkeyword buckets (non-exclusive):')
for k in sorted(rows, key=lambda k: -len(rows[k])):
    lst = sorted(rows[k], key=lambda i: -i['number'])
    print('  %-18s %3d   newest: %s' % (k, len(lst), ', '.join('#%d' % x['number'] for x in lst[:6])))

with io.open(os.path.join(out, 'issues.tsv'), 'w', encoding='utf-8') as f:
    for n in sorted(iss, reverse=True):
        i = iss[n]
        f.write('%d\t%s\t%s\t%d\t%s\t%s\t%s\n' % (
            n, i['created_at'][:10], i['updated_at'][:10], i['comments'],
            'MENTIONED' if n in ours else '-',
            ' | '.join(l['name'] for l in i['labels']), i['title'].replace('\t', ' ')))
with io.open(os.path.join(out, 'prs.tsv'), 'w', encoding='utf-8') as f:
    for n in sorted(prs, reverse=True):
        p = prs[n]
        f.write('%d\t%s\t%s\t%d\t%s\t%s\t%s\n' % (
            n, p['created_at'][:10], p['updated_at'][:10], p['comments'],
            'DRAFT' if p.get('draft') else 'open',
            'MENTIONED' if n in ours else '-', p['title'].replace('\t', ' ')))
print('\nwrote %s/issues.tsv and %s/prs.tsv' % (out, out))
PY

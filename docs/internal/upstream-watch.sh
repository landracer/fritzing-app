#!/usr/bin/env bash
#
# upstream-watch.sh — has anything arrived upstream since we last looked?
#
# WHY THIS EXISTS
# The standing risk on a fork is not that upstream moved yesterday. It is that a fix lands upstream (or
# in an upstream PR someone reviews) while we are mid-flight, and nobody notices until a conflict months
# later. That risk is worse when upstream is quiet: upstream develop took zero commits between
# 2026-07-17 and 2026-12-31, so "nothing to check" feels true and is exactly the wrong habit. This script
# gives the check a memory, so the answer is a diff against the last look rather than a re-read of 468
# issues -- which is the difference between a 2-minute habit and a chore nobody does.
#
# WHAT IT ANSWERS
#   1. Are there commits on upstream develop whose content our tree does not have? (patch-id, not titles)
#   2. Which PRs have been MERGED upstream since the last look?  <- the "arrives fixed later" case
#   3. Which issues/PRs have been UPDATED since the last look?    <- new reports, new reviewer info
# It reports; it does not decide. Dispositioning goes in docs/internal/upstream-sweep-2026-12.md (or the
# next month's file), one line per item naming the measurement -- see docs/internal/upstream-sweep.sh,
# which builds the full inventory when you need the whole backlog rather than the delta.
#
# USAGE
#   bash docs/internal/upstream-watch.sh              # report only
#   bash docs/internal/upstream-watch.sh --record     # report, then store today as the last look
#   SKIP_FETCH=1 bash docs/internal/upstream-watch.sh # analyse without touching the network for git
#   TOP=25 bash docs/internal/upstream-watch.sh       # show more titles per section
#
# EXIT STATUS  0 = nothing new · 10 = upstream commits we lack · 11 = merged-PR activity to review
# (10/11 are advisory: wire it into a schedule as a warning. Failing CI because upstream is alive teaches
# nobody anything.)
#
# NOTES
#   - The API calls work unauthenticated (low rate limit). Export GITHUB_TOKEN to raise the ceiling.
#   - The marker file records "<sha> <date>"; the date drives the API queries, the sha drives the diff.

set -uo pipefail

ROOT=$(git rev-parse --show-toplevel 2>/dev/null) || { echo "not inside a git repo" >&2; exit 2; }
cd "$ROOT" || exit 2

UPSTREAM_REMOTE=${UPSTREAM_REMOTE:-origin}
UPSTREAM_REPO=${UPSTREAM_REPO:-fritzing/fritzing-app}
UPSTREAM_BRANCH=${UPSTREAM_BRANCH:-develop}
TOP=${TOP:-12}
RECORD=0
[ "${1:-}" = "--record" ] && RECORD=1
MARKER="docs/internal/upstream-last-checked.txt"
API="https://api.github.com"
AUTH=()
[ -n "${GITHUB_TOKEN:-}" ] && AUTH=(-H "Authorization: Bearer $GITHUB_TOKEN")

say() { printf '%s\n' "$*"; }
hr()  { printf -- '----------------------------------------\n'; }

# ---- the memory -------------------------------------------------------------
mark_sha=""
mark_date=""
if [ -f "$MARKER" ]; then
	read -r mark_sha mark_date <"$MARKER" || true
fi
if [ -z "$mark_date" ]; then
	mark_date=$(git log -1 --format=%cd --date=short "$UPSTREAM_REMOTE/$UPSTREAM_BRANCH" 2>/dev/null || date -d '90 days ago' +%F)
	say "no marker yet -- assuming we last looked at $mark_date (the upstream tip's date)."
	say "run with --record once you have read this output."
fi
say "upstream:   $UPSTREAM_REPO  ($UPSTREAM_REMOTE/$UPSTREAM_BRANCH)"
say "last look:  ${mark_sha:-<none>}  ${mark_date}"

# ---- fetch ------------------------------------------------------------------
if [ "${SKIP_FETCH:-0}" = "1" ]; then
	say "fetch:      skipped (SKIP_FETCH=1) -- results are as of the last fetch"
else
	if git fetch --quiet "$UPSTREAM_REMOTE" "$UPSTREAM_BRANCH" 2>/dev/null; then
		say "fetch:      ok"
	else
		say "fetch:      FAILED (offline?) -- reporting from local refs"
	fi
fi

rc=0
tip=$(git rev-parse "$UPSTREAM_REMOTE/$UPSTREAM_BRANCH" 2>/dev/null)
if [ -z "$tip" ]; then say "cannot resolve $UPSTREAM_REMOTE/$UPSTREAM_BRANCH"; exit 2; fi
say "tip now:    ${tip:0:12}"

# ---- 1. commits we do not have (by content, not by subject) -----------------
hr
say "1. COMMITS on upstream/$UPSTREAM_BRANCH not present in our tree"
say "   (git cherry judges by patch-id: '-' = our tree already carries that change,"
say "    '+' = genuinely new content, which is the only kind worth reading)"
if [ -n "$mark_sha" ] && git merge-base --is-ancestor "$mark_sha" "$tip" 2>/dev/null; then
	window="$mark_sha..$tip"
	window_note="since the marker"
else
	# No marker yet, or it was rebased away: judge the whole branch by patch-id instead. That number is
	# the branch's entire history, so label it as such -- reporting "4684 commits since the marker" on a
	# first run reads like a crisis and teaches you to ignore the script.
	window="$tip"
	window_note="whole branch (no usable marker yet)"
fi
cherry=$(git cherry -v HEAD "$tip" 2>/dev/null)
newlist=$(printf '%s\n' "$cherry" | awk '$1=="+"' | sed -n "1,${TOP}p")
total_new=$(printf '%s\n' "$cherry" | awk '$1=="+"' | wc -l | tr -d ' ')
count_window=$(git rev-list --count "$window" 2>/dev/null || echo '?')
say "   commits $window_note: $count_window · of those, not in our tree by patch-id: $total_new"
if [ -n "$newlist" ]; then
	printf '%s\n' "$newlist" | sed 's/^/   /'
	rc=10
else
	say "   none -- anything new upstream is not yet in our tree, or already merged in some form"
fi

# ---- helper for the API sections -------------------------------------------
# search "<qualifiers>" "<heading>" [quiet-rc]
search() {
	local q="$1" heading="$2" out total
	out=$(curl -sS -m 30 -H 'Accept: application/vnd.github+json' "${AUTH[@]}" \
		--get "$API/search/issues" \
		--data-urlencode "q=repo:$UPSTREAM_REPO $q" \
		--data-urlencode "per_page=$TOP" \
		--data-urlencode "sort=updated" \
		--data-urlencode "order=desc" 2>/dev/null)
	total=$(printf '%s' "$out" | jq -r '.total_count // "ERR"' 2>/dev/null)
	hr
	say "$heading  (since $mark_date)"
	if [ -z "$total" ] || [ "$total" = "ERR" ] || [ "$total" = "null" ]; then
		say "   API unavailable or rate-limited -- re-run with GITHUB_TOKEN exported"
		printf '%s' "$out" | jq -r '.message // empty' 2>/dev/null | sed 's/^/      /'
		return 0
	fi
	say "   $total item(s)"
	printf '%s' "$out" \
		| jq -r '.items[]? | "#\(.number)  \(.state)  created \(.created_at[:10])  \(.title[0:74])"' 2>/dev/null \
		| sed 's/^/   /'
	if [ "$total" != "0" ] && [ -z "${3:-}" ]; then rc=11; fi
	return 0
}

# ---- 2. the "arrived fixed" case -------------------------------------------
search "is:pr is:merged merged:>=$mark_date" \
	"2. MERGED UPSTREAM since the last look  <-- the 'arrives fixed later' case"

# ---- 3+4. everything that moved (advisory only: do not flip rc on these) ----
search "is:pr updated:>=$mark_date"    "3. PRS UPDATED since the last look"    quiet
search "is:issue updated:>=$mark_date" "4. ISSUES UPDATED since the last look" quiet

hr
say "reading list: docs/internal/upstream-sweep-2026-12.md (disposition table + the rules that keep"
say "the 2014-16 mass from being re-litigated). Full backlog inventory:"
say "    bash docs/internal/upstream-sweep.sh"
if [ "$RECORD" = "1" ]; then
	printf '%s %s\n' "$tip" "$(date +%F)" >"$MARKER"
	say "recorded: $MARKER -> ${tip:0:12} $(date +%F)"
	say "commit the marker file so the next session inherits the memory."
else
	say "nothing recorded. Re-run with --record after reading this, or the same items come back"
	say "next time -- which is how a useful habit turns into a script nobody runs."
fi
say "exit: $rc"
exit "$rc"

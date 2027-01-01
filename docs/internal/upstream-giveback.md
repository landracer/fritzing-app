# Upstream give-back pack — what we owe fritzing/fritzing-app and how to send it

The point of this file is that a give-back should be **assembled once, verified, and then trivial to
send**, rather than re-derived in a rush every time someone remembers to be a good citizen. Everything
here is already built and tested.

**Sending status (2026-12-31): the token authenticates but upstream is read-only.** `gh auth status` now
logs in as `landracer`, so the earlier *"the token in default is invalid"* is gone — but the token is a
**fine-grained PAT scoped to `landracer/fritzing-app`**, and on upstream it reports
`{"admin":false,"maintain":false,"pull":true,"push":false,"triage":false}`. So all three sends fail with
*"Resource not accessible by personal access token"* (`addComment`, `createPullRequest`). Git is unaffected
— it goes over SSH, which is why pushes worked all day while the API did not.

**One scope change unblocks everything:** add `fritzing/fritzing-app` to the token's repository access with
*Issues: read & write* + *Pull requests: read & write* (or switch to a classic `public_repo` token). The
three bodies are extracted and reproducible; nothing needs re-deriving.

## State

| # | Item | Upstream refs | Form | Ready? |
|---|---|---|---|---|
| 1 | Pick-and-place file contract: rotation frame/range, THT detection, missing parts, **+ 14 tests** | #4351/#4353/#4355, fixes #4352/#4354/#4356 (krperry) | **PR** — branch `upstream/cpl-contract` at `bf5d19a4` (pushed) | yes, verified on upstream's tree |
| 2 | The same rotation bug in the IPC-D-356 exporter | none (nobody had looked) | folded into #1 (see why below) | yes |
| 3 | Empty-circuit ngspice crash | #4344, PR #4345 (sadra-barikbin) | **comment**, not a PR — it is their fix; ours is the same guard re-derived | text below |
| 4 | A *different* simulator crash class | PR #4347 (jstbyte) | no action, just a disposition (§dispositions) | n/a |
| 5 | Real per-board gerbers (the panelizer's missing half) | none | future PR = **P0** of `docs/design/multilayer-pcb.md` | not yet built |
| 6 | Net-aware copper fill so DRC can see a pour | #4338 (closed as designed) | future PR = **P6** of the same plan | not yet built |
| 7 | Stop silently dropping unknown layer ids on load | none | future PR = **P7** of the same plan | not yet built |

## Item 1 — verified, not assumed

`upstream/cpl-contract` is a real branch on `landracer`, one commit on top of upstream's current tip
(`5aa56a51`), and I did not merely eyeball the conflict surface:

```sh
git worktree add -b upstream/cpl-contract /tmp/ub origin/develop
git -C /tmp/ub cherry-pick -x --no-commit afd243fb    # 2 conflicts: pri/svg.pri, tests/auto/auto.pro
# resolve by hand: our versions reference fork-only files (fabexporter.cpp, 19 test suites)
# build OUT OF TREE (AGENTS 3) and note the run form: this suite is QTEST_GUILESS_MAIN, so it
# takes NO -platform arg -- hand it one and it prints its help and exits without testing anything.
mkdir -p /tmp/bt && ( cd /tmp/bt && qmake6 /tmp/ub/tests/auto/test_pickandplace/test_pickandplace.pro 
  && make -j8 )
/tmp/bt/test_pickandplace                        # -> Totals: 16 passed, 0 failed
```

**8 files, +811/−96.** `gerbergenerator.cpp` is **+50/−92** — the decisions left the untestable file and
went into `src/svg/pickandplace.{h,cpp}` (pure QtCore), which is the whole reason a suite for this is
possible at all: `gerbergenerator.cpp` cannot be linked headlessly.

Two things this exercise caught that the fork-only version could not have:

1. **The `ipc_d_356.cpp` fix has to travel in the same PR as the guard test.** Our suite contains a guard
   that greps every shipped fab writer for a hand-rolled `atan2(m1x, m1y)`. Upstream's
   `ipc_d_356.cpp:162` still hand-rolls it (`int ccw_angle = round(atan2(...)); // ... from
   GerberGenerator::exportPickAndPlace`), so a PR carrying the test without the IPC fix **fails its own
   guard**. Sending the two together is also the honest unit of behaviour: one file format, one rule.
2. **The guard needed one portability fix, which is a real (small) bug in our own suite.** It asserted
   each listed writer was readable, so on a tree without `src/svg/fabexporter.cpp` — i.e. upstream, or
   any fork without the panelizer — it failed on a file that legitimately does not exist. It now skips an
   absent writer and still **hard-fails when the repo root cannot be found**, which is the only state in
   which it could ever have silently stopped covering anything (AGENTS §5's silent-skip trap).
   Re-verified after the change: 16/16 green here, and planting a hand-rolled `atan2` back into
   `ipc_d_356.cpp` still fails it by name.

### PR body (paste-ready)

> **Pick-and-place: fix the rotation frame, THT detection and missing parts — with tests**
>
> Re-derives the three fixes from #4352/#4354/#4356 (#4351/#4353/#4355, krperry — the findings and the
> fix shape are theirs, this just adds the test coverage and the two extra call sites).
>
> The rotation bug is not one bad call site: the CPL file's **X/Y columns are written mirrored in Y**
> (Gerber/CPL are math-positive Y-up) while the Rotation column carried `atan2(m12, m11)`, a *clockwise*
> scene measurement. A mirror negates an angle, so every rotated part landed reflected about X on the
> picker. The header string in the same function already promises *"Rotation in degree (0-360, math.
> pos.)"* and the code delivered (−180, 180] — the promise was a literal nothing tested.
>
> The three decisions (rotation, mount technology, whether a part is listed at all) move into
> `src/svg/pickandplace.{h,cpp}`: pure QtCore, no widgets, no `QSvgRenderer`. That is not tidiness —
> `gerbergenerator.cpp` pulls in the sketch widgets and cannot be linked into a headless suite, so
> outside that file there is nowhere to put a test.
>
> `tests/auto/test_pickandplace` adds 14 tests: rotation frame + range + wrap, the 3×4 matrix a real
> board produces, THT detected through an unrecognised package name, sort order, the header contract,
> the mirrored-transform limitation (pinned, not guessed — a mirrored transform has no honest single
> angle), and a guard that fails if any shipped fab writer re-derives the angle by hand. That guard is
> why `ipc_d_356.cpp` is in this PR: it had the same line, copied with the comment
> `// from GerberGenerator::exportPickAndPlace`, and no test.
>
> Every fix was mutation-tested: break it, and the named test fails.
>
> **Caveat on verification:** built and 16/16 green on this tree's Qt, but `phoenix.pro` caps
> `QT_MOST=6.10.10` and my box runs 6.12, so I could not run the full application build against
> `develop` — CI is the verifier for the app target. The test suite builds standalone with no app
> dependency (`qmake6 tests/auto/test_pickandplace/test_pickandplace.pro && make && ./test_pickandplace`).

### Opening it

```sh
cd /home/sysadmin/Documents/git/fritzing-app
# scope the body to the PR-body section -- NOT every blockquote in this file (see the trap below)
awk '/^### PR body/,/^### Opening it/' docs/internal/upstream-giveback.md \
  | grep '^> ' | sed 's/^> //' > /tmp/prbody.md

gh pr create --repo fritzing/fritzing-app --base develop \
  --head landracer:upstream/cpl-contract \
  --title "fix(fab): pick-and-place rotation frame, THT detection, missing parts (+tests)" \
  --body-file /tmp/prbody.md
```

**Trap found while staging this:** the command documented here used to be
`--body-file <(sed -n '/^> /p' docs/internal/upstream-giveback.md | sed 's/^> //')`. That grabs **every**
blockquote in the file — 30 lines, including the #4344 ngspice comment — so the PR would have shipped with
an unrelated comment pasted into its body. Scoped to the section it is 23 lines. Same family as the
"capture tool that silently ignores an argument" lesson: a command that looks like it extracts one thing and
extracts three is worse than one that errors.

**With the current token** `gh pr create` fails on scope, not on auth, so the fallback is one click — the
branch is already pushed, so GitHub can pre-fill the whole PR:

```
https://github.com/fritzing/fritzing-app/compare/develop...landracer:upstream/cpl-contract?expand=1
```

Title: `fix(fab): pick-and-place rotation frame, THT detection, missing parts (+tests)` ·
Body: `/tmp/prbody.md`.

## Item 3 — comment on #4344 / #4345 (do not open a competing PR)

The crash is real and their guard is the right shape; opening our own PR for the same two lines would be
noise. What we can add is the measured failure mode and the test idea:

> Reproduced independently on our fork. The crash is `simulate()` reaching ngspice with an empty
> netlist; the guard in this PR is the right fix. Two things we found while landing it: (1) the same
> input also needs the UI to say *why* nothing happened — we grey out the non-simulatable parts and log
> the reason, otherwise "no simulation" reads as "the button is broken"; (2) it is worth refusing before
> the library call rather than after, because the abort happens inside the shared library and is not
> catchable — `try/catch` will not save you here (that is what #4347 is about, and it is a different
> failure class).

## Dispositions found on the way

- **PR #4347** (jstbyte, *handle simulation errors gracefully*, 1 commit, 2 files, +363/−317) is
  **not** a duplicate of #4345. It wraps `Simulator::simulate()` / `showSimulationResults()` in
  `try/catch` for exceptions escaping into `FApplication::notify()` (which aborts), and validates ngspice
  symbol resolution so an unresolved export cannot be called through a null pointer. Complementary
  failure class, same subsystem. Not landed here: the +357/−316 shape is a whole-file re-indent inside
  try/catch, which is unreviewable as written, and we have no repro for the symbol-mismatch half. If we
  ever want it, the ask back upstream is to split the reformat from the behaviour.
- **`src/svg/fabexporter.cpp` is fork-only** (the panelizer's production-bundle writer). Nothing upstream
  to send its fixes to; that is also why item 1's guard had to learn to skip an absent file.
- **Nothing is missing from our tree today.** `git cherry -v HEAD origin/develop | awk '$1=="+"'` prints
  **0** — every commit on upstream `develop` is patch-present in our line. That is the baseline the
  standing watch check compares against next time; see the next section.

## Staying current (the "arrives fixed later" problem)

Upstream `develop` took **no commits** between 2026-07-17 and 2026-12-31, which is exactly the condition
under which a fork stops looking. The habit is now one command with a memory:

```sh
bash docs/internal/upstream-watch.sh            # what changed since the last look
bash docs/internal/upstream-watch.sh --record   # ...and remember that I read it
```

It reports upstream commits we lack **by patch-id** (so a merged cherry-pick does not look like new
work), PRs **merged** upstream since the last look (the case where something we patched locally arrives
upstream in a different shape), and issues/PRs updated since. It does not decide anything; dispositions
go in `upstream-sweep-2026-12.md` (or next month's file). Run it before a release, and on a schedule the
length of a work week — the cost is one fetch and three API calls.

## The rule this file encodes

A give-back is not a `git cherry-pick` in the right direction. Before anything goes upstream: **build it
against upstream's tree in a throwaway worktree, run the tests there, and state in the PR body what you
could not verify.** Two of this file's findings (the guard/IPC coupling, and the guard's own missing-file
bug) only existed because someone built the patch on the wrong tree in their head.

# Upstream sweep — 2026-12-31

> **Living document, and a re-runnable probe.** `https://github.com/fritzing/fritzing-app` has
> **468 open issues and 41 open PRs**. This file is the disposition of that backlog against *our*
> tree, plus the command that regenerates the inventory. It complements two narrower records:
> `issue-triage-log.md` (single issues we investigated to the bottom) and `feature-backlog.md`
> (decision-grade triage of deferred upstream PRs). New sweeps append here; individual deep dives
> move to `issue-triage-log.md`.

## 0. State at this sweep (measured, not remembered)

| measured | value | how |
|---|---|---|
| open upstream issues | **468** | `search/issues?q=repo:fritzing/fritzing-app+is:issue+is:open` |
| open upstream PRs | **41** | same, `is:pr+is:open` |
| issues closed upstream since 2025-06-01 | 87 | same, `is:closed closed:>2025-06-01` |
| upstream `develop` last commit | **2026-07-17** (`5aa56a51` "Modernize German translation") | `git merge-base`/`git log` |
| commits our `develop` carries on top of that same base | **74** | `git rev-list --count 5aa56a51..develop` — NOTE: **our** `develop`, not upstream's. They are different branches with the same name, and ours is not the newest line of our own work — see §7 |
| open issues opened in 2026 | 18 (6 since 2026-10-01) | inventory below |
| last full sweep before this one | 2026-10-25 (36 open PRs) | `feature-backlog.md` |
| suites green here, by kind | **19 / 19**: 8 `-platform offscreen` QtTest suites = 249 functions (265 runner passes), 2 GUILESS QtTest suites = 20 functions (24 passes), 9 Boost suites rc=0 with no assertion failures | run from a fresh tree; `auto.pro` `SUBDIRS` re-counted |

Two things fall out of that table. Upstream's `develop` has not moved in five and a half months
while this fork carries 74 commits on the same base — so "keep up with upstream" is now mostly a
question of issues and PRs, not of merged code we might be missing. And the issue backlog is old:
223 of the 468 were opened in 2014. Age is not evidence of invalidity, but it does decide how much
effort each tier deserves (§4).

## 1. Tier 1 — everything opened since the last sweep, dispositioned

Six issues and ten PRs are new since 2026-10-01. Each row says what we measured in **our** tree,
not what the report asserts.

| item | what it is | our finding | disposition |
|---|---|---|---|
| **#4351** + PR **#4352** | pick-and-place `Rotation` has the wrong sign | `gerbergenerator.cpp` emitted the raw scene angle while the same function already mirrors Y for the coordinates; the file header promises "0-360, math. pos." and the code delivered (-180,180] clockwise | **FIXED here** (see §3) |
| **#4353** + PR **#4354** | through-hole parts exported as `SMT` | our `checkMountTechnology()` fell through to `return "SMT"` whenever the package name matched no table | **FIXED here** |
| **#4355** + PR **#4356** | some SMD parts missing from the file | we gated on `ItemBase::hasConnectors()` (the item's own cached connector items), so a part whose pins all live on the other copper layer was skipped | **FIXED here** |
| **#4344** + PRs **#4345**, **#4347** | simulator crashes Fritzing when the sketch has nothing to simulate | our `Simulator::simulate()` had no empty-circuit guard before handing ngspice `.option interp` with an empty netlist; ngspice is in-process, so its abort is our abort | **FIXED here** via the minimal guard (#4345's shape); #4347 not taken (rewrites 291 lines of `simulate()` incl. our transient-sim fork) |
| **#4349** | trace does not reach a square pad that meets it at an edge (`bug, Priority-High, PCB`) | not reproduced; needs a board file, see §5 open question | **OPEN — needs the reporter's .fzz** |
| **#4350** | accessibility beta (Ken Perry) — see the dedicated assessment | 114 files, +16,274/−61, of which 54 files/~397 KB are a new `src/accessibility` subsystem; **only 61 deleted lines** | **OPEN — plan in `accessibility-4350-assessment.md`** |
| PR **#3942** | dragging bendpoints of 4+ wires (fixes #3006), 7 comments | 3 files, 6 KB; not yet content-reviewed | **BACKLOG** |
| PR **#4343** | WebAssembly build for web hosting (69 files, 190 KB) | interesting, orthogonal to our line; no Qt6/wasm CI here | **BACKLOG (watch)** |
| PR **#4348** | openSUSE Qt5 install instructions | our `INSTALL.txt` documents Qt6 per-distro already, openSUSE among them | **SUPERSEDED** |
| PR **#4017** | "Fix leaks" (3 files) | 3-year-old, unreviewed, no valgrind evidence | **BACKLOG — re-derive if a leak is reported** |
| PR **#3967** | "In reference to Issue #3767" (3 files, 0 comments) | title says nothing; #3767 not triaged here | **BACKLOG — needs reading** |

**Landed today** (this fork, not upstream): the pick-and-place trio and the simulator guard — see §3.
Credited: the three CPL PRs are Ken Perry's (#4352/#4354/#4356) and the ngspice guard is sadra-barikbin's
(#4345). We re-derived rather than cherry-picked, because the repo rule is that a messy PR to a
restructured subsystem gets re-derived — and because none of those PRs ships a test.

## 2. Tier 2 — the accessibility cluster (#4350 and its neighbours)

#4350 is the one to act on; full review and slice plan in
**`docs/internal/accessibility-4350-assessment.md`**. The neighbours are cheap and worth naming
because they are the same users:

- **#4220** (2025-01-31, 4 comments) — breadboard shown with higher contrast. A colour/contrast
  preference, not a subsystem.
- **#3948** (2022-05-10) — user colour choices to tell top from bottom copper. Same family.
- **#166** (2014!) "Document the code base", **#3733** Windows build instructions — documentation
  asks we can partly answer already (`AGENTS.md`, `INSTALL.txt`).

## 3. What landed today, and the proof behind it

Three of these were reported independently by three people in the same week (Ken's PRs and the
issues behind them) — a fab-data bug family, and exactly the class this repo's rules exist for: the
artifact looks plausible, every downstream consumer accepts it, and the board comes back wrong.

The decisions now live in **`src/svg/pickandplace.h/.cpp`**, a pure QtCore unit, because
`gerbergenerator.cpp` cannot be linked into a headless suite (it pulls `QSvgRenderer`, the sketch
widgets and the item/connector graph — the same link-closure wall documented for `KicadModule2Svg`).
`GerberGenerator::exportPickAndPlace` keeps the scene-graph questions (`pinCoverage()`) and delegates
every decision about the bytes.

| fix | what changed | golden(s) | mutation that proves it |
|---|---|---|---|
| rotation sign/range (#4351) | negated into the y-up frame the exporter already uses for X/Y, folded into [0,360) | `rotationIsCounterClockwiseInTheExportedFrame`, `rotationStaysInsideTheRangeTheHeaderPromises` | `M1` drop the negation → **both fail** (`scene -713 emitted 7 expected 353`) |
| near-zero is zero | both ends of the circle snap to 0 after the wrap | `rotationOfAnUnrotatedPartIsExactlyZero` | `M2` disable the snap → **fails** |
| THT by pin geometry (#4353) | an unknown package name falls back to "does every pin carry copper on both layers" | `mountTechnologyAsksThePinsWhenTheNameIsSilent` | `M3` always return SMT → **fails** |
| package name still wins | name tables consulted before geometry | `mountTechnologyReadsThePackageNameFirst` | `M7` ignore the THT name → **fails** |
| no package = no guess | `MANUAL`, never a substituted default | `mountTechnologyRefusesToGuessWithoutAPackage` | `M5` guess SMT → **fails** |
| parts listed by board pins (#4355) | `hasConnectors()` → pins realized in the PCB view | `listsInFileNeedsAPinOnTheBoard` | `M4` list everything → **fails** |
| reproducible file order | sort moved into the unit with its tie-break | `sortOrdersSideThenMountThenPositionThenRefDes`, `sortIsDeterministicWhateverTheInputOrder` (pins the 24-row order verbatim) | `M6` drop the reference tie-break → **both fail** |
| header/contract drift | the header text is generated next to the code it constrains | `headerAndRotationsAgreeWithEachOther`, `valueKeysAreTheHeaderDescriptionColumn` | — structural: they are one function now |

Suite: **`tests/auto/test_pickandplace`, 14 test functions / 16 runner passes, green**; every mutant
killed by its own golden, restore re-verified green with 0 `MUTANT` markers left in the tree.
Eight of eight mutants killed (M1-M7 against the unit, M8 against the writers).

**Whole-suite state after this sweep: 19 of 19 suites green.** Stated in the three parts, because a
single number here was briefly wrong: a runner that counted only the suites it passed `-platform offscreen`
to silently omitted the two `QTEST_GUILESS_MAIN` suites (`test_peviewwriter` 6, `test_pickandplace` 14
functions) and all nine Boost suites. The honest total is **269 QtTest functions across the 10 QtTest
suites (289 runner passes) plus 9 Boost suites passing with no assertion failures**. If you publish an
aggregate, publish it with the run form that produces it — three of my own miscounts this session came
from a counter that quietly measured a subset. Getting there surfaced a real, still-live build
bug that had nothing to do with the change: `tests/auto/test_gerberpreview` and `tests/auto/test_panelizer`
still listed their sources **relatively**, and Qt 6.12 qmake keys a `CONFIG += testcase` suite's
`<name>.moc` dependency to the path form used in the source list — so in a *fresh* shadow build the
dependency is written as `../../tests/auto/test_gerberpreview/test_gerberpreview.moc` with no rule to
build it, and the aggregate dies with `No rule to make target`. Both suites had been green for months in
the long-lived build directory, which is the worst kind of latent break: **it fails exactly when you
follow the documented advice to build from scratch in a new dir.** Fixed by the same rule the seven
working suites already follow (test source relative so the `.moc` rule keys correctly, every other entry
via `$$absolute_path()`), and *proved* by touching the test source in a fresh tree and watching `moc`
actually run. If you add a suite, that is the shape to copy.

**Honest limit.** The unit is covered; the *wiring* (`pinCoverage()` reading real `Connector` items)
is covered only by the application build and by reading, because it needs a live scene. The follow-up
is a `-ftesting` probe that exports the shipped resistor board and diffs the emitted file against a
golden — which would also settle the mirrored-part question below with a real bottom-side part.

**And it was not only the reported writer — the guard found two more.** After fixing the one site, a
golden was added (`noFabWriterDerivesRotationOutsideThisUnit`) that scans every shipped fab writer for a
hand-rolled `atan2` over a transform's first column. It failed immediately, on files nobody had looked at:
our **own panelizer CPL writer** (`FabExporter`, the `production/cpl/*_cpl.csv` the fab-upload path
generates — where the panel code also did `rot += 90` for a counter-clockwise board pre-rotation, a second
sign error that half-cancelled the first) and **`ipc_d_356.cpp`** (variable named `ccw_angle`, next to a
comment saying Y is mirrored). Both now call the one rule. The general shape: this was never one call
site's arithmetic, it is a **contract between two columns of one file** — mirrored Y and an un-mirrored
angle — and that shape had been copied by imitation twice (`// from GerberGenerator::exportPickAndPlace`).
When the bug is a format contract, grep every writer of the format and land a test that fails if anyone
re-derives the rule. Details: triage-log entry of 2026-12-31 for the two extra writers.

**Known limitation, pinned not hidden.** A mirrored transform (negative determinant — anything a
bottom-side part gives us) cannot be described by one angle, and the format has no chirality column.
`mirroredTransformPinsItsKnownLimitation` pins the current value (the direction of the part's local
+x axis, which is what the pre-fix code emitted) so nobody changes it by accident. Settling it needs a
real board measured against real fab data — the one thing the upstream PRs also leave open.

Simulator: `Simulator::simulate()` now returns before ngspice sees an empty netlist, logs
`No parts to simulate, skipping ngspice`, and greys out the non-simulatable parts. No headless golden
is possible — the guard's whole point is that an in-process ngspice abort would kill the test binary
too — so the comment carries the reason and the reachable-crash check is manual: open a sketch with
only wires and connectors, press simulate, expect a message and a still-running application.

## 4. Tiers 3 and 4 — how the remaining 460-odd get handled

The 468 do not get individually triaged in one session, and pretending otherwise produces a doc
nobody trusts. What is true now:

- **Tier 3 — the pain-ranked head.** By comments + reactions, the top of the open backlog is: #3443
  (2019 roadmap, 34c/76r — a discussion, not a defect), **#1334 "redo parts editor" (57c)** — which
  this fork has actually done, see `docs/design/pe-engine-rewrite.md`; #2199 pin numbering of pin
  headers (35c); #1129 FirstTimeHelp (24c); **#3706 "make development intentions clear" (18c/7r)** —
  answered in practice by this fork's README/AGENTS; #4188 user-parts location (19c); #4038 Arduino
  code support (4c/24r); #4185 op-amp SPICE models (14c); #1269 `gradients`/`<use>` do not export to
  svg (15c); #3120 thick traces overlap holes (13c); #1270 DRC should check silkscreen against copper
  pads (11c); #3909 `dominant-baseline`/`dy` ignored in svg text (10c, already tracked in our docs).
  Each needs a reproduce-then-dispose pass in `issue-triage-log.md` form, one per session.
- **Tier 4 — the 2014-2016 mass (245 issues).** The rule, so it is not re-litigated: an issue that
  old is reopened for investigation only when (a) it still reproduces on a current build of this
  fork, or (b) a user hits it again. Everything else stays closed-by-time, and we say so rather than
  leaving it silently ambiguous.
- **Keyword buckets** (non-exclusive; the exact output of `upstream-sweep.sh`, so the doc and the
  probe agree — an earlier draft of this paragraph carried numbers from a throwaway script with
  different regexes and did *not* reproduce): crash/freeze 98, save/load 93, routing/DRC 63, parts
  editor 60, 3D/print/export 58, gerber/fab 35, build/package 35, performance 21, simulation 11,
  accessibility 5, pcb/multi-layer **1**. The multi-layer bucket is one issue because the whole ask
  lives in **#4065** "Support for More Layers in a PCB" (2023-09-17) — the upstream tracking issue
  for the 4-layer work on our own roadmap, and worth knowing as the single thread to watch there.

## 5. Open questions this sweep did not close

1. **#4349** — needs the reporter's `.fzz`. "Trace does not reach a square pad that connects at an
   edge" points at trace-endpoint/pad-annulus handling, but guessing at a geometry report is how
   speculative fixes ship.
2. **Mirrored / bottom-side rotation** (§3) — needs a real part measured against real fab data.
3. **The CPL file has no end-to-end golden** — only the pure decisions do. A `-ftesting` export probe
   closes this and #2 together.
4. **#4347** was declined on size; if the transient-sim fork is ever rewritten, revisit its error
   validation deliberately rather than re-declining it from a stale table row.

## 6. Re-running this sweep

```sh
# Inventory + cross-reference. Unauthenticated GitHub API: core 60/hr, search 10/min -- this makes
# 8 calls total, paced. It writes /tmp/sw/issues.tsv and /tmp/sw/prs.tsv and prints the counts.
bash docs/internal/upstream-sweep.sh
# Did upstream merge anything since the base recorded in section 0?
git fetch origin --quiet && git rev-list --count 5aa56a51..origin/develop
```

The script is deliberately dumb: it fetches, cross-references our `docs/` and `git log` for `#NNNN`
mentions, buckets by keyword, and prints counts. **It decides nothing.** The dispositions above are
the human part; a table that quietly goes stale is worse than no table, so every row names the
measurement that produced it, and §0 is updated in the same commit that changes it.

Cadence: re-run before any release, and after any upstream activity. If
`git rev-list --count 5aa56a51..origin/develop` is still 0, nothing has merged and only the issue and
PR lists need reading.
## 7. Where this work actually lives (found while committing, not while planning)

The five commits of this sweep are on **`rehearsal/merge-a-b`** (pushed to `landracer`), not on
`develop`, because `develop` (local and `landracer`, both `28bf1848`, 2026-10-29) does **not contain the
parts-editor engine rewrite at all** — `git ls-tree develop -- src/partseditor/peengine` is empty, and
`pesvgeditor.cpp` / `pelinkstatus.cpp` are absent. The panelizer/gerber-preview/welcome work *is* on
`develop`. The branch was named `rehearsal/...` because it was a rehearsal; the merge into `develop` was
never performed, while `AGENTS.md` recorded it as done. Both the bullet and this section now say what is
measurably true.

**Consequence for the roadmap:** the fork's canonical branch did not carry the thing the fork is most known
for, and the upstream "become mainline" story depended on fixing that, because a reviewer who cloned
`develop` saw neither the parts editor nor the fab-data fixes.

> **RESOLVED 2026-12-31 — promoted.** The owner said promote. `develop` was a strict ancestor of the
> rehearsal line (0 behind / 118 ahead), so this was a fast-forward, not a merge:
>
> ```sh
> git tag backup/develop-pre-promotion-20261231 develop        # and pushed the tag
> git checkout develop && git merge --ff-only rehearsal/merge-a-b
> git push landracer develop          # 28bf1848..dafa973f
> git config branch.develop.remote landracer   # local develop tracked the READ-ONLY upstream
> ```
>
> `git ls-tree -r --name-only develop -- src/partseditor/peengine | wc -l` is now **25** and
> `pesvgeditor.cpp` is present. Two things worth keeping from the episode: local `develop` had been
> tracking **`origin/develop`** (upstream, push-disabled) rather than `landracer`, so a plain
> `git push` on the fork's canonical branch aimed at someone else's repo; and the claim that the merge
> had happened survived because prose outlives the merge that made it true — re-measure a branch claim
> before repeating it, which is what the §7 paragraph did its job by doing.

## 8. Owner decisions — answered 2026-12-31

1. **Promote `rehearsal/merge-a-b` into `develop`?** → **Yes, done** (fast-forward, §7). `develop` is the
   canonical line again; `rehearsal/merge-a-b` remains as the branch the rehearsal was named for.
2. **S0 — contact Ken Perry?** → **Yes.** Message written and send-ready at
   `docs/internal/outreach/ken-4350.md`. **Not sent: this box's `gh` token is invalid** (`gh auth status`
   → "The token in default is invalid"), so anything needing the GitHub API — the comment, and every PR
   below — is one `gh auth login` away, not more work.
3. **`boardarranger` vs the panelizer?** → **The panelizer, first and foremost.** `boardarranger` comes
   second and must be reconciled with it rather than shipped beside it, so the one remaining question for
   Ken is whether his `boardarranger`/`boardfiles` is a *workflow* or a *placement engine*
   (`outreach/ken-4350.md`, question 2).
4. **Push the fixes back upstream?** → **Yes, where genuinely possible** — assembled as a verified pack,
   see §9.

## 9. The give-back pack, and staying current

`docs/internal/upstream-giveback.md` holds it. Headline: the pick-and-place contract PR is not a patch
file in a drawer — it is branch **`upstream/cpl-contract`** (`bf5d19a4`, pushed), one commit on upstream's
current tip, **built and 16/16 green against upstream's own tree** in a throwaway worktree.

Three findings came out of assembling it rather than from writing it:

- **The IPC-D-356 fix must travel with the guard test.** Upstream's `ipc_d_356.cpp:162` still hand-rolls
  the placement angle, so a PR carrying our guard without that fix fails its own guard.
- **Our guard had a real portability bug** — it hard-failed on a writer that does not exist upstream
  (`src/svg/fabexporter.cpp` is fork-only). Fixed to skip an absent file while still hard-failing when the
  repo root is missing; re-mutation-tested (plant the bug, the named test fails).
- **Nothing is missing from our tree right now**: `git cherry -v HEAD origin/develop | awk '$1=="+"'`
  prints **0**. That is the baseline for the standing watch.
- **PR #4347** (exceptions escaping into `FApplication::notify()`, ngspice symbol validation) is a
  *different* failure class from #4345/#4344 and not a duplicate; not landed here, because its +357/−316
  shape is a whole-file re-indent wrapped in `try/catch`. The ask, if we ever want it, is to split the
  reformat from the behaviour.

The staying-current habit is now a command with a memory — **`docs/internal/upstream-watch.sh`** — because
upstream sitting frozen for five months is precisely the condition under which a fork stops looking. It
diffs upstream commits by **patch-id** (so a merged cherry-pick is not re-read as new work), lists PRs
merged upstream since the last look, and lists what moved; `--record` stores the marker so the next run is
a delta. Run it weekly and before any release.

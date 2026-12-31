# Issue triage log

> **Living document.** Newest-first, dated. This is the permanent record of *upstream issues we
> investigated and shot down* — the "did we actually have a bug here, and what did we find" log that
> complements the feature-development logs (`panelizer-progress.md`). Read the top to know current state.

## Conventions

- **Newest-first.** Newest dated entry at the top (after this conventions block).
- One entry per triaged issue: **issue # → what we suspected → what we found → disposition → commits.**
- **Dispositions:** `FIXED` (real bug, code changed) · `NOT REPRODUCIBLE` (could not reproduce) ·
  `USER ERROR` (report reflects misuse, not a defect) · `WONTFIX` · `DESIGN LIMITATION` (real but by
  design, not a bug).
- Link the mechanism/anchor file+lines so a future reopen starts warm, not cold.

## 2026-12-31 — The same rotation bug we fixed for #4351 was also in our OWN two other fab writers
**Disposition:** `FIXED` (2 more writers, 3 sign errors) — `src/svg/fabexporter.cpp`, `src/ipc/ipc_d_356.cpp`, + a new guard golden.

**Suspected:** nothing — this was found by the guard, not by a report. After fixing the rotation in
`GerberGenerator::exportPickAndPlace` I wrote `noFabWriterDerivesRotationOutsideThisUnit`, a slot that
scans the shipped fab writers for a hand-rolled `atan2` over a transform's first column. It failed on
its first run, on a file I had not looked at.

**Found.** The bug is not "the pick-and-place writer computes the angle wrong"; it is **a frame mismatch
between two columns of the same file**: the X/Y columns are deliberately mirrored in Y (`boardBottom - y`,
because Gerber/CPL/IPC are math-positive Y-up) while the angle column is the scene's clockwise `atan2(m12,
m11)`. A mirror negates an angle, so every rotated part is reflected. That shape had been copied — by
comment-sanctioned imitation, the old code literally says `// from GerberGenerator::exportPickAndPlace` —
into:
1. **`FabExporter`'s panelizer CPL writer** (`production/cpl/<project>_cpl.csv`, header `Rotation`, the file
   our fab-upload path generates): one sign error, plus a **second** one downstream — the panel placement
   code did `rot += 90` for a board pre-rotated CCW 90°, which is adding a counter-clockwise quarter turn
   to a clockwise-measured number. The two half-cancelled, so the panelised file was wrong in a way that
   looked plausible in review.
2. **`ipc_d_356.cpp`** — whose variable is named `ccw_angle`, next to a comment stating Y is mirrored.

Neither writer had any rotation test, which is why both survived.

**Fix.** Both call sites now call the one implementation, `PickAndPlace::rotationDegrees` (negate into
the exported frame, wrap to [0,360), snap near-zero at both ends of the circle). The panel `rot += 90` is
kept and is now correct, with a comment saying that its correctness depends on the convention. The known
mirrored-transform limitation is restated at each site rather than silently inherited: an angle cannot
describe a mirrored part and the format has no chirality column.

**Proof, and the part worth keeping.** The guard golden fails when a hand-rolled rotation returns
(mutant M8: `src/ipc/ipc_d_356.cpp derives a placement angle by hand: atan2(transform.m12`), and it had to
be made **comment-aware** first — on its first run it matched the explanatory comment that quotes the bad
expression. A guard that cries wolf on English is a guard that gets deleted, so prose is stripped before
matching. It also hard-fails rather than `QSKIP`-ing when the repo root is not found: a silently opted-out
guard is the trap this repo has already been bitten by, and building outside the repository is not a
supported configuration (AGENTS.md 3).

**Generalisable rule:** when you fix a bug that is really a *contract* between two columns of an output
format, do not stop at the reported call site — grep every writer of that format, and then land a test
that fails if anyone re-derives the rule. Three of these four bugs were the same two lines copied twice.

**Anchors.** `PickAndPlace::rotationDegrees` (`src/svg/pickandplace.cpp`); call sites
`src/svg/gerbergenerator.cpp::exportPickAndPlace`, `src/svg/fabexporter.cpp::collectPlacedParts` (+ the
`rotated90` branch of the CPL writer), `src/ipc/ipc_d_356.cpp::electricalTestRecordFor`; guard golden
`noFabWriterDerivesRotationOutsideThisUnit` (`tests/auto/test_pickandplace/test_pickandplace.cpp`).

---

---

## 2026-12-31 — Pick-and-place file: wrong rotation sign, THT marked SMT, SMD parts missing (#4351 #4353 #4355)
**Disposition:** `FIXED` (three real bugs) — `src/svg/pickandplace.{h,cpp}` (new), `src/svg/gerbergenerator.cpp`,
new suite `tests/auto/test_pickandplace`. Carried the same week as the simulator crash fix (#4344).

**Suspected:** upstream filed all three on 2026-12-30 with three PRs by the same author (krperry,
#4352/#4354/#4356). Our tree is based on the same commit those PRs patch, so the question was not
"did upstream break it" but "do we still have it" — and content-wise we did, line for line.

**Found.** `GerberGenerator::exportPickAndPlace()` emitted the raw scene angle
(`atan2(m12,m11)`) into the `Rotation` column while the same function already mirrors the Y axis for
the *coordinates* (`bottomLeft.y() - loc.y()`); a mirror negates an angle, so every rotated part was
reflected about X on the placement machine, and the emitted range was (-180,180] when the file's own
header comment promises "Rotation in degree (0-360, math. pos.)". **The header and the code were the
same bug's two halves** — a spec sitting in a string literal that nothing tested. `checkMountTechnology()`
answered "what package is this" from the package *name* only and fell through to `return "SMT"`, so a
through-hole part with an unrecognised package string was exported as surface-mount (a reflow oven
waiting to happen). And parts were listed on `ItemBase::hasConnectors()`, which reads the item's own
cached connector items — a part whose pins all live on the other copper layer therefore reported
nothing and was silently dropped from the file.

**Fix.** All three decisions moved into a pure QtCore unit, `PickAndPlace`, because `gerbergenerator.cpp`
cannot be linked headlessly (it pulls `QSvgRenderer` + the sketch widgets + the item graph). The unit
owns the rotation conversion, the mount-technology decision, the listing predicate, the `Row` type with
its column order, the sort order, and the file header itself — so the promise the header makes and the
numbers written under it can no longer drift, and a golden can assert one against the other. What stays
in `GerberGenerator` is the scene-graph question (`pinCoverage()`): `onBoard` = a connector realized in
the PCB view; `everyPinPlated` = every connector carries copper on both Copper0 and Copper1. A part with
no package at all stays `MANUAL` rather than being guessed at, per the repo rule about invented
defaults.

**Proof.** 14 test functions (`test_pickandplace`, GUILESS, core+gui only) and **7/7 mutants killed, each
by its own golden**: drop the negation (2 tests), disable the near-zero snap (1), default an unknown
package to SMT (1), ignore the THT package name (1), guess a missing package (1), list everything (1),
drop the sort tie-break (2, including a golden that pins the 24-row file order verbatim). Two of the
goldens caught mistakes of mine on the way: the near-zero guard I first wrote was **dead code** (after
`fmod` the residue of a hair-off-zero angle lands just above 0, not just below 360), and my first
expectation for the sort order assumed THT-before-SMT when the comparator has always sorted the labels
alphabetically. Both were the test being right and the prose being wrong.

**Not closed.** A mirrored transform (negative determinant — a bottom-side part) has no honest single
angle and the format has no chirality column; `mirroredTransformPinsItsKnownLimitation` pins today's
value (the direction of the part's local +x) so nobody changes it blind. Closing it needs a real board
measured against real fab data. The `pinCoverage()` wiring is covered by the application build and by
reading, not by a headless test — the follow-up is a `-ftesting` probe that exports a real board and
diffs the file.

**Anchors.** `PickAndPlace::rotationDegrees` / `mountTechnology` / `listsInFile` / `fileHeader` /
`sortRows` (`src/svg/pickandplace.cpp`); `pinCoverage()` + the call sites
(`src/svg/gerbergenerator.cpp::exportPickAndPlace`); goldens in
`tests/auto/test_pickandplace/test_pickandplace.cpp`.

---

## 2026-12-31 — Simulator aborts the application on a sketch with nothing to simulate (#4344)
**Disposition:** `FIXED` — `src/simulation/simulator.cpp`, guard only.

**Suspected:** upstream #4344 (2026-11-08) reports Fritzing dying when *Run Simulation* is pressed on
a sketch with no simulatable parts; PR #4345 (nine lines) and PR #4347 (36 KB) both propose fixes.

**Found.** `Simulator::simulate()` built the netlist, and if nothing in the sketch contributed,
handed ngspice an empty circuit with the default `.option interp`. ngspice aborts inside the library
("There are no vectors currently active") and Fritzing loads it **in-process**, so the abort is the
application's abort. Nothing upstream of it guards on an empty `rawItemBases`.

**Fix.** Take #4345's shape: return before ngspice is asked, log
`No parts to simulate, skipping ngspice`, and grey out the non-simulatable parts so the user sees why
nothing happened. Declined #4347 — it rewrites 291 lines of `simulate()` including the transient path
this fork has its own work in; revisit if that fork is rewritten.

**Verification, honestly bounded.** Compiles and links into the application. **No headless golden is
possible**: the bug is an abort in an in-process library, so driving it for real would take the test
binary with it. Manual check that is the actual claim: open a sketch of nothing but wires/connectors,
press simulate, expect a message and a still-running application.

**Anchors.** `Simulator::simulate()` just after `m_itemBases` is populated
(`src/simulation/simulator.cpp`); `removeSimItems()` / `greyOutNonSimParts()`.


---


## 2026-10-29 — Part Migration dialog: "New" appeared to do nothing + re-asked forever
**Disposition:** `FIXED` (real bug, code changed) — `src/sketch/migrationhandler.cpp` only.

**Suspected:** clicking **New** in the Part Migration dialog did nothing, and the sketch re-prompted on
every open.

**Found (root cause).** `onVersionChosen()` (the handler for picking a version radio) set `info.decided`
then called only `updateDialogForCurrentMigration()` — re-rendering the *same* panel, never advancing or
closing. For a single `recommended` part the "keep / don't ask" radio is hidden (`canSilence` is true only
for `optional`), so only **Close** is an obvious control; clicking **New** swapped silently but left the
dialog looking unchanged, so it appeared inert and the file re-prompted every load. Separately, the dialog's
labels fell back to the dark system palette (grey-on-grey text, black history box) because they matched no
rule in the per-`MainWindow` `fritzing.qss`.

**Fix.** (1) `onVersionChosen` now calls `processNextMigration()` after recording the decision — advance to
the next undecided part, or close when none remain (the existing "Update all"/multi-part termination path).
A radio choice is now a terminal action: **New** swaps and dismisses. (2) The dialog sets its own scoped
`setStyleSheet(...)` (object-name rules) so it renders dark-on-light regardless of theme; `fritzing.qss`
unchanged. Recommended parts still re-ask by design (per-session `decided`, not persisted); **saving** the
migrated sketch is what stops the re-flag. No automated test drives the dialog (manual + `-ftesting` probe).

**Anchors.** `MigrationHandler::onVersionChosen` / `processNextMigration` / `createMigrationDialog`
(`src/sketch/migrationhandler.cpp`); routing entry `MainWindow::routeHistoryMigrations`
(`src/mainwindow/mainwindow_menu.cpp:4128`). Full reference: `docs/design/part-migration.md`.

---
## 2026-10-25 — Feature backlog decisions: 1 ported (#4323), rest formally ditched
**Disposition:** of the deferred *feature* PRs, **only #4323 (breadboard autorouter) was landed**; the rest are
**ditched**, each with an author-facing write-up in `docs/internal/feature-backlog.md` explaining why. This
turn also overhauled `README.md` / `INSTALL.txt` (per-distro install incl. Ubuntu) and `AGENTS.md`.

- **#4323 breadboard autorouter — LANDED** on `feature/breadboard-autorouter`. Ported with a 3-way apply; all
  new `src/autoroute/breadboard*.cpp` + the `pri/autoroute.pri`/mainwindow/auto.pro seams applied cleanly against
  the Qt-6 `develop`. Its latent DMI default-argument bug (ctor `= Options()` using not-yet-complete default
  member initializers) was fixed with an out-of-line delegating ctor overload. All 8 Boost suites + 2 QtTest
  suites green on Qt 6.11.2.
- **#4076 AC/transient sim, #3587 part-load perf, #3401 tent vias — DITCHED.** Auto-graded `stale` and
  (for #4076) coupled to a parts PR + overlapping our own sim fork. Per the repo rule "messy PRs targeting
  restructured subsystems are re-derived, not ported," these stay backlog. Each entry now carries: scope →
  was-the-code-good-or-garbage → why-ditched → what-the-author-should-consider → a *Why?* reflection.
- **Why #4323 got an exception to "re-derive, don't port":** its hygiene (isolated additive files, touches only
  existing seams, self-tested) made a faithful port cheap and low-risk — the exception that proves the rule.

---

## 2026-10-25 — Upstream PR backlog triage (all 36 open `fritzing/fritzing-app` PRs)
**Disposition:** bulk triage of the open-PR backlog → **5 ported as real fixes**, **rest = LANDED / OBSOLETE / FEATURE-BACKLOG**. See matrix below; commits for the ported fixes noted per-row.

**Method (port-first, content-level):** for each open PR we fetched its diff and asked *"is this
change already carried on `develop`, and if not is it a genuine behavior fix?"* — not branch
ancestry (most are squash-merged so git can't see equivalence). 5 PRs are genuine, isolated,
behavior-correcting fixes **not** on develop → ported in commit `c53dcf74` on `fix/upstream-micro-fixes`.
Everything else is either already carried (superseded by our Qt-6/panelizer line), obsolete (stale
base), or a *feature* that is not an issue to fix but a "added feature" to be chosen deliberately.

### PORTED (genuine fixes, commit `c53dcf74`, all build+link on Qt 6.11.2)
- **#4341** negative zoom — `fitInWindow()`/`updateZoomFromCurrentTransform()` now `qAbs(transform().m11())`
  so a mirrored/rotated view reports a positive zoom %. (develop had raw `m11()` → negative.)
- **#3755** voltage fallback — `symbolpaletteitem` had a dead `else { if (ok) }` so `DefaultVoltage`
  never fired; fixed (set default in the `else`, hoist `setLocalProp` out of the branch). Real bug.
- **#4311** QStringBuilder — `folderutils` ternary mixed `const char*` with `QString` (type mismatch);
  guard both arms as `QString(...)`. (develop had the unfixed `? "" : ... + join(...)`.)
- **#4336** reproducible `parts.db` — `insertPart()` strips the random per-session PartFactory temp folder
  from the stored path (`QFileInfo(path).fileName()`). (develop lacked it.)
- **#4033** C++17 cleanup — drop deprecated `register` storage class in `clipablewire` `CrossingsTest`.

### ALREADY ON DEVELOP / SUPERSEDED (close as LANDED — equal-or-better fix already carried)
- **#3757** checkMoved readability — develop *rewrote* `checkMoved` (id-keyed `QHash` + validation loop);
  the PR targets a superseded older structure. OBSOLETE.
- **#3896** jump-label right-click — develop already has the `Qt::RightButton` guard (partlabel.cpp:193)
  and `m_doDrag = false` in mouseReleaseEvent (254). LANDED.
- **#4342** quazipdetect stray text (`intuisphere`) — develop's quazipdetect rewrite removed it. LANDED.
- **#3993** quazip pkg-config — superseded by develop's major-version-keyed quazip scheme. SUPERSEDED.
- **#3864** libgit2 `LIBGIT_STATIC` codename logic — develop already on floating/dynamic libgit2;
  bionic/focal codename branching is stale. OBSOLETE.
- **#3754** ruler rounding — develop's `0.196875` constant is numerically equivalent to `.125 + (1.15/16)`.
  NO-OP cleanup. OBSOLETE.

### BUILD/DOCS (stale, do not port)
- **#3831** hicolor icon path (develop uses its own install layout), **#3822** libgit2 doc,
  **#3770** mingw (huge/stale), **#4331** MSVC libs (targets the same quazipdetect we rewrote → conflict),
  **#4302** #4268 Qt5→Qt6 (we already did Qt6).

### FEATURE / TRANSLATION BACKLOG (not "issues to fix" — deliberate feature decisions)
- **Features:** #4323 breadboard autorouter (draft), #4329 breadboard CSV import (draft),
  #4294 embed visual programming tool (14.9 MB diff), #4076 AC simulation (draft), #4014 CMake build (draft),
  #3401 tented vias, #3587 part-load speedup, #3673 doxygen, #3966/#3984/#4004/#3973 simulator bits,
  #3928 swapTimer interval.
- **Translations/licensing:** #4289 Russian (conflicting), #4237 trans+sim, #4250 licenses+README,
  #4313 macOS icns (binary), #3822 libgit2 docs.

**Non-regression proof:** the 2 non-green suites (`test_gerber`, `test_ngspice_simulator`) SIGABRT on
*clean develop too* — `test_ngspice` configure even logs the real cause: *"ngspice not found in
/tmp/ngspice-42"* (hardcoded harness path; real install is `~/Documents/git/ngspice-42`), and `test_gerber`
aborts in the offscreen golden harness. Both are pre-existing env/harness fails; none of the 5 touched
files feeds those subsystems. The 6 suites exercising touched code pass: test_svg, test_textutils,
test_svg2gerber, test_project_properties, test_panelizer (6/6), test_gerberpreview (8/8).

**Commits:** `c53dcf74` (the 5 ported fixes) on `fix/upstream-micro-fixes`.

---

## 2026-10-24 — #4338: "ground plane pour bridges foreign nets / DRC ignores pour geometry"
**Disposition:** NOT REPRODUCIBLE / likely USER ERROR (a real-but-intended design limitation, *not* a bug)

**What was suspected (the mechanism traced):** the reporter's board, once a ground fill is applied,
supposedly pours copper over a *foreign* net, shorting two nets that should stay separate, and the DRC
stays silent because it ignores the fill geometry.

**Root-cause analysis (real mechanism — this part is accurate and useful):**
- `PCBSketchWidget::groundFill()` (`src/sketch/pcbsketchwidget.cpp:1411`): `collectGroundFillSeeds()` →
  `ConnectorItem::collectEqualPotential()` expands each user-picked seed to its whole net; the *ground*
  net's copper is rendered; the fill polygon = board **minus** all other copper (the keepout), merged onto
  the board's `groundplane`/`groundplane1` layer as new `GroundPlane` items.
- `GroundPlaneGenerator::generateGroundPlaneFn()` (`src/svg/groundplanegenerator.cpp:257`): keeps copper
  inside the ground-seed zones; everything else is carved away (keepout) via `ctDifference` with
  `copperWithoutGroundConnectors`; foreign copper shrunk by `keepoutMils` both sides. Default
  `GPG_Keepout` = 10 mil (`GroundPlaneGenerator::KeepoutDefaultMils`).
- **The "DRC ignores the fill" fact is true and by design:** `DRC::startAux()` (`src/autoroute/drc.cpp`)
  builds its per-net raster from `ViewLayer::copperLayers(placement)` then
  `.removeOne(GroundPlane0); .removeOne(GroundPlane1);` (`drc.cpp:392-393` **and** `488-489`). A
  `GroundPlane` carries **no net**, so it is never part of any net's `equi`/raster — a fill is *not* a
  checked conductor and *is* excluded from clearance checks. So a netless pour cannot itself be flagged.

**Live reproduction attempt (the owner, human):** ran the full sequence — Routing → *Choose Ground Fill
Seed(s)...* → *Ground Fill* → *Design Rules Check (DRC)* (Shift+Ctrl+D) — on **both** the reporter's board
(minus its one genuinely-missing part) **and** the owner's own board, across multiple fill/keepout
variations (`Set Ground Fill Keepout...`). Verbatim result: *"I can only get it to fail DRC with legit
size mismatches ... non issues as I see it working as expected."* In every variation the fill correctly
avoided foreign copper; **no** fill ever bridged a foreign net that wasn't already a *real,
already-flagged* trace-trace clearance problem. The reporter's attached `.fzz` in fact stores
`GPG_Keepout`/`DRC_Keepout` at the 10-mil defaults and no user `fillType="ground"` fill — i.e. the board
as attached exercises neither the fill nor a fill-bridging path.

**Conclusion:** for a normal, competently-routed board the ground-fill carve + DRC behave **as designed**.
A netless pour only "misleads" in the sense that *its own* copper isn't a net — which is correct (the fill
is a single net's copper; it can't be "foreign"). The reporter's symptom is consistent with a **user**
misreading a normal clearance flag, or attaching a board that has no actual ground fill. No speculative
fix was written against an unreproducible report.

**Reopen condition:** a future report must ship a board that **actually** stores `fillType="ground"` *and*
visibly bridges two distinct nets in the GUI; then the §8.18 mechanism above is the head start (the only
code changes that would matter are: stop stripping `GroundPlane0/1` in `drc.cpp`, and/or bind the fill to
its net).

**Commits:** `25e91d8b` (root-cause capture), `45b950bd` (owner live-test outcome + reframe).

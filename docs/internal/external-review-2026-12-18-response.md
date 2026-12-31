# Re: Review of `landracer/fritzing-app` — response, item by item

> **What this file is.** A point-by-point answer to the external review in [`external-review-2026-12-17.md`](external-review-2026-12-17.md)
> (three passes: the B/B+ assessment, the defect hand-off list, and the final consolidated audit), plus its
> round-two re-review [`external-review-2026-12-17-round-two.md`](external-review-2026-12-17-round-two.md), answered
> in §8. Every finding
> is answered with its status as of **2026-12-18**, the branch and commit that carries the fix, and the test that
> pins it. Nothing here restates a claim without checking the code first — that habit is what produced two of the
> errors we had to retract this month, so it is the one method assumption to bring to this document.
>
> **Round two happened.** A second review fetched both branches and verified this document against the code. It
> found two factual errors **in this file**; both are corrected in place and recorded in §8 rather than argued about.
>
> **Status legend:** ✅ fixed and tested · 🔄 fixed, but differently than proposed (reason given) · 🟡 partial ·
> ⬜ open (scoped, next slice named) · ❌ declined (reason given).

---

## 0. Read this first: where the work actually lives

Your single most valuable finding was *"src/partseditor has zero changed files in the develop diff — don't point
anyone at develop expecting parts editor work."* That was **correct**, and it is still true. It also now applies
in the opposite direction, so state it before you read anything else: **there are two long-running branches and
neither is merged.** Do not demo `develop` for either feature.

| Branch | Commits over `develop` | Contains | Pushed? |
|---|---|---|---|
| `develop` @ `28bf1848` | — | the tree you reviewed (2026-10-29) | yes |
| `fix/panelizer-truth` @ `ddc4d72d` | 4 | **your whole defect register**: P0-1, P0-2, P1-1, P1-2, the orphaned golden, P2-1, P2-2, the Excellon fix, the hygiene sweep | **yes — `landracer/fix/panelizer-truth`**, local == remote *(corrected in round two: this row said **no**)* |
| `feature/pe-engine-rewrite` @ `412f287c` | 93 | the parts-editor engine rewrite + connector link layer + undoable authoring + app-wide startup/modal fixes | yes (this is the branch under review now) |

> **Remote-naming trap, learned in round two.** In this clone `origin` is the **read-only upstream**
> `fritzing/fritzing-app` (push URL deliberately disabled) and `landracer` is the fork. Both branches are on
> `landracer`; `git ls-remote origin` for them returns nothing and looks exactly like “never pushed”. Check
> the fork: `git ls-remote --heads landracer 'refs/heads/*panelizer*' 'refs/heads/*pe-engine*'`.

Both branches share `28bf1848` as their merge base, and the overlapping paths are **only** `AGENTS.md`,
`docs/internal/panelizer-progress.md`, `.gitignore` and `resources/images/splash/splash_screen_start-EDA.png`
(the splash blob is byte-identical on both: `a6c5b7b8`). **No source file conflicts.** Merging them is a
documentation-collision exercise, not a rebase — see §5.

Two more orientation facts:

- **Your review is already in the tree.** `docs/internal/external-review-2026-12-17.md` on `fix/panelizer-truth`
  is byte-identical to the scratch copy you sent us (20,879 B) — promoted out of scratch in commit
  `ddc4d72d`, and its round-two follow-up is now in the tree beside it as
  `external-review-2026-12-17-round-two.md`. That promotion is
  the direct answer to your hygiene complaint: *"promote first, then leave them out"* is now the written policy in
  `.gitignore`, with your review and the progress log cited as the worked examples.
**Verification status of this document.** A **QtTest `Totals:` line counts `initTestCase` + `cleanupTestCase`**: the
inherited pair is in the test database and is counted even when the class never declares it, so **runner total = test
functions + 2** (verified: `initTestCase` appears nowhere in `test_panelizer.cpp`, yet the run prints
`PASS : TestPanelizer::initTestCase()`). Round two caught us quoting runner totals, so every figure below is **test
functions**, runner total in parentheses where useful.

Merged tree at the rehearsal (both lines unified, clean build dir, Qt 6.12.0): **all 18 suites green, 247 test
functions / 265 runner-reported passes / 0 failures** — 9 Boost suites report “No errors detected”, and the 9 QtTest
suites were `test_peengine` **84** (86), `test_pesvgeditor` **86** (88), `test_pealign` **24** (26), `test_panelizer`
**14** (16), `test_gerberpreview` **8** (10), `test_peunits` **11** (13), `test_peviewlayermap` **9** (11),
`test_peviewwriter` **6** (8), `test_pedfault` **5** (7). Parts-editor line alone: **225 functions / 239 runner
passes**. Panelizer growth is **4 → 14** functions (+10) and **6 → 8** (+2) — the number that means something against
“one 12-line fixture”. See §8 for the merge itself.

**Current tree, after §9 (same two lines, plus the six goldens your review asked for): 253 test functions / 271
runner-reported passes / 0 failures, all 18 suites green.** Per suite: `test_pesvgeditor` **88** (90), `test_peengine`
**87** (89), `test_pealign` **24** (26), `test_panelizer` **15** (17), `test_peunits` **11** (13),
`test_peviewlayermap` **9** (11), `test_gerberpreview` **8** (10), `test_peviewwriter` **6** (8), `test_pedfault`
**5** (7). The delta is exactly +6 functions — the six goldens, nothing else added and nothing removed. Every one of
them was mutation-tested; two of them found shipped bugs (§9.2, §9.3). **Round four adds two more** — the
`confirmClose` pair of §11.1 — taking the tree to **255 test functions / 273 runner-reported passes**, with
`test_pesvgeditor` at 90 (92).

- **This file is itself the pattern you flagged — and it has now been promoted.** It was written untracked at the
  repo root, which is the sin; it now lives at `docs/internal/external-review-2026-12-18-response.md`, committed, for
  the reason given in §7 item 8 (the untracked original was deleted mid-session and had to be rebuilt from a log).
  Do not keep a review conclusion in a scratch file: promote it, then let the working tree be clean.

---

## 1. The defect register, answered

Your consolidated numbering (final audit table, items 1-10) with the ⚠️ reconciliation from pass two.

| # | Finding, as written | Status | Where, and what pins it |
|---|---|---|---|
| ⚠️ | `src/partseditor` has zero changed files in the develop diff | ✅ **Reconciled** | `feature/pe-engine-rewrite`, 93 commits, pushed to `landracer`. Verified with the command you gave: 0 commits touching `src/partseditor` on `develop`, 63 on the feature branch. Your conclusion stands: docs that describe the PE as landed **overpromise `develop`**. |
| **1 (P0)** | `emitPanel()` sets `result.success = true` unconditionally after only warning about a failed `FabExporter` bundle | ✅ **Fixed — and it was three sites, not one** | `fix/panelizer-truth` `809a4711`. `result.success = artifactsOk && bundleOk` (`src/autoroute/panelizerengine_emit.cpp:157`); `FabExporter::exportFromPanel` now `r.success = realOK`; and the third site you had not reached — **both call sites dropped `result.warnings` on the success path** — now keeps them (`m_lastWarnings`) and prints them in the wizard completion dialog, with the interactive dialog going **amber** rather than green. |
| **2 (P0)** | Unknown board size silently becomes 3.94×3.94 in | ✅ **Fixed harder than proposed** | Unknown size is a **hard error naming the file** (`panelizerengine.cpp:162-172`); both size probes return an empty `QSizeF` instead of a plausible default; `reseedEditor()` explains instead of seeding a guess; `runPanelize()` validates **every** instance including blended-in boards before emitting. A bonus defect fell out of it: `isLayoutValid()` is *vacuously true* for zero boards, so the wizard could reach emit having placed nothing — `PanelArrangePage::isComplete()` now blocks Next on an empty arrangement. |
| **3 (P1)** | `rotated = (packed.width != c.w)` is wrong for a square board | 🔄 **Fixed by deleting the inference** | See §4b. The vendored `GuillotineBinPack` grew the upstream `allowsFlip` parameter (default `true`, so the unrelated PCB pack-onto-board path is untouched); `layout()` passes each source's `allowRotate90` straight through, so rotation is never *inferred after the fact* — no post-hoc branch left to get wrong. Residual honestly recorded in §5 item 3. |
| **4 (P1)** | Doc claims `RectBestAreaFit` "only rotates when it would not otherwise fit" | ✅ **Fixed** | Comment rewritten (`panelizerengine.cpp:113-123`); it now says the old claim was false (the packer rotates whenever rotation improves the fit score) and records why dimension-comparison inference cannot be honoured once the free rects are already split. |
| **5 (P1)** | `fixtures/golden_panel.xml` appears orphaned; the byte-identical invariant is unenforced | ✅ **Fixed — deleted, per your alternative** | Your instruction was "wire it in or delete it." Its only consumer was a scratch doc describing a `./Fritzing -p` CLI mode that does not exist (see §2 item 3). A fixture that documents a phantom contract is worse than none. The intent is now asserted directly by ten engine goldens. |
| **6 (P2)** | `panelpreviewpage.h:50` stale comment claims the page calls `layout()` + `emitPanel()` | ✅ **Fixed** | Rewritten: the page renders only, and it now states *why* emission lives in the shell — both surfaces (wizard and interactive dialog) must share one success/failure contract, so a page must not call `emitPanel()`. |
| **7 (P2)** | Unused `#include <QTemporaryDir>` | ✅ **Fixed, structurally** | That include was the symptom: `panelizerengine.cpp` carried app-spine includes (`mainwindow`, `fapplication`, `referencemodel`, `resizableboard`, `textutils`, `folderutils`) its own geometry never used — the only real user was `emitPanel()`. The emitting half moved to `panelizerengine_emit.cpp`; the geometry TU is now QtCore/QtGui-only and links inside a QtTest binary. 0 occurrences remain. |
| **8 (P2)** | `breadboardautorouter.cpp` is 3,616 lines with several internal classes in one TU | ⬜ **Open, by your own sequencing** | Still 3,616 lines. You asked for it *after* P0/P1 land so blame stays readable; P0/P1 landed on the other branch and are not merged yet, so this is deliberately queued behind the merge. Context you may not have had: 1,301 lines were already extracted into sibling TUs (`breadboardpartpolicy` 169, `breadboardplacementkernel` 85, `breadboardroutegraphcore` 375, `breadboardroutegraph` 305, `breadboardroutingscore` 54, `breadboardtopology` 348). What remains is `PlacementPass` (line 885), `NetRoutingPass` (line 2274) and the session caches. |
| **9 (P2)** | ~20 unchecked `toDouble()/toInt()` on user-typed wizard text | 🟡 **Partial** | Fixed where it could produce a wrong panel: the size probes and the arrangement page now refuse instead of defaulting. Not fixed: 27 unchecked reads remain across `panelizerpages/*.cpp` + `panelizerwizard.cpp`, and **none** of them uses an `&ok` out-param — the only five in all of `src/autoroute` are environment-variable reads in `breadboardroutegraph.cpp` and a net-label parse in `mazerouter.cpp`. Re-measured today, so the gap is slightly larger than the "~20" you counted. Field-level range validation is queued in §5 item 4. |
| **10 (P2)** | `excellonparser.cpp` `decDigits` from file input, unbounded; G91 / zero-suppression silent-wrong-coordinate class | ✅ **Fixed — and you were right about which corner mattered** | `bc65326d`: `G91` incremental was **not implemented at all** (ignoring it plots every hole at a plausible absolute position, so the whole pattern drifts); `METRIC,TZ,000.000` was reduced to "metric", discarding the fraction-digit count that scales every implied-decimal coordinate — off by a power of ten, with a preview that still looks like a board. Now: declared format honoured, TZ padding restored only when declared (Fritzing's own drill writer emits full-width zero-padded coordinates, `svg2gerber.cpp:355`, which must decode untouched), an over-wide coordinate is reported rather than plotted, and the dead `if (decimalLiteral) {}` block got a real job. `test_gerberpreview` 8 → 10. The **gerbv oracle corpus** you asked for is still ⬜ (§5 item 6). |

**Verification of the above, stated honestly:** all ten panelizer-side claims were mutation-tested on `fix/panelizer-truth` (restoring the size default, `allowsFlip=true`, cutting at full gutter instead of the midline, dropping the gutter sort, dropping the G91 accumulation, dropping the TZ padding, suppressing the overflow warning — each killed by exactly one named golden). But see §7 item 1: **that branch was verified against 10 test suites, not 18,** because the parts-editor suites do not exist at `develop`. No tree has ever run both halves together. That is the first thing to fix, and it is why §6 opens with it.

---

## 2. The five "honest concerns", answered

**2.1 "Your own rubric says test rigor is C+ ... one meaningful golden file (12 lines)." → 🔄 Addressed, with a change of target.**
You were right, and the diagnosis was exactly on target: the load-bearing invariant was unwired. Where it stands now:

| Suite | At review | Now | What the new tests assert |
|---|---|---|---|
| `test_panelizer` | 4 | **14** functions (+10; runner prints 16) | `layout()` + separators, headless: rail containment, no overlap, does-not-fit failure, unmeasurable-geometry refusal, the rotate-allowed / refused / upright triplet, squares never rotated, V-cut count and exact gutter midline, per-axis frame containment, mouse-bite slot+hole counts on the right groups, output independent of board order |
| `test_gerberpreview` | 6 | **8** functions (+2; runner prints 10) | Excellon G90/G91 accumulation, declared fraction-digit scaling, TZ padding, over-wide coordinate reporting |
| `test_peengine` | 0 (did not exist) | **84** | typed DOM, cascade, `style=`-as-CSS, transform chain, paint servers, hit-test → live node handle, per-kind edit primitives, undo, DOM-change snapshots |
| `test_pesvgeditor` | 0 | **86** | the editor surface driven through its real entry points (`handlePress`/`handleMove`/`handleRelease`), real shipped parts, plus pixel A/B render goldens |
| `test_pealign` / `peunits` / `peviewlayermap` / `peviewwriter` / `pedfault` | 0 | **24 / 11 / 9 / 6 / 5** | alignment, unit conversion, view↔layer mapping, view writing, default-part path |

That is **225 golden test functions (239 runner-reported passes) and 6,951 lines of test source** in the parts editor alone, against zero when you looked — which reverses your "least-tested area of the app" line rather than merely improving it. The method change that matters more than the count: every new engine claim is **mutation-tested** (build the wrong behaviour, prove a named test fails). Fourteen mutants were killed across the two slices; one survived and is documented rather than hidden (§4c).

**2.2 "The blend-mode bug is still your most serious known defect ... P0 before the parts editor gets another hour." → 🟡 Partial, and the severity needs re-measuring.**
Round two's verdict: downgraded to **P1 preview, not P0 production**, explicitly *contingent on the golden that does
not exist yet* — which is how we state it too now (§5 item 13). This is the one finding where we think the *location* of the defect was inferred rather than observed. Short version: the packer receives the real footprint of every blended board, so the panel geometry on disk is right; what is wrong is the **arrange-canvas preview**, which draws every instance at the primary board's outline. Full argument and the honest limit of our verification in **§4a** — we would rather you check it than take our word, because if we are wrong about this one it *is* a P0.

**2.3 "CLI parity for the panelizer is still open ... `Fritzing --panelize <fzz> <paneldef.xml>` with a golden output test." → ⬜ Open. Confirmed, and your premise got better.**
There is still no CLI: no `--panelize`, no `-p`, and `FApplication` does nothing with `arguments()` beyond storing them. The related cleanup happened though — the orphaned `golden_panel.xml` referenced a `./Fritzing -p` mode that has never existed, and that fixture is now gone rather than quietly promising a feature. Your seam argument is now literally true and easier than when you wrote it: after item 7 above, `panelizerengine.cpp` is a QtCore/QtGui-only TU with no `MainWindow`, no `FApplication`, no file IO, so a headless `--panelize` entry point can call `layout()` + `separationSvg()` in a binary that never opens a window. Emitting the Gerber bundle still needs the app spine (`panelizerengine_emit.cpp` → `FabExporter`), which is the part that should be behind a flag in the CLI, not the blocker. Queued as §5 item 5.

**2.4 "Divergence debt is compounding ... consider a scheduled upstream sweep." → ⬜ Open, and you were under-calling it.**
The last upstream merge into `develop` was `2f28382c` on **2026-10-29** — seven weeks ago. Since then we added 97 commits across **two** branches stacked on that same frozen tip, which is the exact shape you warned about, one level worse. Two concrete asks for you in §6: bless a merge order, and hold us to the cadence. Our proposal: merge `fix/panelizer-truth` into `develop` first (4 commits, doc conflicts only), land the PE branch as its own PR, then a scheduled sweep — `git fetch upstream && git merge upstream/develop` into a `sweep/upstream-<date>` branch monthly, sized in single digits of commits each time rather than in quarters.

**2.5 "Repo hygiene was graded D and I can't confirm it's fully fixed." → ✅ Fixed on branch A; not yet on this one.**
`.gitignore` gained `/dist/` (692 MB of packaged drops in the working tree was build output, not source) and, with the reasoning written into the file, `/homerun*.md` and `/pr-*.md`:

> *Working scratch notes. Anything behavior-bearing belongs in docs/, not here: these were the only copy of review conclusions for months, which is how a fact disappears when someone cleans up. Promote first, then leave them out.*

Your review and the panelizer progress log are cited in that comment as the promote-first examples, and moc/uic/rcc and per-suite test binaries were already ignored. The honest caveat: those three blocks exist on `fix/panelizer-truth`, **not** on `feature/pe-engine-rewrite`, until the merge happens — and this response file at the repo root is, as noted in §0, still committing the sin.

---

## 3. "The parts editor — finishing it properly": your seven items, one by one

You asked for this list before the engine rewrite existed, so it maps onto work that has since landed on
`feature/pe-engine-rewrite`. Answering each with what is actually shipped there.

**3.1 Connector workflow completeness — 🟡 two of three shipped.**
*Editing terminal points visually rather than by hand-entered coordinates:* ✅ done. `peterminal.*` upserts the
`connectorNterminal` locator rect into the *declared* layer group and refuses an unknown group; the editor draws a
draggable handle per connector, seeded from the stored terminal or the pad centre, and the drag live-writes the
rect and commits one undo step (`place_terminalDragIsUndoableAsOneStep`).
*Click-to-place a missing link exactly where you point* (not on your list, but it is the same pain): ✅
`PELinkPanel` in a dock retargeted to the active view tab, plus a chip per tab carrying the count
(`place_clickWritesPinAndAnchorWherePointed`, `place_createsTheGraphicTheFzpDeclares`).
*Reassignment after import, breaking silently:* 🔄 addressed at the root rather than with a mapping dialog. The
graphic that represents a connector is **read from the fzp** (`PELink::graphicIdsForView`), never derived by
concatenation, because we measured the library: of the 1,455 shipped core pcb svgs, **943 author `connector0pad` and
only 253 `connector0pin`** — so the `cid + "pin"` assumption silently missed two thirds of the copper library while
breadboard and schematic looked fine. A silent break is now a *visible* state
(`Linked / PinMissing / AnchorMissing / NotInView / NoDocument`) in the dashboard, the dock row, and the per-tab
chip (`link_graphicIdsForViewHonoursDeclaredNames`, `link_detectsUnrealizedPin`,
`link_demandsAnchorsOnlyWhereDeclared`).
*Bulk pin numbering / description editing:* ⬜ **not built.** `PEConnectorsView` is wired (`pemainwindow.cpp:822`)
and `PEMetadataView` edits the part-level description, but there is no table to edit number / type / description
across all connectors at once. This is now the top item on the PE list (§5 item 7).

**3.2 Layer-awareness validation on import — ⬜ open, but the failure class is partly gone.**
There is still **no part-checker pass** at import or in the save flow; that is a real gap and you named the right
finish line. What has changed is that the uglier failure mode is closed structurally: art can no longer be misfiled
onto the `<svg>` root, which is the bug that silently blanks a view (an element outside a layer group is invisible
to the layer filter, and the fzp still thinks the layer exists). An unknown target layer is a **recorded refusal**
(`place_refusesViewWithNoLayerGroup`, `link_ensurePinRealizesTheLinkAndRefusesUnknownLayer`). `PEViewLayerMap`
resolves declared layers per view and `PELink.build` already reports missing pins and anchors per view, so the
three probes a checker needs exist — the up-front validator and the save-time gate are the missing composition.

**3.3 Live cross-view preview — 🔄 the ask and the data model disagree.**
In Fritzing there is no shared artwork between views and no wire: four separate svg files are tied together by one
connector id declared in the `.fzp`. So "edit breadboard → see schematic update immediately" has no artwork to
propagate. What *is* live, and was not before: the **link** is. Every editor emits `linkStateChanged` on any edit,
which refreshes the dock, the per-tab chips and the whole-part Links page, and the status bar nudges when a pin-
count bump creates unrealized links. Each tab is a live editor over its own document — nothing has to be saved and
reopened to see an effect. If the ask is really "show me where this connector sits in the other views while I work",
that affordance does not exist and it is a fair thing to want.

**3.4 Undo/redo coverage audit — ✅ done, and it was the last real gap. This was slice S11.**
You described the classic bug class precisely: *some operations push undo commands, others don't.* Ours was real
and it was worse than inconsistent — **every raw-DOM write the connector linker made was invisible to undo**, and
`reloadFromDocument()` called `load()`, which cleared the whole stack. Both halves had to be fixed; a non-clearing
reload alone would have made Ctrl+Z jump silently past the last placement to some older edit. `PEUndo::Entry::Kind`
is now `{Move, Resize, Anchor, Stroke, Property, TextContent, Create, Delete, MoveToLayer, Authoring}`, and the
authoring paths (place click, terminal drag, clear anchor, bulk "realize all") record `PEDomChange` snapshots —
before/after subtree, parent id and slot — replayed by id. Four details in that slice are load-bearing and each is
pinned by its own golden; see §4c. Coverage is stated line-by-line in
`docs/design/pe-engine-rewrite.md` §6.0 ("Undo coverage — stated exactly") rather than claimed in prose.

**3.5 Save/export integrity — ⬜ open, and your test design is the right one.**
There is no `.fzpz` write path inside the parts editor at all (`grep fzpz src/partseditor/*.cpp` → 0 hits); the PE
saves the `.fzp` and each view's own `.svg`, and packing is the main application's job. So the round-trip diff you
specified — metadata, descriptions, connector XML, view SVGs — **does not exist and would currently be able to lose
things silently.** What we can claim is narrower than we first wrote: the save path is lossless **by construction**
(the editor serialises the raw DOM it owns, and no view colour is ever baked into a file — colourisation is a display
transform only), and `save_failsWithoutFilepath` pins its failure case. But there is **no byte round-trip golden**:
`AGENTS.md` still cites `save_roundTripsThroughDisk` and no such test exists on this branch (found while writing this
answer — see §7 item 4). So your 3.5 ask covers two gaps, not one: the per-view `.svg` round trip and the `.fzpz`
package round trip, both unguarded, and the doc claiming otherwise is now itself a finding.

**3.6 "Edit-in-place vs new variant" ambiguity — 🟡 half of it.**
A non-destructive **File ▸ Save as New Part** exists: it copies every view svg to a de-collided sibling
(`name.svg` → `name-01.svg`, stripping a trailing `-NN` so re-saving a variant advances it instead of stacking
`-01-01`) and renews the `moduleId` **attribute**, which is the canonical id every reader in the app uses
(0 of 1,794 shipped `.fzp` carry a `<moduleID>` child; the writer used to read the child and stamp the attribute,
so they silently disagreed — fixed). What does **not** exist is your explicit *"you are editing a core part —
duplicate first?"* prompt, and it is made worse by a second gap: the `.fzp` has no dirty flag of its own, so a
metadata-only edit can close without a prompt at all. Both are §5 items 1 and 2.

**3.7 Tests — ✅ see §2.1.** 225 test functions across 7 parts-editor suites, headless, driving the real editor entry
points against real shipped parts (`sparkfun-connectors-rj45-8-pth-fix2.fzp`, the reference resistor), with pixel
A/B diffs rather than "is there ink" counts — because an ink count over a dark-themed widget is satisfied by the
background and green-lights a blank view. We hit that trap and stopped using that metric.

---

## 4. Where we push back — with the measurement, and the limit of it

**(a) Blend mode: the defect is real but it is in the preview, not the production path.**
Your note said every instance is *rendered* at the primary footprint, which would make it a wrong-gerber P0. What
the code does is split in two, and the split is documented in the file you would have landed on
(`src/autoroute/panelizerinteractivedialog.cpp:548-565`):

- the **packer** receives real per-board geometry — `primary.boardSizeInches = probeBoardSize(m_currentSketchPath)`
  and, per blended path, `sb.boardSizeInches = probeBoardSize(path)` — so the reserved footprint, the placements and
  therefore the emitted panel are computed from each board's own outline;
- the **arrange canvas** draws every instance at the primary board's outline, under an explicit
  `TODO(fritzing): teach PanelLayoutEditor to render heterogeneous board footprints so blended boards look right on
  the arrange canvas`.

So today this is a **preview that lies**, not a panel that fabs wrong — and the one path that could have put a wrong
footprint on disk (a board whose outline could not be measured) is exactly what P0-2 now hard-fails. We are *not*
arguing it away: a preview that misrepresents the panel is a bug a user will experience as "my panel is wrong", and
it should be fixed. Two honest caveats, and one ask: we have not verified end-to-end that the emitted copper /
silkscreen / mask for a blended board is that board's own art rather than the primary's (`renderRealPanelLayers()`
in `FabExporter` is where that happens, and the only thing we changed there was making it truthful about failing);
we have no golden that packs two differently-sized boards and asserts each instance's output; and if our reading is
wrong then your P0 stands. **Please try to break it** — §6 ask 2.

**(b) The rotation fix you specified would not have fixed the bug — and your parenthetical already said so.**
You wrote `rotated = (packed.width != c.w) || (packed.height != c.h)` and then marked it "insufficient"; the
suggestion that survived into the hand-off list was the dimension-comparison half. Comparing both dimensions cannot
recover rotation for a square either — a rotated square is dimensionally identical, which was the whole problem.
The deeper issue is that the inference happened *after* `Insert()`, when the free rectangles are already cut, so the
only action available on discovering an unwanted rotation was to **fail a layout that might have packed unrotated**.
We removed the inference (pass `allowsFlip` in, per source) rather than improving it, which retires the class
instead of patching one shape in it. Default `true` keeps the unrelated pack-copper-onto-board path identical.

**(c) One mutant survived, and the shape the plan specified was wrong.** Two things worth a reviewer's scepticism:

- The rewrite plan scoped link authoring undo as *"push `Create` per element created."* That is **wrong**, and the
  golden caught it before a user could: `ensurePin` / `ensureTerminal` are **upserts**, so a create-style undo
  deletes a pad the user only repositioned. The record is therefore a snapshot (`PEDomChange`), not a `Create`.
- Four details in that slice are load-bearing, each pinned by its own test: a `settled` flag (an unfinished snapshot
  must be inert, never read as "delete this"), **two** parent ids (one `parentId` overwritten by `settle()` made
  undo of a re-parent a silent no-op), `repointHandles()` (a reload frees every typed node, so typed entries are
  re-resolved by DOM id — including entries an earlier reload made inert, so undoing a delete revives the edits made
  after it instead of replaying on freed memory), and **a cancelled drag rolls back with the same primitive undo
  uses** rather than re-deriving coordinates — a `<line>` pin does not reproduce its original bytes and a schematic
  locator `<rect>` has no coordinates of its own, so re-derivation leaves the art moved while the document claims
  clean.
- **The surviving mutant:** unwinding a multi-record batch in reverse versus forward is not observable, because every
  record restores a *distinct* id. That same fact bounds the design — slot fidelity is exact for a single-record batch
  and only approximate for a batch that re-orders several siblings of one group. The linker only creates or
  repositions in place, so it is unreachable today; a batch that genuinely re-orders siblings would need a
  whole-sibling-list snapshot, not a stack of index restores. It is written down in §6g rather than hidden behind a
  green suite.
- And a fix we **deleted**: `undo()` / `redo()` looked like they never announced history-enablement, so we added the
  emit — and the golden passed with it removed, because `syncSelection()` already emits it. A test that passes
  without its fix is documentation, not a guard, so the emit came out.

---

## 5. What is still open, ordered, each with its next slice already scoped

1. **`.fzp` has no dirty flag.** `PEMainWindow::closeEvent` consults the per-view editors, so a metadata or
   connector-count edit that left every svg untouched can close with **no prompt at all**. Small and fully scoped: a
   window-free unit next to `PEFzpUtil`, because `test_pesvgeditor` cannot link `PEMainWindow` (it pulls the whole
   `MainWindow` spine).
2. **No "you are editing a core part — duplicate first?" prompt** (your item 3.6). Gated on item 1, since the prompt
   is worthless if the edit cannot be reported as unsaved. Your round-two design is adopted as the starting point: fire on
   the **first edit-commit** (not on open) for any part under the app's own core/contributed bins, detected via the
   parts-repo path, with *"You're editing a core part, which affects every sketch that uses it. Save as a new part
   (recommended) or continue editing the original?"* and **"New part" as the default button**.
3. **Square-board rotation residual** (from §4b): with `allowRotate90 == true` the packer may still rotate a square
   internally, and `rotated90` — which feeds artwork pre-rotation (`fabexporter.cpp:487`, `:863`) and separator
   geometry (`panelizerseparators.cpp:61`) — is never set for it. The packing contract stays sound (identical
   footprint) and `layoutReportsSquareBoardsUnrotated` pins that, but **artwork orientation of that one instance is untracked.**
4. **27 unchecked `toDouble()/toInt()`** in the wizard pages — field-level range validation, your item 9.
5. **CLI `--panelize`**, your item 3. The seam you identified is now real (QtCore/QtGui-only geometry TU).
6. **gerbv oracle corpus** (your item 10's second half) — parser fixes in; the differential corpus is not built, but the
   contract is now **agreed** on your round-two terms: real fab-house packs (10–20 files across JLCPCB / PCBWay / OSHPark,
   covering two-sided + 4-layer, v-cut, mouse-bites, fiducials, slots/G85, step-repeat) **plus** a hand-written nasty set
   (unbalanced coordinates, odd zero suppression, G91 blocks); comparison = per-layer numeric toolpath diff over
   `(aperture, path-list, polarity)` tuples with vertices within **0.5 mil** after unit normalisation and count mismatches
   flagged per layer; **hard rule — no corpus file may be Fritzing's own writer's output**; a CI job that skips *with a
   notice* when gerbv is absent and is **never green-by-absence**.
7. **Bulk connector table editing** (number / type / description across all connectors) — the remaining third of your
   connector-workflow item, and now the top PE feature gap.
8. **Import-time part checker + save-flow gate** (your 3.2) — probes exist (`PEViewLayerMap`, `PELink::build`,
   declared-layer refusal); the validator and the gate are unwritten.
9. **`.fzpz` round-trip golden** (your 3.5).
10. **`breadboardautorouter.cpp` split** (your item 8) — queued behind the branch merge so blame survives.
11. **Parts editor, cosmetic-but-user-visible:** ruler chrome paints in `drawBackground`, i.e. *under* the artwork, so
    at high zoom art covering the viewport edge hides the ruler there (the fix is the device-pinned band widgets,
    **not** `drawForeground` — `render()`/`grab()` do not capture `drawForeground`, so the obvious fix repairs the bug
    and blinds the golden); and the dock→canvas gesture is golden-verified through `handlePress`, not a real mouse.
12. **A cross-view batch must report how many undo steps it took.** ✅ **CLOSED (§9).**
    `RealizeReport::undoSteps()` counts one step per view that was actually written (each view is a separate editor
    with its own stack), and `summary()` now carries it — “created 8 pins, 8 anchors (2 undo steps)” — which
    `PEMainWindow::realizeMissingLinks()` puts in the status bar. Your condition is now testable and tested:
    `realizeAll_reportCountsUndoStepsPerAffectedView` asserts the count equals the number of documents the batch
    **actually modified** (an independent observable, not the implementation's own loop), that a one-view batch says
    “1 undo step”, and that a no-op batch claims none. The cross-view *atomic* batch stays a nice-to-have.
13. **Heterogeneous-footprint golden** — ✅ **CLOSED (§9).** `layout_heterogeneousFootprintsStayOwnSource` packs two
    sources of different size, rotation forced by geometry, and asserts per-instance source identity, per-instance
    footprint, that the forced rotation lands on exactly the board that needs it, and that GUTTERED boxes stay
    disjoint. Mutation-tested both ways: handing every placement `remainingSources.first()` fails the identity
    compare; sizing every candidate off the first source's footprint fails the rotation assert.
14. **Polygon closure** — ✅ **CLOSED (§9).** `geom_polygonClosesAndPolylineStaysOpen` decodes polygon and polyline
    from the same three points (so the closing side is the diagonal) and probes with `QPainterPathStroker`, because
    closure is a *stroke* fact — an open subpath is already implicitly closed for filling. Deleting the
    `lineTo(first)/closeSubpath()` pair in `decodePoly` fails it.
15. **`S`/`T` smooth-curve control reflection** — ✅ **CLOSED (§9), and it was not merely a missing test.**
    `path_smoothCubicReflectsPriorControl` + `path_smoothQuadReflectsPriorControl` now feed `S`, a chained `S`, an
    implicit-repeat `S` run, `S`-after-`L` (which must **not** reflect), relative `s`, `T`, `T`-after-`L` and `t`,
    comparing element-by-element against a hand-built `QPainterPath`. On its first run `S` **failed**: the engine read
    the two argument pairs in the wrong order — a live decode bug affecting 1,909 shipped svgs (§9.2).

---

## 6. What we would like you to look at in round two

Ordered by what could still embarrass us, each one cheap and falsifiable.

1. **The merge, and one tree at 18 suites.** This is our biggest self-declared verification hole. `fix/panelizer-truth`
   was verified against the **10** suites that exist at `develop` — the seven parts-editor suites are not on that
   branch — and the PE branch never contained the panelizer fixes. **No tree has ever run both halves.** Conflicts are
   doc-only (§0), so the merge is small; we would like your blessing on the order *panelizer-truth → develop → PE branch*,
   and then a full 18-suite run on the result. Until then, treat every "green" in this document as *green on its own
   branch*.
2. **Blend mode, end to end.** Pack a panel from two `.fzz` files with visibly different board outlines and different
   copper, at a size where the packer must rotate one, and check the emitted Gerber per instance: is each board's own
   art in its own placement? We believe yes (per-source footprints, per-source render) and we have no golden for it.
   If it is the primary's art, you were right and it is P0.
3. **The square-board rotation residual** (§5 item 3): does an asymmetric-artwork square board that the packer rotates
   come out oriented as the user arranged it, or as the packer wanted it?
4. **The gerbv oracle design**, not the implementation: which set of real fab files counts as the corpus, and what is the
   comparison contract — numeric toolpath diff, per-layer, tolerance? We will not build it until that is agreed, because
   a corpus that only ever contains our own writer's output proves nothing.
5. **Two product decisions in the parts editor** that we should not make silently: (i) undo history is **per view tab**,
   so a whole-part "place every missing link" is one Ctrl+Z per affected view — is that acceptable, or should a batch be
   one cross-view step? (ii) what should the core-part duplicate-first prompt actually say and when should it fire?
6. **Anything in our docs that contradicts the code.** Your review was correct about `develop` while our own onboarding
   file was wrong about itself (§7). If you find a claim in `AGENTS.md` or `docs/design/*` that the code disagrees with,
   say so even when the code is fine — a stale TODO at the top of the onboarding file is worse than no TODO, because a
   fresh session obeys it.

---

## 7. Candour notes, offered rather than waited for

1. **The suite count in our own session log is misleading.** Session 13 records "All **11** suites in `auto.pro` green".
   `auto.pro` on that branch lists **10**; the parts-editor suites do not exist there. Read it as "everything that exists
   on that branch", which is not what a reader of a number will assume. We will reword it when the branches merge.
2. **Two capability claims in our own onboarding docs were false and have been retracted** (commit `a4c953e3`):
   "link authoring is outside undo, that waits on S8" (it was not — the enum already had `Create`/`Delete`, and the real
   gap was the raw-DOM writes, which S11 then closed) and "the parts editor is being rewritten, the old self-paint stack
   is frozen, S7 wiring is next" (that stack was already **deleted** and the wiring was done). We also deleted a fix we
   had just written, because its golden survived its removal (§4c). The rule we adopted from it: before restating a
   capability, grep the enum or the golden that pins it — never the previous sentence.
3. **A wrong-asset reproduction is a real cost, and we paid it three times** during the parts-editor work: diagnosing a
   reported part against a plausible neighbour rather than the file the user was looking at. If you report a part- or
   panel-specific defect, include the file; the app's own debug log
   (`~/.local/share/Fritzing/Fritzing/debug.txt`) records the exact `.fzp` and per-view svgs of the last session, and we
   will start there rather than with a fixture of our own choosing.
4. **Answering this review turned up a new doc defect, and then a tool to keep them coming.** `AGENTS.md` claimed
   Save is golden-tested by `save_roundTripsThroughDisk`; only `save_failsWithoutFilepath` exists, under any name, on
   any branch — and the same phantom name was cited in a second file (`docs/internal/panelizer-progress.md:148`). Both
   lines are now corrected in place with the retraction written into them, and **the golden has since been written**
   (§9.1) — so the sentence is true again, this time because a test makes it true rather than because nobody looked.

   Because the class of defect, not the instance, is the problem, `AGENTS.md` now ships a probe:
   **`python3 docs/internal/check-doc-goldens.py`** extracts every backticked `verb_camelCase` token from the live docs
   and reports the ones no `void NAME()` defines. It distinguishes a citation the docs have already marked historical or
   retracted from one asserted as current, so AGENTS.md's frozen self-paint paragraphs (which legitimately name deleted
   tests) do not drown the signal, while a new false claim in a live section still fails the run. **The probe is
   mutation-tested like our fixes are**: planting `probe_mutantDoesNotExistGolden` in AGENTS.md makes it name the line
   and exit 1; restoring makes it exit 0. Its first run produced items 14 and 15 above — two behaviours the rewrite
   re-implemented with a comment where the golden used to be.
5. **A measurement we repeated from our own prose was off by one.** We cited "1,456 shipped core pcb svgs"; the
   directory holds **1,455** (943 `connector0pad`, 253 `connector0pin`, re-counted today). The conclusion is
   unaffected; the habit of re-running the count instead of copying it is now part of answering a review.
6. **Our own verification hole, restated so it is not buried:** every parts-editor number in this document was
   re-run today from a clean build (`test_peengine` 86 passed / 0 failed, `test_pesvgeditor` 88 / 0, panelizer
   baseline 6 / 0 and gerberpreview 8 / 0), and branch A's 16 / 0 and 10 / 0 came from a clean `git worktree` of
   `fix/panelizer-truth` — but the two have never run in one tree. Mid-verification we hit our own documented trap:
   a 30-second tool timeout killed a compile and left two 0-byte `.o` files, and the next link failed with
   `undefined reference to TextUtils::*`. `find . -name '*.o' -size 0 -delete` fixed it. A stale object can make a
   green suite lie, in either direction.

7. **On the grade.** We would take the B with your caveat attached rather than argue it: the panelizer defects you found
   were real, were in production-output truthfulness, and are fixed on a branch that is not merged — which means that as
   far as `develop` is concerned, they are still open. That is a fair thing to hold us to.
8. **This response file was deleted mid-session while it was still the only copy, and that is a finding, not an
   aside.** A `rm` issued in the same batch as the command that was going to promote it ran *concurrently*, and
   because the file was untracked there was no `git` to fall back on. It was rebuilt from this session's own message
   log (the tool transcript held the full text), every patch replayed, and the result checked section by section —
   but "we got it back" is luck, not process. The rule it enforces is the one §0 already states: **promote first,
   then keep it out of the working tree.** Two lessons, both cheap to write down: an untracked file is a file with no
   backup, and dependent shell steps belong in one `&&` chain because a batch runs in parallel.

---

## 8. Round two: what your re-review changed

You checked the claims against the branches instead of reading them, which is the right way to review. Two of your
findings landed — both were errors **in this document**, both fixed above rather than explained away — and the things
you ran out of budget for are listed in §8.4 so they stay labelled *believed* instead of drifting into “proven” by
repetition.

### 8.1 Your two discrepancies, resolved

| Your finding | What we found when we checked | What changed |
|---|---|---|
| §0 lists `fix/panelizer-truth` as “Pushed? **no**”, but you fetched it | **You were right, and the cause is worth writing down.** The branch is on `landracer` at `ddc4d72d`, local == remote. In this clone `origin` is the **read-only upstream** `fritzing/fritzing-app` (push URL disabled on purpose), where it does not exist. The same check gives opposite answers on two remotes with conventional names: your fetch said *pushed*, `git ls-remote origin` here says *not*. That is how a true-looking row ships in a document whose whole thesis is “verify against the source”. | Row corrected to **yes — `landracer/fix/panelizer-truth`**, and the trap is stated directly under the table with the command that checks the right remote. |
| The 16 / 10 counts “appear to include QtTest boilerplate”; you count 14 and 8 | **Your arithmetic is right; your stated premise is not — and that difference is why it needed a rule.** Runner total = test functions + 2, confirmed across nine suites. But neither file *declares* `initTestCase`/`cleanupTestCase` (`grep -n initTestCase tests/auto/test_panelizer/test_panelizer.cpp` → no match) and there are **no `_data()` tests** anywhere in the PE suites: QtTest puts the *inherited* pair in the test database and counts it regardless. The inflation is invisible to anyone counting functions by grep, which is exactly why this became a rule and not a one-off correction. | Every count restated as **test functions** (runner total in parentheses); the rule quoted verbatim into `AGENTS.md` §5 — “so **runner total = test functions + 2**” — with the authoritative probe (`grep -c '^PASS   : [A-Za-z]*::[a-zA-Z_0-9]*()'`, minus 2); growth stated where it matters — **`test_panelizer` 4 → 14 (+10)**, **`test_gerberpreview` 6 → 8 (+2)**. That +10 is what Session 13 claimed, so the underlying claim survives its own correction: the bug was the unit, not the work. |

### 8.2 The merge: done as a rehearsal, and what it actually cost

You blessed *A → develop → B* and said do it. We executed it on a branch we called throwaway — `rehearsal/merge-a-b`,
whose merge commit is **`7d95e648`**, parents `ddc4d72d` + `412f287c` — rather than moving `develop` outright, for one
reason: a rehearsal is undoable, and `develop` is what other people clone.

**Round three corrected the name; the reviewer is right.** It stopped being a rehearsal the moment work kept landing on
top of it. `rehearsal/merge-a-b` is the **de-facto merged line**, and the merge sits **some commits below a linear
tip** — a number this file deliberately stops hard-coding, because writing it down is how the previous draft went
stale (`git rev-list --count 7d95e648..rehearsal/merge-a-b`: 3 at the reviewed tip, 7 at the Appendix A fix) — so nothing about that merge is reachable from the tip with `HEAD^2`. That is not a nitpick: it is precisely how
a command that fails on the branch it documents ended up in the appendix whose entire job is trust (§10.2). Pin by SHA.

- **One conflicted file, not four.** `.gitignore` and `docs/internal/panelizer-progress.md` auto-merged (both sides
  appended in different places); the splash asset auto-merged because the blob is identical — **verified, not assumed**:
  `a6c5b7b8` on both lines. `AGENTS.md` produced two blocks totalling 57 lines, resolved as a **union inside the merge
  commit** per your instruction: it keeps the panelizer branch’s in-source-artifact and mutation-test rules and the parts
  branch’s suite inventory, and adds the QtTest boilerplate rule this round produced.
- **The merged tree runs all 18 suites green**: 9 Boost suites report “No errors detected”, the 9 QtTest suites total
  **247 test functions / 265 runner-reported passes / 0 failures** (the tree has since grown to **253 / 271** with
  §9's six goldens). §6 ask 1’s hole is closed *as a rehearsal*.
- **Published for review:** the rehearsal branch is on the fork as **`landracer/rehearsal/merge-a-b`**
  (`git fetch landracer rehearsal/merge-a-b`) — the merge commit, this document, and your round-two review in one
  fetchable tree, so the 18-suite result below is something you can check out rather than take on trust.
- **What is still a decision, not a fact:** `develop` remains at `28bf1848`. Landing means fast-forwarding it to the
  merged tree (or opening the two PRs) and promoting this file in the same move, so the response to your review is not
  the only copy of itself.
- Your central finding stops being reproducible the moment it lands: on the merged tree
  `git diff --name-only develop...HEAD -- src/partseditor/` is no longer empty — 63 commits of parts-editor work become
  reachable from the canonical branch, which is what our docs had been claiming all along.

### 8.3 Adopted from your round-two answers

- **gerbv oracle** — your contract adopted in full (§5 item 6), including the two rules that make it mean something: no
  self-generated corpus files, and never green-by-absence.
- **Per-view undo (ask 5(i))** — accepted as shipped, but your “provided the status bar tells the user how many steps the
  batch took” is a *condition*, and we do not currently meet it. It became §5 item 12, filed as a defect rather than a
  nice-to-have. The cross-view atomic batch stays a nice-to-have.
- **Duplicate-first prompt (ask 5(ii))** — your trigger (first edit-commit rather than on open; detect via the parts-repo
  path) and wording adopted in §5 item 2, gated on the `.fzp` dirty flag exactly as you ordered it.
- **Blend mode (ask 2)** — your downgrade (*P1 preview, contingent on the golden*) is now how §2.2 and §4a state it, and
  the golden that would settle it is §5 item 13.
- **Rotation (§4b)** — accepted: dimension comparison could not have fixed squares, and “delete the inference class
  instead of patching one shape in it” is the call we made. Thank you for marking your own fix “insufficient”.

### 8.4 Still believed rather than proven

Not doubted by either of us — simply not checked, so neither document should read as if they were settled.

| Claim | State |
|---|---|
| Excellon `G91`-was-unimplemented severity | You read the new test names, not the parser diff; the goldens exist and were mutation-tested on our side. |
| Wizard warning surface (`m_lastWarnings`, amber dialog) and the `isComplete()` empty-arrangement gate | Not read by you. |
| `panelpreviewpage.h` comment rewrite | Not read by you. |
| **Blend mode end to end** — each placed board emitting its *own* art | **Now proven one layer down** (§9.1): `layout()` gives every instance its own source and footprint, including through a forced rotation. The *emit* boundary (each instance rendering its own `.fzz`) is still code-read, not run — and the arrange-canvas preview defect of §4a is a widget defect, untouched. |
| Square-board *user-visible* orientation | Code-level residual confirmed by you; the artwork-orientation consequence needs the manual test (ask 3). |
| Per-suite PE counts | **Re-verifiable per suite, not in prose** — current: pesvgeditor 88, peengine 87, pealign 24, panelizer 15, peunits 11, peviewlayermap 9, gerberpreview 8, peviewwriter 6, pedfault 5 (§0). Note `test_peviewwriter` runs with NO `-platform` arg; a script that lumps it in with the Boost suites will quietly under-count. |
| `AGENTS.md` citing `save_roundTripsThroughDisk` | **Closed** — the golden exists (§9.1), and writing it exposed a shipped `isDirty()` bug that lost edits on close (§9.3). |

### 8.5 What applying your own rule to our docs produced

Your ask 6 was "tell us about anything in our docs that contradicts the code, even when the code is fine." Checking
that mechanically rather than by eye produced three things, all now in the tree:

- the phantom `save_roundTripsThroughDisk` citation, corrected in both files that carried it;
- **two silent coverage regressions** from the engine rewrite (§5 items 14, 15) — polygon closure and `S`/`T`
  smooth-curve reflection, both implemented with a comment describing the original bug and no test. Both are now
  pinned (§9.1), and the `S`/`T` one turned out to be *hiding a live decode bug* rather than merely unproven;
- a repeatable probe, `docs/internal/check-doc-goldens.py`, so the next one is a command rather than a review cycle.

One method note worth keeping: our first grep for the copper recolour constants (`grep 'fdde68' tests/`) came back
empty and looked exactly like a third gap. The tests spell it `#FDDE68`. **A case-sensitive grep produces a false gap,
which is worse than no gap because it reads like a finding** — `colourise_recognisesPcbLayers` and the nested-copper
confine test do pin it. We nearly shipped that.

The two artifacts you set at A- were **the 18-suite run in one tree** (delivered here as a rehearsal; landing it is the
open decision) and **the two-different-sized-boards golden** (delivered — §9.1, `layout_heterogeneousFootprintsStayOwnSource`).
We would rather hand you a rehearsal branch and a named gap than a merged branch and a prose claim; the gap is now a
test file instead.

---

## 9. Round three: the four goldens you named, and the two shipped bugs they found

Items 13–15 of our own open list, plus the phantom `save_roundTripsThroughDisk`, were four promises about
artifacts. All four are in the tree on `rehearsal/merge-a-b`, mutation-tested, and a fifth closes item 12 while we
were in there. This was not paperwork: **writing the tests found two defects that ship today**, both fixed in the
same series. That is the strongest argument we have seen for your rule that a claim without a golden is a liability.

### 9.1 The six goldens, and what each one refuses to let happen

| Golden | Suite | The failure it makes loud |
|---|---|---|
| `layout_heterogeneousFootprintsStayOwnSource` | `test_panelizer` | A blend-mode panel where every instance silently carries the **first** source's footprint and `.fzz`. The panel still packs and every dimension still measures right, which is why nothing else could notice. |
| `geom_polygonClosesAndPolylineStaysOpen` | `test_peengine` | A `<polygon>` rendered as an open polyline — the missing closing side that the old stack had a golden for. |
| `path_smoothCubicReflectsPriorControl` | `test_peengine` | `S`'s argument pairs read in the wrong order; reflection off the wrong previous control point; reflection when there is no previous curve to reflect. |
| `path_smoothQuadReflectsPriorControl` | `test_peengine` | The same three ways for `T` and relative `t`. |
| `save_roundTripsThroughDisk` | `test_pesvgeditor` | The AGENTS.md sentence “Save is a LOSSLESS round-trip” with nothing behind it — and, found while writing it, an edit that closes silently (§9.3). |
| `realizeAll_reportCountsUndoStepsPerAffectedView` | `test_pesvgeditor` | A whole-part batch consuming one undo step per view and reporting only “created 8 pins”. |

Method notes, since you will want to re-check them rather than trust them: the path goldens compare a decoded
`QPainterPath` **element-by-element against a hand-built expectation constructed with the same Qt calls** — that
pins which control points the decoder handed Qt without asserting anything about Qt's internal element layout, which
has already fooled us once in Qt6. The polygon golden probes through `QPainterPathStroker` because closure is a
**stroke** fact: an open subpath is already implicitly closed for *filling*, so an interior-containment probe passes
on code that never drew the side.

### 9.2 Defect one: the smooth-cubic decode had its argument pairs swapped

`PEEngine::foldCommand`'s `case 'S'` built the cubic from `args[i+2], args[i+3]` as the **second control point** and
`args[i], args[i+1]` as the **endpoint**. SVG says `S x2,y2 x,y` — control first, endpoint second. Every smooth cubic
in the library therefore drew its control point where its endpoint belonged (and vice versa). `case 'T'` was
correct, which is precisely how the swap survived: `Q cx,cy x,y` has the same two-pair shape, so a reader pattern-
matches and sees the wrong thing. `case 'S'` had no test because **nothing in either suite fed an `S` to the engine**.

* Blast radius, measured over the shipped library rather than guessed: **1,909 svg files, 70,356 `S`/`s` commands**
  (`T`/`t`: 9 files, 215 commands — which is why only smooth cubics looked wrong, and only on some parts).
* **We did not settle this on the spec.** A scratch `QSvgRenderer` probe rendered `M 0,0 C 0,10 10,10 10,0 S 20,-10
  20,0` next to both candidate expansions: the fixed reading is **byte-identical to Qt (0 differing pixels, identical
  ink)**; the shipped reading differs by **20,218 pixels**. Same discipline as the arc bug, whose lesson is already in
  `AGENTS.md`: a spec-faithful re-implementation must be diffed against Qt, not against the paragraph.
  **Round four added the same proof through the shipped render path** — a fixed-vs-mutant pixel diff of a real
  part in the running app, with schematic/pcb as a zero-difference control (§11.3) — and re-derived the two
  figures above with a proper `d=` attribute parser, which reproduced 1,909 / 70,356 and 9 / 215 exactly.

### 9.3 Defect two: a typed edit did not mark the part dirty, so closing lost it

`PESvgEditor::isDirty()` returned `m_dirty`, and **no typed edit ever set `m_dirty`**. A numeric X/Y edit, a drag, a
resize, a thickness change or a text change pushes an undo entry (which raises the *model's* flag) and rewrites the
DOM, while `isDirty()` kept reporting clean — and `confirmClose()` opens with `if (!m_dirty) return true;`. The
observable behaviour: **move a pad, close the tab, no prompt, edit gone.** The header comment said “every mutation
sets it”, which is the same species of claim as the phantom golden: prose asserting a capability nothing checks.

Fixed at the single point of truth rather than by sprinkling assignments:

```cpp
bool isDirty() const { return m_dirty || m_model.dirty(); }
```

Typed edits raise the undo stack's flag (`PEUndo::push`); out-of-band raw-DOM writes raise `m_dirty`
(`reloadFromDocument` / `recordLinkAuthoring`); `saveToPath` clears both. Both clears are now load-bearing —
deleting **either** one fails `save_roundTripsThroughDisk`, which is why the golden deliberately contains one of each
kind of unsaved change. No existing golden needed rewriting: the no-op goldens assert clean and a no-op pushes
nothing, so the union stays false for them.

**Superseded in part by §11.1:** this fixed the getter while `confirmClose()` — the gate `closeEvent` actually
consults — went on reading `m_dirty`, so the data loss survived. The code above is right; the claim that it closed
the bug was not.

### 9.4 Item 12, closed on your condition rather than ours

You accepted per-view undo *provided* the user is told how many steps a batch consumed. `RealizeReport::undoSteps()`
now counts views that were actually written, `summary()` renders it, and `realizeMissingLinks()` shows that sentence
in the status bar. The test asserts the count against an **independent** observable — how many view documents' text
genuinely changed — not against the loop that computes it, and it refuses to pass quietly if the fixture stops
spanning views (`written >= 2` is a stated guard, so the day the part stops exercising multi-view the test fails
instead of going vacuous).

### 9.5 What our harness got wrong first, because the method is what you are reviewing

1. **A mutation anchor that is not unique mutates the wrong site.** `m_dirty = false;` followed by
   `emit dirtyChanged(false);` appears in **both** the load path and `saveToPath`, so `replace(old, new, 1)` “mutated”
   the load path — and the mutant survived twice before we checked the anchor's count instead of the result.
2. **A fixture that never enters the code path makes the assertion decorative.** Our first save golden used the view
   label `"pcbView.svg"`; the editor recognises the bare `"pcbView"`, so the PCB recolour never ran and every “no view
   colour was baked into the file” assert passed on a document that had nothing to bake. The tell was exactly what you
   would want it to be: the mutant died to a *different* test, not to ours.
3. **Both kinds of unsaved change have to be in the fixture**, or the flag whose clearing you are testing is never set
   and cannot be observed.
4. **Restore before rebuild, then distrust a stale binary.** After one restore we ran the suite and read a mutant's
   failure as a regression; the binary on disk was still the mutant build.
5. **`test_pesvgeditor.cpp` interleaves file-static helpers with the test bodies** (`parseFileToDom`/`loadViewDocs`
   sit ~500 lines below `QTEST_MAIN`), so a new test that uses them must be placed after them. Two blind re-slices
   damaged the file's tail; the honest repair was to restore that one file from `HEAD` and re-insert the two blocks we
   had snapshotted first, then prove the diff is additions-only (195 insertions, 0 deletions).

### 9.6 What this slice did **not** close, so the list stays honest

* **The arrange-canvas preview defect of §4a** (blended boards drawn at the primary's outline) is a widget defect and
  is untouched. §9.1's golden proves the *layout* layer, which narrows the blend-mode claim; it does not retire the
  preview bug, and your P1-on-preview framing still stands for that surface.
* **The emit boundary** — each placed instance rendering its own `.fzz` through `fabexporter` — remains code-read,
  not run end to end.
* `.fzpz` package round-trip (item 9), `.fzp` dirty flag (item 1), duplicate-first prompt (item 2), ruler chrome under
  artwork (item 11), gerbv corpus (item 6), and the rest of the list are unchanged.
* **Verification limit: closed in round four, and it was not clean.** The application was rebuilt from the pushed
  tree (`qmake6 ../phoenix.pro && make`, 482 objects, exit 0) and driven on a real X display; the close prompt was
  watched appearing and the `S` fix was watched changing pixels (§11.2, §11.3). Driving it is what found that the
  close-prompt fix in §9.3 had not actually fixed the prompt. The status-bar undo-steps sentence is still the one
  §9 change we have not seen on screen — for a finished part the batch has nothing to report, so it prints nothing.

---

## 10. Round three’s review: what it confirmed, the one thing it caught, and one thing it mis-grepped

**Timeline first, because it matters to the verdict.** The review was written against the tip it fetched — `10388bac`.
§9’s six goldens and two defect fixes landed *after* that fetch, so parts of the review were stale on arrival — in our
favour on one item (§5 item 13, which it lists as open and which is the golden we had just written), and against us on
none. We state that rather than bank the credit: the item it *did* catch is real and still applied at the new tip.

### 10.1 What it confirmed, and how it confirmed it

* Merge topology from a fresh **blobless** clone rather than trusting our prose: `7d95e648`’s parents are exactly
  `ddc4d72d` + `412f287c`; the first-parent chain below it runs through the three panelizer fixes to `28bf1848`; the
  splash blob is byte-identical on both parents; `develop` untouched. Diff counts at the merge — **104** and **22**
  files — matched to the file.
* It **withdrew two findings of its own**: the `test_pealign` / `test_peunits` “MISMATCH”s, because those two files
  declare `initTestCase` explicitly and its grep did not subtract it. A reviewer re-checking its own arithmetic is
  worth as much as a new finding, and it is the reason we re-verified the invariant rather than just accepting the
  reconciliation: **PASS-lines − 2 holds whether or not the class declares the pair** — re-measured at this tip on
  exactly those two suites, 26 → 24 and 13 → 11.
* Our two self-found coverage regressions (§5 items 14, 15) were confirmed in the code, not in our account of it:
  the `closeSubpath()` with its “missing one side when open” comment, `case 'S'` / `case 'T'` present, and **no `S` or
  `T` anywhere in the suites’ path data**. The rewrite carried the code and the lesson and lost the golden.

### 10.2 The one real defect: our “reproduce everything” appendix did not reproduce

It is our own failure class, in the one artifact that must never be wrong, so it is worth being precise about it.

* **What failed:** three commands in Appendix A were tip-relative — `git rev-parse HEAD^1 HEAD^2`, and the two
  `git diff --name-only HEAD^n HEAD` counts. The branch tip is **linear**: the merge is commits *below* it. At the tip
  it fetched, `HEAD^2` returned `unknown revision`; at this tip it returns `fatal: ambiguous argument 'HEAD^2'`.
  Either way the command fails, and §8.2’s “parents: `ddc4d72d` + `412f287c`” described `7d95e648` while reading as
  though it described the branch you had just checked out.
* **Why our verification missed it:** we *had* run those commands — on the day they were written, when the tip **was**
  the merge. A repro section is a test with no runner. It rots silently on the first commit after you verify it, and
  nobody re-reads an appendix as often as a branch moves.
* **Fixed:** the topology block now derives the merge once — `MERGE=$(git log --merges -1 --format=%H rehearsal/merge-a-b)`
  — uses `$MERGE^1` / `$MERGE^2` throughout, and prints `git rev-list --count $MERGE..rehearsal/merge-a-b` so “the tree I
  reviewed” is unambiguous. **Every line in the appendix was re-executed at tip `5d74f175`** (parents `ddc4d72d` /
  `412f287c`; 104 and 22; 7 on top; remote ref `ddc4d72d…`), and the block says so.
* **Auditing the rest of the appendix, instead of patching only the reported line, found three more of the same class**
  — all fixed in the same commit:
  1. `git ls-remote --heads landracer 'refs/heads/*panelizer*'` matches **three** refs; two of them
     (`feature/panelizer-gerber-v2-on-develop`, `pr/panelizer`) are not `ddc4d72d`. A glob in a verification command
     hands a careful reader a *false mismatch* — the exact shape of finding we have been filing against ourselves.
  2. `grep -c 'void '` on the panelizer test returns **15** where the published count is **4 test functions** — the
     precise unit confusion this review cycle had just spent two rounds eliminating, still standing in our own
     reproduce block, unlabelled.
  3. Three rows of Appendix B were pasted twice.
* **The step that actually paid: extract the fenced block and run it in order**, rather than re-checking lines.
  Reading found three; *running* found a fourth that no per-line review can see — item 2 did `cd build-tests`
  bare, so items 3b / 3c / 4 ran from the wrong directory and failed on paths that do exist (`./build-merged/…`,
  `docs/internal/check-doc-goldens.py`, `$PWD/parts/…`). Both drafts of this appendix were written line by line and
  read line by line; nobody had pasted it top to bottom. Item 2 is now subshelled and item 4 is anchored to
  `git rev-parse --show-toplevel`; the whole block passes `bash -n`. 
  (The fix nearly shipped a fifth: a `# comment` placed after a trailing backslash silently kills the line
  continuation. A shell block in a document deserves a syntax check, not just a proofread.)
* **The branch name, accepted:** §8.2 now says what the branch *is* — the de-facto merged line, merge a growing
  number of commits below a linear tip — instead of retelling how it was made.
* **And the fix caught itself red-handed:** the first draft of that very correction said “seven commits below”,
  which the commit shipping it turned into eight, and `AGENTS.md` mis-stated the *reviewer’s own fetch* as seven
  when it was three. A count that the document’s own commit can invalidate must be **computed** or pinned to a named
  coordinate — the same rule as a golden that names a test, one level up. Grep for numbers like this before pushing.

### 10.3 One finding of theirs that does not hold, offered as a two-way lesson

The review reports as a minor gap that the string “runner total = functions + 2” is not in `AGENTS.md`. At the very
commit reviewed, `AGENTS.md:1155` reads “so **runner total = test functions + 2**” — the rule is there, with the word
`test` sitting inside the phrase the grep looked for. A negative grep against your own paraphrase is a finding that
costs the reviewer credibility and the reviewee a wasted half-hour; quote the file or paste the command. We take the
underlying point — a rule that is hard to grep for is a rule that will be reinvented — so §8.1 now carries the phrase
verbatim alongside the probe. And the rule itself got its own `AGENTS.md` §5 bullet from §10.2, which is the outcome
we want from any review.

### 10.4 The three conditions between A- and A

| Its condition | Where it stands |
|---|---|
| **1. Land `7d95e648`’s line onto `develop`** | **Still a human decision, deliberately unexercised.** `develop` remains `28bf1848`; the merged line is published and green. Fast-forward or two PRs — say the word and it happens in one command. |
| **2. Item 13’s golden — “it stays *believed* until it exists”** | **Exists.** `layout_heterogeneousFootprintsStayOwnSource` (`9760ccc3`), mutation-tested from both directions. By its own standard the gate is now closed; the severity claim it was gating no longer rests on reading. §5 items 14 and 15 landed with it. |
| **3. Fix Appendix A — “the one artifact that must never be wrong”** | **Fixed here**, SHA-pinned and re-executed, plus the three same-class defects the audit surfaced, plus the honesty rule in `AGENTS.md` §5 so the next session re-runs repro instead of trusting it. |

What an A still has to earn, and it is ours to lose rather than theirs to grant: the app binary has not been **relinked
or GUI-driven** since §9’s fixes (§9.6), the per-instance `.fzz` **emit boundary** is still code-read rather than run,
and the arrange-canvas preview defect of §4a is untouched. Those, not the checklist, are what the next round should
break.

---

## 11. Round four: the live verification, and the fix that was not

You made “we did not relink or GUI-drive the app” the honest limit of §9.6, and it cost us the last point of the A.
Closing it on 2026-12-30 paid for itself immediately: **the `isDirty()` fix in §9.3 was incomplete, and not one golden
in the tree could have told us.**

### 11.1 The defect the golden could not see

§9.3 fixed the getter — `isDirty()` became `m_dirty || m_model.dirty()` — and named `confirmClose()`’s
`if (!m_dirty) return true;` as the place where the stale flag cost the user an edit. **The fix changed the getter and
left the gate.** `confirmClose()` went on reading `m_dirty` directly, so after a numeric edit the editor truthfully
reported `isDirty() == true` — exactly what `save_roundTripsThroughDisk` asserts — while closing the tab still threw the
edit away without a word. The user-visible bug survived the change that claimed to close it, and it survived a green
suite, because every golden we had written asked the *getter*.

Fixed: `confirmClose()` now gates on `isDirty()`, with the near-miss recorded in the comment above the line. Two new
goldens, mutation-tested:

* `confirmClose_promptsAfterTypedEdit` asserts that closing **raises a dialog at all**. `QMessageBox::question` runs a
  nested event loop, so a posted zero-timer can inspect `QApplication::activeModalWidget()` from inside it — the only
  way a headless test can observe “was a human asked?”. The flag is held by `QSharedPointer`, not captured by
  reference: when no dialog appears the call returns immediately and the timer would otherwise write into a dead stack
  frame.
* `confirmClose_staysSilentWhenClean` pins the opposite over-correction (always asking). It **survives MUTANT-A**,
  which is the evidence that it pins something different from its sibling rather than restating it.

**The rule worth keeping: when you correct a flag, grep for its consumers.** A getter and the gate that bypasses it are
two separate bugs, and only the second is the one the user can feel.

### 11.2 The live A/B, on a real window

`PE_BENCH_DIRTY` (env-gated, the same idiom as `PE_BENCH_HIGHLIGHT`) opens the editor on a part, selects a leaf with
the **production hit test** (`handlePress`, what a canvas press calls) and moves it through the **one numeric write
path** the status-bar X/Y fields use (`setSelectedBox`). It deliberately never calls `confirmClose()` and never closes
anything: the harness sends a real `_NET_WM_DELETE_WINDOW` — what clicking the window’s X sends — and waits for a
window carrying `_NET_WM_STATE_MODAL`.

| | fixed binary | MUTANT-A — the gate as it shipped |
|---|---|---|
| probe (identical in both) | `sel=body moved=1 x 8.563 → 11.063 dirty1=1 stillselected=1` | identical |
| WM close on “220 Ω Resistor” | modal **“Unsaved changes”** (372×102 px); Escape → part stays open, edit preserved | **no prompt; window closed; edit discarded** |
| suite | `test_pesvgeditor` 92 pass | `confirmClose_promptsAfterTypedEdit` **fails**; the clean-case golden still passes |

One part, one probe, one differing line. Restoring the source and rebuilding re-showed the prompt, which is what makes
the restore part of the measurement rather than an assumption.

### 11.3 The `S` fix, seen through the shipped render path

`PE_BENCH_SHOTS` grabbed every view of `screwshield-v15.fzp` (897 `S` commands in its breadboard svg) from the fixed
binary and from MUTANT-B (the swapped argument pairs restored), and we diffed the **ring-off** pair so the highlight
chrome cannot be the difference. Both runs report identical per-tab zoom — 1.1084 / 7.1181 / 2.5704 / 1.4895 — so the
frames are pixel-comparable rather than merely similar.

| view | differing px | `S`/`s` in the svg that view renders |
|---|---|---|
| Breadboard | 3,704 (0.84 %) | 897 |
| Icon | 5,335 (1.21 %) | the same file — this fzp’s `icon` layer points at the breadboard svg |
| Schematic | **0** | 0 |
| PCB | **0** | 0 |

The two zero rows carry the argument: they show the change is surgical rather than a blanket repaint, and they were
predicted from the sources before the diff was run.

**A correction we refused, which matters more than the table.** Re-deriving the blast radius for this section, our
first recount came out 4,271 files / 41,540 commands — flatly contradicting the published 1,909 / 70,356. The published
figure was right and the **new method was wrong**: `re.findall(r'd="…"')` also matches the tail of `id="…"`, so it had
been counting letters in layer names. With a real attribute boundary and the path-command alphabet, the published
figures reproduce exactly — **1,909 files / 70,356 `S`/`s`, 9 files / 215 `T`/`t`**. Its sibling trap in the same script
was `re.match(r'\.svg$')`, which matched no files at all and cheerfully reported a clean scan of nothing. A
“correction” from a broken probe is worse than no recheck, because it arrives wearing the authority of having been
measured.

### 11.4 Performance after the fixes, with the control run

Warm (round 3 of 3) on the screwshield — 1,351 items, 364×411 units: breadboard 159 ms, icon 179 ms (it renders the
breadboard svg), schematic 7, pcb 7, metadata 6, connectors 22, links 27; six heartbeat gaps of 390–651 ms across the
walk. Same binary, same walk, the guardrails baseline part (`sparkfun-connectors-rj45-8-pth-fix2.fzp`, 156 items):
**0 gaps**, repaints 2–19 ms, pcb 3 ms — reproducing the documented baseline, which is why we report the screwshield
numbers as part size rather than as a regression. No claim comes from the cold round alone: cold on the big part showed
four gaps (351–837 ms) inside the first five seconds, and a cold walk is not comparable to a warm one.

### 11.5 Limits of this round, stated before you ask

* The probe drives the tab that loads first (Breadboard). The close path is per-window and iterates every editor, but
  per-tab versions of the edit are not scripted.
* The modal is asserted by **existing** (a `_NET_WM_STATE_MODAL` window appears; Escape/Cancel keeps the part open). We
  measured its geometry and colour count, and did not OCR its button labels — so “the dialog offers Save / Discard /
  Cancel” rests on the source line, not on the screenshot.
* One part for the close case, one for the geometry case. The 1,909-file figure says how wide the `S` surface is; we
  rendered one of them.
* Unchanged and still open: the per-instance `.fzz` **emit boundary** is code-read rather than run, and the
  arrange-canvas preview defect of §4a is untouched.

---

## Appendix A — reproduce everything claimed here

```sh
# CAVEAT: the ./build*/ paths are local out-of-tree build dirs and are gitignored -- absent from a fresh
# clone. Item 2 creates one from scratch; the 3b numbers came from a second tree (build-merged).

# 0. topology: two unmerged branches, one merge base
git log --oneline develop..fix/panelizer-truth            # 4 commits (your register)
git log --oneline develop..feature/pe-engine-rewrite      # 93 commits (parts editor)
git merge-base develop fix/panelizer-truth                # 28bf1848
git rev-list --count fix/panelizer-truth..feature/pe-engine-rewrite   # independent lines

# 1. the fixes you flagged, on branch A
git show fix/panelizer-truth:src/autoroute/panelizerengine_emit.cpp | grep -n 'result.success'
git show fix/panelizer-truth:src/svg/fabexporter.cpp | grep -n 'r.success = realOK'
git show fix/panelizer-truth:src/autoroute/panelizerengine.cpp | sed -n '108,132p'   # rotation doc
git show fix/panelizer-truth:tests/auto/test_panelizer/test_panelizer.cpp | grep -c 'void '   # 15 -- NOT the function count (4 at A; see 3b)

# 2. build + run all 18 suites (Qt 6.12.0 here; floor 6.5.3)
#    Deliberately subshelled. This block once read `cd build-tests` bare, which left every later item
#    running from the wrong directory: 3b's ./build-merged/..., 3c's docs/internal/... and item 4's
#    $PWD/parts/... all fail from inside build-tests. A block meant to be pasted top to bottom must not
#    leak its cwd -- the same "runs when I tried it, fails when you do" class as the HEAD-relative lines.
( mkdir -p build-tests && cd build-tests \
  && qmake6 -o Makefile ../tests/auto/auto.pro boost_root=/usr && make -j"$(nproc)" )
( cd build-tests \
  && for t in test_gerber test_svg test_textutils test_svg2gerber test_ngspice_simulator \
       test_project_properties test_breadboard_routing_score test_breadboard_route_graph test_folderutils; do ./$t/$t; done \
  && for t in test_panelizer test_gerberpreview test_peviewlayermap test_peunits test_pealign \
       test_pesvgeditor test_pedfault test_peengine; do ./$t/$t -platform offscreen; done \
  && ./test_peviewwriter/test_peviewwriter )   # GUI-less suite: takes NO -platform arg

# 3. the merge: two blessed lines, one tree, 18 suites
#      published for review: git fetch landracer && git switch -c review landracer/rehearsal/merge-a-b
#      develop deliberately untouched at 28bf1848.
#      THE PUBLISHED TIP IS LINEAR and the merge is NOT at it -- count it with the rev-list below (3 at the
#      reviewed tip 10388bac, 7 at this fix, +1 per commit since). The branch is the de-facto merged
#      line, not a rehearsal (see §8.2, §10.2). Pin the merge by SHA -- a HEAD-relative command rots the
#      instant anything lands on top, which is the defect round three caught in this very appendix.
#      Everything below is SHA-pinned and was re-executed at tip 5d74f175 on 2026-12-29.
MERGE=$(git log --merges -1 --format=%H rehearsal/merge-a-b)      # -> 7d95e648...
git rev-parse --short $MERGE^1 $MERGE^2                     # ddc4d72d 412f287c
git diff --name-only $MERGE^1 $MERGE | wc -l                # 104 files (the PE line arriving)
git diff --name-only $MERGE^2 $MERGE | wc -l                #  22 files (the panelizer line arriving)
git rev-list --count $MERGE..rehearsal/merge-a-b            #   N commits on top of the merge
#   Do not hard-code this one: this appendix once published a literal 7 that the commit
#   adding the comment had already invalidated.
git ls-remote --heads landracer refs/heads/fix/panelizer-truth    # ddc4d72d... -- it IS pushed
#   Explicit ref name, not a glob: 'refs/heads/*panelizer*' also returns
#   feature/panelizer-gerber-v2-on-develop (3ed9de67) and pr/panelizer (3f29babc), neither of which is
#   ddc4d72d -- a glob here hands a careful reader a false mismatch on the remote check.

# 3b. count test FUNCTIONS, not runner totals: runner total = functions + 2
# build-merged is a local build dir, not a repo path -- substitute your own
./build-merged/test_peengine/test_peengine -platform offscreen 2>&1 \
  | grep -c '^PASS   : [A-Za-z]*::[a-zA-Z_0-9]*()'          # 89 runner -> 87 functions
#     sum the 9 QtTest suites (test_peviewwriter takes NO -platform arg):
#     90+87+24+15+11+9+8+6+5 = 255 functions / 273 runner passes -- see §0, §9.1 and §11.1
#     The invariant is PASS-lines minus 2, and it holds WHETHER OR NOT the class declares the pair: verified
#     at this tip on the two suites that DO declare initTestCase -- test_pealign 26 -> 24, test_peunits
#     13 -> 11. Counting 'void' declarations in the source is what does not work (see item 1 above).

# 3c. doc/code drift probe: does every golden named in the docs exist?
#     clean = exit 0; planting a fake golden name in AGENTS.md makes it name the line and exit 1
python3 docs/internal/check-doc-goldens.py

# 4. the parts editor, driven as the app drives it (env-gated bench; inert on a normal launch)
#    Repo-root anchored (not $PWD) so it works from wherever items 0-3c left the shell, and note that
#    build/Fritzing is a LOCAL app build you must have built -- `make -C build -j"$(nproc)"`.
ROOT=$(git rev-parse --show-toplevel)
PE_BENCH_FZP=$ROOT/parts/core/sparkfun-connectors-rj45-8-pth-fix2.fzp \
PE_BENCH_TABS=/tmp/bench.txt PE_BENCH_ROUNDS=1 $ROOT/build/Fritzing   # per-tab repaint ms + GAP/MODAL lines
#   Control for that sentence: the same walk on the guardrails baseline part must show 0 GAP lines
#   and single-digit repaints (measured: 2-19 ms, pcb 3 ms, RJ45 @156 items).

# 5. the two LIVE checks of §11 -- both need an X display, so run them detached and read the log after;
#    a foreground GUI run dies on a harness timeout and leaves an orphan process behind.
# 5a. close-prompt A/B: the probe makes one numeric edit via handlePress + setSelectedBox, then the
#     harness sends a real WM close request and looks for a _NET_WM_STATE_MODAL window.
#     Pick the parts-editor window BY TITLE: the app also opens a blank sketch window, and that one is
#     bigger and legitimately closes without asking -- measuring it 'proves' the bug is back.
PE_BENCH_FZP=$ROOT/parts/core/resistor.fzp PE_BENCH_DIRTY=/tmp/dirty.log \
  FRITZING_UNATTENDED=1 $ROOT/build/Fritzing &      # then: wmctrl -i -c <pe-window-id>
# 5b. geometry A/B: capture every view twice (fixed build, then the mutant build) and diff the _off pair.
#     Both runs must report the SAME zoom per tab or the diff means nothing.
PE_BENCH_FZP=$ROOT/parts/core/screwshield-v15.fzp PE_BENCH_TABS=/tmp/b.log PE_BENCH_ROUNDS=1 \
  PE_BENCH_HIGHLIGHT=1 PE_BENCH_SHOTS=/tmp/shots FRITZING_UNATTENDED=1 $ROOT/build/Fritzing
```

## Appendix B — refs

| Thing | Ref |
|---|---|
| Your review, in-tree | `fix/panelizer-truth:docs/internal/external-review-2026-12-17.md` (`ddc4d72d`) |
| Panelizer truthfulness | `fix/panelizer-truth` `809a4711` |
| Excellon G90/G91 + declared format | `fix/panelizer-truth` `bc65326d` |
| Splash asset tracked (build fix) | `fix/panelizer-truth` `7832200d` |
| Parts-editor engine rewrite, slices S1-S11 | `feature/pe-engine-rewrite` (93 commits) — status §6.0, latest slice §6g of `docs/design/pe-engine-rewrite.md` |
| Undoable link authoring | `d0d4eb4f` (feat), `e215b54d` (test + mutations), `412f287c` (docs) |
| Doc retractions | `a4c953e3`, `506f7f45` |
| Performance guardrails (binding for paint paths) | `docs/design/pe-performance-guardrails.md` |
| Hands-on QA sheet (and which known gaps not to file) | `docs/internal/pe-qa-checklist.md` |
| Round-three goldens + the two defects they found | `a7af08fd` (`S` decode + polygon/`S`/`T` goldens), `9760ccc3` (blend-mode footprint golden), `851c76a8` (`isDirty()` + batch undo-cost reporting) |
| Round-three docs | `5d74f175` (§9 + items 12–15 closed), and the §10 follow-up that fixes this appendix |
| Round-three review | received 2026-12-29 against the then-tip `10388bac`; disposition in §10 |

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

Merged tree (both lines unified, clean build dir, Qt 6.12.0): **all 18 suites green, 247 test functions / 265
runner-reported passes / 0 failures** — 9 Boost suites report “No errors detected”, and the 9 QtTest suites are
`test_peengine` **84** (86), `test_pesvgeditor` **86** (88), `test_pealign` **24** (26), `test_panelizer` **14** (16),
`test_gerberpreview` **8** (10), `test_peunits` **11** (13), `test_peviewlayermap` **9** (11), `test_peviewwriter`
**6** (8), `test_pedfault` **5** (7). Parts-editor line alone: **225 functions / 239 runner passes**. Panelizer growth
is **4 → 14** functions (+10) and **6 → 8** (+2) — the number that means something against “one 12-line fixture”.
See §8 for the merge itself.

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
12. **A cross-view batch must report how many undo steps it took.** Your round-two answer to ask 5(i) accepts per-view
    undo *"provided the status bar tells the user how many steps the batch took — if it silently consumed N undo steps,
    that would be a bug."* Agreed, and by that condition **we have a defect, not a nice-to-have**: "realize all" consumes
    one step per affected view and says nothing about it. Filed here as a defect to close, separate from the cross-view
    atomic batch, which stays a nice-to-have.
13. **Heterogeneous-footprint golden** — the artifact gating the blend-mode downgrade (§4a, §8.3): a pure-function
    `layout()` test packing two sources of **different** sizes with rotation forced, asserting that each placement carries
    its own source's footprint — and, at the emit boundary, its own source's art. No widgets needed. Until it exists,
    blend-mode correctness is *believed*, not *proven*, and we say so in the same breath as the claim.
14. **Polygon closure is implemented and untested.** The engine calls `closeSubpath()` for a `<polygon>` at
    `src/partseditor/peengine/pegeom.cpp:357`, with a comment naming the original bug ("a created polygon was missing
    one side when open"). The golden that used to prove it (`geom_polygonShapeIsClosed`, a closed-vs-open pixel A/B) was
    deleted with the self-paint stack and **was never rewritten**: the only `<polygon>` tests (`test_peengine.cpp:882`,
    `:939`) exercise move and resize, never the closing segment. Found by `docs/internal/check-doc-goldens.py`.
15. **`S`/`T` smooth-curve control reflection is implemented and untested.** `pegeom.cpp:160` and `:184` implement the
    reflected-control-point rules for `S` and `T`, and **no test in either suite feeds an `S` or `T` command into a path
    at all** (grep the `d=` strings: no matches). The old stack pinned this (`geom_pathSmoothCurveReflects`) after a
    real bug where a stray `S`/`T` reflected off the wrong previous control point. Same class as item 14: the rewrite
    carried the code and the comment across, and left the golden behind.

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
   lines are now corrected in place with the retraction written into them, and the round-trip golden stays open as a
   gap (§5 item 9) rather than being quietly deleted from the prose.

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
| The 16 / 10 counts “appear to include QtTest boilerplate”; you count 14 and 8 | **Your arithmetic is right; your stated premise is not — and that difference is why it needed a rule.** Runner total = test functions + 2, confirmed across nine suites. But neither file *declares* `initTestCase`/`cleanupTestCase` (`grep -n initTestCase tests/auto/test_panelizer/test_panelizer.cpp` → no match) and there are **no `_data()` tests** anywhere in the PE suites: QtTest puts the *inherited* pair in the test database and counts it regardless. The inflation is invisible to anyone counting functions by grep, which is exactly why this became a rule and not a one-off correction. | Every count restated as **test functions** (runner total in parentheses); the rule written into `AGENTS.md` §5 with the authoritative probe (`grep -c '^PASS   : [A-Za-z]*::[a-zA-Z_0-9]*()'`, minus 2); growth stated where it matters — **`test_panelizer` 4 → 14 (+10)**, **`test_gerberpreview` 6 → 8 (+2)**. That +10 is what Session 13 claimed, so the underlying claim survives its own correction: the bug was the unit, not the work. |

### 8.2 The merge: done as a rehearsal, and what it actually cost

You blessed *A → develop → B* and said do it. We executed it on a throwaway branch — `rehearsal/merge-a-b`, parents
`ddc4d72d` + `412f287c` — rather than moving `develop` outright, for one reason: a rehearsal is undoable, and `develop`
is what other people clone.

- **One conflicted file, not four.** `.gitignore` and `docs/internal/panelizer-progress.md` auto-merged (both sides
  appended in different places); the splash asset auto-merged because the blob is identical — **verified, not assumed**:
  `a6c5b7b8` on both lines. `AGENTS.md` produced two blocks totalling 57 lines, resolved as a **union inside the merge
  commit** per your instruction: it keeps the panelizer branch’s in-source-artifact and mutation-test rules and the parts
  branch’s suite inventory, and adds the QtTest boilerplate rule this round produced.
- **The merged tree runs all 18 suites green**: 9 Boost suites report “No errors detected”, the 9 QtTest suites total
  **247 test functions / 265 runner-reported passes / 0 failures**. §6 ask 1’s hole is closed *as a rehearsal*.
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
| **Blend mode end to end** — each placed board emitting its *own* art | Neither of us has run it. Code-reading agrees; §5 item 13 is the gate. |
| Square-board *user-visible* orientation | Code-level residual confirmed by you; the artwork-orientation consequence needs the manual test (ask 3). |
| Per-suite PE counts | **Now verified** — 84 / 86 / 24 / 11 / 9 / 6 / 5 functions, re-run from the merged tree. |
| `AGENTS.md` citing `save_roundTripsThroughDisk` | Found by us before you checked; still open, both as a doc defect and as a missing golden (§5 item 9). |

### 8.5 What applying your own rule to our docs produced

Your ask 6 was "tell us about anything in our docs that contradicts the code, even when the code is fine." Checking
that mechanically rather than by eye produced three things, all now in the tree:

- the phantom `save_roundTripsThroughDisk` citation, corrected in both files that carried it;
- **two silent coverage regressions** from the engine rewrite (§5 items 14, 15): polygon closure and `S`/`T`
  smooth-curve reflection are implemented, carry comments describing the original bugs, and have no test. The rewrite
  moved the code and the lesson and left the golden behind;
- a repeatable probe, `docs/internal/check-doc-goldens.py`, so the next one is a command rather than a review cycle.

One method note worth keeping: our first grep for the copper recolour constants (`grep 'fdde68' tests/`) came back
empty and looked exactly like a third gap. The tests spell it `#FDDE68`. **A case-sensitive grep produces a false gap,
which is worse than no gap because it reads like a finding** — `colourise_recognisesPcbLayers` and the nested-copper
confine test do pin it. We nearly shipped that.

The two artifacts you set at A- were **the 18-suite run in one tree** (delivered here as a rehearsal; landing it is the
open decision) and **the two-different-sized-boards golden** (open, §5 item 13). We would rather hand you a rehearsal
branch and a named gap than a merged branch and a prose claim.

---

## Appendix A — reproduce everything claimed here

```sh
# 0. topology: two unmerged branches, one merge base
git log --oneline develop..fix/panelizer-truth            # 4 commits (your register)
git log --oneline develop..feature/pe-engine-rewrite      # 93 commits (parts editor)
git merge-base develop fix/panelizer-truth                # 28bf1848
git rev-list --count fix/panelizer-truth..feature/pe-engine-rewrite   # independent lines

# 1. the fixes you flagged, on branch A
git show fix/panelizer-truth:src/autoroute/panelizerengine_emit.cpp | grep -n 'result.success'
git show fix/panelizer-truth:src/svg/fabexporter.cpp | grep -n 'r.success = realOK'
git show fix/panelizer-truth:src/autoroute/panelizerengine.cpp | sed -n '108,132p'   # rotation doc
git show fix/panelizer-truth:tests/auto/test_panelizer/test_panelizer.cpp | grep -c 'void '

# 2. build + run all 18 suites (Qt 6.12.0 here; floor 6.5.3)
mkdir -p build-tests && cd build-tests
qmake6 -o Makefile ../tests/auto/auto.pro boost_root=/usr && make -j"$(nproc)"
for t in test_gerber test_svg test_textutils test_svg2gerber test_ngspice_simulator \
         test_project_properties test_breadboard_routing_score test_breadboard_route_graph test_folderutils; do ./$t/$t; done
for t in test_panelizer test_gerberpreview test_peviewlayermap test_peunits test_pealign \
         test_pesvgeditor test_pedfault test_peengine; do ./$t/$t -platform offscreen; done
./test_peviewwriter/test_peviewwriter          # GUI-less: takes NO -platform arg

# 3. the merge: two blessed lines, one tree, 18 suites
#      published for review: git fetch landracer rehearsal/merge-a-b
#      parents: ddc4d72d (panelizer-truth) + 412f287c (pe-engine-rewrite); develop deliberately untouched
git rev-parse HEAD^1 HEAD^2                                # ddc4d72d 412f287c
git diff --name-only HEAD^1 HEAD | wc -l                   # 104 files (the PE line arriving)
git diff --name-only HEAD^2 HEAD | wc -l                   #  22 files (the panelizer line arriving)
git ls-remote --heads landracer 'refs/heads/*panelizer*'   # ddc4d72d -- it IS pushed; origin is read-only upstream

# 3b. count test FUNCTIONS, not runner totals: runner total = functions + 2
./build-merged/test_peengine/test_peengine -platform offscreen 2>&1 \
  | grep -c '^PASS   : [A-Za-z]*::[a-zA-Z_0-9]*()'          # 86 runner -> 84 functions

# 3c. doc/code drift probe: does every golden named in the docs exist?
#     clean = exit 0; planting a fake golden name in AGENTS.md makes it name the line and exit 1
python3 docs/internal/check-doc-goldens.py

# 4. the parts editor, driven as the app drives it (env-gated bench; inert on a normal launch)
PE_BENCH_FZP=$PWD/parts/core/sparkfun-connectors-rj45-8-pth-fix2.fzp \
PE_BENCH_TABS=/tmp/bench.txt PE_BENCH_ROUNDS=1 ./build/Fritzing   # per-tab repaint ms + GAP/MODAL lines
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
| Doc retractions | `a4c953e3`, `506f7f45` |
| Performance guardrails (binding for paint paths) | `docs/design/pe-performance-guardrails.md` |
| Hands-on QA sheet (and which known gaps not to file) | `docs/internal/pe-qa-checklist.md` |

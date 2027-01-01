# Parts Editor — capability audit and build plan (2026-12-31, measured)

> **Why this file exists.** The PE has three other documents and each is doing a different job:
> `pe-engine-rewrite.md` §6.0 is the **live status** (S0–S11, what ships), `pe-feature-gap-audit.md` is the
> **parity inventory** against the deleted old editor, and `pe-editor-roadmap.md` is the **R1–R6 build file**
> with its "definition of done". All three are correct and all three are dated 2026-12-17/18. The owner's
> ask was a **deep dive**: what the editor *is* now, what it genuinely cannot do, and what to build next —
> with the numbers re-measured rather than carried forward, because AGENTS.md's own rule is that a claim
> must be re-measured before it is repeated.
>
> **This file supersedes the status/capability claims of the other three, and keeps them as history and as
> the parity map.** Where they disagree, they win on *why* something was built and this file wins on *what
> exists today*. Every number below names its command.

## 1. What the parts editor is, measured

| | Measured | Command |
|---|---|---|
| Shell (`src/partseditor/*.cpp/.h`) | **12,602 lines** | `cat src/partseditor/*.cpp src/partseditor/*.h \| wc -l` |
| Engine (`src/partseditor/peengine/`) | **4,020 lines**, 25 files | `cat src/partseditor/peengine/* \| wc -l` |
| Reference-only old cluster | **8,407 lines, NOT compiled** (`grep -c obsolete pri/partseditor.pri` = 0) | kept as the parity source, never linked |
| Parts-editor test functions | **234** across 7 suites (`test_pesvgeditor` 90, `test_peengine` 87, `test_pealign` 24, `test_peviewwriter` 8, `test_peunits` 11, `test_peviewlayermap` 9, `test_pedfault` 5) | the `functions=` line of the green 19-suite run |
| Window surface | 4 view tabs + **Metadata** + **Connectors** + **Links**; 5 menus (File, Tools, View, Edit + the Import CAD submenu) | `grep -n 'addTab\|addMenu' src/partseditor/pemainwindow.cpp` |

So: roughly **16,600 lines of shipped editor with 234 goldens**, and an 8,400-line reference implementation
sitting next to it that the build never touches. That ratio is the answer to "is it far from complete?" —
the *engine and interaction* are not; what is missing is listed in §4, and most of it is **editor chrome and
authoring affordances, not rendering**.

## 2. What it does (each pinned by a golden or a named manual check)

- Renders and edits all four views on the typed-tree engine (`PEModel` = `PEScene` + `PEUndo` + `PEEdit`);
  the self-paint stack it replaced is deleted.
- Select (smallest-area leaf, live node handles), move, resize, path-anchor edit, stroke/property/text edits.
- **Undo across ten kinds** — `Move, Resize, Anchor, Stroke, Property, TextContent, Create, Delete,
  MoveToLayer, Authoring` — including the connector link layer (S11).
- Authoring: create rect/circle/ellipse/line/polyline/polygon **into a named layer**, delete, duplicate
  (Ctrl+D), insert a foreign part's graphic with id de-collision, move-to-layer, New Part from template,
  Import SVG, Import CAD (KiCad footprint / KiCad symbol / GEDA element), Save / Save As / Save as New Part.
- The connector **link layer**: per-connector × per-view status (`Linked / PinMissing / AnchorMissing /
  NotInView / NoDocument`), a per-view linker dock with place mode, terminal drag, and undoable realization.
- Measurement: rulers with origin crosshair and live cursor tick, on-canvas dimension chips, px/in/mm/mil
  readout **and entry** (X/Y/W/H spin boxes that write through the same `moveBy`+`resizeTo` a drag uses),
  snap + grid, alignment.
- Metadata + connector editing, and a **lossless raw round-trip** (no display colour is ever baked in).
- The roadmap's own "definition of done" (`pe-editor-roadmap.md` §3) is **satisfied** — every line of it is
  ticked, which is why §4's list is *beyond* old-PE parity.

## 3. The open list carried from §6.0 (still true, unchanged)

1. **Ruler chrome paints in `drawBackground`, i.e. under the artwork** — at high zoom the art covers it.
   Scoped fix: move ticks+labels into the ruler **band child widgets** (not `drawForeground`, which
   `QWidget::render` does not capture and which would blind the pixel A/B golden).
2. **The dock → canvas place gesture is golden-verified through `handlePress`, not with a real mouse**, and
   the dock's live appearance has not been eyeballed (QA rows Q23–Q30).
3. **`.fzp`-side edits have no dirty flag** — `closeEvent` consults only the per-view `confirmClose`, so a
   metadata or connector-count edit that left every svg untouched can be lost with no prompt. The decide-
   prompt-what logic must live in a window-free unit (`test_pesvgeditor` cannot link `pemainwindow.cpp`).
4. **Links-page content bleed** seen once inside the bench harness during a WM resize; not reproduced
   outside it, untouched until reproducible.

## 4. What it cannot do — measured, with the probe that says so

Each row is a `grep` against the shipped editor, not a recollection.

| Capability | Probe | Status / note |
|---|---|---|
| Path boolean ops (union / subtract / intersect of user geometry) | `grep -n 'unite\|subtract\|xor' src/partseditor/peengine/*.cpp` | **absent as a feature** — the only hit is `out.united(stroker.createStroke(out))` at `pescene.cpp:71`, i.e. hit-test plumbing. This is the biggest *drawing* gap for symbol authoring. |
| Text on a path / curved text | `grep -rn 'textPath' src/partseditor/` | **absent** — SVG `<textPath>` never decodes |
| Copy / paste (clipboard) | `grep -rn 'clipboard\|QClipboard' src/partseditor/*.cpp` | **absent** — duplication is in-document (`duplicateSelected`) and cross-part is `insertGraphic`; neither round-trips a clipboard |
| Raster → vector import | `grep -rn 'X2svg\|x2svg' src/partseditor/` | **absent** — the app has `src/svg/x2svg.cpp` (the old PE's `createSvgFromImage` used it); the CAD import covers KiCad/GEDA only |
| Library-at-hand **browser** | `grep -rln 'QTreeWidget\|QListView' src/partseditor/*.cpp` | **absent as UI** — the only tree/list widgets are the link panel/widget. The *engine* is done (`insertGraphic` clones a foreign graphic with id de-collision), so this is a widget, not a capability. |
| **Layer panel** (visibility / lock / active layer) | same probe | **absent as UI** — layers are per-tab workspace seeds plus the "Move selected to layer" menu. The data model is real (`availableLayers()`, `PEViewLayerMap`). |
| Fix-unavailable-fonts dialog | `grep -rl 'fixFonts' src/partseditor/` | **obsolete cluster only** (`obsolete/fixfontsdialog.{h,cpp}`, never compiled) — the last un-ported old-PE feature (gap M7) |
| Mismatch-validation dialog | `grep -rl 'mismatchingconnector' src/partseditor/` | **obsolete cluster only** — deliberately replaced by the Links dashboard, which reports continuously instead of one-shot. Not a gap; a re-derivation. |
| Multi-select | `grep -n 'rubberBand\|selectionRect' src/partseditor/pesvgeditor.cpp` | **present** — do not rebuild |
| Entering the app's library | `addToMyPartsSignal` → `MainWindow::addToMyParts` (`mainwindow_menu.cpp:2460-2470`) | **present** — a saved part can be added to My Parts; the PE is not a dead end |

**Candidate gaps I did NOT measure** (so the next session measures instead of inheriting): a sketch/3D
preview of the part being edited; part-fitting and annotation affordances from the old cluster; fzp↔svg
validation beyond the link dashboard (orphan ids, a view declared with no svg); and batch edits across
parts. The obsolete cluster is 8,407 lines that nobody has mined since its recovery — some of those are
affordances worth having.

## 5. Ranked plan

Ordered by user-visible value per session, not by difficulty. Each is independently landable.

| # | Slice | Why here | Exit criterion | Headless? | Size |
|---|---|---|---|---|---|
| **PE-1** | **Close the four §6.0 items** — ruler chrome into the band widgets, mouse-verify the dock→canvas gesture, the `.fzp` dirty flag (decide-prompt logic in a window-free unit), and the links bleed if reproducible | the only *known-broken* things; leaving them open makes every new session re-derive them | ruler z-order fixed with the pixel A/B golden surviving; the place gesture proven with a real mouse; a metadata edit prompts on close; QA rows Q23–Q30 signed off | partly | 1–2 |
| **PE-2** | **Library browser** — a parts-tree panel over the proven `insertGraphic` | the biggest missing *UI*: "pull a part in" is the point of a parts editor, and the engine already de-collides ids and routes layers | pick a part from the app's palette model → its graphic lands in the active view's declared layer, undoable as one Create; an unknown layer is refused rather than appended at the root | yes | 2–3 |
| **PE-3** | **Layer panel** — visibility / lock / active layer, replacing the move-to-layer menu as the primary affordance | layers are how users think; today they are a menu | per-view layer list with `availableLayers()` semantics; a hidden layer cannot be selected; undoable | yes | 1–2 |
| **PE-4** | **Clipboard copy/paste** — in-document and across parts | expected in every editor; the primitives exist | Ctrl+C/Ctrl+V round-trips, paste de-collides ids, one undoable Create per paste | yes | 1–2 |
| **PE-5** | **Path boolean ops** — union / subtract / intersect on the selected leaves | the biggest *capability* gap; `pegeom` already decodes to `QPainterPath` | the op re-encodes through the existing absolute encoder (the trick that fixed the arc decode), undoable as one `Authoring` entry, and a golden pins a subtract that leaves a hole | yes | 2–3 |
| **PE-6** | **Raster import** — wire the app's `X2svg` behind File ▸ Import, like the CAD import | closes the last old-PE importer (M3's raster half) | a `.png`/`.bmp` becomes view art through `insertGraphic`, undoable; malformed input reports instead of throwing | yes | 1–2 |
| **PE-7** | **Fix-unavailable-fonts** — port `obsolete/fixfontsdialog` | the last un-ported old-PE feature; self-contained (2 files) | a part with a missing font offers the fix and its text renders afterwards | yes | 1 |
| **PE-8** | **Text depth** — `<textPath>`, letter/word spacing, per-run styling | only if a real part asks; decode surface, not architecture | a curved-text part renders and round-trips | yes | 2–3 |
| **PE-9** | **fzp↔svg validation beyond links** — orphan ids, a declared view with no svg, duplicate module ids | a part is two files and nothing checks the pair as a pair | one panel that reports everything wrong with the part | yes | 1–2 |
| **PE-10** | **Preview / batch / 3D** — a sketch preview of the part, batch edits across parts | speculative until a user asks; the old cluster has not been mined for these | decide after PE-2..PE-6 land | — | ? |

**Sequencing note:** PE-1 first — it is small and it is the only known-broken set. Then PE-2 and PE-3
*together*: they are the same shape of problem ("the model exists, the UI does not") and shipping them
adjacently avoids two rounds of the same layout work. PE-5 is the one that changes what the editor can
*draw*, so it is the natural follow-on if the goal is authoring real symbols rather than tidying art.

## 6. Decisions needed

1. **Is the PE's job "tidy existing library art" or "author new parts from scratch"?** PE-2/PE-4/PE-5 are
   the difference between those two goals. The owner's earlier decision was *full-blown* (see
   `pe-feature-gap-audit.md` §3) — this re-asks only because that predates the shipped engine.
2. **Should the layer panel (PE-3) share the app's layer model or grow its own?** The app's `ViewLayer`
   list is view-scoped and the PE's is per-tab; sharing is cheaper and keeps them from disagreeing.
3. **Where does multi-layer work meet the PE?** S5 of `multilayer-pcb.md` needs the PE to author an inner
   copper pad, so `PEViewLayerMap` must know copper2+. If S5 is real, design PE-3 with it.
4. **Do we keep mining the 8,407-line obsolete cluster, or stop?** It is the only record of the old
   affordances, and also 8,407 lines nobody has read since recovery.

## 7. Maintenance rule

This file is a *measurement*, so it rots like one. Re-run §1's commands and §4's probes before trusting
either — two minutes, against a failure mode AGENTS.md keeps recording: a capability claim in prose with
nothing behind it. When you add a feature, add its probe row and its number in the same commit.

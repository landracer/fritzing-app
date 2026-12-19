# Parts Editor — feature roadmap (the "make it useful" build file)

> **⛔ SUPERSEDED as a queue (2026-12-17) — the roadmap below was walked and shipped.** This file still says
> "the sole-renderer spine is DONE … work the remaining slices (R3/R4/R5/R6)". Every R-item listed here has
> since landed, and the renderer it describes (`PEItemPlan` / `PESelfPaintItem` / `PEPrimGeom`) was then
> **deleted** and replaced by the typed-tree engine `src/partseditor/peengine/*`. Treat §0–§n below as the
> history of what was asked for, not what is outstanding.
> **Live status and the real open list: `docs/design/pe-engine-rewrite.md` §6.0.**

> **Read me first (fresh session).** The sole-renderer Parts Editor spine is DONE and green: it renders each view's
> SVG through the self-paint itemizer, and select/move/undo/redo/save round-trip. **R1 resize-that-actually-resizes is
> DONE. R2 measurement/units is DONE** (px/in/mm/mil readout of the selection box + cursor, a real pinned preference,
> display-only — never rewrites geometry). What is missing now is the remaining *tooling* that makes a real vector editor
> useful: **drag-in alignment guides**, **zoom (slider + wheel)**, and a **create/toolbox** to
> add shapes and pull in existing shapes/parts. Work the remaining slices (R3/R4/R5/R6); each lands green + golden-tested +
> a named manual check, committed as its own slice (AGENTS.md §4). Do NOT regress the raw-source-of-truth model or the
> no-double-paint guarantee.

---

## 0. What already exists (do not rebuild this — build ON it)

Current sole-renderer surface (`src/partseditor/`), all green on `feature/vector-editor` and committed/pushed:
- **`PESvgEditor`** (`pesvgeditor.{h,cpp}`) — the editing widget. Owns a `QDomDocument m_doc` (the sole model), a
  `QGraphicsScene`/`PESvgEditorView`, a selection marquee + 8 resize grips (only for `isResizable` kinds; a circle/
  path shows no resize grips) + path-anchor node grips. Interaction entry
  points (public, controller-testable): `handlePress/handleMove/handleRelease`, `undo/redo`. `setDocument(doc,label)`,
  `setVisibleLayers(list)`, `fitToWindow()`, `saveToPath(path)` (Slice F; raw bytes, no colour leak), `saved()` signal,
  `dirtyChanged`, `undoRedoChanged`, `elementSelected(id)`, `selectionInfo(text)`.
- **`PEItemPlan::plan(root, visibleLayers)`** (`peitemplan.{h,cpp}`) — the pure itemization: an id'd primitive with
  bounds → `{id, editable:true}` (its own selectable `PESelfPaintItem`); a group of opaque id-less art →
  `{gid, editable:false}` (renders whole, not selectable). Because a group is whole-OR-descended (never both), nothing
  paints twice.
- **`PESelfPaintItem`** (`peselfpaintitem.{h,cpp}`) — paints exactly one planned unit's decoded `QPainterPath` at the
  identity transform; `hitTestId(scene, point)` → smallest-area id.
- **`PEPrimGeom`** (`peprimitivegeom.{h,cpp}`) — per-kind DOM geometry: `kindFor`, `kindName`, `moveBy(el,delta)`,
  `resizeTo(el, from, to)` (generic: rect/ellipse/line/polyline/polygon; circle/path are NOT box-resizable),
  `isResizable(el)`, `localBounds(el)` (min/max point box; normalized), `findById`, `pathAnchors(el)`, `editPathAnchor(el,i,pt)`.
- **`PEPath`** (`pepath.{h,cpp}`) — `<path d>` decode/encode, relative-aware, stable round-trip.
- **`PETransform::flatten(el)`** (`petransform.{h,cpp}`) — bake ancestor transforms into absolute attrs at load;
  `shapeFromElement` is the self-paint shape source.
- **`peunits.{h,cpp}`** — the R2 units core. px↔in/mm/mil at 90 dpi (`SvgDpi=90`, `pxToUnits`/`unitsToPx`,
  `pxToUnitsStr`), the closed unit registry (`availableUnits`/`isKnownUnit`, `px` and unknown = identity), `convertBox`,
  deterministic `formatBox`/`formatPoint` (`'g',4`), and the preference gate (`readPreference`/`writePreference` on
  QSettings `partsEditorDisplayUnits`, default `mm`). Wired into `PESvgEditor` (R2, done).
- **`PEViewWriter::writeViewSvg(doc, path)`** (`peviewwriter.{h,cpp}`) — atomic serialize on save.
- **`PESvgPartLoader`** (`pesvgpartloader.{h,cpp}`) — `loadPart(fzp/path, View)` returns the **RAW** svg (no recolour;
  colourise is dead on the load path). `View` = {PcbView, BreadboardView, SchematicView}.
- **`PEMainWindow`** (`pemainwindow.{h,cpp}`) — the app-side shell. `init()`/`initSketchWidgets` build a central
  `QTabWidget`: **one `PESvgEditor` per view** (order `m_viewOrder` = Breadboard, Schematic, PCB, Icon) + reused
  **Metadata** (`PEMetadataView`) and **Connectors** (`PEConnectorsView`) tabs. `setInitialItem(paletteItem)` reads the
  `.fzp` into `m_fzpDocument`, then `loadViewDocument(viewID)` reads each `<viewName><layers image="fam/xxx.svg">`
  (resolved against `<partsroot>/svg/<family>`) into `viewDocument(viewID)` and `editor->setDocument(...)`. `saveAs`
  serializes each editor's live doc via `PEViewWriter` and repoints `<layers image>`; fzp save-gate does history+version.
- Golden suite `tests/auto/test_pesvgeditor/test_pesvgeditor.cpp` (**44 tests, QTEST_MAIN, `-platform offscreen`**):
  colourise, geom kind/move/resize/find, path decode/anchor, plan (no-dup, opaque-whole), self-paint (paints-only-own,
  selectable-leaf, subtree-order), pipeline (nested copper once, flatten absolute), interaction (smallest-area select,
  move+undo round-trip), chrome (rect grip round-trip, path node round-trip), save (round-trips, fails w/o path), and the
  R2 units wiring (selection readout uses the unit, unit switch re-formats live, unit switch is display-only, hover emits
  cursor in-unit). The pure units core has its own `tests/auto/test_peunits` suite (13, core+xml only).
- Launch path: `MainWindow::openNewPartsEditor(paletteItem)` (`src/mainwindow/mainwindow_menu.cpp`) → `new
  PEMainWindow` → `init` → `setInitialItem`. Standalone tool: `tools/peditor/main.cpp` (File open/Save/Save As, Undo/
  Redo, `PED_SHOT` headless capture).
- **Legacy is gone** (Slice E): `PEGraphicsItem`/`PEBlankPart`/`PEDocument`/`PESvgImport`/`PEToolView` deleted; the
  whole old cluster is parked (reference only) in `src/partseditor/obsolete/` (`resizablerectitem`, `cornerhandler`,
  `partseditorview*`, `svgview`, `pcbxml`, …). Never re-wire those against the new path — port the *ideas*.
- **View→xml mapping** (`src/viewlayer.{h,cpp}`): `IconView→"iconView"`, `BreadboardView→"breadboardView"`,
  `SchematicView→"schematicView"`, `PCBView→"pcbView"` (`viewIDXmlName`). Layer groups carry ids like `copper0`,
  `copper1`, `schematic`, `breadboardbreadboard`, `silkscreen`, etc.
- **Build/tests:** see AGENTS.md §5 (fresh build dir always; QtTest suites take `-platform offscreen`; Boost suites

---

## 1. Ground rules (carry forward from pe-integration-plan.md §0)

1. DOM is the single source of truth. Every edit mutates `PESvgEditor::m_doc` (by id) then `rebuildScene()`.
2. No `SketchWidget`/`ItemBase`/`ModelPart`-reload round-trip for the graphic. `ModelPart`/`ReferenceModel` only locate
   the `.fzp` (path/moduleId/properties).
3. Raw-source-of-truth: never bake a *view* colour into the saved svg. Geometry edits persist; colours stay authored.
4. No-double-paint is sacred: any new create/insert path must feed `PEItemPlan` so each element is painted exactly once.
5. No silent fallbacks: an unsupported edit is a no-op with an honest status message, never a corrupt write.
6. Golden-test the pure logic (geometry, plan, units, snap math), not just smoke.
7. Land small; each slice green + manual-checked before the next.

---

## 2. Slices (each = build green + golden tests + named manual check + its own commit)

### R1 — Resize that actually resizes  **[DONE]**
**Root cause (confirmed, not guessed).** `pesvgeditor.cpp` `handleMove` treated a grip-drag exactly like a body-move
(translate via `setPos(delta)`), so a corner-drag slid the shape instead of growing it from the grabbed edge. A *second*
latent bug compounded it: `PEPrimGeom::localBounds` for polyline/polygon accumulated per-point boxes with
`QRectF(tl,br).normalized()` where tl==br — a zero-size rect — and `united()` of those stays degenerate, so a polygon's
box came back invalid and any resize silently refused. (Measured against real Qt: `QRectF.isValid()` is false whenever
width **or** height is 0, and `united` of equal-point rects does not widen.) Fixed by computing min/max over all points.
**Fix (landed).**
- `PEPrimGeom` gained a **generic** `resizeTo(el, from, to)` (rect→x/y/w/h; ellipse→box extents; line→endpoints;
  polyline/polygon→scale the point list from `from` to `to`) and `isResizable(el)`. The rect-only `resizeRect` is
  **removed** (its behavior is now `resizeTo`'s Rect case).
- **Design decision (user):** a `<circle>` stores a single `r` — there is no honest per-axis box resize — so it is **NOT**
  resizable (`isResizable` false → no grips drawn; body-drag still moves it). A `<path>` is node-edited per-anchor via
  `editPathAnchor`, never box-resized. `resizeTo` routes Circle/Path/Group/Unknown/Text to an honest `false`.
- `pesvgeditor` `handlePress`/`updateSelectionVisual` gate grips on `isResizable(sel)`; `handleMove` **live-writes** the
  resized box into the DOM (re-bind item + redraw) instead of translating; `handleRelease` commits idempotently;
  `UndoEntry{Resize, from, to}` replays/reverses via `resizeTo(el, localBounds(el), e.to/from)`. Grips stay
  zoom-independent (`kGripPx / viewScale`).
**Golden tests (green):** `geom_resizeRect` (rect via `resizeTo`), `geom_resizeToLine`, `geom_resizeToPolygonScalesPoints`
(scales only the grabbed axis), `geom_resizeToCircle` (asserts **not** resizable / no-op), `geom_resizeToRejectsPath`,
`controller_circleIsNotResizableNoOp` (body-drag moves, `r` unchanged), and `chrome_rectGripResizeRoundTrip` (select →
grab corner → width/height grow from that corner, x/y pinned; undo/redo replay). Manual: select a rect/polygon, drag a
grip → it resizes live from that edge; a circle shows no grips and only moves; a path shows node grips.

### R2 — Measurement / units system  **[DONE]**
**Reuse** `peunits.{h,cpp}` (already px↔in/mm @ 90 dpi; extended to mil + the box/point formatters here).
**Build (landed).**
- `PEUnits` gained the closed unit registry `px/in/mil/mm` (`availableUnits`/`isKnownUnit`), `convertBox`, and
  deterministic `formatBox`/`formatPoint` (`'g',4`, unit name appended so the readout never lies about scale).
  `pxToUnits`/`unitsToPx` now handle `mil` (×1000/90) and `px` (identity); an unknown name is still identity passthrough.
- The unit is a **real preference**: `PEUnits::readPreference`/`writePreference` on QSettings key
  `partsEditorDisplayUnits` (default `mm`); an unknown/corrupt stored value falls back to the default, and an
  unknown write is refused (never poisons the store).
- `PESvgEditor` carries a per-editor `units()`/`setUnits(unit)` (+ `defaultUnits()`, `unitsChanged`); the selection
  readout (`handlePress`) is now `"<id> · <kind> · <formatBox(bounds, unit)>"`. `handleHover` emits `cursorMoved(px, formatted)`
  — a hover never selects and never dirties. **Display-only:** switching unit rewrites NO geometry attribute (golden-tested).
- `PEMainWindow`: `initUnitsReadout()` builds a status-bar readout label + a px/in/mm/mil selector once; `wireEditorUnits`
  connects each view editor's `selectionInfo`/`cursorMoved` to it, and `applyUnitsToAll` keeps every tab + the selector in
  lock-step (persisting the choice). `tools/peditor` mirrors this on its View menu + status bar.
- **Optional ruler:** still deferred (unchanged from the original note) — not part of this slice.
**Golden tests (green):** new `test_peunits` suite (13) — exact per-unit conversion at 90 dpi, round-trip per unit,
identity for px/unknown, the closed registry, `isKnownUnit` case-sensitivity, `formatPoint`/`formatBox` exact strings,
empty for an invalid box, preference default/round-trip/garbage-rejection (pinned to a scratch ini, AGENTS.md §4), and a
**real bundled part** (`11LC010` schematic body) reading back its authored size. `test_pesvgeditor` gained 4: the
selection readout uses the current unit, a unit switch re-formats the live selection, a unit switch is display-only (DOM
byte-identical, never dirty), and hover emits the cursor in-unit without selecting/dirtying.
**Manual (done):** launched `peditor` on a real part under Xvfb (renders green); selecting a shape shows its position+size
in the current unit and switching px/in/mm/mil updates it and persists.


### R3 — Drag-in alignment guides / snapping
**Build (pure + golden-testable).** A `PEAlign` (or extend `PEPrimGeom`) pure function: given the dragged element's box
and the set of sibling element boxes (or a grid), return snap deltas + guide lines:
- edge-align (left/right/top/bottom) and center-align (cx/cy) to any sibling within a tolerance;
- equal-gap / equal-spacing between three in a row (later);
- optional grid snap (grid size in px, from the units preference).
Wire it into `handleMove`/`handleRelease` for both move and (optionally) resize; draw the guide lines as scene chrome
(zoom-independent pen), clear on release.
**Golden tests:** given two boxes, snapping aligns the moved one's left edge to the other's and returns a guide line;
center-align case; no-snap when beyond tolerance. Manual: drag a pad so its top aligns to another pad → a guide line
appears and it snaps; drag away → guide clears.

### R4 — Zoom: slider + wheel
**Build.**
- `PESvgEditorView::wheelEvent`: Ctrl+wheel (or plain wheel — pick one, document it) zooms about the cursor
  (`AnchorUnderMouse` is already set). Keep `kGripPx/viewScale` chrome sizing correct; clamp min/max scale.
- A **zoom slider** (QSlider) in the editor chrome bound to scale (log-ish scale for even feel), + buttons
  (zoom-in/out/fit/100%). Expose `zoomIn()/zoomOut()/setZoom()/zoom()` on `PESvgEditor`.
- Zoom must not corrupt geometry (geometry is px; only the view transform changes).
**Golden tests:** programmatic `setZoom` changes `view->transform().m11()` and grip hit-tolerance tracks scale
(`hitResizeGrip` still hits); `fitToWindow` recomputes after content change. Manual: wheel zooms at cursor; slider
zooms; grips stay grabbable when zoomed far out/in.

### R5 — Create/toolbox: add shapes + pull existing shapes/parts
This is the big "Fritzing fluff". Two complementary abilities:
**5a. Create-from-scratch primitives (DOM-native).** A toolbox panel (dock or toolbar) with tools: rect, circle,
ellipse, line, path (pen), text. Selecting a tool + drag/click on the canvas **appends a new element into the current
view's `m_doc`** under the correct layer group (respect `visibleLayers` + `isLayerGroupId` confinement), assigns a
unique `id`, and it immediately participates in `PEItemPlan` (so it renders once and is selectable/movable/resizable
via R1). Add/delete supported via a command (`pecommands.cpp`) so it is undoable + drives `dirtyChanged`.
- Reuse: the shape semantics from `obsolete/resizablerectitem`/`cornerhandler` (as reference only), `PEPrimGeom` for
  the created element's geometry, existing `pecommands.cpp` for undoable ops.
**5b. Pull from existing shapes/footprints/parts (library-at-hand).** A browse/search panel over the bundled parts
tree (`<partsroot>/{core,contrib,user}` + `svg/<family>`) that lets the user pick an existing part/footprint and insert
its graphic (that view's svg subtree) into the current view DOM (as a nested `<g>` with a fresh id), preserving colours
(raw). This is "easy placement of already existing shapes/footprints/part base".
- Search = moduleID/title/properties; show thumbnails (render via the same self-paint path or a `QSvgRenderer`
  thumbnail — thumbnails may use QtSvg since it's a separate non-editable render, fine).
**Golden tests:** create a rect via the tool API → appears once in `PEItemPlan`, selectable, moves/resizes; create-
undo removes it; inserting an existing part's `<g>` yields exactly one planned unit and no colour baked; id uniqueness.
**Manual:** toolbox → click rect, drag on canvas → a rect appears and is editable; pick a library footprint → it drops
in and is selectable; undo removes.


### R6 — Metadata + Icon blank; Schematic not showing — **DONE**
**The roadmap's original diagnosis was half right, and its proposed fix would not have worked.** Both halves are
recorded here because each one nearly shipped a non-fix.

**Half 1 — the blank-launch default (as diagnosed, but with a sharper edge).**
`PEMainWindow::setInitialItem(nullptr)` fell back to
`m_referenceModel->retrieveModelPart("generic_ic_dip_8_300mil")`. That string is **not a moduleId in the bundled
tree**: verified against every `.fzp` under `parts/`, none of them *declare* `moduleId="generic_ic_dip_8_300mil"`
-- the few files that contain the string only *reference* it from another part's property list. `retrieveModelPart`
is a plain `moduleID`-keyed hash lookup, so it returned null, `setInitialItem` returned false, and
`MainWindow::getPartsEditorFor` **deleted the window with no message**. "Blank Metadata tab / empty Icon tab"
therefore never was a rendering bug: no part was loaded, in any view.

The suggested replacement, `generic_sip_2_300mil`, **would have reproduced the same symptom.** It is a real fzp and
passes a naive "does this moduleId exist" check, but three of its four `<layers image>` svgs are absent from the
tree (only `icon/dip_icon.svg` is present) -- so three of four tabs would have come up blank. The property that
actually matters is *every view's svg resolves*, not *the id exists*.

Fix: `kBlankLaunchDefaultModuleID` = **`ResistorModuleID`** (`parts/core/resistor.fzp`) -- a canonical always-shipped
core part, two connectors, whose four view svgs all exist on disk with real content. Extracted to a named constant
so the golden test asserts the same id the window uses.

**Half 2 — the Metadata tab was blank for EVERY part, including real ones (new finding).**
This is the larger defect and it had nothing to do with the default part. `PEMetadataView` builds its entire UI
inside `initMetadata()`: `m_mainFrame` is initialised to `nullptr` (pemetadataview.cpp:105), only ever assigned at
line 262, and `initMetadata` deletes it on every entry. So *before the first `initMetadata` call the tab has no
widget at all* -- blank is structural, not a data problem. And **nothing on the load path called it**: every call
site lived in a change handler (`changeMetadata` / `changeTags` / `changeHistory` / `changeProperties`) or in
`restoreFzp`. A freshly opened part showed an empty Metadata tab and only grew fields once you happened to edit
one -- which is exactly why users report it as broken rather than as empty. `restoreFzp`, which is only a reload of
the same document, already did the right thing; the initial load was simply never given the call. Fixed with one
`initMetadata(m_fzpDocument)` in `setInitialItem`, before the view loop.

**Icon / Schematic:** both load through the same `loadViewDocument` path (`<fzpDir>/../svg/<family>/<layers image>`,
`pemainwindow.cpp:311`), and that arithmetic is correct. Neither had a defect of its own -- both were symptoms of
half 1 (no part loaded) for the blank launch. **Not separately reproduced for a real part**, so if Schematic still
comes up empty when opening a real part from the palette, that is a *new* report, not this one; start at
`loadViewDocument`'s `svgRoot` line and check the family dir name matches the fzp's folder.

**Golden tests (`tests/auto/test_pedfault`, 7 green):** the default id is readable from the source, is declared by
exactly one fzp (not merely mentioned), resolves all four view svgs through the same path arithmetic
`loadViewDocument` uses, and each svg has real bytes -- plus a case asserting the retired id is *still* absent, so
it cannot be "tidied" back in, and a second independent part checking the path convention itself. Verified by
mutation: every one of the four regressions (retired id, valid-but-incomplete part, renamed constant, svg deleted
from disk) turns the suite red with a message naming the offender. `PEMainWindow` is deliberately **not** linked
into the suite (it would drag in the whole application); the id is read from the source text instead, which greps
rather than calls -- the one honest weakness of this suite.

**Manual (still owed by a human):** open a real part from the palette -> Metadata tab has editable fields on first
open (no edit needed to make them appear); Icon and Schematic tabs render. Half 2 is verified by inspection and by
the `m_mainFrame` argument above, not by a screenshot, because `PEMainWindow` has no CLI entry point -- it needs a
palette click in the running app.

---

## 3. Definition of done for "editor is useful"

- ✅ Resize resizes (all supported kinds), live preview, undoable.
- ✅ Units px/in/mm/mil readout for selection + cursor; unit switchable + pinned in tests (R2).
- ✅ **Numeric X/Y/W/H entry (M1).** Four unit-aware fields (app status bar + standalone tool) seed from the
  selection and WRITE it live and undoably through the one new editor call `setSelectedBox(box, resize)` --
  composed from the proven `moveBy`+`resizeTo` so a typed value behaves exactly like a drag and replays on
  undo. Works for **every editable kind including `<text>`** (a typed X/Y repositions a label precisely --
  the "shapes and text need an editable x/y" gap), W/H grey out for a move-only kind (circle/text/path) so
  the panel never offers a size it would distort. Live re-seed via `selectionResized()`. Goldens:
  `numericBox_moveResizeAndUndo`, `numericBox_textMovesOnly`. This is the real fix for R2 being "mostly
  blind" -- R2 could only *read* a number, never *set* one.
- Alignment guides + grid snap (edge/center), golden-tested (R3).
- ✅ On-canvas rulers + live dimension labels (M2/M3, below) -- the readout is no longer status-bar-only.
- Zoom via wheel (at cursor) + slider; chrome stays zoom-independent.
- Toolbox creates rect/circle/ellipse/line/path/text into the DOM (undoable) and inserts existing part graphics.
- Metadata tab populated; Icon renders; Schematic renders (for parts that have one).
- Full suite green from a fresh dir; no double-paint; raw colours preserved; each slice committed separately.

### Measurement roadmap (the "make it actually usable" follow-on)
- ✅ **M1 — numeric X/Y/W/H entry** (above). The write path the whole measurement UX needed.
- ✅ **M2 — live on-canvas dimension labels.** The selection now shows W/H chips (under the bottom edge and
  beside the right edge) plus an origin crosshair at its (x,y), painted in the current unit by a transparent
  `PEDimOverlay` child of the view that reads the view transform each paint (fixed text size at any zoom).
  It never touches the DOM; refreshed on every select/move/resize/unit change.
- ✅ **M3 — on-canvas rulers with an origin.** Top/left ruler strips with tick marks + labels that follow zoom
  and the current unit (PEUnits-computed nice steps), a unit badge in the corner, an origin crosshair at svg
  (0,0), and a live cursor tick. Ruler tick MARKS paint in scene coords from `drawBackground` (so they track
  pan/zoom and are captured by a scene/grab render); the opaque bands + badge are device-pinned child widgets
  of the overlay (so they always hug the viewport edge regardless of fit letterboxing). A single real,
  persisted preference `partsEditorShowRulers` (View ▸ Show Rulers, on by default) drives it in both shells;
  golden `rulerToggle_roundTripsPreference`. `PESvgEditorView::drawBackground` also now always calls the grid
  paint then `drawRulers` (the grid's early-returns were restructured so rulers survive a grid-less view).

### Measurement meta-lessons (this session)
- **`QWidget::grab()` does NOT paint `QGraphicsView::drawForeground`** (it renders the widget tree, not the
  viewport paint-engine layer), but it DOES capture `drawBackground` (the grid proved this) and opaque child
  widgets. So rulers that must be headlessly diffable paint via `drawBackground` (scene coords) + a child
  band, NOT `drawForeground` device-space. The first ruler draft was in `drawForeground` and was invisible to
  the capture harness -- a real capture-tool trap (plausible code, un-observable output).
- **Don't couple ruler visibility to the selection.** The bands/badge must show with no selection; only the
  W/H dimension chips are selection-scoped. Hiding the whole overlay when nothing was selected hid the rulers.
- **`QAbstractScrollArea::viewportMargins()` is protected.** Expose it via a public accessor on the view
  subclass (or a `friend`); a plain child of the viewport cannot read it, and `mapToScene(QRect)` returns a
  `QPolygonF` (needs `.boundingRect()`).
- **Offscreen `grab()` layout is flaky** (fit letterboxing shifts the art between runs), so a fixed-pixel
  ruler A/B diff is noisy for the TOP ruler; the LEFT ruler + a code-level toggle golden are the reliable
  signals. A golden that asserts a wrong-but-passing contract (a device-space ruler that a grab can't see)
  hides the feature -- prefer a toggle/state golden plus a scene-space render you can actually diff.

## 4. Order of attack (suggested)

R1, R2, R3 (alignment guides + grid snap), R6 (blank Metadata / blank-launch default) and the full
measurement system **M1 (numeric X/Y/W/H) + M2 (on-canvas dimension labels) + M3 (rulers + origin + cursor)**
are done. Next up: R5 (toolbox, the biggest) for creation, then R6 metadata/icon polish.

### Two follow-ups found while re-verifying the measurement system (this session)
- **The measurement chrome was never visible in the APP (fixed).** M1/M2/M3 were unit-tested and the
  standalone tool rendered them, but the app's Parts Editor showed none of it. Root cause: every PE
  status-bar builder (`initUnitsReadout`/`initSnapControls`/`initTextControls`/`initPositionControls`)
  guards `if (m_statusBar == nullptr) return;`, but `m_statusBar` is assigned **only** by the base
  `MainWindow::init()`, which `PEMainWindow::init()` deliberately overrides and skips -- so it was `nullptr`
  and all five controls no-op'd silently. Fix: `if (m_statusBar == nullptr) m_statusBar = statusBar();`
  before the builders (Qt's `QMainWindow::statusBar()` creates the bar on demand). **Meta-lesson: a
  `nullptr` guard can quietly disable a whole feature; "the code is present + unit-tested" is NOT proof the
  user can SEE it -- verify through the real app build + launch, not only the tool/unit tests.** This also
  means the whole "spinning wheels" loop was partly a STALE-BINARY artifact: the app binary shown last
  session predated M1/M2/M3 entirely. Always check `nm/strings <bin> | grep <new-symbol>` and the mtime
  before concluding a change "didn't work."
- **The RJ45 "square / circle / round middle" was a real `moveBy` bug + a real `bakeIntoPath` bug (an
  earlier note here wrongly concluded "just stale binary" — it was NOT).** Re-verified against the EXACT
  shipped asset (title "RJ45 Jack" is `sparkfun-connectors-rj45-8-pth-fix2.fzp`, svg
  `sparkfun-connectors_rj45-8_pcb_fix_bottom.svg`, NOT `RJ45_TRXCOM`). The "square" is an all-relative
  copper `<path>` `d='m2.33,2.81 1.88,0 0,1.88 -1.88,0 0,-1.88z M2.77,3.75 a0.5,0.5 …'` (outer square +
  drill-hole arcs). Two independent bugs: (a) `PEPrimGeom::moveBy` for `Kind::Path` skipped every relative
  segment as "translation invariant" — an all-relative path had nothing to shift, so it returned `true`
  while leaving the shape exactly where it was (the reported "square stays locked"); (b) `bakeIntoPath`
  uppercased the command letter and emitted `points(startCursor)` as one absolute `M`, which mis-resolved
  the folded relative lineto pairs (they are deltas off a running pen, not absolute coordinates) and had
  no arc case at all — so any transform-bake destroyed the drill hole. Fix: path `moveBy` composes a
  `translate(dx,dy)` onto the element's OWN `transform` (the SVG idiom; lossless, encoding-agnostic, never
  touches `d`); `bakeIntoPath` now DECODES via `shapeFromElement` (which folds implicit-lineto and turns
  `A`/`a` into cubics) and re-encodes the `QPainterPath` as absolute `M`/`L`/`C` (`encodePainterPathAbsolute`);
  `localBounds` for a Path folds the element's own `transform` so the numeric X/Y/W/H readout tracks the
  move before the next flatten. Golden `interaction_realRj45SquareIsSelectable` drives a REAL drag through
  the production loader + `handlePress/handleMove/handleRelease` and asserts the square moves by `delta`
  AND undo restores it AND the drill hole still renders punched. The old `geom_movePath` golden pinned the
  broken d-editing contract via transform-ignorant `pathAnchors()` — rewritten to check the decoded-shape
  contract (`localBounds`). Full 94-test suite green. Meta-lesson: **a `moveBy` that returns `true` without
  relocating anything is worse than one that returns `false`, and `bakeIntoPath`'s segment-by-segment
  rewrite was a latent corruption of ANY transformed relative/arc path — the first feature to make it
  reachable (path move) also exposed it.** A "fine because nobody hits it" code path is a loaded gun.
- **The prior session's `interaction_hollowOutlineYieldsToShapeInsideIt` was the wrong diagnosis path.**
  The user complaint was never about a hit-ranking tie between overlapping `connectorN`/`square` on the
  RJ45 Jack: the "square" on this part is not a `<rect>` at all — it is an id-less all-relative `<path>`.
  Ranking by bbox never mattered here because there was never a real `<rect id="square">`. Wrong-asset
  fixture (RJ45_TRXCOM vs. sparkfun RJ45 Jack) sent a prior session off the rails; run real-planner code
  against the EXACT reported title→fzp→svg, not a plausible neighbour.

### UX tweaks shipped alongside the fix (this session, same surface)
- **Selection marquee is now THICK SOLID BLACK** (`pesvgeditor.cpp` `updateSelectionVisual`): the previous
  thin dashed cyan "tracking box" read as faint "blue" and was hard to see on copper-yellow PCB art; a
  2-px cosmetic black line stays visible at any zoom and never competes with the copper colours.
- **Ruler band strip is TRANSPARENT + unit badge translucent** (`pesvgeditor.cpp` `PEDimOverlay`): the
  previous `0x33` opaque QWidget strip covered the ruler tick marks that `drawBackground`/`drawRulers`
  paints *underneath* the overlay — the whole complaint about "hiding the measurement markers". The strip
  is now a transparent container (`Qt::transparent` + `WA_NoSystemBackground`) that still pins the corner
  badge for unit labelling, and the badge itself uses alpha `0xa0` so a portion of the ruler beneath shows
  through. Ruler ticks no longer disappear behind the strip.

### Ruler chrome follow-ups (this session, locked in after the user re-tested the fix)
- **Live cursor tick is now a thin BLACK device-space hairline** (`pesvgeditor.cpp` `PESvgEditorView::drawForeground`):
  it was drawn inside `drawRulers` in SCENE coords with a NON-cosmetic pen, so at fit-zoom (scale ~3-6 px per
  scene unit) a 1-scene-unit pen became a ~10-20 device-px-wide BLUE block — the user's "half an inch thick,
  blocky blue boxes". It is now painted in `drawForeground` in DEVICE space (a fixed-length, `kCursorTickPenPx`
  = 1px, cosmetic BLACK line), so it stays a hairline at any zoom. Golden `rulerCursorTickIsThinBlackHairline`
  pins the thinness contract (the exact applied width isn't observable headlessly — `drawForeground` isn't
  captured by `QWidget::render`, per the measurement-suite trap — so the public constant is the contract).
  **Meta-lesson: a zoom-scaled chrome marker drawn in scene coords grows with the view; anything meant to be a
  fixed-pixel marker must be cosmetic AND drawn in device space.**
- **View ▸ Show Rulers is seeded from the persisted preference** (`pemainwindow.cpp`): the checkable action was
  created but never seeded, so it always started UNCHECKED while the editors' `m_showRulers` defaults to `true`
  — the reported "rulers show but the menu item reads unselected, so the toggle seems to do nothing till you
  click it twice." It now seeds `setChecked(QSettings(partsEditorShowRulers, true))` under a `QSignalBlocker`
  (so seeding doesn't fire the handler before every editor exists). **Meta-lesson: a checkable action bound to
  a persisted default-on preference must seed its checked state from that preference, or its first click is a
  no-op against an already-on feature.**

### Two follow-ups found while re-verifying the measurement system (previous session, still valid)

Everything is on `feature/vector-editor`; commit each remaining slice as you go (Conventional Commits,
`feat(partseditor):` / `fix(partseditor):` / `test(partseditor):`).


## 5. Gotchas / hazards to not repeat

- **Relative include:** app sources include cross-dir headers as `#include "../utils/textutils.h"` (bare include broke
  the app build). Any new `src/partseditor/*.cpp` crossing into `src/utils`/etc. must use the relative form.
- **qmake path-keying** (AGENTS.md §5): list every source/header in a suite `.pro` with explicit `$$absolute_path()`;
  test class `Q_OBJECT` lives IN the `test_*.cpp` (so the `.moc` rule keys). Do not mix globs + absolute entries.
- **0-byte-object / stale build:** always rebuild from a fresh dir; a killed `make` leaves truncated 0-byte objects that
  mislead. Check `stat -c%s *.o` (a real TU is hundreds of KB, not 0).
- **QtTest offscreen raster is flaky** for some captures — use `QT_QPA_PLATFORM=xcb` + `Xvfb :99` for visual QA;
  `PED_SHOT=<png>` on `tools/peditor` renders a PNG once for diffing.
- **Do not** reintroduce the QtSvg-isolation double-render; keep self-paint per planned unit.
- Nested copper confinement: editing a leaf under `copper0`/`copper1` must not disturb the sibling layer group.

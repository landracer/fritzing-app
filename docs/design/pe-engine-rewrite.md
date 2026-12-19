# Parts Editor — ENGINE REWRITE game plan (the backbone, not another fix)

> **Read me first, and read it to the end.** This document is not another fix. It is the decision
> record and build plan for **replacing the parts editor's render/parse backbone** with a real,
> correct SVG engine, modeled on how actual SVG renderers work (lunasvg / ThorVG / nanosvg, vendored
> under `~/Documents/git/SVG/` for study). It exists because every prior session kept dicing the
> *symptoms* (blank icon tab, half-clipped SVG, frozen GUI, unselectable pads) and the symptoms kept
> coming back, because the *architecture* is wrong. **STOP shipping per-tab fixes. This is the fix.**

## 0. TL;DR — the decision

- **Product-owner decision (this session):** build a **proper in-house SVG engine** — tree-walk +
  inherited-state model — that parses **any and all** SVG correctly. It is a *full-blown editor*, so
  parsing/rendering correctness is **first and foremost**: we cannot edit an SVG we mis-parse, and
  "miles off" is exactly the symptom of a hand-rolled, attribute-only, flatten-to-absolute model.
- We **do NOT** adopt lunasvg/ThorVG/nanosvg as a dependency. We **dice them up for architecture**
  and build our own, because an editor needs a *queryable, editable DOM tree*, which those
  render-only engines don't give us cleanly.
- The engine is **new code** (`src/partseditor/peengine/`), golden-tested in isolation, and **only
  wired into the app after each layer proves out**. The old self-paint stack stays until the new
  engine passes the old suite's goldens; then it is deleted wholesale (Slice E in one shot).

## 1. WHY the current model is structurally broken (not a fix, a redesign)

The current sole-renderer (`peselfpaintitem.*`, `peitemplan.*`, `peprimitivegeom.*`, `petransform.*`,
`pepath.*`) gets the **PCB tab** right and is wrong on **breadboard, schematic, and icon**. Not by
accident — *structurally*. Three compounding architecture errors:

1. **Attribute-only property resolution (the CSS-blind bug).** `styleOf`/`styleAttrOrInherited` read
   `fill`/`stroke`/`stroke-width` **from the element or its ancestors**, but a large fraction of real
   library art declares properties in the CSS **`style="..."`** attribute, not as SVG attributes. We
   patched one call-site at a time, but the real problem is *there is no cascade*. Real renderers own
   the cascade (lunasvg `SVGLayoutState(parentState, element)`). We re-resolve properties on every
   read, in the wrong places, forever.
2. **Flatten-to-absolute (the coordinate bug).** `PETransform::flatten()` bakes transforms into
   absolute coordinates at load, then `shapeFromElement` decodes the *flattened* geometry. That
   destroys the tree's transform structure, which is what every other tab's art depends on. Real
   renderers carry `parent.currentTransform() * localTransform` (lunasvg `SVGRenderState`) and
   compose at paint time. We *destroyed* the information we need to render.
3. **Flatten + `findById` (the id-collision bug).** `rebuildScene()` resolves each planned unit with
   `findById(root, p.id)` → the **first** DOM match. A run of identical id-less primitives (the
   resistor's 9 body `<line>`s) all resolve to ONE node, so 8 of 9 never render → the "two floating
   pins" schematic bug. `PEItemPlan`'s descend-or-whole rule then compounds the collision because
   it, too, is keyed on id.

All three collapse to one statement:

> **There is no proper DOM tree with inherited state.** Everything else is a downstream accident of
> that omission. We are not in "left field" because we tried three libraries and failed — we are in
> left field because we never built the thing they all have: the inherited-state walk.

## 2. THE ARCHITECTURE WE ARE BUILDING (in-house, tree-walk + inherited state)

This section is the contract. Everything else flows from it. Modeled directly on lunasvg's split
(`SVGLayoutState` / `SVGRenderState` / `SVGElement` / `SVGGeometryElement::updateShape` / paint
servers), but ours, headless-first, and **editable** (that's the editor part they don't do).

### 2.1 The typed DOM (`src/partseditor/peengine/`)

A real node hierarchy, NOT raw QDomElement + regex:

```
PENode                    // abstract: parent, children, clone()
  └ PEElement             // attributes, specificity-aware property table (own cascade)
      ├ PEContainerElement// <g>, <svg>, <switch>, <a> (just children)
      ├ PEGraphicsElement // adds bbox from geometry + transform-aware hit-test
      │   ├ PEGeometryElement  // rect/circle/ellipse/line/polyline/polygon/path
      │   │                     // -> localPath() (identity transform; transform applied on walk)
      │   └ PETextElement      // -> localPath() via font metrics, anchor
      ├ PETextPositioningElement // <tspan> (inherits text props)
      ├ PETextContentElement     // <text> -> glyphs -> QPainterPath
      ├ PEPaintElement           // <linearGradient>,<radialGradient>,<pattern>,<stop>
      └ PESvgDocument            // root; viewBox, width/height, defs
```

- **`localPath()` replaces the global `shapeFromElement`**. A geometry node returns its path in
  **local coordinates** (its own `x/y/r/d/points` decoded correctly, relative `d` folded, arcs
  decoded). No absolute baking anywhere.
- **Attribute → typed value.** `getElementAttribute`/`SVGNumber`/`SVGNumberPercentage`/`Length`/`Color`/
  `Paint`/`Transform` parsers (lunasvg `svgproperty.*` equivalent) that **understand `style=`** as a
  CSS declaration block with specificity, NOT a fallback we bolt onto an attribute read. The cascade
  is computed ONCE, at load, into the element's own resolved style, by walking ancestors — not at
  every paint, per primitive.

### 2.2 The inherited state — `PELayoutState` (replaces the regex cascade)

`PELayoutState(parent, element)` built ONCE at load, then handed to children.

- Fields (mirroring lunasvg's `SVGLayoutState`): `fill` (Paint), `stroke` (Paint), `color`,
  `stop_color`, `fill-opacity`, `stroke-opacity`, `stroke-width`, `stroke-dasharray/-offset`,
  `stroke-linecap/-join`, `stroke-miterlimit`, `fill-rule`/`clip-rule`, `opacity`, `display`,
  `visibility`, `overflow`, `pointer-events`, `mask`/`clip-path` references, `font-family`,
  `font-size`, `font-weight/-style`, `letter/word-spacing`, `baseline-shift`, `dominant-baseline`,
  `alignment-baseline`, `text-anchor`, `writing-mode`, `direction`, `marker-start/mid/end`.
- A **property table maps property-id → field** (one resolve, no per-read regex).
- **SVG initial values** are the default: `fill=black`, `stroke=none`, `stroke-width=1`,
  `fill-rule=nonzero`, `opacity=1`, `visibility=visible`, `display=inline`, `font-size=12`.
- A `<stop>`/gradient is resolved through this too, so gradient art is not a special case.

### 2.3 The inherited transform — `PERenderState` (replaces flatten-to-absolute)

```
PERenderState(element, parent, localTransform):
    m_currentTransform = parent.currentTransform() * localTransform   // NOT flattened
    m_canvas, m_mode = parent.canvas(), parent.mode()
```

- We **never bake transforms into the DOM.** The tree keeps each node's `transform` intact.
- A paint pass composes the chain, exactly as lunasvg does. Hit-testing does the same chain, so
  **what you select is exactly what you see**, no matter how the file was authored.
- Group `transform`, path `transform`, rect `transform` — all real transforms on the node, all
  composed by the walk. The whole `flatten()`/`bakeInto*` machinery **deletes**.

### 2.4 Paint servers, clip, mask, marker (the ceiling we never had)

- **`PENode::resolvePaintServer(url)`** → gradient/pattern (lunasvg `SVGPaintServer`/`SVGPaintElement`).
- **Clip** via `clip-path` reference + `clip-rule`. **Mask** via `mask` + `mask-type`. **Markers**
  at line/polyline/path vertices via `marker-*`.
- `use`/`href`: a `<use>` resolves to its referenced node and clones (deep clone, like lunasvg
  `clone(deep=true)`).

### 2.5 Editability (the editor part lunasvg doesn't do)

- Every editable leaf carries a **stable, unique id** (we mint ids for id-less leaves at load,
  `normalizeIds` pattern; id-less **groups** stay non-editable but DO render via inherited style).
- **Selection** = the node under the point whose *local path ∩ composed transform* contains the
  point, smallest-area wins. Hit-test does the same transform chain as paint. No id lookup.
- **Move** = compose `translate` into that node's `transform` (lossless; never touches `d`).
- **Resize** = per-kind geometry rewrite (`x/y/width/height`, `r`, points-list scaled), but now the
  geometry is read from the node's own **typed** values, and resize replays exactly because we never
  flattened.
- **Node edit** = decode a path's anchors (full command coverage — see §3.2), drag one, re-encode
  the `d` (absolute form), which now round-trips because we encode from the decoded path.
- **Save** = serialise the DOM **unchanged in structure** (no flatten), so the raw file stays the
  source of truth. (The old flatten-on-load is *why* a raw round-trip was fragile — we baked edits
  in destructively.)

### 2.6 Undo

One undoable entry per commit, replayed by re-resolving the **same node** (we hold a live handle into
the owned DOM tree; `clone` for insert/remove). No id re-resolution, so no collision, no duplication.

## 3. CAPABILITY CHECKLIST — what "do all the things" actually means

### 3.1 Parsing (the hard, non-negotiable part — must pass against every real asset)
- **Full element set:** `svg`, `g`, `defs`, `symbol`/`use` (clone), `switch`, `a`, `rect`, `circle`,
  `ellipse`, `line`, `polyline`, `polygon`, `path`, `text`, `tspan`, `image`, `linearGradient`,
  `radialGradient`, `stop`, `pattern`, `clipPath`, `mask`, `marker`.
- **CSS cascade** (the bug that has bitten us every session): specificity + inherited props +
  `style=` blocks. A property resolves once, at load.
- **`<text>`** — real font metrics, anchor (`start/middle/end`/end-by-measured-advance), size, family,
  weight, style. Renders via `drawText`/path, hit-tests via font-metric box.
- **`<path d>`** — **the whole spec**, not a command subset:
  - `M m L l H h V v C c S s Q q T t A a Z z`, **every** command's implicit-repeat run, H/V runs
    advancing the running cursor on the held axis, M's implicit lineto, S/T reflection across the
    running control point, arcs per SVG 1.1 F.6 (endpoint→centre, split into cubics, **self-closing
    arc → full ellipse**; **near-full arc → midpoint guard** so the spurious root doesn't explode).
  - `Z` closes; relative is relative-to-running-pen; `isValid`/zero-box never gates a line (the
    `width()>0 || height()>0` bug that dropped every axis-aligned wire/pin).
- **`image`** — preserveAspectRatio (meet/slice, xMinYMin…xMaxYMax, align) and href (svg/base64 png/jpg).

### 3.2 Editing (the "full-blown" part)
- Move any editable node. Resize any resizable node (rect/ellipse/line/polyline/polygon; circle
  uniform-r; path node-edit via anchor; text via x/y). Path anchor node-edit. Stroke-width. Text
  content/size/face/colour. Color (fill & stroke). Opacity. Layer move (move to a layer group).
  Align/distribute, snap-to-grid/guides. Copy/paste (clone). Select-all/none. Group/ungroup. Delete.
- Authoring (full-parity gap list, carried from `pe-feature-gap-audit.md`): **create new part from
  scratch**, **inject `connectors` layer + per-view terminal points**, **import external svg/raster**,
  **library browser at hand**, **create `<text>`/`<path>`**, **new-variant non-destructive save**,
  **save svg to dest with friendlier name**, **mismatching-connector cross-view validation**, **font-fix dialog**.

### 3.3 View integration
- Four view tabs render the same engine, layer-filtered per view (the view's declared layer ids +
  unknown-id art never hidden; canonical layer groups always descended; nested copper0/copper1
  resolved to **innermost** layer — already correct in the old code, keep that rule).
- PCB recolor is a **paint transform**, keyed off the element's resolved **innermost** canonical layer
  (never baked in; raw file stays source of truth). Breadboard/schematic/icon are NOT recolored.
- Zoom (cursor-anchored), fit (deferred to a non-zero viewport — the `showEvent`/`resizeEvent` fix),
  actual-size (`absoluteZoom(dpi*100/90)`, not scale 1.0), rulers, dimension labels, grid lattice.

## 4. LANDABLE SLICES (small, each testable, each keeps the app buildable — see AGENTS.md §4)

- **S0 — scaffold.** Create `src/partseditor/peengine/*` with the typed nodes (`PENode`/`PEElement`/
  `PEContainerElement`/`PEGraphicsElement`/`PEGeometryElement`/`PETextElement`/`PEPaintElement`) and
  the value types (`PEPaint`/`PEColor`/`PELength`/`PEPaintServer`/`PENumberPercentage`). Wire into
  `pri/*.pri`. Golden: typed value parse/round-trip (`test_peengine`). No wiring to the app.
- **S1 — parser.** The real loader: bytes → typed tree. Style/cascade resolved once. `style=` parsed
  as CSS. `normalizeIds` mints stable per-leaf ids. Golden: parse each shipped `core` sample of every
  kind, assert resolved style + tree shape. Mutation-test the cascade (style=-only art must resolve).
- **S2 — transform chain + paint server + clip/mask/marker.** `PERenderState` composition; paint
  server resolve; clip/mask/marker; `use`. Golden: a nested-transform rect selects+moves correctly;
  a gradient fill resolves; a clip cuts; a marker draws; a `use` clones.
- **S3 — `localPath` per kind.** rect(rx/ry)/circle/ellipse/line/polyline/polygon/path(full
  command table)/text(font-metric). Golden: the exact shipped resistor schematic body (the 9 id-less
  `<line>`s) resolves to 9 nodes + correct transform; icon disc (self-closing arc) renders as a disc;
  a near-full arc doesn't explode. Mutation-test each against the OLD broken decoder.
- **S4 — scene + hit-test + selection.** Build the QGraphics scene from the resolved tree (NoIndex,
  no id lookup, paint via the same code path, hit-test via transform-chain ∩ path, smallest-area).
  Golden: same end-to-end selection/move/undo goldens the old suite had (port them).
- **S5 — editing primitives (DONE)** (move/resize/anchor/layer) — the same *behaviors* the old PE had, but
  reading typed node values and replaying through one handle. Ported every old golden (moveBy, resizeTo,
  editPathAnchor, layer-move, stroke-width, text-*) against the new engine in `src/partseditor/peengine/peedit.{h,cpp}`
  (`PEEngine::PEEdit`). Key contracts pinned by `test_peengine` goldens (56 tests):
  (1) **moveBy** per kind rewrites the node's OWN geometry attrs; a `<path>` composes `translate(delta)` onto
  the node's OWN transform and NEVER touches `d` (an all-relative path "stayed locked" under the old d-edit
  scheme) — verified by the DECODED local shape being unchanged and `localTransform().dx/dy` moving by delta.
  (2) **resizeTo** is per-kind; a `<circle>` is NOT per-axis resizable but a resize sets `r` UNIFORMLY from the
  LARGER axis (pinned with a taller-than-wide box so a width-only mutant fails); text/path/group are not box-
  resizable. (3) **path node-edit**: `pathAnchors` flattens the decoded path via `QPainterPath::toSubpathPolygons`
  (arcs/curics → segments); `editPathAnchor` replaces a flat-index vertex and re-encodes ABSOLUTE `M/L..Z` per
  subpath (the normalized-intermediate rule; the old "keep relative convention" is overridden — absolute re-encode
  bypasses every fold bug). (4) **moveToLayer** reparents into the layer group found from the ROOT (a layer group
  is a SIBLING of the node's parent, so searching from the parent MISSES it — the first draft did exactly this);
  it refuses an unknown layer (no mis-file on the root). (5) text content/size/family/colour + stroke-width write
  the node's raw attrs (the loader already folded the cascade in at load).
- **S6 — undo (DONE).** One handle-keyed entry per commit. Ported every undo golden.
- **S7 — shell wiring (IN PROGRESS).**
  - **S7-keystone (DONE):** every typed node is bound to the `QDomElement` it was loaded
    from (`pedocument.cpp::bindSources`, run after load so load-time fills stay source-less);
    `PEElement::setRawAttribute/setAttribute/setId/setLocalTransform/setTextContent` and
    `PEEdit::moveToLayer` MIRROR onto that DOM element, so an engine edit lands on the raw
    file (the single source of truth) as well as the typed map. Mutation-tested goldens
    `dom_editMirrorsToDomElement` / `dom_transformWriteReParses` /
    `dom_moveToLayerReparentsDomElement` / `dom_textContentRoundTripsThroughDom`.
  - **S7-model (DONE):** `src/partseditor/peengine/pemodel.{h,cpp}` — `PEEngine::PEModel`, a
    headless editor model that composes `PEScene` (typed tree + hit-test→handle) + `PEUndo`
    (handle-keyed) + `PEEdit`. select-by-point, move/resize/anchor/stroke/text/font/fill/
    layer commits (no-op-safe: unchanged value pushes nothing), and handle-keyed undo/redo.
    Fill/font readout reads the LIVE raw attrs (the resolved `PELayoutState` is frozen at
    load; edits write raw). `test_peengine` is now **76 tests green** (9 S7 goldens).
  - **S7-wiring (DONE — supersedes this bullet's TODO wording).** `PESvgEditor` drives a `PEEngine::PEModel`
    (`m_model`, `pesvgeditor.h`) for render, hit-test→handle, every edit and undo; `PEMainWindow` points at
    it. The public API stayed stable, so the shells did not change, and the behavior goldens now live in
    `test_pesvgeditor` (82 green). Verified in the running app, not just headless.

- **S8 — authoring (DONE, with one caveat).** What landed on the engine: create (`createGraphic`, layer
  targeted and never mis-filed on the `<svg>` root), delete, duplicate, insert a foreign graphic with id
  de-collision (`insertGraphic`), move-to-layer, `<text>`/`<path>` as first-class editable art, File ▸ New
  Part, Import SVG, Save As, Save as New Part (de-collided sibling names), the `connectors` layer + per-view
  terminal injection (`peterminal.{h,cpp}`), and the whole connector LINK layer (§6c–§6f). The create /
  delete / duplicate / layer-move paths push `PEUndo::Entry::Kind::{Create, Delete, MoveToLayer}`, so they
  are reversible. **Caveat:** the link-layer authoring path (§6c bulk `realizeAll`, §6d click-to-place) still
  writes raw DOM and lands via `reloadFromDocument()` → `load()`, which clears history — see §6.0 item 1.
  Not ported / still open from the original list: mismatch-validation and the font-fix dialog.
- **S9 — delete the old stack (DONE).** `peselfpaintitem.*`, `peitemplan.*`, `peprimitivegeom.*`,
  `petransform.*` — and finally `pepath.{h,cpp}`, retired 2026-12-17 together with the four `pePath_*` goldens
  that were the only thing still exercising it — are gone from disk, from `pri/partseditor.pri` and from the
  test `.pro`. The engine never called `PEPath` (it decodes through `SVGPathLexer/Parser` + a symStack fold in
  `pegeom`, pinned by the `path_*` engine goldens), so those four green tests were coverage that could not
  fail for any live reason. §6.0 records the detail.

**Rule for every slice:** port the relevant old goldens to the new code path and keep the aggregate
suite green on a **fresh** build (AGENTS.md §5). Do NOT wire a slice into the app until its unit
suite is green AND the app links. Do NOT ship the engine until every old `test_pesvgeditor` golden
that tests *behavior* (not old-architecture implementation detail) passes against it.

## 5. NON-NEGOTIABLES (the traps that caused this whole saga)

1. **A property is resolved ONCE, into the element's own style map, at load, by walking ancestors.**
   `style=` is CSS, not an attribute fallback. The cascade is computed once, never per-primitive per-paint.
2. **A transform is composed by the walk and NEVER baked into coordinates.** The DOM stays raw. The
   old flatten-on-load is the deepest error of the old stack; it is what made the raw round-trip
   fragile and per-tab behavior diverge.
3. **A run of identical primitives is N separate nodes** (typed, with unique ids), so the id-collision
   class of bug cannot recur. A node is *the* handle; selection and undo resolve it directly.
4. **Path decode honors the whole command table** including every implicit-repeat run, M's implicit
   lineto, S/T reflection, arcs (self-closing=disc, near-full=guard), Z close, and never gates
   a line on `isValid()` (zero in one axis is *valid* geometry — `width()>0||height()>0`).
5. **`QRectF::isValid()` is width>0 AND height>0.** Every place the old code used it as "is there
   geometry here" silently dropped axis-aligned art. This is *why* the old code couldn't select most
   PCB/schematic art. The new code's "is there geometry" test must be honest about line-like art.
6. **No id-based re-resolution of an editable node.** The handle is the identity. Undo replays the
   handle. Re-resolution-by-id is the collision bug and the duplicate-on-undo bug.
7. **A capture/verification tool that ignores an argument must fail LOUD.** (The icon-as-schematic
   capture that hid this for rounds.)
8. **Don't trust a metric the chrome saturates.** The ink metric that counted the dark theme as art
   green-lit a blank tab forever. Measure artwork (dark-on-white scene render), never a signal the
   background satisfies.

## 6. STATUS
### 6.0 Where the editor stands (2026-12-17) — read this first; it supersedes stale lines below

**The rewrite is shipped, not in flight.** `PESvgEditor` is a thin shell over `PEEngine::PEModel`
(`src/partseditor/peengine/`: `pedocument` typed DOM + one-pass cascade → `perenderstate` transform chain →
`pescene` hit-test → live node handle → `peedit` primitives → `peundo`). The legacy self-paint stack is
deleted from disk and from `pri/partseditor.pri`.

| slice | state |
|---|---|
| S0 typed values (`petransform2d`) | DONE |
| S1 typed DOM + cascade + `normalizeIds` (`pedocument`) | DONE |
| S2 render state + paint servers / clip / mask / marker / `use` (`perenderstate`) | DONE |
| S3 `localPath` per kind + full path command table (`pegeom`) | DONE |
| S4 scene + hit-test + selection-by-handle (`pescene`) | DONE |
| S5 edit primitives (`peedit`) | DONE |
| S6 undo (`peundo`) | DONE |
| S7 DOM-mirror keystone + `PEModel` + **widget & shell wiring** | DONE |
| S8 authoring — create / delete / duplicate / insert / layer-move / new part / import / save-as-variant / connectors + terminals | DONE — its last remainder (the link layer was outside undo) closed 2026-12-18 by §6g |
| S9 delete the old stack | DONE — sweep completed 2026-12-17: `pepath.{h,cpp}`, the last file left, is gone with the four goldens that exercised it |
| render correctness, the link layer, the per-view linker | DONE — §6b–§6f |
| S11 undoable link authoring (`PEDomChange` + `Entry::Kind::Authoring`) | DONE — §6g |

**Undo coverage — stated exactly, because several lines further down are out of date.**
`PEUndo::Entry::Kind` is
`{Move, Resize, Anchor, Stroke, Property, TextContent, Create, Delete, MoveToLayer, Authoring}`:
structural authoring **is** reversible — `PEModel::domAppendChild` / `domRemoveById` / `domCloneAppend` push a
`Create` / `Delete` entry and then call `reload()`, which rebuilds the typed tree but **keeps** history
(`reload()` is not `load()`; only `load()` clears the stack). Goldens:
`editor_createGraphicIsUndoableAndRedoable`, `editor_deleteGraphicRemovesAndRestoresInPlace`, and the R5c
layer-move undo/redo test. **And since S11 (§6g) so is the connector link layer**: a place click, a terminal
drag, clearing an anchor and a bulk `PELink::realizeAll` each push one `Authoring` entry — a raw-DOM write has
no typed node to replay and no handle that survives the reload, so the record is a before/after snapshot of
the graphic itself (`PEDomChange`), keyed by id. Any sentence below that says "reversible create/delete is
S8", or that the linker's art "cannot be taken back", predates those kinds.

**Verification.** 18/18 suites green (`tests/auto/auto.pro`): `test_peengine` 86, `test_pesvgeditor` 88,
`test_pealign` 26, `test_peviewwriter` 8, `test_peunits` 13, `test_peviewlayermap` 11, `test_pedfault` 7,
`test_panelizer` 6, `test_gerberpreview` 8, plus the 9 Boost suites — 5,499 lines of parts-editor goldens in
`test_peengine` + `test_pesvgeditor` alone. App-level: the env-gated tab bench in
`docs/design/pe-performance-guardrails.md` drives the real `PEMainWindow` through the real event loop —
per-tab repaint 0–44 ms, no starvation `GAP`, no `MODAL` — and `PE_BENCH_HIGHLIGHT=1 PE_BENCH_SHOTS=<dir>`
proves the §6f highlight fix on a live screen. Hands-on QA (what a person should click, and what NOT to file
as a bug): `docs/internal/pe-qa-checklist.md`.

**Cleared since the first status pass (2026-12-17).** `pepath.{h,cpp}` — the last file of the deleted
self-paint stack — is gone from disk, `pri/partseditor.pri` and the test `.pro`, together with the four
`pePath_*` goldens that exercised it. Nothing was lost: **the engine does not call `PEPath` at all** (grep for
it outside `pepath.*` returns nothing; the engine decodes through `SVGPathLexer/Parser` + a symStack fold in
`pegeom`), and that decode behaviour is pinned by engine goldens — `path_implicitRepeatChainDecodes`,
`path_relativeArcWithHoleDecodes`, `path_fullCircleArcIsDiscNotPacMan`, `path_nearFullArcStaysAtEndpoints`,
`edit_pathAnchorsRoundTrip`. Four green tests that only ever exercised dead code were the definition of a
golden that cannot fail.

**Open, honestly — each with the next slice already scoped, so a fresh session does not have to re-derive it:**

1. ~~**Link authoring is the one authoring path outside undo.**~~ **CLOSED 2026-12-18 (S11, §6g).** A place
   click, a terminal drag, clearing an anchor and a bulk `PELink::realizeAll` are all one Ctrl+Z each. The
   scoped guess ("push one `Create` per element actually created") turned out to be the wrong shape — `Create`
   cannot express *reposition* — and the shipped record is a before/after snapshot of the graphic keyed by id
   (`PEDomChange` → `Entry::Kind::Authoring`). See §6g for why, and for the three bugs the goldens caught on
   the way.
2. **Ruler chrome paints in `drawBackground`, i.e. *under* the artwork**, so at high zoom, art covering the
   viewport edge hides the ruler there.
   *Next slice:* move the ticks + labels into the **ruler band child widgets** rather than to
   `drawForeground`. The bands are already device-pinned children of the view (that is what makes them paint
   above the viewport, hence above the items) and they are captured by `QWidget::render`, so
   `rulerLabelsStayLegibleAndBoundedAtHighZoom`'s pixel A/B survives the move. Moving the paint to
   `drawForeground` would fix the z-order but **blind the golden**, because `render()`/`grab()` do not capture
   `drawForeground` (measured — see the note in `rulerCursorTickIsThinBlackHairline`). Device space throughout;
   never divide a font size by the zoom (guardrails R1/R3).
3. **The dock → canvas gesture** is golden-verified through `handlePress` → `placeConnectorAt`, not with a
   real mouse, and the dock's live appearance has not been eyeballed. QA rows **Q23–Q30**.
4. **`.fzp`-side edits have no dirty flag.** `PEMainWindow::closeEvent` consults only the per-view
   `PESvgEditor::confirmClose`, so a metadata or connector-count edit that left every svg untouched can be
   lost with no prompt.
   *Next slice:* an `m_fzpDirty` on the shell, set by every `m_fzpDocument` mutation (`connectorCountChanged`,
   metadata apply, `declareTerminal`, `realizeAll`'s terminal stamp) and cleared on save, consulted in
   `closeEvent`. `test_pesvgeditor` **cannot link `pemainwindow.cpp`** (it pulls the whole `MainWindow`
   spine), so put the decide-prompt-what logic in a small window-free unit next to `PEFzpUtil` and golden-test
   *that* — AGENTS §1b(8).
5. **Links-page content bleed** seen once inside the bench harness during a window-manager resize; not
   reproduced outside it. Untouched until it is reproducible.

**Golden names drift.** Names quoted in the historical sections of this file and of `AGENTS.md` sometimes
predate the S3–S6 renames (e.g. the old `geom_relativePathWithArcDecodes` is now
`path_relativeArcWithHoleDecodes`). Grep the suite for the *behaviour*, not for the name in the prose.


- **PERF-FIX (ruler label font; wired surface, this session — NOT the S8 authoring slice below):** the reported "clicking another view tab takes
  seconds" was **one line** in the M3 ruler paint — labels drawn in SCENE space at `7.5 / scale` pt. At PCB fit
  (`scale ~= 21` on a 15-unit viewBox) that is **0.36 pt**, a zero-pixel glyph run that Qt rasterises at roughly
  **3 s per label**. Measured on the reported part (`sparkfun-connectors-rj45-8-pth-fix2.fzp`): first PCB visit
  **51 048 ms -> 4 ms**, GUI-thread starvation gap eliminated entirely; all other tabs were already <= 171 ms,
  which is what made the symptom look tab-dependent and intermittent.
- **Unattended-mode fix (found while timing the above; the "startup takes minutes" claim was WRONG).** The
  launch does not take minutes -- `ModelBase::loadFromFile` reports unresolvable parts with a **modal**
  `FMessageBox::exec()`, so on a box whose library is missing a couple of module ids the process waits for a
  human to click OK. Measured: an interactive launch held a `_NET_WM_STATE_MODAL` window for 2m42s until one
  synthetic Return released it in <6 s; the same launch unattended reaches the bench in ~7 s. Added
  `ModelBase::setModalReportsEnabled(bool)` (static, default true), cleared by `FApplication::startup()` when
  `PE_BENCH_TABS` or `FRITZING_UNATTENDED` is set -- the list then goes to the debug log instead of a dialog, so
  the library gap stays visible. Interactive behaviour unchanged and re-verified (modal still appears, OK still
  releases it). The bench also calls `dismissStrayModals()` before every timed step and logs
  `MODAL <class> auto-dismissed`, because a mid-walk dialog parks its wait inside the NEXT step's measurement.
  Post-change numbers stand: PCB at zoom 21 repaints in 3-5 ms, 0 starvation gaps, 18/18 suites green.
- **The missing-parts startup dialog itself was a loader bug, now fixed at the source (it was never something an
  end user could act on).** `PaletteModel::loadParts` skips `:/resources/parts` whenever `parts.db` exists, on the
  stated assumption that the database already holds those parts. True for 46 of the 49 application parts shipped in
  the `.qrc`, false for 3 that exist ONLY inside the binary -- `v5NetLabelModuleID`, `NotoSchematicLogoTextModuleID`
  and `NotoBreadboardLogoTextModuleID` (confirmed absent from `parts.db` with sqlite). With a `parts.db` present they
  never reached the reference model, so the Core Parts bin reported "Unable to find 2 part(s)" and blocked the launch.
  `PaletteModel::loadMissingApplicationParts()` now walks `:/resources/parts` and loads only module ids
  `containsModelPart()` does not know, and runs from `FApplication::loadReferenceModel` AFTER `loadFromDB` -- earlier
  placement cannot know what is genuinely missing (initParts runs before the db read), and re-loading a
  db-provided id would hit `loadPart(update=false)`'s duplicate-module-id dialog. `PaletteModel`'s constructors also
  set `m_reportMissingModules = false` (bins are app content: log, do not block), while a user's own document keeps
  its report via the sketch model. Verified live: an interactive launch with no env vars logs the 3 parts loading,
  emits no `unable to find` line, and opens its window with zero modals; the bin-vs-library completeness diff now
  leaves only `__spacer__` and the `generic_*`/`mystery_part_*` ids that `PartFactory::genFZP` synthesises at runtime.
  - **Fix:** labels are painted in **DEVICE space** (`resetTransform()` + `mapFromScene`) at a size supplied by
    the single seam `PESvgEditor::rulerLabelPointSize(qreal zoomScale)`, deliberately independent of zoom, so
    neither legibility nor rasterisation cost can degenerate. Tick marks stay in scene space (cosmetic pens have
    no such cliff). Golden: `test_pesvgeditor::rulerLabelsStayLegibleAndBoundedAtHighZoom` (size contract across
    the whole zoom range + a real widget paint at the zoom that used to hang + an A/B chrome-presence check
    against rulers-off, using a part-sized document). `test_pesvgeditor` is now **54 tests green**.
  - **Diagnostic rig kept (env-gated, inert on a normal launch):** `PE_BENCH_FZP` / `PE_BENCH_TABS` /
    `PE_BENCH_ROUNDS` drive the real `PEMainWindow` tab widget through the real event loop and log `sync` +
    `repaint` per tab plus `GAP <n>ms gui-thread starved` from a 10 ms heartbeat. This exists because the
    offscreen test harness paints the identical scene in single-digit milliseconds and therefore CANNOT see a
    paint-cost freeze; `processEvents()`-based timing measures a pending-socket park, not the UI. See AGENTS.md
    S8 meta-lessons (1)-(5).
  - **Unrelated crash fixed en route (it was corrupting measurements):** `QNetworkReply` is a child of its
    `QNetworkAccessManager`; both `VersionChecker::finished` and `FApplication::gotOrderFab` destroyed the
    manager before the reply, so the reply's own deferred delete hit freed memory
    (`glibc "corrupted size vs. prev_size"`, SIGABRT in `~QNetworkAccessManager`). Delete the reply first, then
    the manager.
  - **Open defect, deliberately NOT fixed here:** the ruler marks/labels are painted in `drawBackground`, i.e.
    UNDER the items, so once artwork covers the viewport edge (measured: zoom >= 6 on a 400x300 document) the
    rulers are invisible. Moving them to `drawForeground` is the fix, but `grab()`/`render()` do not capture
    `drawForeground`, so the headless presence check must move with it. Tracked in AGENTS.md S8 (7).

- **Phase:** **S0 (value layer) + S1 (parser/typed DOM/cascade) + S2 (render-state/paint-server/clip/mask/marker/use) + S3 (localPath) + S4 (scene/hit-test/selection) + S5 (editing primitives) + S6 (handle-keyed undo) DONE and green; S7 keystone (DOM-backed typed nodes) + S7 model (`PEModel`, the headless editor model) DONE and green (76 tests).** The old `PESvgEditor` widget + `PEMainWindow` still drive the frozen self-paint stack; rewiring them onto `PEModel` is the remaining S7 sub-task (see S7-wiring below).
  - **S0** — `src/partseditor/peengine/` holds the typed value layer: `pepaint` (PEColor/PEPaint +
    color/paint/enum parsers), `pelength` (PELength+resolve, PENumberPercentage, parseNumber/NumberList/
    PointList), `petransform2d` (parseTransform). Pure QtCore, headless, golden-tested in
    `tests/auto/test_peengine` (QtTest, `QT += core xml testlib`).
  - **S1** — `pelayoutstate` (the inherited `PELayoutState` + `pePropId` name→id + `resolve`/`resolveAttrs`),
    `penode` (`PENode`/`PEElement`/`PEContainerElement`/`PEGraphicsElement`/`PEGeometryElement`/
    `PETextElement`/`PEPaintElement`, raw-attribute store, `std::vector<unique_ptr<PENode>>` children,
    per-node local `QTransform`), `pedocument` (`PEDocument::load` walks the `QDomDocument` → typed tree,
    merges raw presentation attrs (spec 0) with `style=` declarations (spec 1, 2 if `!important`) so style
    wins, resolves the cascade ONCE per node, and `IdNormalizer::mint` gives every id-less leaf a unique
    stable id).
  - **S2** — `perenderstate` (`PERenderState` composing `parent.current() * local`, pre-multiply, never
    baked; `resolveFill/resolveStroke` → `PEPaintServer`; `markerTransform`; `hasCycleReference`) and the
    `pedocument` second pass that builds an `id→node` map during the walk then resolves every
    `fill/stroke/clip-path/mask/marker url(#id)` to a **node pointer** (so S3/S4 never re-resolve by id) and
    expands `<use href="#id">` by deep-cloning the target's subtree (one level). `test_peengine` is now
    **28 tests green** (`paintServer_fillUrlResolvesToGradient`, `clipMaskMarker_resolveToNodes`,
    `use_deepClonesTarget`, `use_cycleGuardSkipsSelf`).
- **Trap caught in S0 (a non-negotiable to carry forward):** SVG `transform` composes by
  **pre**-multiplication — an earlier command is the *ancestor* frame of a later one. So
  `translate(10,10) scale(2)` maps a point by scaling it first, then translating (map(0,0)=(10,10)).
  A naive `m = m * local` (post-multiply) scales the translate's origin and yields (20,20). The
  golden `transform_composesInOrder` pins the correct (10,10) result; do not "fix" it to 20.
- **S1/S2/S3 traps:** (1) a `QDomDocument::setContent` fixture MUST quote attribute values (`id="r"`, not `id=r`)
  or the root parses with **zero children** (looks like a loader bug — it's a bad fixture). (2) `color` is
  resolved before `fill`/`stroke` so `currentColor` resolves. (3) children are `std::vector`, not `QList`,
  because `QList<unique_ptr>` cannot instantiate a move-only element's copy path. (4) `<use>` expansion is a
  **snapshot clone** — the cloned subtree is not re-walked, so a `use`→`use`→target chain stays bounded.
  (5) `emit` is a Qt keyword macro — a lambda named `emit` fails to compile (renamed `flush` in pgeom.cpp).
- **S3 (localPath per kind) DONE:** `src/partseditor/peengine/pegeom.{h,cpp}`. `localPath(PEGeometryElement,
  QPainterPath&)` dispatches by tag: rect (honours `rx`/`ry`, one defaults to the other), circle/ellipse
  (addEllipse), line (move+line), polyline (open chain), polygon (closes), path (`decodePathD`). `decodePathD`
  reuses the app's `SVGPathLexer/Parser` grammar and folds each command by walking `parser.symStack()` DIRECTLY
  (no `SVGPathRunner` QObject/moc; no `TextMetrics` closure) with `pathCommandArgCount` mirroring the runner's
  arity check. The path command table (`foldCommand`) honours the implicit-repeat run for EVERY command (M/L
  advance the running cursor per pair; H/V loop the run; C/S/Q/T/A loop their coordinate groups against an
  advancing `base`). `arcToCubics` is ported: self-closing arc (start==end) → full disc (4 quadrant cubics),
  near-full arc (chord<rmax AND centre>1.5r from midpoint) → reject the spurious root. `textBounds` gives a
  `<text>` a font-metric box honouring text-anchor. Mutation-tested: rx/ry ignore, self-closing early-return,
  near-full guard removal, and implicit-repeat moveTo-every-pair each fail their golden.
- **S4 (scene + hit-test + selection) DONE:** `src/partseditor/peengine/pescene.{h,cpp}` — `PEScene` OWNS the
  typed tree (`std::unique_ptr<PEElement> m_root`) and turns it into SELECTABLE UNITS. `hitTest(QPointF)` walks
  the tree in DOCUMENT ORDER collecting editable leaves, hit-tests each `sceneHitPath(node)` (the node's
  `localPath()`/`localBounds()` mapped through `composedTransform(node)` — the SAME pre-multiply chain paint
  uses), and returns the **smallest-area** leaf's **node handle** (a live `PEGraphicsElement*`), ties broken by
  document order (later = on top). **No id lookup anywhere** — the handle IS the identity (rewrite 2.6/5.6), so a
  run of identical primitives stays N distinct units. `select(node)`/`selected()`/`clearSelection()` hold the
  handle. `isEditable` gates on `PEGeometryElement`/`PETextElement` (not a paint-server/`defs`/`symbol`/`marker`
  /`clipPath`/`mask`/gradient/pattern/stop/filter container) and honours `pointer-events:none`/`display:none`/
  `visibility:hidden|collapse`. `localHitPath` STROKES the fill geometry by `stroke-width` (SVG initial 1) so a
  zero-area `<line>` is clickable along its length (the legacy "outline unclickable" bug) and unions the text
  font-metric box. `collectEditable` treats a non-selectable container as a HARD BOUNDARY it does not descend
  into (so a `<rect>` inside a `<clipPath>`/`<defs>` is never selectable) and only walks real groupers
  (`g`/`svg`/`switch`/`a`). `test_peengine` is now **42 tests green** (7 S4 goldens). Mutation-tested, each
  golden fails when its behaviour is removed: identity hit-shape (no composed chain) → nested-transform golden
  fails; no-stroke-inflate → hairline golden fails; no visibility/pointer-events guards → hidden golden fails;
  descend-into-defs → defs golden fails; tie-break-earliest (not smallest/on-top) → handle-stability golden fails.
- **S4 meta-lessons:** (1) The scene is **headless pure logic** (no `QGraphicsScene`) like S0–S3; a `QGraphicsItem`
  shell (S7) drives it. (2) Selection returns the **node handle**, never an id — proven by `scene_handleStable…`:
  after a live edit, the selected handle object is unchanged and the on-top unit under a coincident box is the
  *document-order-later* one (`b`), which an id-collision lookup would have wrongly collapsed to `a`. (3) A
  hit shape that is fill-only can never be clicked on a hairline — **stroke the geometry** (`QPainterPathStroker`
  at stroke-width, default 1), exactly as the legacy `hitShape()` did; the composed chain must be applied to the
  STROKED local shape (a nested translate then positions the clickable region). (4) A `<clipPath>`/`<defs>`/
  `<marker>` subtree is a **definition boundary**: collectEditable must STOP there, or its inner `<rect>` becomes
  spuriously selectable (this is what the first `scene_defsAndMarkerNotSelectable` run caught as a real bug).
- **S5 (editing primitives) DONE** — see §4 S5 (move/resize/anchor/layer/text/stroke). `test_peengine` grew to 56.
- **S6 (handle-keyed undo) DONE (this session):** `src/partseditor/peengine/peundo.{h,cpp}` — `PEEngine::PEUndo`, a
  headless `Entry{ Kind ∈ {Move,Resize,Anchor,Stroke,Property,TextContent}; PEGraphicsElement* node; … }` stack with
  `push/undo/redo/clear/canUndo/canRedo/count/pos/dirty`. **The entry stores the live node HANDLE (the same pointer
  `PEScene::hitTest` returns), never an id** — so the legacy `findById(e.id)` collapse onto the first match is
  structurally impossible. `undo()`/`redo()` call `PEUndo::apply(e, forward)` which re-invokes the SAME `PEEdit`
  primitive the forward commit used (`moveBy(node, ±delta)`, `resizeTo(node, currentBounds, from/to)`,
  `editPathAnchor(node, seg, anchor)`, `setStrokeWidth(node, …)`, `setRawAttribute(name, value)`, `setTextContent`).
  A `push` drops the redo tail (`m_stack.resize(m_pos)` then append). Create/Delete are NOT here — they need a
  clone+reinsert and belong to **S8 authoring**. `test_peengine` is now **67 tests green** (11 S6 goldens).
  Mutation-tested: the "ignores the forward flag" mutation on moveBy fails 5 goldens; the stroke-branch mutation fails
  `undo_strokeRestoresWidth`. `undo_noIdCollisionIdenticalNodes` proves two identical rects stay two distinct units.
- **S6 meta-lessons:** (1) Because a Move stores the delta and replays `moveBy(node, -delta)`, a `<path>`'s inverse
  move subtracts the composed translate back to identity — the decoded local shape is UNCHANGED across the cycle
  (the whole S5 path-move contract survives undo). (2) A resize/anchor undo re-derives the CURRENT bounds to scale
  from — it must fit back to the recorded `from`, not replay the raw geometry string.
- **Next:** **S7 — shell wiring**: `PEMainWindow` drives the headless engine (`PEScene` + `PEEdit` + `PEUndo`) instead
  of the old self-paint renderer; a `QGraphicsItem` shell paints the tree; File ▸ Save (raw DOM, no flatten),
  per-tab editor, menus/actions.
- **On completion:** rewrite `docs/design/pe-selfpaint-renderer.md` to point here (it documents the
  stack this replaces); this doc becomes the reference for *all* future parts-editor work.

### 6b. Render-correctness pass on the wired engine (2026-12-15, post-S9 wiring)

Three user-reported defects on the now-wired engine (`PESvgEditor` + `peengine/*`). Two were real and are
fixed and golden-tested in `test_pesvgeditor` (**57 tests green**); the third turned out to be a surfacing
gap, not a broken path. Reproduced against real shipped assets, never a hand-written fixture.

**(1) PCB: drill holes painted over — FIXED (`render_pcbPadHoleStaysSeeThrough`).**
`PELeafItem::paintLeaf` resolved authored visibility as `fillVis = haveOverride || fill.isVisible()`, so on the
PCB tab (where a per-layer recolour override is active) *every* element got a fill — including the ones the
author set to `fill="none"`. A standard Fritzing through-hole pad **is** a `fill="none"` circle with a thick
stroke: an annulus whose empty middle IS the drill hole
(`<circle fill="none" cx="37.5" cy="43" r="27.5" stroke-width="20" id="connector0pin"/>`). Forcing the fill
painted every pad as a solid disc, so nothing showed through the hole. Measured: the drill centre sampled
`#fffdde68` (copper) before the fix, white after. Scope check: **694 of the 1455** shipped pcb svgs use
`fill:none`, and every plated through-hole in the library is drawn that way.
*Contract:* a layer-colour override **recolours the ink that exists; it never decides which ink exists**.
Authored visibility (and a `url(#…)` paint-server reference) is the only thing that gates a fill/stroke.
The existing `fill-rule` handling was already correct and was not the cause — the RJ45 pad-with-hole path
golden kept passing throughout, which is why "the hole is broken" needed the *annulus* fixture to show up.

**(2) Schematic: part lettering MIA — FIXED (`render_schematicLabelPaintsInk`).**
`PEEngine::textBounds` fed the authored size to `QFont::setPointSizeF()`. SVG `font-size` is in the view's own
user units, and schematic views are authored in **millimetres** (`font-size='0.881944'`), so the request was
for a ~1 px face: FreeType fails outright — `render glyph failed err=62`, one per digit — and Qt draws nothing
at all. Quantified with an A/B render of the real resistor schematic (text present vs every `<text>` removed
from a byte-independent copy): **3 differing pixels** on the broken path — i.e. the labels literally were not
there — versus a legible glyph run after the fix and **zero** glyph failures.
*Contract:* one em mapping, used by BOTH the metrics box and the paint (guardrails R5). `textBounds` measures
at a fixed 128× overscale and divides back (exact, DPI-independent, fractional-safe — `QFont::setPixelSize` is
int-only, so the naive route is unavailable); `paintText` paints in **device space** at
`em = textUserFontSize × levelOfDetailFromTransform`, drawing at the mapped **baseline point** (a point draw is
never clipped; `drawText(rect, …)` clips to the rect). Below ~2 device px the run is skipped rather than
handed to the rasteriser as a degenerate request. This is the artwork's own size and must scale with the art —
it is *not* the R1 chrome-label case; R1 still forbids dividing a chrome label size by the zoom.
Also folded in: `textFontFamily` strips CSS quotes and takes the first list entry (`font-family="'Droid Sans'"`
is ordinary in the library, and passing the quotes defeats the font match), raw attribute wins over the frozen
cascade value (so an edit repaints) with the cascade as fallback (so a size declared on an enclosing `<g>`
works), and text with neither fill nor stroke paints nothing instead of invented black.

**(3) "No way to connect the schematic to the PCB" — the path WORKS; it is invisible.**
Verified end to end by `terminal_linkConnectorToViewWritesRectInThatViewsLayer` on the real resistor:
`setConnectors` → `setTerminalEditing(true)` → `terminalHandlePos("connector0")` seeds on the connector's own
`connector0pin` pad → press/move/release writes `<rect id="connector0terminal">` **inside that view's layer
group** (not the svg root) and it reads back where it landed. So the netlist binding the OE offered
(fzp `<p svgId="connectorNpin" terminalId="connectorNterminal" layer="…"/>` + the per-view locator rect) is
intact for both views; anchoring the same connector id in the schematic and on the pcb is the link.
*What is actually missing is the workflow surface, not the engine:*
* handles are hidden by default behind **View ▸ Show Terminal Handles** — no toolbar/mode button, no shortcut,
  no on-canvas hint, and `pesvgeditor.h` still advertises a "File ▸ Terminal Mode" that does not exist;
* nothing reports **per-connector, per-view link state** ("connector0: pcb anchored ✓ / schematic not
  anchored ✗"), so there is no way to see whether the two views are tied together, which is the whole point
  of the operation;
* `PEConnectorsView` (the Connectors tab) drives connector count/type/metadata via `initConnectors`, but does
  not surface or lead the anchoring step.
So the work item is a UX decision (a terminal mode with status, or a Connectors-tab-driven "anchor in each
view" flow), not an engine slice. Do not re-derive this from scratch: the primitives are
`PESvgEditor::{setConnectors,setTerminalEditing,terminalHandlePos,hitTerminalHandle,drawTerminalHandles,
terminalLayerGroup}` + `PETerminal::{setTerminalRect,terminalCenter,terminalIdForConnector}`, all live and
green.

### 6c. The connector LINK layer — schematic↔pcb authoring (2026-12-16, closes §6b's open item)

The called-out gap ("the old parts editor could tie the schematic to the pcb through a pin/hole, and a
from-scratch part has no way to do it") is now implemented as `PELink` (pure) + `PELinkWidget` (thin view),
wired into `PEMainWindow` as the **Links** tab.

**How the link actually works in Fritzing** — this is the thing to understand before changing any of it:
there is no wire object between views. One connector id ties the views together, declared per-connector in
the fzp and realized by a *named graphic* in each view's svg:

```xml
<p layer="breadboard" svgId="connector0pin" legId="connector0leg"/>
<p layer="schematic"  svgId="connector0pin" terminalId="connector0terminal"/>
<p layer="copper0"    svgId="connector0pin"/>
```

* **`svgId`** = the graphic that must exist in that view. Missing ⇒ `PinMissing` (declared and broken).
* **`terminalId`** = the tiny locator rect the user drags. Declared but absent ⇒ `AnchorMissing`.
* **Terminals are a schematic-view concept.** Measured on the shipped library: 1004 of 1283 core schematic
  svgs carry `connectorNterminal`, only 3 of 1455 pcb svgs do, and **no** shipped fzp declares a
  `terminalId` on a copper layer. A dashboard that demanded an anchor in every view would call nearly every
  part in the library broken, so state is driven strictly by *declared vs present*, never by an assumed
  shape. This is pinned by `link_demandsAnchorsOnlyWhereDeclared` and re-verified live: the shipped resistor
  and the RJ45 both read **0 problems**.

**The gap that made this necessary:** `PEMainWindow::connectorCountChanged` clones `<connector>` elements and
rewrites `<p svgId="connectorNpin"/>` — and writes **nothing** into any view svg. Bump a from-scratch part to
8 pins and you get 8 declared, unrealized links: the app believes the part has pins it has never drawn.
`PELink::realizeAll` is the one call that closes that, and the Links tab surfaces it (status-bar message on
count-change → tab → "Create Missing Graphics").

**Design decisions worth keeping:**
* **Never misfile art.** `ensurePin`/`ensureTerminal` write *into the declared layer group*; an unknown
  group is a recorded failure, never an append to the `<svg>` root — root-level art is invisible to the
  layer filter and unresolvable by the app.
* **A created pin is an annulus** (`fill:none` + thick stroke), the library's own through-hole idiom, so the
  middle stays a drill hole. A solid disc has no hole (see `pe-performance-guardrails.md` §6 / §6b).
* **Placement is proportional and deterministic**: radius scales with the view's `viewBox` (a pcb viewBox is
  ~17 units, a breadboard's ~850 — one fixed radius is a dot in one and a blob in the other) and a batch is
  staggered so new pins never pile on one pixel. Two runs on identical input must produce identical bytes,
  or the action is not reproducible; pinned by
  `link_realizeAllPlacesPinsApartAndScalesToTheView`.
* **Bulk authoring writes raw QDom, so it is not yet undoable.** `PESvgEditor::reloadFromDocument()`
  resets the engine's undo stack (there is no reversible op to record — see S8 create/delete). What it must
  never do is come back **clean**: a raw-DOM write never touches the model's dirty flag, so the reload has
  to *set* it, or the Save/Discard prompt won't fire and the user loses every graphic just created. That was
  a real bug in the first draft, caught by `reloadFromDocumentKeepsDirtyAndPicksUpExternalWrites`, and both
  halves of that golden are mutation-tested.
* **Domestic note:** `PELink::viewBox` deliberately parses a *more* permissive separator grammar than
  `TextUtils::extractViewBox` (which splits on `,| ` without skipping empties and so rejects `"0, 0, 10, 20"`).
  All 8,957 shipped svgs are plain space-separated, so the difference is invisible on shipped content but
  not on an imported/hand-authored part. Being strictly more permissive is safe here because the value only
  chooses where a *new* pin lands, and anything unparseable is reported rather than guessed.

**Tests** (`test_pesvgeditor`, 66 total): `link_shippedResistor_isFullyLinked`,
`link_detectsUnrealizedPin`, `link_demandsAnchorsOnlyWhereDeclared`,
`link_ensurePinRealizesTheLinkAndRefusesUnknownLayer`, `link_declareAndClearTerminal`,
`link_viewBoxParsesAndRejectsJunk`, `link_realizeAllClosesTheFromScratchGap`,
`link_realizeAllPlacesPinsApartAndScalesToTheView`,
`reloadFromDocumentKeepsDirtyAndPicksUpExternalWrites`.

**Verified in the running app, not only headless** (`PE_BENCH_FZP`/`PE_BENCH_TABS`, `FRITZING_UNATTENDED`):
the Links tab is tab index 6 of 7; the shipped resistor and the RJ45 both log
`PE link dashboard: 0 unrealized link(s)`; a fixture carrying a declared-but-undrawn `connector2pin` logs
`3 unrealized link(s)`; Links-tab repaint 9–53 ms with no `GAP`/`MODAL` lines.

**Not done at the time of writing (superseded in places by §6d — read that before acting on this list):**
clicking "Create Missing Graphics" was not exercised through real GUI automation (the env-gated bench exits
when it finishes, and a `.fzp` command-line arg opens the main app, not the parts editor) — the button's
handler is the same `realizeAll` + `reloadFromDocument` proven above, but the literal click path is
unverified. `PELinkWidget::connectorSelected` **is now connected** (§6d wired it via
`PESvgEditor::setHighlightedConnector`, which existed but was unreachable). Undo for bulk link creation still
waits on S8; the per-view click-to-place path added in §6d inherits that same limitation.

### 6d. The PER-VIEW linker — interactive, click-for-click (2026-12-16, S10)

§6c shipped a correct link model and a whole-part dashboard, and the user's verdict was honest and right:
*"it's not intuitive to work with. Each page that needs to link (breadboard, schematic, PCB) needs access to
the linker on their tabs — this way the linking is interactive, click for click, similar to the old PE. We can
keep the Links tab as a great verification page."*

That is a real distinction the first cut blurred. **Verification and authoring are different jobs with
different shapes:**

| | Links tab (§6c) | Per-view linker (this section) |
|---|---|---|
| question it answers | "is this part whole?" | "tie THIS pin out, here" |
| scope | the whole part, every view at once | the view on screen |
| authoring | batch `realizeAll()` → pins land on a viewBox centre, you drag them in after | one click puts the pin where the pointer is |
| when you use it | after a connector bump, to audit | while building, one pin at a time |

**The two halves, split deliberately**

* **`PELinkPanel` in a `QDockWidget`** (`pelinkpanel.{h,cpp}`) — the workspace. One panel, retargeted to
  whichever view tab is current (`PEMainWindow::retargetLinkPanel()` from `tabWidget_currentChanged`), so
  breadboard/schematic/PCB all get linking on their own page **without three copies of the state**. A dock
  and not a tab because linking happens *while looking at the canvas you are clicking on* — a tab would hide
  it. Per-row **Place pin here / Anchor to pin**, a per-view **Place All Missing Here**, a per-view
  Terminal Mode box, and a right-click **Clear anchor here** (the old PE's `removeTerminalPoint`).
* **`PELinkChip`** (`pelinkchip.{h,cpp}`) — the notice. One line floated over each view's canvas,
  "3 links need placing — click to fix", hidden at zero so it cannot decay into decoration. Clicking it
  opens the dock. A panel you must know to open is a panel you do not know you need.

**The editor primitive that makes it click-for-click: place mode**

`PESvgEditor::beginPlaceConnector(cid, terminalId)` arms the next canvas click;
`placeConnectorAt(cid, terminalId, scenePoint)` writes the pad **and** the declared anchor at exactly that
point, then `handlePress` disarms before returning. The branch sits **before every hit test** — the user said
"put this pin here", and a shape under the cursor must not steal the click. `Escape` cancels
(`PESvgEditorView::keyPressEvent`), `setDocument` cancels (an armed placement belongs to the document it was
armed on, or a pending click lands a pin in the wrong svg), and the viewport takes a cross cursor so an armed
editor is recognisable from across the room.

This closes the workflow gap §6c could not: batch creation is two jobs (create, then drag in) where the old
PE asked for one.

**Ownership, unchanged on purpose:** the editor writes the view svg; the shell owns `m_fzpDocument`. The click
emits `connectorPlaced(cid, terminalId)` and `PEMainWindow::stampPlacedTerminal` writes
`<p terminalId="…"/>`. Neither reaches into the other's document.

**Two-way selection sync, finally live.** `setHighlightedConnector` / `connectorActivated` /
`setConnectorLabels` all already existed in `PESvgEditor` and were wired to nothing — §6c even documented
`connectorSelected` as needing "a select-by-id entry point PESvgEditor does not have". It had one. Both
directions are connected now: clicking a row rings that connector **in every view** (you ask "show me pin 5"
to see where it sits across views), and grabbing a handle selects the row. **Meta-lesson: before accepting a
documented "blocked, needs an API that does not exist", grep for it.** The gap note was stale within one
session, and the missing entry point was already implemented, tested-adjacent, and simply unconnected.

**Shared decisions, so the two surfaces cannot disagree.** The dock renders `PELink::actionFor(cell)`; it
does not re-derive a row's button from `Cell::state`. `PELink::problemsIn(rows, view)` is per-view (a chip on
the PCB tab reporting the schematic's problems would send the user hunting for a pin that is not on the page).
`PELink::pinRadius(doc)` was factored out of `realizeAll` so a click-placed pin and a batch-placed pin are the
same size in the same view. `realizeAll(..., onlyView)` scopes the batch to one view.

**Tests: 10 new goldens in `test_pesvgeditor` (76 total, all mutation-tested).**
`link_actionForDrivesThePerViewRow`, `link_problemsInCountsOneViewOnly`, `link_pinRadiusScalesWithTheView`,
`link_realizeOnlyViewLeavesTheOthersAlone`, `place_clickWritesPinAndAnchorWherePointed`,
`place_escapeWritesNothing`, `place_refusesViewWithNoLayerGroup`, `place_undeclaredTerminalWritesPinOnly`,
`chip_showsTheCountAndHidesWhenClean`, `panel_listsThisViewsConnectorsAndCountsProblems`.

Five mutants, each killed by exactly the test that should kill it and nothing else: drop the `onlyView`
filter → `link_realizeOnlyViewLeavesTheOthersAlone`; drop the view filter in `problemsIn` →
`link_problemsInCountsOneViewOnly`; never hide the chip → `chip_showsTheCountAndHidesWhenClean`; neuter the
place branch in `handlePress` → `place_clickWritesPinAndAnchorWherePointed`; skip the anchor write →
`place_clickWritesPinAndAnchorWherePointed`.

**Still open (honest):**
1. **Undo.** Bulk `realizeAll` and the new place click both write raw DOM, so neither is reversible;
   `reloadFromDocument` resets history. Reversible create/delete is S8. Until then a user who places 8 pins
   cannot Ctrl+Z them — worth stating out loud rather than leaving to be discovered.
2. **The literal click path** still needs manual GUI QA (no GUI automation here). The handler is
   `placeConnectorAt`, which the goldens drive directly through `handlePress`, but the real dock→canvas
   gesture is unverified by machine.
3. **A stale-panel class of bug is guarded, not structurally impossible**: the dock acts on
   `currentLinkEditor()`, so a future navigation path that forgets `retargetLinkPanel()` would write into the
   view the user left. Every navigation path that exists calls it.
4. **An fzp-only edit has no dirty flag.** `stampPlacedTerminal` relies on the same click having dirtied the
   editor's svg. True for every path that exists; a future fzp-only edit needs its own flag.

4. **An fzp-only edit has no dirty flag.** `stampPlacedTerminal` relies on the same click having dirtied the
   editor's svg. True for every path that exists; a future fzp-only edit needs its own flag.

### 6e. First real drive of the linker — highlight + defaults (2026-12-16, S10b)

The user opened the parts editor and came back with two concrete reports. Both were real, both were small,
and neither was where the symptom pointed.

**"Highlight on canvas does not highlight the connection/shape it's linked to."** It highlighted nothing at
all, in every view, by default. The amber highlight was drawn *inside* `drawTerminalHandles()`, whose first
statement is `if (!m_terminalEditing || !m_scene) return;` — Terminal Mode ships off, so `setHighlightedConnector()`
resolved the connector, set the member, called a function that returned immediately, and drew nothing. Two
fixes:

* `PESvgEditor::drawConnectorHighlight()` is now its own function, called from `drawTerminalHandles()`
  **before** that early return. Terminal Mode is a question about draggable handles; it was never a question
  about whether a selection is visible.
* It rings **the graphic the connector is linked to** — the id the fzp's `<p svgId="…"/>` declares for this
  view, else the `connectorNterminal` locator rect — resolved through
  `PEScene::sceneHitPath(node).boundingRect()` so a pad inside a transformed group rings where it is drawn,
  not where its raw attributes say. Ring = cosmetic amber pen (one device px at any zoom) + a faint wash,
  because a plated through-hole is authored `fill:none` with a thick stroke, and at fit-zoom a bare hairline
  ring is two pixels of amber lost in copper. The box test is `width() > 0 || height() > 0`, never
  `QRectF::isValid()` (that is false for any axis-aligned connector line — the same trap that once blanked
  every horizontal line out of selection).
  *(As first written, "the id the fzp declares" was aspirational: the code derived `connectorNpin` by
  concatenation and so missed two thirds of the pcb library — §6f.)*
* **No ring when the view has no graphic for that connector.** That state is `PELink::PinMissing`; drawing a
  ring at a guessed position would be a lie, and the row already offers "Place pin here".

**A second bug under it:** `updateSelectionVisual()` began with `if (m_selectedId.isEmpty() …) return;`, and
`rebuildScene()` ends in that function — so *every* tab load or finished edit silently discarded the terminal
handles as well as the highlight. Chrome refresh must never sit behind a selection guard.

**"Set those on by default."** The dock now opens shown. `PELinkPanel::dockShownByDefault()` (key
`partsEditorShowConnectorLinker`, default **true**) is the single source of the decision, and a deliberate
hide is remembered — but only when `PEMainWindow::isVisible()`, because `QDockWidget` also fires
`visibilityChanged(false)` when the *main window* is hidden or closed. Persisting that would have written
`false` on every normal shutdown and silently un-done the new default for every later launch.

**Tests: 3 new goldens (79 total, all mutation-tested).**
`highlight_ringsLinkedGraphicWithTerminalModeOff` (drives the default state; asserts a ring enclosing the
linked pad **and** an A/B pixel diff), `highlight_survivesRebuildAndIgnoresMissingPin` (rebuild keeps the
ring; a missing pin gets none), `linkerDock_defaultsToShowAndRemembersAHide` (pins and restores the key).
Mutants: drop the highlight call → geometry assert; create the ring but `setVisible(false)` → **passed** the
geometry check (Qt lists invisible items) and died only on the pixel diff, which is why both halves stay;
**Tests: 3 new goldens (79 total, all mutation-tested).**
`highlight_ringsLinkedGraphicWithTerminalModeOff` (drives the default state; asserts a ring enclosing the
linked pad **and** an A/B pixel diff), `highlight_survivesRebuildAndIgnoresMissingPin` (rebuild keeps the
ring; a missing pin gets none), `linkerDock_defaultsToShowAndRemembersAHide` (pins and restores the key).
Mutants: drop the highlight call → geometry assert; create the ring but `setVisible(false)` → **passed** the
geometry check (Qt lists invisible items) and died only on the pixel diff, which is why both halves stay;
revert the selection guard → the rebuild golden; flip the dock default → the preference golden.

### 6f. A connector graphic's name is not a convention (2026-12-17, S10c)

**"I see the highlight working on the schematic tab. I still dont see it highlighting on the PCB tab."**

Not a paint bug, not a z-order bug, not a zoom bug: a **naming assumption**. The highlight resolved its
target by concatenation — `cid + "pin"`, else `cid + "terminal"` — and never asked the fzp which graphic the
connector actually is in this view.

```
$ grep -rlE "id=['\"]connector0pad" parts/svg/core/pcb | wc -l   →  943
$ grep -rlE "id=['\"]connector0pin" parts/svg/core/pcb | wc -l   →  253   (of 1456 files)
```

So on copper the declaration is usually `connector0pad`, and the code looked for a graphic that does not
exist → no ring. Breadboard and schematic really do use `…pin`, which is why those tabs worked and why this
read as "PCB is broken" rather than "the resolver is broken". The part in the user's session (from
`~/.local/share/Fritzing/Fritzing/debug.txt`) was `sparkfun-connectors-rj45-8-pth-fix2.fzp`:

```xml
<p layer="breadboard" svgId="connector0pin"/>
<p layer="schematic"  svgId="connector0pin" terminalId="connector0terminal"/>
<p layer="copper0"    svgId="connector0pad"/>
<p layer="copper1"    svgId="connector0pad"/>
```

Note the two copper `<p>` sharing ONE svgId for ONE view — per-view resolution has to dedupe, not pick one.

**The contract.** A connector's graphic id is *read*, never derived:

* `PELink::graphicIdsForView(fzpRoot, connectorId, viewXmlName)` — the declared `<p svgId>` values for that
  view, best candidate first (a `<p>` carrying a `terminalId` leads, matching the existing `pForView`
  scoping), deduped. Empty when the connector is not in that view, so a caller refuses instead of guessing.
  Built on `psForView()`, which is `pForView()`'s filter extracted to return the whole ordered set; the
  single-element `pForView()` keeps its exact previous ordering (terminals before others), so nothing that
  already worked changed.
* `PEMainWindow::updateConnectorGraphicIds()` is the only place the fzp is translated into per-view ids, and
  it feeds every view editor — on each `loadViewDocument` and on each dashboard refresh (an fzp-side edit
  such as `connectorCountChanged` stamps new `<p svgId>` values, so the map must follow the fzp).
* `PESvgEditor` stays fzp-agnostic: it receives `setConnectorGraphicIds(cid → svgIds)`. Two private consumers
  only — `connectorGraphicCandidates()` (read: highlight ring, terminal-handle seeding) and
  `authoredGraphicIdFor()` (write: `ensurePin`) — so the ring, the handles and the authoring cannot disagree
  about which graphic represents a connector.
* `cid + "pin"` survives **only** as the last fallback for a from-scratch connector whose `<p>` the shell
  stamped and whose art has never been drawn. It is never the first choice.

**Three symptoms, one assumption.** The same concatenation sat in `connectorGraphicBox()` (no ring on PCB),
in `placeConnectorAt()` / `createPinFor()` (place mode drew `connector0pin` on a part declaring
`connector0pad`, so the panel went on reporting *pin missing* after the user had clicked — authoring that
looked like it worked and fixed nothing), and in `terminalHandlePos()` (Terminal-Mode handles had no seed
position on such a pcb). Grep for the assumption, not the symptom.

**Tests: 3 new goldens (82 total, all mutation-tested).**

* `link_graphicIdsForViewHonoursDeclaredNames` — pure: a fixture fzp with pin/pin/pad/pad declarations
  resolves breadboard→`connector0pin`, schematic→`connector0pin`, pcb→`connector0pad` (the two copper
  declarations collapsing to one entry), and an undeclared connector to empty; plus the shipped RJ45's copper
  must not resolve to the `pin` spelling.
* `highlight_ringsTheLinkedGraphicInEveryView` — the user's sentence as a machine check. Runs **both naming
  families** (resistor = pin-named copper, RJ45 = pad-named copper) across all three linkable views through
  the app's real load shape (`loadViewTheAppsWay`: declared layers → `setDocument` → connector ids → declared
  graphic ids), asserting for each a ring that encloses the *declared* graphic's own box.
* `place_createsTheGraphicTheFzpDeclares` — strip the declared pad from the shipped RJ45 pcb, place at a
  point, and require the created element to carry the DECLARED id and not a stray `connector0pin`.

Mutants, each killed by its own test: ignore the declared map in the highlight → `pad-named copper / pcbView:
highlighting connector0 drew no ring around 'connector0pad'`; ignore it in `placeConnectorAt` → only the
place golden; make `graphicIdsForView` return empty → all three. Restored after each, verified by grepping for
the mutant marker **after** the restore (see AGENTS S10c on a `cd` leak that silently defeated a restore).

**Live verification (the part the user was actually looking at).** Same fix, same screen, using the
env-gated A/B shot pair added to the tab bench (`PE_BENCH_HIGHLIGHT=1 PE_BENCH_SHOTS=<dir>`, documented in
`docs/design/pe-performance-guardrails.md`): each view tab is grabbed with the highlight OFF and ON, and the
pair is diffed, so the changed pixels can only be the ring.

| tab | changed px **before** the fix | **after** the fix |
|---|---|---|
| Breadboard | 674 (140 amber) | 674 (140) |
| Schematic | 1421 (325) | 1421 (325) |
| **PCB** | **0 — nothing was drawn** | **1100 (352 amber)** |
| Icon | 0 | 0 (correct: this view carries no connectors) |

The "before" column is the bug report itself: breadboard and schematic ringed, PCB drew nothing. Diff, do not
count amber in a single shot — pcb copper is recoloured to `#fdde68`/`#f9a435` and authored `#f7bd13`, all
within a few channel units of the ring's `#ffc400`, so a colour match there is a coin toss.



## 6g. S11 — undoable link authoring (2026-12-18)

Closes §6.0 open item 1. The linker is the authoring surface that writes the **raw DOM** instead of going
through `PEEdit`: `PELink::ensurePin` / `ensureTerminal` and their callers (`PESvgEditor::placeConnectorAt`,
`PEMainWindow::placeConnectorHere`, `PEMainWindow::realizeMissingLinks`) upsert `<circle>` / `<line>` / `<rect>`
elements into a view's layer group, then refresh the typed tree.

**Two halves, both required.** `PESvgEditor::reloadFromDocument()` called `m_model.load(document())`, and
`load()` **clears the stack** — so the first change was the non-clearing `reload()`. That alone would only have
made Ctrl+Z jump to the previous *typed* edit rather than the previous *placement*: nothing had ever recorded
the write. **The record is the feature**; the reload was the trap that hid its absence.

**The record: `PEDomChange`** (declared in `peundo.h` beside the typed `Entry`, implemented beside `PEUndo`):
before/after snapshots of the graphic plus `beforeParentId` / `afterParentId` and `beforeIndex` / `afterIndex`;
`settle()` closes it; `changed()` answers "is there anything here to remember". One
`Entry::Kind::Authoring` holds a **list**, because the unit of undo is the user's action and not the element: a
place click creates the pin *and* the declared locator, and `realizeAll()` is one action per view. Undo replays
the list in reverse, redo forward, restoring by **id** — reusing the recorded node where it is still the live
element with that id (the common case: only an attribute changed) and re-attaching the snapshot otherwise, into
the current tree by the recorded parent id so a reload that rebuilt every node cannot strand it.

**Why not `Kind::Create`, the shape §6.0 scoped.** `ensurePin` / `ensureTerminal` are **upserts**: the same
click creates a graphic or moves one that exists. A create-recorded undo **deletes a pad the user only moved**.
The snapshot describes what was there before the click, so both branches undo correctly — which also covers "the
user moved a pad that has no anchor" (a reposition, nothing created) and "the user moved a graphic the engine
cannot move" (an art change with nothing to record).

**`settled` is load-bearing.** `before.isNull()` cannot mean both "there was nothing here" and "the snapshot was
never finished": the first is a creation, the second must make the record **inert**, or cancelling a
half-finished authoring step would delete the graphic the next time Ctrl+Z was pressed.

**Cancel reuses undo's primitive.** `restoreDomChange()` is exported from the engine and the terminal drag's
release-on-its-own-start-point calls it instead of writing coordinates again. Two measured reasons: rewriting a
`<line>`'s `x1`/`x2` as `oldX + (newX - startX)` does not reproduce the original bytes when the author shipped
the endpoints in the other order; and a schematic pin's locator is a `<rect>` **with no coordinates of its own**
(it is positioned by its parent group's transform), so rewriting it lands in the wrong place while looking like
it worked. A cancelled drag must be undone exactly, not re-derived.

**A reload frees the typed tree, so typed entries are re-pointed rather than trusted.** `reloadFromDocument()`
ends in `PEUndo::repointHandles()`: every entry is re-resolved by id, **including entries a previous reload made
inert** — undo of a delete brings a graphic back, and a typed edit recorded after it must be replayable. An
entry whose id no longer resolves becomes inert (`e.node = nullptr`; the typed `case`s all guard on it) instead
of pointing at freed memory. Selection survives the same way, because `reload()` re-resolves it by id.

**UI wiring.** `undo()` / `redo()` now emit `linkStateChanged()` and `dirtyChanged()`. After an undo the chip,
the dock and the Links dashboard re-read the fzp + DOM and the row flips back to *Pin missing* without a tab
switch; the dirty flag tracks the document instead of the last raw write. `PEModel::recordAuthoring()` dirties
only on a change that was actually recorded, so a no-op click does not make a clean part unsaved.


**No-op is not "record nothing".** A drag that ends where it began must also **roll its live writes back**.
Recording nothing while leaving the anchor at the furthest point the mouse reached is exactly the reported bug
shape: the document claims clean and the art is somewhere else.

**Goldens.** Engine (`test_peengine`, +8): `domchange_snapshotSettleChangedMatrix`,
`domAuthoring_createUndoRemovesRedoReinserts`, `domAuthoring_repositionUndoRestoresOldBox`,
`domAuthoring_reparentUndoMovesBackToOldGroup`, `domAuthoring_batchIsOneStepAndRedoRestoresOrder`,
`domAuthoring_noOpPushesNothingAndKeepsSelection`, `domAuthoring_reloadsRepointEarlierTypedEditsById`,
`domAuthoring_untouchedEntrySurvivesReload`. Editor (`test_pesvgeditor`, +10):
`place_undoRemovesBothTheCreatedPadAndAnchor`, `place_undoOfARepositionedPadRestoresItsOldSpot`,
`place_writesTheAnchorAndLeavesArtItCannotMove`, `place_noOpClickPushesNothingAndStaysClean`,
`place_terminalDragIsUndoableAsOneStep`, `place_terminalDragBackToItsStartPushesNothing`,
`clearTerminalFor_undoRestoresTheAnchorLocator`, `realizeAll_batchUndoRestoresTheWholeView`,
`realizeAll_recordsLandOnlyInTheViewTheyDescribe` (two live editors: undoing the schematic tab must leave the
pcb tab's bytes alone, and vice versa), and `undoRedo_announcesHistoryEnablement` (the shell is told the
history changed, and the flags it reads back are the new ones). The two
`undoCount()` probes exist because `canUndo()` stays true once anything has ever been committed — "this action
consumed no undo step" needs the count, and `PESvgEditor` had to expose one to be testable at all.

**Mutation results.** M2 `restoreDomChange` uses `afterParentId` in both directions → killed by
`domAuthoring_reparentUndoMovesBackToOldGroup`. M3 `PEDomChange::changed()` returns true whenever settled →
killed by `domchange_snapshotSettleChangedMatrix` + `domAuthoring_noOpPushesNothingAndKeepsSelection`. M4 skip
the cancel rollback in `handleRelease` → killed by `place_terminalDragBackToItsStartPushesNothing`, which
compares the markup byte-for-byte. M5 `repointHandles` keeps an existing non-null node instead of re-resolving →
killed by `domAuthoring_reloadsRepointEarlierTypedEditsById`. M6 `realizeAll` files every pin record under one
hard-coded view instead of `cell.view` -> killed by `realizeAll_recordsLandOnlyInTheViewTheyDescribe`. M7 drop
`syncSelection()` from `PESvgEditor::undo()` (the announcement the Edit menu listens for comes out of it) ->
killed by `undoRedo_announcesHistoryEnablement`. **M1 survived, and that is recorded rather than
hidden:** unwinding the batch forward instead of in reverse is not observable, because every record restores a
*distinct* id and the linker never produces two records touching one element. The same fact bounds the design:
**slot fidelity is exact for a single-record batch and only approximate for a batch that re-orders several
siblings of one group**, each graphic returning to the index it recorded against the pre-batch tree. The linker
creates or repositions in place, so that is unreachable today; a batch that genuinely re-orders siblings needs a
whole-sibling-list snapshot, not a stack of index restores.

**Meta-lessons.**
1. **The shape written in the TODO was wrong, and the golden caught it before a user could.** §6.0 said "push
   one `Create` per element actually created"; the first draft of the golden — place, then place again elsewhere,
   then undo twice — showed what that means: the second undo deletes the pad the user only moved.
   Upsert + undo ⇒ snapshot.
2. **Shipped library data broke two assumptions.** A schematic connector's pin is a `<line>` (it has `x1/y1`, no
   `cx`): an anchor centred on `cx` passed on a breadboard fixture and failed on the real resistor schematic.
   And the locator the fzp declares for it is an **invisible** `<rect>` positioned by a group transform. Same
   lesson as §6c/§6e — reproduce against the part, not the fixture.
3. **`ensurePin` must not move art it cannot move.** The batch action feeds the same upsert, so "nudge the
   existing graphic to the click" would have dragged every already-realized pad to a viewBox centre. An
   un-movable graphic is left exactly where it is and the caller says *art changed, nothing to record*.
4. **Two-sided state needs two fields.** `settle()` overwrote the single `parentId` with the after-group, so
   undoing a re-parent re-attached the node where it already was — a silent no-op. Three tests failed in three
   different ways before it was visible, one of them a wrong assertion in my own batch golden, which had been
   green for exactly that reason.
5. **`PESvgEditor::undo()` is `void`.** Assert the effects (history, markup, selection, dirty), not a return
   value — a `QCOMPARE(editor.undo(), true)` golden is a compile error.
6. **Qt6 `QDomElement` has no `toString()`** (only `QDomDocument` does); subtree comparison goes through
   `QDomNode::save()` into a `QTextStream`, in the engine and in the suite (`markupOf()`).
7. **A stale build directory invents failures.** One directory reported `test_svg` failing to link
   `SvgFileSplitter::separateByLayer` while two others built it clean — and `test_svg` includes nothing this
   slice touched. Fresh dir + fresh qmake before believing a red.
8. **A fix I wrote and then deleted: check WHICH call site carries the guarantee.** `undo()` / `redo()` looked
   as though they never emitted `undoRedoChanged()`, which is what the Edit menu (`PEMainWindow` connects it to
   `updateEditActions()`) and the standalone tool listen to for enablement, and the AGENTS history says that
   binding was once genuinely dead. So I added the emit plus a golden -- and the golden **survived** deleting my
   emit, because `undo()` calls `syncSelection()`, which emits it unconditionally. The redundancy was harmless,
   but a change that cannot be falsified is not a change: it came out, and the golden was rewritten to pin the
   observable contract (after undo/redo the shell is told, and the flags it reads back are the new ones), which
   M7 kills. A stale menu needs three things -- a signal, a call site that emits it, and a listener; verify all
   three before adding a fourth.


**Honest gaps.** History is **per view tab**: `realizeAll()` is one Ctrl+Z *per affected view*, not one step for
the whole batch across views — each editor owns its stack, which is what each tab's Undo means. The `.fzp` side
still has no dirty flag of its own (§6.0 item 4), so a metadata-only link edit does not prompt on close. And the
dock→canvas gesture is exercised in goldens through `handlePress` rather than a real mouse (§6.0 item 3).


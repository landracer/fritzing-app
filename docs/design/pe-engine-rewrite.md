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
  - **S7-wiring (TODO):** make the `PESvgEditor` widget (`pesvgeditor.{h,cpp}`) drive a
    `PEModel` instead of the old `PEItemPlan`/`PESelfPaintItem`/`PEPrimGeom` render+hit path,
    and repoint `PEMainWindow`/`pemainwindow` to it. Keep the public API stable so the shells
    are unchanged; port the remaining `test_pesvgeditor` behavior goldens.

- **S8 — authoring** (the full-parity gap list): create new part from blank (the old
  `createFakeModelPart` → now our own blank doc builder), create `<text>`/`<path>`, the
  `connectors` layer + per-view terminal-point injection (`addConnectorsIfNeeded` → typed-node
  builders), import svg/raster, library browser, new-variant, save-to-dest, mismatch-validation,
  font-fix dialog. All already-existed-as-DOM (audit §3) — port them, not resurrect ItemBase.
- **S9 — delete the old stack.** Remove `peselfpaintitem.*`, `peitemplan.*`, `peprimitivegeom.*`,
  `petransform.*`, `pepath.*` (path decode is now in the engine) — `git rm`, update `pri`, update
  this doc's §1 to past tense, append the outcome to `docs/internal/panelizer-progress.md`.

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

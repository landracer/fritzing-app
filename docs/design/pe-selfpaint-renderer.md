# Parts Editor — self-paint renderer (the real sole-renderer landing)

> **⛔ SUPERSEDED — being rewritten. This document describes the stack being REPLACED.** The self-paint
> renderer (`peselfpaintitem`/`peitemplan`/`peprimitivegeom`/`petransform`/`pepath`) is structurally
> broken (attribute-only style, flatten-to-absolute, `findById`-collision on id-less runs) — that is the
> root cause the rewrite addresses. **Read `docs/design/pe-engine-rewrite.md` (the live plan) instead.**
> Everything below is **historical** — it is the best record of *why* the old stack fails (and thus the
> requirements the rewrite must satisfy), not a task list. Do not patch the code it describes.

> **Read me.** How the PCB double-draw was actually fixed. A–E are **landed** (A render, B rewiring, C
> hit-test/move/undo, D selection chrome + path node-edit, E dead-code sweep deleting the legacy cluster). No new
> libs, no greenfield — QtSvg-item isolation is impossible, so the editor self-paints.

## 1. Root cause (proven, not theorised)

`PESvgEditor` rendered each graphic as its own `QGraphicsSvgItem` + `setElementId(id)`. Qt's
`QSvgRenderer::render(painter, elementId)` does **not** isolate that element — it repaints the **whole
document** clipped to the element's bbox (verified: rendering element `A` also painted sibling `B`). So a
whole-group item + a leaf inside that group always double-paint. `PEItemPlan`'s itemization is *correct as a
decision* (descend-or-whole, no id twice) but it fed a renderer that cannot honor "draw only this subtree."
The rest of Fritzing avoids this by **self-painting**: `PETransform::shapeFromElement()` decodes an element to
a `QPainterPath`; fill/stroke only that path. No clip bug, and no `<path>`/`<text>` ceiling.

## 2. What was built (Slice A + B — landed)

`src/partseditor/peselfpaintitem.{h,cpp}` — a `QGraphicsObject` that:
- decodes the primitive(s) it **owns** (one editable leaf, or every descendant of an opaque group) into
  `QPainterPath`s via `PETransform::shapeFromElement`;
- `paint()` fills/strokes **only** those, each with its own fill/stroke/stroke-width/fill-rule;
- `boundingRect()` = union bbox (+ half the widest stroke) — exact path hit-testing;
- `setElement(element)` binds the unit; **item transform is always identity** (see §3).

`PESvgEditor::rebuildScene()` now: `PEItemPlan::plan(root, visibleLayers)` → per planned unit `findById` +
`PETransform::flatten(el)` → ONE `PESelfPaintItem` (editable leaf carries `data(0)=id` + selectable; opaque
group paints whole subtree, not selectable). Deleted: `QSvgRenderer`, `QGraphicsSvgItem`, `setElementId`,
`applyDocToRenderer`, `m_renderer`, `m_itemBasePos`. Move = `setPos(sceneDelta)` preview + `moveBy` commit +
rebuild; undo/redo replay the id-keyed delta and rebuild.

## 2b. Hit-test — smallest-area, on PESelfPaintItem (Slice C)

`PESelfPaintItem::hitTestId(scene, point)` (public static) is the selection resolver `PESvgEditor::handlePress`
calls: among every item carrying an id under `data(0)` whose `boundingRect()` contains the point (mapped via
`mapFromScene` — identity transform, so exact), it returns the id of the **smallest-area** one. A pad drawn over
a bigger mounting-hole box / layer background therefore selects the *pad*, not the layer. Opaque groups and the
selection outline carry no `data(0)` → never selected. It lives on the item (not `PESvgEditor`) so it is
golden-tested headlessly against a scene of `PESelfPaintItem`s, and reused verbatim by the editor.

## 3. Transform model — flatten-at-load (the chosen contract)

Chosen over carrying per-item ancestor transforms (which I twice double-applied while prototyping). Every
planned element is flattened (`PETransform::flatten`, idempotent) before binding: its inherited ancestor+own
`transform` is baked into absolute geometry attrs and the `transform` attribute is dropped. So items are at
identity, decoded paths are already absolute == scene coords, and a scene-space drag delta maps straight onto
the raw attrs. **Colour is NOT baked in** — the view/layer display colour is applied as a paint-time transform
(`PESelfPaintItem::setDisplayColor`, computed per enclosing canonical layer in `rebuildScene`), so Save stays
a lossless raw-source-of-truth round-trip (§8). `flatten` is idempotent (already-absolute attrs → no-op on
re-flatten), which is what makes a move→commit→rebuild→undo cycle lossless.

### 3b. PEItemPlan: top-level editable leaves (Slice C root-cause fix)

Slice C's flat-pad interaction test (`<svg><circle id='pad'/></svg>` — a primitive that is a DIRECT child of
`<svg>`) exposed a real `PEItemPlan::plan` defect: the old top loop descended INTO groups but never emitted a
top-level leaf, so any primitive directly under `<svg>` (a flat part) was silently un-selectable. Fix: the
top level now applies the same rule set to each root child (emit editable leaf / emit whole opaque group /
descend into a group-with-editables), keeping the `visibleLayers` filter for top-level layer groups. `walk()`
handles nested levels identically.

## 4. Selection chrome — marquee + grips + path node edit (Slice D, landed)

Selecting a graphic draws a dashed, **cosmetic** (zoom-independent) marquee of the element's absolute bounds,
plus **handles**:
- A **`<rect>`** (the only kind that stores a box) gets the 8 grips (4 corners + 4 edge midpoints). Grabbing one
  and dragging sets the grabbed edge(s) by the drag delta; on release `PEPrimGeom::resizeRect(el, toBox)` commits.
- A **`<path>`** has its decoded segment **anchors** rendered as draggable node grips; grabbing node `i` and
  dragging calls `PEPrimGeom::editPathAnchor(el, i, scenePoint)` (rewrites that segment's anchor, preserving the
  source's abs/rel convention). So a `<path>` is edited by its **nodes**, not a bbox — its geometry attrs are a
  `d`, not a box.
- Other primitives (circle/line/…) store a position, not a size: they have **no** resize affordance; they move by
  body-drag (`moveBy`).

All chrome is drawn in absolute scene coords (elements are flattened to absolute), zoom-independent by dividing
the on-screen grip size by `m_view->transform().m11()`. Grip hit-test = nearest center within half a grip; node
hit-test = nearest anchor within tolerance. `PESvgEditor::handlePress` gives a grabbed grip/node of the *current*
selection priority over re-hitting the body. Undo is a tagged `UndoEntry` (Move: delta; Resize: from→to box;
Anchor: segmentIndex + from→to anchor), so each kind replays/reverses exactly.

The enabling root-cause fix: `PEItemPlan::isEditableGraphic` previously required `localBounds(el).isValid()`, but
`localBounds` is deferred (empty) for `<path>` — so a path was **never selectable/movable**. Fixed: a `<path>` is
editable iff its anchors decode (`!pathAnchors(el).isEmpty()`), so paths are now first-class selectable/editable.
The 4 pure `geom_*` path-anchor tests + 2 controller `chrome_*` tests (rect grip round-trip, path node-edit
round-trip, both undo-tested) prove it.

## 5. Status after Slice E (dead-code sweep — done)

The legacy QtSvg-isolation cluster (`PEGraphicsItem`/`PESvgView`/`PEToolView`/`PEDocument`/`PEElement`/`PEPrimitive`/
`PEConnector`/`PEBlankPart`/`PESvgImport`) is deleted; `pri/partseditor.pri` carries only live units. Remaining
non-code gap: true mouse-click QA on the GUI still needs a human (the logic behind it is golden-tested headlessly).

## 6. Risks / deferred (honest)
- ~~`<text>` self-paint deferred~~ **LANDED**: `shapeFromElement` has no `QPainterPath` for `<text>`, so
  `PESelfPaintItem` keeps a path-less `Sub` per `<text>` and renders it via `paintText` (baseline `drawText`,
  honouring `text-anchor` middle/end by measured advance, `font-size`, `font-family`, `fill` default black);
  `boundingRect` unions `textBoundsFor` so a text-only unit repaints. Golden: `app_loadDefaultPart_allViewsRenderArt`
  (schematic pin labels `1`/`2` must draw).
- Paint fidelity (linecap/dash/opacity): current paint is fill/stroke/width only (what parts use); extend later.
- A `<path>` body-drag (translate the whole path) is still a no-op (`moveBy` Path → false); paths are moved by
  dragging their **node grips** one at a time, which is the intended node-editing model for this surface.

## 7. Definition of done
PCB/schematic render with **no double**; pads individually selectable & movable; undo works; `PESvgEditor` no
longer uses QtSvg item isolation (done). The whole-group-repaints-leaf bug class cannot recur (done by §3).
Selection chrome (marquee + 8 grips for rect + path node grips) with move/resize/node-edit + undo is landed (§4).
**Slice E (done):** the entire legacy QtSvg-isolation cluster is deleted — `PEGraphicsItem`/`PESvgView`/`PEToolView`/
`PEDocument`/`PEElement`/`PEPrimitive`/`PEConnector`/`PEBlankPart`/`PESvgImport` and their `test_pedocument` suite
(live `PEPath` goldens ported into `test_pesvgeditor`). So DO NOT reintroduce `ItemBase`/`SketchWidget`/`ModelPart`
or the old `PEElement`/`PEGraphicsItem` double-render — the self-paint item decodes via `PETransform::shapeFromElement`
alone; `PEPath` (live) supplies path decode/round-trip.

## 8. Render-fidelity invariants (THE MULTI-WEEK SAGA — DO NOT REGRESS)

These fixes cost weeks and are **the reason the old parts manager was retired**. Each is pinned by a named
golden in `test_pesvgeditor`; if one breaks, its golden breaks — **do not delete or weaken a golden to go
green, and do not "simplify" the renderer path it protects.** Root-cause each failure against the EXACT part
the reporter is looking at (see the reproduce-the-real-file rule below).

**8.1 The PCB "lightning bolt" = TWO bugs in `PEPathShapeAdapter::onCommand` (`petransform.cpp`), NOT `rx`/`ry`,
NOT a fill rule.** The RJ45 Jack PCB tab (`sparkfun-connectors-rj45-8-pth`, image
`sparkfun-connectors_rj45-8_pcb_fix_bottom.svg`) drew a solid copper-yellow quad at the footprint's top-left.
That quad is the id-less copper **pad-with-drill-hole** path: an outer square drawn as a relative-moveto
implicit-lineto chain (`m2.33,2.81 1.88,0 0,1.88 -1.88,0 0,-1.88z`) plus a round hole drawn as two half-circle
elliptical arcs (`M2.78,3.75 a.5,.5 0 1 0 1,0 a.5,.5 0 1 0 -1,0z`). Two decoder bugs corrupted it:
- **SVG implicit-repeat was not handled for `M`/`L`.** `SVGPathRunner` folds a command *plus all its implicit
  repeats* into ONE `commandSignal` (the square arrives as `command='m' relative=true` with 10 args). Per SVG,
  after a moveto the first pair is the start and every later pair is an implicit **lineto relative to the
  running pen**. The decoder treated every pair after the first as another `moveTo` and never advanced the
  cursor → the whole square was dropped. Curve branches (`C/S/Q/T`) had the mirror bug (each repeated group
  reused one stale `const QPointF c` base). **Fix:** first pair `moveTo`, rest `lineTo`, advancing the working
  cursor each pair; curve cases carry a `base` that advances to each new anchor.
- **`A`/`a` (elliptical arc) had NO `case`** — the runner emits `'A'` (svgpathrunner.cpp:92) and the switch
  silently no-op'd, **dropping the drill hole**. With the hole gone, the outer square's **non-zero fill** filled
  the whole box → the bolt. **Fix:** `arcToCubics` (SVG 1.1 F.6 endpoint→centre conversion, split into ≤90°
  cubics, tangent handles per Qt's `arcTo`).
- **The two are coupled:** fix only the moveto and you still get a solid square (the hole is what cancels the
  square's winding). `fillRuleOf` already defaulted correctly (WindingFill) — never a fill-rule bug.
- Golden: **`geom_relativePathWithArcDecodes`** (exact `d`; asserts the outer-square bbox + arc→curve elements +
  rendered white-in-the-hole / copper-in-the-body). A separate latent rect bug (`shapeFromElement` ignored
  `<rect rx/ry>` → hard-cornered pad) was ALSO fixed (`addRoundedRect` when `rx||ry`, matching
  `SvgFileSplitter`) — golden **`geom_roundedRectHonoursRxRy`**, but that was NOT the bolt.

**8.2 Blank Schematic / Icon = the render path, in three independent places (all must hold or ink stays zero).**
- `PEItemPlan::Planned` carries a direct `QDomElement el`; `rebuildScene` paints `p.el` and NEVER re-resolves a
  synthetic (id-less) unit by id. Id-less siblings once shared one synthetic id, so `findById` collapsed a run
  (e.g. the schematic resistor's 9 id-less body `<line>`s) onto the first → tab showed only 2 pins.
- `styleOf`/`paintOne` resolve fill/stroke/stroke-width by walking ancestors AND by lifting the CSS `style=`
  attribute (many library svgs author colour only in `style=`); a raw-DOM renderer that reads attributes only
  blanks every style-authored part. Falls back to SVG **initial values** (fill=black, stroke=none, sw=1), not
  empty, so a shape declaring neither still draws.
- The layer filter hides ONLY a group whose id is a KNOWN canonical layer that isn't declared for this view;
  an unrecognised group id (Inkscape `g20`/`Layer_1`, or icon art sitting directly under `<svg>`) is never hidden.

**8.3 PCB see-saw (fix one tab, break another) — the two rules that satisfy all four tabs at once.**
- **A canonical layer group is a hard boundary that is DESCENDED into even when nested** (`copper0`→`copper1`):
  each pad becomes its own unit and `enclosingLayerId(el, m_visibleLayers)` keys the display colour off the
  **innermost** layer the pad truly lives in, keyed by the *view's declared layer set* (mirrors
  `ItemBase::setUpImage`, which recolours by the layer being drawn, never an outer ancestor). Painting a layer
  group "whole" both bled its bbox (artifact) and mis-resolved copper1 pads to copper0/silkscreen colour.
- Colour is a **paint transform** (`setDisplayColor`), never written to the DOM → lossless Save.

**8.4 Reproduce the REAL file; do not trust a single number.** Every one of these was first "fixed" against the
wrong part or a lying metric. Discipline, now codified:
- **Map title → fzp → `<layers image>` → svg and render THAT file**, not a plausible neighbour (`RJ45-TRXCOM`
  ≠ "RJ45 Jack"; testing the flat one hid the nested-copper bug).
- **Dump the path signal stream** (`command`,`relative`,`args`) **and** the decoded `QPainterPath` elements —
  the bolt was obvious once the 10-arg `m` and the missing arcs were visible.
- **A dark-pixel count lies two ways:** the dark theme canvas saturates a blank scene, and recoloured copper
  `#fdde68`/`#f7bd13` is LIGHT (qGray>128) so a drawn PCB rates "blank." The honest check renders the SCENE on
  WHITE and counts **dark OR non-neutral colour**, or counts the white background inside a known hole.
- **After any shared-renderer change, re-RENDER ALL FOUR TABS as images before shipping.**
- Test-scale is load-bearing: a sub-pixel rounded arc / thin arc edge is unresolvable at 1:1 — render zoomed.

`test_pesvgeditor` is now **97 green (now 101 after §8.6)** and is the regression fence for all of the above. Treat a green suite as
necessary but not sufficient — the four-tab image re-render is the final gate for the render path.

**8.5 The "pac-man" icon disc + blank breadboard = arc endpoints that coincide (or nearly do).**
The DB25M part's Icon tab showed pins as **pac-man** glyphs (a coloured disc with a wedge knocked out) and its
Breadboard tab was blank. Both were the SAME class: the geometry is drawn with elliptical **arcs whose endpoints
coincide (icon disc) or nearly coincide (breadboard body)**, and `arcToCubics` mishandled both:
- **Icon (exact `start == end`).** A gem/pin disc is authored as one self-closing arc (`a r,r 0 1 1 0,0`, the
  endpoint lands back on the start). SVG 1.1 **F.6.5.6**: equal arc endpoints are a FULL ELLIPSE, not a
  zero-length no-op. The old code did `if (start == end) return;` and DROPPED the disc, so the base circle under
  the four coloured facet wedges vanished → the bare wedges floated alone → "pac-man." **Fix:** when
  `start == end`, draw the full ellipse centred on `start` as four exact quadrant cubics (`k = 4/3·tan(π/8)`).
- **Breadboard (near-full, `chord << r`).** The body is `a 7517,7517 0 1 1 -0.02,-17.72` — start and end differ
  by a hair. Raw F.6.5.3 is **ill-conditioned as the chord →0**: the centre's sqrt numerator and denominator both
  →0 and their ratio is noise, so the centre resolved to **x = -5.6e7** (off-canvas → blank tab). **Fix:** for a
  near-full arc, if the resolved centre is absurdly far (>1.5r) from the endpoint midpoint — clearly the spurious
  root of the degenerate quadratic — fall back to the midpoint, the only centre consistent with a near-full circle.
- **Proof, not guesswork:** a headless probe fed the RAW view bytes both to the app's `QSvgRenderer` and to the
  PE planner+flatten+paint path, rastered both, and diffed. `QSvgRenderer` painted the near-full arc's disk at
  x≈111000; the raw-F.6 (and the buggy PE) put it at x=-5.6e7 — Qt is robust here, the raw formula is not. That
  is why the guard rejects the far root rather than trusting the ratio.
- **The `start==end` early-out is NOT the same as `chord < rmax`.** A near-full arc has start ≠ end, so it never
  touches the full-ellipse branch; it needs the far-root rejection in the general path. Golden for each:
  **`geom_fullCircleArcIsDiscNotPacMan`** (self-closing arc → full disc bbox) and
  **`geom_nearFullCircleArcStaysAtEndpoints`** (tiny-chord arc → stays near its endpoints, not ±millions). Both
  were mutation-tested: restoring `if (start==end) return;` fails the first; disabling the `chord < rmax` guard
  fails the second.

**8.6 "Only half the icon SVG shows" = H/V implicit-repeat RUNS were truncated (the real icon-tab cause).**
The user's repeated report was the ICON tab rendering only half its art, exactly the class the PCB tab once had.
Root cause — NOT a planner/filter/colour bug and NOT an arc: **`PEPathShapeAdapter::onCommand` handled `H`/`V`
with a single value.** SVG lets ONE `H`/`V` command carry an implicit-repeat RUN of coordinates ("`H4.581 12 20`"
= three horizontal line-tos; each advances only x). The decoder read `args.value(0)` once and DROPPED every value
after the first, so any path whose outline chains `H`/`V` runs (nearly every icon/breadboard shape uses absolute
`H`/`V` heavily) rendered with half its outline missing. `V`/`H` are everywhere in real library art — this is why
the same bug class reappeared on the icon tab after the tab's art was authored differently than the PCB's.
- **The authoring path had the mirror bug:** `PEPathSegment::anchor()` had `if (args.count() >= 2) {… pair …}`
  checked BEFORE its `H`/`V` single-coord branches, so an `H`/`V` segment never matched those branches and fell
  through to the pair branch (mis-resolving the single value). A node-edit grip would snap to garbage.
- **Systemic lesson (the real one):** the PE path decoder is a *re-implementation* of SVG path semantics and drifted
  on the **implicit-repeat continuation** for `H`/`V` (the `S`/`T`/`A` cases and the M/L run were already handled
  and correct; H/V were not). The app's own flattener sidesteps it by *preprocessing H/V away*, so the shared
  "guts" the PE was supposed to mirror actually normalises H/V to L at load — the PE must honour the full run.
  **Rule: any per-command decode must loop the whole implicit-repeat run and advance the running cursor per group,
  for EVERY command, not just M/L.** `m_lastCurve` is set to `'L'` after an M/L/H/V run so a following `S`/`T`
  reflects a line (== current point) rather than a stale curve control.
- **Goldens (all mutation-tested):** `geom_pathHVRunDecodesFully` (a square authored purely from `M`/`V`/`H` decodes
  to the full box — reverting to the single-value decode loses the right edge), `geom_pathAnchorsHVRun` (the H/V
  node anchors are `(0,0),(10,0),(10,10)` — reverting to the pair-branch-for-HV falls through and mis-resolves),
  `geom_pathSmoothCurveReflects` (S reflects the prior cubic; top<-1 proves a real bulge, not a line),
  `geom_pathArcRunDecodes` (two folded half-arcs trace a full circle; dropping the second flattens it).
- **This is why "fix X, break Y" kept happening:** each tab's art exercises a different path command, and the shared
  decoder was missing that command's continuation. Don't chase per-tab symptoms — make the shared `onCommand`/
  `anchor` decode EVERY command's implicit-repeat run correctly, and the whole class goes away at once.

`test_pesvgeditor` is now **101 green**.



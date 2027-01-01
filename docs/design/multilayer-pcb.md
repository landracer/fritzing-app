# Multi-layer PCB — scoped plan (upstream #4065)

> **Status: planned. Zero code on any branch.** Priority, per the owner on 2026-12-31: **the panelizer
> first and foremost, then `boardarranger`, then this.** This document exists so that when the front
> opens, the first session does not have to re-measure the tree — the measurement is here, with the
> command that produced each number.
>
> Planned test names in this file are deliberately **not** in backticks.
> `docs/internal/check-doc-goldens.py` reads a backticked `verb_camelCase` token as a present-tense claim
> that a golden exists; not one of these does yet. If you implement one, rename it into backticks in the
> same commit that lands it, and add this file to the probe's doc list.

## 1. The thread, and why it is still open

Upstream **fritzing/fritzing-app#4065** "Support for More Layers in a PCB" (opened 2023-09-17, open,
2 comments, no labels, no linked PR). The ask: more than two copper layers, colour-coded traces,
user-named layers, the layer selector turned into a list/dropdown, and View ▸ copper toggles turned into
a checklist.

Both replies are correct, and they are the reason nothing happened:

- **KjellMorgenstern**: "not really actionable, as there are quite a bunch of open questions."
- **vanepp**: "more layers (without a lot of care) is going to break all the current parts which assume
  one or two layers … I expect this to be a large amount of work at the code level as it currently
  assumes 2 layers."

I searched for prior art rather than assuming there was none: upstream PRs with "layer" in the title
return **3 hits, all unrelated** (#3772 layer repaint, #3705 ignore bb/schema wires when setting pcb
layer count, #3554 ground-fill seed perf); nothing in our own history matches
`multi.layer|inner layer|copper2|four layer`; and `grep -rni 'innerlayer|layerCount|numLayers' src/`
finds only the panelizer preview's gerber count and an IPC comment. **Nobody has started this.** That is
also what makes it the largest genuine give-back available to us — see §10.

What this doc adds is the thing #4065 lacked: the questions closed, and a cost per slice.


## 2. "More layers" is four features wearing one name

Splitting them is the only way to get a cost, because they are one order of magnitude apart:

| | Feature | Cost | Who asks for it |
|---|---|---|---|
| **A** | **Fabricate** N layers: emit one gerber per copper layer, correct names, stack up in the viewer | **lowest** — the renderer is already per-layer | the person who draws in KiCad and wants Fritzing to produce the job |
| **B** | **See and name** N layers: layer list, per-layer colour/visibility, active-layer picker | **low** — UI over an existing table | the issue's own words (dropdown, checklist, names) |
| **C** | **Draw** on inner layers: routes, pads and vias that terminate inside the stack | **high** — touches addressing, hit-testing, part model | the person who wants a real 4-layer board |
| **D** | **Rip up and reroute** inner layers automatically | **research-grade** | nobody in the thread |

A and B are worth doing on their own. A 4-layer **plane** (a pour with no traces on it) needs A + B +
part of C, and is the single most useful deliverable for the hobbyist 4-layer board — which is most of
what people actually want when they say "more layers". D is out (§5).

## 3. Measured state of this tree

Every row was produced by the named command on `develop` at `dafa973f` (2026-12-31). Read the last
column as "what has to change".

**The plumbing that already exists (more than the thread assumes):**

| Mechanism | Where | Today |
|---|---|---|
| A board carries a **numeric layer count** | `resizableboard.cpp:114` (`localProp("layers")`), `modelPart->properties().value("layers")` | 1 or 2, chosen by swapping the board part |
| Changing the count is a **first-class undoable operation** | `PCBSketchWidget::swapLayers` / `isBoardLayerChange` / `ChangeBoardLayersCommand` + `SetPropCommand(…, "layers", …)` (`pcbsketchwidget.cpp:736-800`) | full flip of SMDs, pad↔copper0-pad conversion, ratsnest/wire cleanup |
| Layer resolution is already **funnelled through one function** | `PCBSketchWidget::multiLayerGetViewLayerID` (`:151`) | named "multiLayer" already; maps placement → layer id |
| The gerber converter **takes a layer count parameter** | `SVG2gerber::convert(svg, bool doubleSided, …)` (`svg2gerber.h:47`) | it is one bit: `boardLayers == 2` at `gerbergenerator.cpp:343` |
| Per-side layer **triples** exist as data | `viewlayer.cpp:169-171` (`l0`/`l1` = copper + trace + groundplane) | two hardcoded lists, then crossed into `unconnectables` |

**The model that is boolean, with counts:**

| Fact | Evidence |
|---|---|
| Layers are addressed as **sides, not indices**: `ViewLayerPlacement { NewTop, NewBottom, NewTopAndBottom, UnknownPlacement }` — there is no third value | `viewlayer.h`; **266 references across 44 files** (`grep -rn 'ViewLayerPlacement' src/ --include=*.cpp --include=*.h`) |
| The layer set is a **compile-time enum** `ViewLayerID` (…, GroundPlane0, Silkscreen0, Copper0, Copper0Trace, GroundPlane1, Copper1, Copper1Trace, …) used as a `QHash` key and `Q_DECLARE_METATYPE` | `viewlayer.h` |
| Per-layer metadata lives in **static tables**: `names`, `alternatives` (copper0↔copper1 only), `unconnectables` (a 3×3 cross-product of the two side triples), `xmlHash` | `viewlayer.cpp:130-176` |
| **296** explicit `Copper0`/`Copper1` mentions across **37 files**; **137** of the `"copper0"`/`"copper1"` string form | `grep -rc 'Copper0\|Copper1' src/` |
| Colours are **two constants** (`Copper0Color`, `Copper1Color`, `Copper0WireColor`, `Copper1WireColor`) → N layers need N colours, which is exactly the issue's "colour-coded" ask | `viewlayer.h` |
| Layer-count logic is **written as booleans**: 26 sites test `== 2` / `doubleSided`, 9 test `> 1` | `grep -rn 'boardLayers() == 2\|m_boardLayers == 2\|layers == 2\|doubleSided' src/ --include=*.cpp` |
| `setBoardLayers` **shows/hides the top-side layers by comparing to 2**: `layer->action()->setEnabled(layers == 2)` | `pcbsketchwidget.cpp:716-733` |
| **Two** gerber suffix constants exist for copper (`_copperTop.gtl`, `_copperBottom.gbl`) | `gerbergenerator.h:43-44` |
| The fab-bundle writer has a **10-row fixed layer table** (F_Cu/B_Cu/masks/silks/pastes/Edge_Cuts/Drill) | `fabexporter.cpp:94-105` (`kLayers`) |

**Two things I found that are not in any doc, and both change the plan:**

1. **The panelizer's production bundle has no copper in it.** `FabExporter` writes copper, silk, mask
   and paste as `header + M02` **stubs** (`fabexporter.cpp:70-74` NOTE, `:576`), and its only call site
   passes `/*sketchBoard=*/nullptr, /*sketchWidget=*/nullptr` (`panelizerengine_emit.cpp:140-142`), with
   `TODO(landracer): full GerberGenerator integration per board` and a `PR #G6` reference. Reporting is
   honest — a failed bundle is flagged incomplete — but the content is empty. **The real renderer is
   `GerberGenerator::exportToGerber`, reached only from the app's Export-for-Production menu.** Any
   layer work aimed at the fab bundle must be built on the real renderer, so this is P0 regardless of
   layers. (Panelizer work and multi-layer work are the same work here.)
2. **A file that contains a layer we do not know loses it silently.**
   `ViewLayer::viewLayerIDFromXmlString()` returns `UnknownLayer` for anything not in `xmlHash`
   (`viewlayer.cpp:247`), and `ResizableBoard` counts/skips only recognised ids
   (`resizableboard.cpp:346-348`). So a 4-layer `.fz` opened by a 2-layer build does not warn — it
   drops copper. Forward compatibility is therefore a **feature we have to add**, not preserve (§9).

## 4. The one decision that sets the cost: sides vs. indices

Everything above is one design fact seen from different angles: **Fritzing addresses copper by *side*,
not by *index*.** `NewTop` / `NewBottom` / `NewTopAndBottom` is the vocabulary that 266 call sites speak,
and a third copper layer is not expressible in it. Three ways out:

**A. Do nothing** — keep the 2-layer ceiling and tell users to use KiCad (upstream's current answer).
Costless, and a real product limitation we would keep shipping.

**B. Extend the enum** — add `Copper2…Copper7`, `Copper2Trace…`, `GroundPlane2…`, six colours, six suffix
constants, and widen the `unconnectables` cross-product from 3×3 to 7×7. Tempting because it is mechanical
and the compiler finds the switch statements. **It is a trap**: it leaves all 266 side-addressed sites
semantically wrong (an inner layer has no side, so `viewLayerPlacement()` starts lying everywhere it is
read — flip, silkscreen pairing, label layer, gerber mirroring, hit-test-from-below), it makes the layer
set a recompile, and it changes the `.fz` vocabulary in a way that cannot be reconciled with a later data
model. Cost ≈ the same as C, and it forecloses C.

**C. (recommended) One data-driven layer registry, index-addressed; the enum stays as legacy aliases.**
A pure, widget-free unit — call it `PCBLayerStack` — owning an ordered list of copper layers, each:

```
ordinal      0..N-1          (0 = outer bottom … N-1 = outer top)
role         Signal | Plane | Mixed
xmlName      "copper0" … "copper5"    (legacy names keep working for 0/1)
displayName  user-editable  ("GND", "SIG3")   ← the issue's "name your layers"
colors       fill + wire (per layer, not per side)   ← "colour-coded traces"
gerberName   per-profile suffix, resolved by the fab exporter (§7)
traceLayer / planeLayer / labelLayer   the triple, generated instead of hardcoded
isOuter()    outer layers keep mask/silk/paste/drill behaviour
```

and answering the questions the code actually asks: `layerForOrdinal()`, `ordinalForXmlName()`,
`copperStack(count)`, `canConnect(a, b)` (replacing the `unconnectables` cross-product with a rule),
`isSideRepresentable(ordinal)`. `ViewLayerID` keeps its current values so nothing in the 44 files breaks at
compile time; `ViewLayer::copperLayers(placement)` and friends become *adapters over the registry*, and each
of the 26 boolean sites migrates to a registry query in its own commit, with the existing behaviour pinned at
every step. That is the AGENTS rule "when a bug is a contract between columns, put the rule in one unit and
add a guard that fails if anyone re-derives it", applied to a feature instead of a bug.

## 5. Target for the first campaign, and what is deliberately out

**In scope:** a 4-layer board — outer signal, inner plane, inner signal, outer signal — user-named and
user-coloured, drawable and routable by hand, fabricated correctly, and openable/round-trippable.

**Out of scope, with reasons:** autorouting inner layers (a router rewrite, not a layer change; §6 P8);
more than 6 layers (the issue says "up to 100"; nothing in the fab pipeline we target needs 6, and each
one makes the compatibility surface bigger); controlled impedance, differential pairs, stackup maths and
field solvers (a different product); mass-migrating the parts library (§9); and netlist-aware *topological*
routing (different subsystem).

## 6. Slices

Sizes are my estimate in focused sessions, assuming the current tree and no library work. "Headless" =
provable in `tests/auto` with the existing suites, which is what makes a slice reviewable.

| # | Slice | Exit criterion | Headless? | Size | Depends on |
|---|---|---|---|---|---|
| **P0** | **Make the fab bundle real** (#G6): per-board copper/silk/mask rendered by `GerberGenerator`, not stubbed | the panelizer writes a bundle whose copper file contains apertures and flashes for a known board; delete the stub branch | yes (byte-level gerber golden) | 2–3 | — |
| **P1** | `PCBLayerStack` pure unit + contract tests, **zero behaviour change** | registry answers match today's tables exactly for count 1 and 2 (a probe that walks the live `ViewLayer` tables and compares) | yes | 1 | — |
| **P2** | Migrate the 26 boolean + 44 side-addressed sites to the registry, still only ever 1/2 layers | **byte-identical gerber/CPL/IPC output** on the existing goldens; every suite green | yes | 3–4 | P1 |
| **P3** | Layer stack UI: count, names, colours, visibility, active layer (replacing the two fixed menu actions) — features A + B | a 4-layer board can be created, named, viewed, colour-coded; nothing drawable on inner layers yet | partly | 2–3 | P1 |
| **P4** | Inner-layer authoring: wire/pad/via that terminates on an inner layer; hit-test + z; inner trace layer triple (feature C) | a hand-routed inner track survives save/reload and hit-tests; a via can stop on an inner layer | partly | 4–6 | P2, P3 |
| **P5** | Fab data for N layers: per-layer gerber names per profile, `.gbrjob` stackup, preview, IPC access codes (feature A) | a 4-layer job from a real board passes at the fab (final acceptance) and matches the pinned name table | yes + 1 real order | 2–3 | P0, P2 |
| **P6** | DRC + fill on inner layers; **net-aware** copper fill | inner copper participates in per-net rasters; a pour that bridges two nets is reported | yes | 3–4 | P4 |
| **P7** | Compatibility & honesty: version stamp, refuse/degrade loudly instead of dropping unknown layers, sample 4-layer board | a 2-layer build opening a 4-layer file says so and loses nothing silently; round-trip golden | yes | 1–2 | P3 |
| **P8** | Autorouter on inner layers | decide after P4 whether to attempt at all | — | ? | everything |

P0 and P1 are independent and both are worth doing **before** any layer feature: P0 because the panelizer
needs real gerbers anyway (owner priority), P1 because it is the cheapest place to discover that the
registry cannot express something.

## 7. Fab data is where correctness lives — do not improvise names

Gerber is a filename convention as much as a format. Inner layers have **no drill file** (nothing to drill
inside the stack), so only the copper set, the `.gbrjob` stackup and the apertures change; the drill, CPL
and BOM writers are untouched. KiCad spells inner copper `.G1`/`.G2`, JLC wants its own set, and a bundle
with a clever-but-unrecognised name is silently ignored by the viewer and the fab — which is the AGENTS rule
about a `success` flag arriving in a different costume: a job with a missing layer still "exports".

Therefore P5 is one table plus a guard, in the same shape as `PickAndPlace` (see `src/svg/pickandplace.h`):

- extend the `kLayers` table in `fabexporter.cpp` from a fixed 10 rows to rows **generated from
  `PCBLayerStack`**, keeping today's ten byte-identical for a 2-layer board;
- one seam resolving `ordinal → filename` per profile (JLCPCB / PCBWay / OshPark / generic), no ad-hoc
  suffix anywhere else, and a test that greps the writers for a hand-rolled gerber name the way
  `noFabWriterDerivesRotationOutsideThisUnit` greps for rotation;
- `.gbrjob` gains the stackup (layer count, names, roles) — that is where a fab actually learns the board
  is 4-layer;
- IPC-D-356 already documents the right field: *"01 if Primary side only. >01 means internal layers"*
  (`ipc_d_356.cpp:72`). Use it; do not invent an access scheme.
- **Acceptance is one real 4-layer order.** No amount of headless goldens substitutes for a fab accepting
  the job, and the first order is the only honest test of the name table. Budget one board run.

The panelizer adds one twist: a panel's gerbers are merged per suffix (`panelizer.h` carries the suffix
table), so an N-layer panel must produce N copper files **per board** and merge each independently. P0 lands
the plumbing; P5 makes it N-wide.

## 8. Inner copper makes an existing blind spot dangerous

Today a ground fill carries **no net** and `DRC::startAux` explicitly removes the ground-plane layers from
every per-net raster (`drc.cpp:392-393, 488-489`), so a pour that shorts two nets is invisible to DRC
(upstream #4338, closed as designed; AGENTS §6). On a 2-layer board that is a nuisance. **On an inner plane
layer it is the failure mode people buy a 4-layer board to avoid** — an inner pour is invisible on screen by
definition, and today it is equally invisible to the checker. So:

- **inner *plane* layers must not ship before P6** (net-aware fill + inner layers in the per-net rasters).
  Inner *signal* layers can ship earlier, because traces already carry nets.
- P6 is also the fix for #4338 and should be written that way — "make DRC see the fill, and give the fill a
  net" is a better-motivated patch than a layer feature, and it is another give-back.

## 9. The parts library is the real cost, and the compatibility contract

vanepp's objection is correct and it is not about our code: a part's `.fzp` declares per-view `<layer>`
entries and its svg carries a group per declared layer. **Nothing declares a third copper layer today**, so
inner-layer *pads* are a library question before they are an engine question. The plan's stance:

- Inner layers are **optional per part**. A 2-layer part on a 4-layer board must behave exactly as today
  (its pads live on the two outer layers). That keeps all 1,500+ shipped parts valid with no migration, and
  it is what makes P2's byte-identical requirement meaningful.
- Authoring an inner pad eventually needs the **parts editor** to know copper2+ too: `PEViewLayerMap`,
  `PEFzpUtil` and the PE's declared-layer filter are the same declared-layer model, and the PE already
  refuses unknown target layers rather than appending art at the svg root. Note it as a P4 dependency
  instead of discovering it mid-slice.
- **Forward compatibility is today a silent data loss** (§3.2). Minimum honest behaviour: stamp the layer
  count into the `.fz`, and on load report *"this board uses 4 copper layers; this build supports 2 — inner
  copper will not be shown"* instead of dropping it, and refuse to overwrite the file silently. That belongs
  in P7 and is worth doing even if nothing else here ever ships, because it is the same code path that today
  drops any unknown layer id.

## 10. Why this is the best give-back we have

Upstream's answer to #4065 is "use another EDA tool", and nobody has a branch. A mergeable **P0 → P1 → P2**
sequence (real per-board gerbers, then a layer registry with today's behaviour pinned byte-for-byte) is also
the precondition upstream states for *any* layer work, and it would arrive with test coverage upstream's
suite has never had. Two frictions to state now rather than hit later:

- upstream caps Qt at **6.5.3–6.10.10** (`git show origin/develop:phoenix.pro`) while this box runs 6.12, so
  **their CI, not our build, is the verifier** for anything we send. Say so in the PR body.
- the `#G6` note in our own tree (`fabexporter.cpp:70-74`) means P0 should open with an upstream question —
  do per-board gerbers belong in `GerberGenerator` or in a new unit — rather than with a patch. Ask, then
  send; that is how the pick-and-place trio went, and it is cheap.

The most valuable upstream items in this whole plan are **P0** (real gerbers), **P6** (net-aware fill, i.e.
#4338) and **P7** (stop silently dropping unknown layers). None of them need a layer *feature* to be worth
merging.

## 11. Risks, ranked

1. **Library drift, not code** — parts assume two layers (§9). Mitigation: inner layers optional per part;
   the P2 byte-identical gate.
2. **Building on the stub path** (§3.1). Mitigation: P0 first, and delete the stub so nothing reuses it.
3. **DRC blind spot on hidden copper** (§8). Mitigation: P6 gates inner planes; inner signal layers can go
   earlier.
4. **The enum is a metatype and a `QHash` key across 44 files** — a mechanical refactor with a wide blast
   radius. Mitigation: adapters, one call site per commit, all 19 suites green each time, no big-bang commit.
5. **Scope pull toward "100 layers"** (the issue's own sentence). Mitigation: the 4-layer target, and a
   registry whose contract does not change as it grows.
6. **A layer UI that is invisible to a screen reader** — the layer list #4065 asks for is exactly the surface
   #4350 is about. Mitigation: build P3 as ordinary widgets with real accessible names, not custom-painted
   chrome (the same lesson the ruler labels taught: chrome belongs in the widget tree a reader can walk).

## 12. Decisions needed before P2 (not before P0/P1)

1. **Registry vs enum extension** — §4 C vs B. I recommend C; B is cheaper for one quarter and forecloses
   the rest.
2. **Layer naming vocabulary in the `.fz`/`.fzp`** — reuse `copper2`…`copper5` (boring, greppable, consistent
   with `copper0`/`copper1`) or a namespaced `innerN`. This is a file-format decision and cannot be changed
   quietly later.
3. **Is a plane a layer *role* or a separate item type on a layer?** P6 is much smaller if it is a role.
4. **Does a panel of 4-layer boards need to mix layer counts per sub-board?** (Affects P5's merge key.)
5. **Who owns the fab-acceptance test** — a real 4-layer order costs money and a week of latency; it needs a
   named owner and a budget line, or P5's exit criterion is fiction.

## 13. The queue (nothing checked, by design)

Ordered so every item is landable alone. P0/P1 need **no** decision from §12, so they can start while the
decisions are open.

**P0 — real gerbers in the fab bundle (panelizer work; do this first regardless of layers)**
- [ ] Load the synthetic panel sketch in `emitPanel` so `sketchBoard` / `sketchWidget` are non-null
      (`panelizerengine_emit.cpp:137-142`).
- [ ] Extract the per-layer render `GerberGenerator::exportToGerber` does today into a callable that takes
      (board, widget, layer set, output dir) instead of driving menus and message boxes.
- [ ] Route `FabExporter::exportFromPanel` through it; delete the stub writer and the `NOTE(landracer)`
      comment that excuses it.
- [ ] Golden: a known 2-layer board's bundle copper file contains apertures + flashes (not `header + M02`),
      and a deliberately-failing render is reported as incomplete rather than successful.
- [ ] Re-run the panelizer bench + a real bundle through a gerber viewer; update
      `docs/internal/panelizer-progress.md` and `docs/panelizer.md` (the user docs currently promise a
      complete bundle — check what they claim and correct it in the same commit).

**P1 — the layer registry, behaviour frozen**
- [ ] First command: `grep -rn 'ViewLayerPlacement' src/ --include=*.cpp --include=*.h | wc -l` → 266. Keep
      that number in the commit messages as the migration burndown.
- [ ] New pure unit `src/model/pcblayerstack.{h,cpp}` (+ `pri/model.pri`, new `tests/auto/test_pcblayerstack`)
      with the §4 contract; no callers yet.
- [ ] Probe test: build the registry for count 1 and 2 and compare field-by-field against the live
      `ViewLayer` tables (`copperLayers`, `silkLayers`, `maskLayers`, `findAlternativeLayers`,
      `canConnect`) — this is the test that proves the abstraction can express today.
- [ ] `canConnect` as a *rule*, not a table, and a test that enumerates every pair and asserts it matches
      today's `unconnectables` for 2 layers.

**P2 — move the callers, prove nothing moved**
- [ ] `SVG2gerber::convert`'s `doubleSided` → a count/role parameter (start here: it is the single bit that
      says "two").
- [ ] `setBoardLayers`' `layers == 2` visibility logic; `getLabelViewLayerID`; the two silkscreen colour
      sites; `multiLayerGetViewLayerID`.
- [ ] Gerber suffix constants → registry-resolved names (2-layer output must stay byte-identical).
- [ ] Guard test in the `test_pickandplace` style: no new hand-rolled `== 2` copper assumption outside the
      registry (strip comments first, hard-fail if the repo root is missing — same two traps).
- [ ] Exit gate: byte-identical gerber/CPL/IPC on the existing goldens.

**P3 — the layer UI (features A + B, the part #4065 actually asks for)**
- [ ] Layer stack editor on the board properties; count, per-layer name and colour, visibility, active
      layer; ordinary widgets with accessible names (§11.6).
- [ ] Replace the two fixed View ▸ copper actions with a generated list; persist per-document.
- [ ] Still no inner-layer drawing — say so in the UI, or ship it behind the same release as P4.

**P4 — inner-layer authoring** · [ ] wire/pad/via on an inner layer · [ ] hit-test + z order ·
[ ] inner trace layer triple · [ ] `.fz` round-trip · [ ] PE support for authoring an inner pad
(`PEViewLayerMap` / `PEFzpUtil` / declared-layer filter) · [ ] a via that terminates on an inner layer.

**P5 — N-layer fab data** · [ ] `kLayers` generated from the registry · [ ] per-profile ordinal→filename
table pinned by test · [ ] `.gbrjob` stackup · [ ] IPC access codes for internal layers · [ ] per-board
per-layer panel merge · [ ] **one real 4-layer order accepted**.

**P6 — DRC and fill, before any inner plane ships** · [ ] inner layers in per-net rasters ·
[ ] copper fill carries a net · [ ] stop removing fill layers from the DRC rasters · [ ] a golden where a
pour bridges two nets and the DRC reports it (this closes the #4338 family).

**P7 — honesty** · [ ] layer count stamped in `.fz` · [ ] loud report instead of dropping unknown layer ids
(`viewLayerIDFromXmlString` → `UnknownLayer` is today silent) · [ ] refuse silent overwrite of a
newer-format file · [ ] a shipped 4-layer sample board.

**P8 — autorouter on inner layers**: write the go/no-go memo after P4, do not start it.

## 14. If you only do one thing this quarter

Do **P0**. It is the panelizer's missing half, it is what the fab bundle needs to be trustworthy, it makes
the gerber path testable at byte level, and it is the single item here that upstream also needs — so it is
a give-back, a bug fix and a prerequisite at once.

*Written 2026-12-31 on `develop` at `dafa973f`. Every number reproducible by the command quoted beside it.*

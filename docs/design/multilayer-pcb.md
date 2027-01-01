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

> **REVISION 2026-12-31 (owner): LAYERS ARE THE MAIN PRIORITY** — ahead of the parts editor — and the build
> order is now **standards-first**. The rationale as given: the panelizer work showed the industry's
> top-down production model, and integration is "just a matter of bringing that industry standard into
> Fritzing past 2-layer production"; if a fabrication house can produce it, we should be able to nail it
> out. §15 records the standard and measures our gap against it; §16 re-orders the slices to match and
> **supersedes §6's ordering where the two differ** (§6's table stays as the slice inventory and cost
> model — its exit criteria and headless-provability columns are what §16 reuses).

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
| **C** | **Draw** on inner layers: routes, pads and **through-vias** that terminate inside the stack | **high** — touches addressing, hit-testing, part model | the person who wants a real 4-layer board |
| **D** | **Rip up and reroute** inner layers automatically | **research-grade** | nobody in the thread |

A and B are worth doing on their own. A 4-layer **plane** (a pour with no traces on it) needs A + B +
part of C, and is the single most useful deliverable for the hobbyist 4-layer board — which is most of
what people actually want when they say "more layers". D is out (§5).

**Feature A's "stack up in the viewer" is owned by S1, not left implicit** (§16): the preview is already
real and test-backed, so making it render an N-layer stack and read layer roles from X2 `TF.FileFunction`
is the cheapest way to *see* a 4-layer job during S1–S5 — and, per the items-14/15 lesson, an un-sliced
promise is an un-tested surface.

## 3. Measured state of this tree

Every row was produced by the named command on `develop` at `dafa973f` (2026-12-31). Read the last
column as "what has to change". **Counts are commit-pinned and drift:** re-measured at `5938946e` during
the plan review, two of them moved (see §18) — quote the commit with any number from this table.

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
| **296** explicit `Copper0`/`Copper1` mentions across **37 files**; **137** of the `"copper0"`/`"copper1"` string form. **Scope matters:** 291/35 excludes the never-compiled `src/partseditor/obsolete/` cluster — quote the scope with the number (§18) | `grep -rn 'Copper0\|Copper1' src/ --include=*.cpp --include=*.h` (all) · `… \| grep -v '/obsolete/'` (compiled) |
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

**`canConnect` is a rule, and the rule is written here so it can be reviewed before 266 call sites depend on
it (S0's contract, not P1's discovery):**

> Two layers are connectable **iff a plated feature spans both**. Outers connect through any through-via;
> an inner layer connects to an outer only through a via that reaches it; **a plane connects only to its
> own net** (a pour is not a wire — it has no ratsnest edge of its own, which is exactly the #4338 blind
> spot §8 describes). A layer with no plated feature touching a net is not connectable to anything.

The falsifiable guard is the P1 probe: enumerate every pair for count 1 and 2 and assert the rule reproduces
today's `unconnectables` cross-product exactly. If the rule cannot express the current table, the registry is
wrong — and that is cheaper to learn before the migration than after it.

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
| **P4** | Inner-layer authoring: wire/pad/**through-via** that terminates on an inner layer; hit-test + z; inner trace layer triple; **inner traces carry net membership** (feature C) | a hand-routed inner track survives save/reload and hit-tests; a through-via joins an L2 trace to an L3 trace and the ratsnest treats the stack as ONE connectivity space | partly | 4–6 | P2, P3 |
| **P5** | Fab data for N layers: per-layer gerber names per profile, `.gbrjob` stackup, **N-layer preview reading X2 roles**, IPC access codes (feature A) | a 4-layer job from a real board passes at the fab (final acceptance), matches the pinned name table, **and the preview shows the stack** | yes + 1 real order | 2–3 | P0, P2 |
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
  **their CI, not our build, is the verifier** for anything we send. Say so in the PR body — and better,
  **build the give-back branch against upstream's own cap in CI**, because a branch that only configures on
  6.12 fails at configure time on their runner and the goodwill spend is wasted. (The CPL branch already has
  this discipline: it was built and tested *in a worktree of upstream's own tree*, 16/16 green there.)
- the `#G6` note in our own tree (`fabexporter.cpp:70-74`) means P0 should open with an upstream question —
  do per-board gerbers belong in `GerberGenerator` or in a new unit — rather than with a patch. Ask, then
  send; that is how the pick-and-place trio went, and it is cheap.
- **The guard pattern is already ours, so cite it rather than proposing it fresh:** the rule is written in
  `AGENTS.md` §5 ("fix every writer of that format and land a guard that fails if anyone re-derives it") and
  implemented once, in `noFabWriterDerivesRotationOutsideThisUnit` (`test_pickandplace.cpp:59`) — comment-aware,
  skips absent files, hard-fails when the repo root is missing. S0's name-table guard follows that shape
  exactly, which is a stronger argument than a new pattern. (The plan review counted this as "twice in tree";
  measured, it is one test plus the rule that mandates it — recorded here so the citation is accurate.)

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
7. **DRC runtime, added by the review (2026-12-31)** — S7 multiplies per-net raster area by ~2–3× on a
   subsystem with a known perf history (upstream #3554). Mitigation: per-layer-pair raster caching; measure
   DRC runtime on the shipped sample board **before and after** S7; and gate S7's exit on a budget (≤ 2× the
   2-layer baseline). Without the budget, S7 lands and someone notices the checker takes minutes.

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
6. **Layer-count DOWNGRADE semantics (added by the review, before S4)** — S4 gives users a count control, so
   4→2 must decide what happens to inner traces, pours and vias on layers that cease to exist.
   `ChangeBoardLayersCommand` already does pad flips for 1↔2, so the machinery is adjacent. Three honest
   options: **refuse-with-explanation** (cheapest, honest), **relocate-to-outer** (lossy but useful), or
   **preserve-and-warn**. This is the same silent-data-loss family §9/P7 flags. **Minimum viable: a downgrade
   that would destroy content is refused with a message naming what would be lost.** An
   upgrade → edit → downgrade → save cycle must never silently delete inner work. Decide before S4, not as
   S5 discovery.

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
- [ ] `canConnect` as a *rule*, not a table — the rule text is already written in §4C, so this slice
      implements and proves it: a test that enumerates every pair for count 1 and 2 and asserts it matches
      today's `unconnectables` cross-product exactly.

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

**P4 — inner-layer authoring** · [ ] wire/pad/**through-via** on an inner layer · [ ] hit-test + z order ·
[ ] inner trace layer triple · [ ] `.fz` round-trip · [ ] PE support for authoring an inner pad
(`PEViewLayerMap` / `PEFzpUtil` / declared-layer filter) · [ ] **inner traces carry net membership and the
ratsnest treats the stack as one connectivity space** (a through-via joining an L2 trace to an L3 trace is
the test) · [ ] a through-via that terminates on an inner layer. **Blind/buried vias are OUT of this slice**
(§18 decision 1) — the default drill pair is L1↔LN and that is what S5 ships.

**P5 — N-layer fab data** · [ ] `kLayers` generated from the registry · [ ] per-profile ordinal→filename
table pinned by test · [ ] `.gbrjob` stackup · [ ] **the gerber preview renders an N-layer stack and names
layers from X2 `TF.FileFunction`** · [ ] IPC access codes for internal layers · [ ] per-board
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

*Written 2026-12-31 on `develop` at `dafa973f`; **revised the same day after an external review** (§18) —
counts re-measured at `5938946e`. Every number reproducible by the command quoted beside it.*

## 15. The industry standard, precisely (2026-12-31 revision)

"Support more layers" is not the standard. The standard is a **named, ordered, top-down stackup document**
plus one image file per layer plus a drill set, and the fab's CAM pipeline reads all three. Sources rather
than memory: Gerber is "one Gerber file for each image layer" and **GerberJob (`.gbrjob`) exists to convey
information about the entire PCB as opposed to single layers**; **X2** adds per-object/layer metadata
(attributes), which is how a modern viewer learns a layer's role instead of guessing from a filename;
KiCad — the de-facto multi-layer reference — "supports PCBs with up to **32 copper layers**". Our own
`docs/design/gerbview-port-reference.md` already anticipated the job file (its Phase 4 is *".gbrjob
parsing + print"*), so this is not an invented ambition.

### 15.1 What the standard names, and what we actually have

| The standard says | Where we are | Gap |
|---|---|---|
| One file per image layer, **named by layer** | two tables: `kLayers` (10 rows, fab profile suffixes, `fabexporter.cpp:94-105`) and `LayerThing` (11 rows, keyed by `ViewLayer::copperLayers(NewTop/NewBottom)`, `fabexporter.cpp:258-267`) | two sources of truth for one question, and **neither can express an inner layer** — one is keyed by profile, the other by *side* |
| Layer **role + side** metadata inside the file (X2 `TF.FileFunction`, e.g. `Copper,L1,Top` / `Copper,L2,Inner`) | `grep -rc 'TF.FileFunction'` over emitted gerbers = **0** | our layers are anonymous; a viewer must infer the stack from filenames |
| Polarity / offsets per layer | `%LPD*%` is emitted **only by the placeholder writer** (`fabexporter.cpp:570-576`); the real writer emits `%OFA0B0*%` + `%FSLAX` only | the two writers disagree about what a layer file contains |
| The **job file** carries whole-board info: stackup, layer order, materials, thickness | we write a minimal X3 job: Header + a per-file `FileFunction` list (`fabexporter.cpp:581-640`) | **no `Stackup` section** — from our bundle alone nothing can tell a fab the board is 4-layer |
| The stackup is ordered **top → bottom** (that is how impedance and drill pairs are specified) | `ViewLayerPlacement { NewTop, NewBottom, NewTopAndBottom }` — no third value; 266 refs | the ordering the industry assumes is exactly what we cannot express (§4) |
| Drill is specified by **pair** (from-layer → to-layer), not one global file | one drill file for everything: `LayerThing("drill", ViewLayer::drillLayers(), …)` | blind vias, through-hole and edge slots all collapse into one file |
| N copper layers | 2 (and 1) | the issue itself |

### 15.2 The measured code facts, each with the command

These are why the standards work comes *before* the drawing work, not after it:

1. **`GerberGenerator::exportToGerber` is four `if (sketchWidget->boardLayers() == 2)` guards** wrapped
   around a linear sequence of `doCopper` / `doMask` / `doPasteMask` / `doSilk` calls
   (`gerbergenerator.cpp:96-126`). That single function is where "2" stops being a parameter and becomes
   the *shape of the program*. The fix is one loop over a stack, and that loop is the whole of P2 — so P2
   is not a refactor for elegance, it is the prerequisite for any layer count at all.
2. **Two callers of the same converter disagree about the layer count.** `SVG2gerber::convert` takes
   `bool doubleSided`; the app passes `boardLayers() == 2`, and the panel path passes a **hardcoded
   `false`** (`fabexporter.cpp:133`) — not even the board's count. Two truths, one file format.
3. **In the panelizer bundle `Edge_Cuts` and `Drill` are real and every copper/mask/silk/paste layer is a
   placeholder** (`fabexporter.cpp:1000-1015`): the two synthetic layers are converted from the panel
   composites (frame, separations, fiducials, tooling), while the per-board SVG fragments arrive null.
   `docs/panelizer.md` claimed the whole set came from `GerberGenerator` — **corrected in this pass**, see §17.
4. **The registry is already the shape of the code.** Every call above walks through
   `ViewLayer::copperLayers(placement)` / `maskLayers` / `silkLayers` / `drillLayers`. P1 is therefore not
   an abstraction exercise: it is *replacing the argument of functions we already call*, and the guard-test
   pattern from `PickAndPlace` keeps the two tables from re-forking.
5. **What the standard costs us is metadata, not drawing.** Names, roles, order, polarity, drill pairs and
   a stackup document — none of it needs new geometry. That is the argument for S0–S3 before S5, and the
   strongest form of the owner's point: a fab can produce a 4-layer board we can already *describe*; what
   we cannot yet do is describe it.

## 16. Standards-first build order (supersedes §6 where they differ)

Same slices and same costs as §6, re-ordered so the artifact the industry consumes leads. Exit criteria are
§6's; what changed is **what comes first** and **what the first artifact is**.

| S | Slice | = old | Exit criterion | Size |
|---|---|---|---|---|
| **S0** | **The stackup document** — one pure unit owning an ordered, top-down layer descriptor (ordinal, role Signal/Plane/Mixed, xmlName, user displayName, colours, side hint, per-profile gerber names, **drill pairs defaulted to L1↔LN**), **plus a `.gbrjob` `Stackup` writer**, **plus the `canConnect` rule from §4C as executable text** | P1 + part of P5 | widget-free; goldens compare it field-by-field against the live `ViewLayer` tables, a 2-layer board's job file matches today's bytes, **and the `canConnect` rule reproduces today's `unconnectables` cross-product for every pair** | 1–2 |
| **S1** | **X2 layer attributes** — emit `TF.FileFunction` (role, ordinal, side) and polarity per layer; make the job file carry the stackup; **and make the gerber preview render an N-layer stack, naming/role-ing layers from those attributes** (the review's #3 — feature A's "stack up in the viewer" gets an owner here rather than staying an un-sliced promise) | new, from §15.1 | a viewer reads each layer's role **from the file**, not its filename; golden pins the attribute string; **a 4-layer job renders as a stack in the preview** | 1–2 |
| **S2** | **One loop over the stack** — replace the nine `== 2` guards, the hardcoded `doubleSided=false`, and both layer tables with the registry | P2 | **byte-identical** gerber/CPL/IPC output for a 2-layer board; 19/19 suites green | 3–4 |
| **S3** | **Real per-board gerbers in the panelizer bundle** (#G6) — the panelizer's missing half | P0 | the bundle's copper contains apertures and flashes for a known board; the placeholder writer is deleted | 2–3 |
| **S4** | **The layer UI** — count, names, colours, visibility, active layer, and a top-down stackup view, **plus the downgrade guard (§12.6): a count change that would destroy inner content is refused with a message naming what would be lost** | P3 | a 4-layer board can be created, named and viewed; nothing drawable on inner layers yet; **4→2 with inner traces is refused, not silently flattened** | 2–3 |
| **S5** | **Inner-layer authoring** — wire/pad/**through-via** on an inner layer, hit-test, z, `.fz` round-trip, PE support, **and inner traces carry net membership so the ratsnest treats the stack as one connectivity space**. **Blind/buried vias deferred (§18.1)** — the fab-availability reason is recorded there | P4 | a hand-routed inner track survives save/reload and hit-tests; **a through-via joins an L2 trace to an L3 trace and DRC sees both** | 4–6 |
| **S6** | **Fab acceptance** — per-profile names pinned, drill pairs, accepted `.gbrjob`, one **real 4-layer order** | P5 | the fab accepts the job; the name table is proven by a real order, not by a reader | 2–3 |
| **S7** | **DRC + net-aware fill** — inner layers in per-net rasters; the pour gets a net; **per-layer-pair raster caching, with DRC runtime on the shipped sample board measured before/after and gated at ≤ 2× the 2-layer baseline (§11.7)** | P6 | a pour bridging two nets is reported (closes the #4338 family); **the checker did not become minutes-slow** | 3–4 |
| **S8** | **Compatibility honesty** — layer count stamped in `.fz`, loud report instead of dropping unknown layers, shipped 4-layer sample | P7 | a 2-layer build opening a 4-layer file says so and loses nothing silently | 1–2 |
| **S9** | **Autorouter on inner layers** | P8 | go/no-go memo after S5; do not start it | ? |

**Why S0 before S3**, when S3 is what the panelizer needs: S0 is the document both consumers read. Doing S3
first means writing the per-board render against the *side-addressed* model and then rebuilding it when the
stack arrives. S0 is also the cheapest load-bearing slice in the plan, and it is the one that turns "if a
fabrication house can produce it, we should nail it out" into a testable claim.

**One honest caveat to carry into S6:** the standard is not one standard. KiCad's inner-layer spelling
(`In1.Cu`), JLC's expected gerber names and IPC-2581's X2 attribute values are three vocabularies over the
same board, and a bundle that satisfies one is not automatically readable by the others. S0 must therefore
resolve `ordinal → filename` **per profile**, and S6's real order is what decides whether our spelling is
one they accept.

## 17. What this pass corrected in the docs (the "well documented" audit)

The owner's point was that the panelizer work is documented and should carry the case for expansion.
Checking that claim turned up a false one:

- **`docs/panelizer.md` said `emitPanel()` "renders the placed boards (through the standard SVG normalizer
  and `GerberGenerator`)" and "writes the Gerber/drill set".** The code says: it writes `panel_separation.svg`
  and `panel_extras.svg` (real), converts `Edge_Cuts` and `Drill` from the panel composites (real), and
  writes **every copper / mask / silk / paste layer as `header + M02` placeholders** because the per-board
  fragments arrive null (`fabexporter.cpp:1000-1015`; `TODO(landracer): full GerberGenerator integration per
  board` at `panelizerengine_emit.cpp:69`). `docs/panelizer.md` is corrected in this commit, and the
  correction is the strongest sentence in the case for expansion: **the panelizer already produces the
  industry's named per-layer bundle — it just has nothing to put in the copper layers yet.** That is S3, and
  S3 is a prerequisite for every layer slice, not a follow-on.

Lesson recorded here because it generalises: a user-facing doc that describes intent ("writes the
Gerber/drill set") reads exactly like a doc that describes reality, and only the code distinguishes them.
The same shape as the panelizer's own `success`-flag lesson — the artifact existed and the content was a
placeholder, which is why "it exports" was true and "it's ready for a fab" was not.
## 18. Review response (2026-12-31) — the plan, reviewed against the tree

An external review checked every measured claim in this document against `origin/develop` and then asked for
seven additions. **All seven are now in the slices above**, and two of the review's findings were about the
document's own numbers.

### 18.1 Verification of the measured claims

| Claim | Measured | Verdict |
|---|---|---|
| 266 `ViewLayerPlacement` refs / 44 files | 266 / 44 | exact |
| Stub `NOTE(landracer)` at `fabexporter.cpp:70-74`; placeholder writer at `570-576` (`%LPD*%`); placeholder emit branch ~`1000-1015` | all present | exact |
| `svg2gerber.h convert(..., bool doubleSided, ...)`; panel path passes a hardcoded `false` (`fabexporter.cpp:133`) | exact — **and worse than stated: the panel path does not even pass the board's count** | exact |
| `viewLayerIDFromXmlString` → silent `UnknownLayer`; `resizableboard` counts only known ids (114, 346-349) | exact | exact |
| `drc.cpp:392-393, 488-489` removes ground-plane layers from per-net rasters | exact | exact |
| IPC-D-356 access-code comment at `ipc_d_356.cpp:72` | exact | exact |
| "19 suites" | `auto.pro` SUBDIRS = 19 | exact |
| **296 `Copper0`/`Copper1` mentions / 37 files** | **296/37 across all of `src/`; 291/35 excluding the never-compiled `obsolete/`** | **both right — a scope ambiguity, now pinned in §3** |
| **"nine `if (boardLayers() == 2)` guards"** | **four** (`gerbergenerator.cpp:101, 110, 118, 145`) | **wrong number — my failure class: a figure with a command quoted beside it that the command does not produce. Fixed.** |

The "nine" is the same disease this file keeps writing about: a number asserted with a citation attached,
where the citation was never run. The conclusion survives — those four guards are one per layer-pair
(copper, mask, paste, outline-convert) and they are exactly where "2" becomes the shape of the program — but
the figure was wrong and is now right. **26 sites test `== 2`/`doubleSided` across all of `src/`; the four
in `exportToGerber` are the load-bearing ones.**

The 296-vs-291 disagreement is not an error on either side: the review measured *compiled* code, I measured
everything under `src/`, and the difference is `src/partseditor/obsolete/` (4 in `partseditorview.cpp`, 1 in
`partseditorviewswidget.cpp`) plus `src/testing/FProbeWire.cpp`. **The lesson §3 now carries: a count without
a scope is not a measurement.**

### 18.2 The seven additions, and where each landed

| # | Review item | Landed as |
|---|---|---|
| 1 | **Blind vias scope a feature our target fabs don't sell** — JLCPCB-class standard pools are through-only; blind/buried is a premium laser process | **S5 scoped to through-vias** (§2C, §6 P4, §13 P4, §16 S5); blind/buried recorded as an explicit deferral with the fab-availability reason; drill pair defaults to L1↔LN in S0. *The reviewer's hardest push — and the error that would have surfaced at the worst possible time, at S6's real order.* |
| 2 | **Layer-count downgrade semantics are absent** — S4 gives a count control, so 4→2 must decide what happens to inner content | **§12.6** (decision, before S4) + S4's exit criterion: *a downgrade that would destroy content is refused, naming what would be lost*. Same silent-data-loss family §9/P7 |
| 3 | **N-layer gerber preview is un-sliced** — feature A promises "stack up in the viewer" and no slice owns it | **S1** now owns it (§2, §6 P5, §13 P5, §16 S1): render the stack, read roles from X2 `TF.FileFunction`. The items-14/15 lesson applies — un-sliced means un-tested |
| 4 | **The net model needs an explicit line** — inner traces must carry net membership or S7's rasters are meaningless | **S5's exit criteria** + §6 P4 + §13 P4: the ratsnest treats the stack as ONE connectivity space; the test is a through-via joining an L2 trace to an L3 trace |
| 5 | **DRC performance is not in the risk list** — S7 multiplies raster area 2–3× on a subsystem with a perf history (#3554) | **§11.7** + S7's exit criterion: per-layer-pair raster caching, measured before/after on the shipped board, **gated at ≤ 2×** |
| 6 | **`canConnect` as a rule, not a table — write the rule now** so 266 call sites don't migrate to an unread rule | **§4C** now carries the falsifiable text; S0's contract requires it as executable text; the P1 probe is the guard |
| 7 | **§10 should say CI, not just the PR body, and cite the guard precedent** | **§10** extended: build the give-back branch against upstream's Qt cap in CI; cite the AGENTS §5 rule + `noFabWriterDerivesRotationOutsideThisUnit` as the pattern S0's guard follows |
### 18.3 What the review confirmed (kept, because it is the part worth re-using)

- §4's **sides-vs-indices** analysis: option B is "a trap that costs the same as C and forecloses it", and
  registry-as-adapter with the enum kept as legacy aliases is the only path that does not touch 44 files
  semantically.
- The **standards-first reorder** (§16), justified by the strongest sentence in the document: *a fab can
  produce a 4-layer board we can already describe; what we cannot yet do is describe it.*
- **S6's exit criterion is one real order**, and **§8's "inner planes must not ship before S7"** is the
  correct safety gate — the one place where shipping the feature without the checker would actively burn
  users.

**Verdict carried forward: execution-ready for S0–S3 as written; S4/S5 now carry the five decisions the
review named.** The single action it pushed hardest on — scoping vias to through-only — is taken.

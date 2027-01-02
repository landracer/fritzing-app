# AGENTS.md — agent onboarding & working contract

> **Read me first.** This file is the entry point for any AI agent (or human) picking up
> this project in a fresh session. It tells you what this repo is, how it is built, how to
> verify a change, and the conventions this fork follows — so a new session becomes
> *project-aware* in minutes instead of re-discovering everything.

> ## ⛔ STOP — the parts-editor engine rewrite has SHIPPED. Read `docs/design/pe-engine-rewrite.md` §6.0 first.
>
> `PESvgEditor` is a thin shell over `PEEngine::PEModel` (`src/partseditor/peengine/*`: typed DOM + one-pass
> cascade → transform chain → scene / hit-test → live node handle → edit primitives → undo). The self-paint
> stack it replaced (`peselfpaintitem`/`peitemplan`/`peprimitivegeom`/`petransform`) is **deleted** — absent
> from disk and from `pri/partseditor.pri`. Do not go looking for it and do not add goldens to it.
> **The live TODO is the numbered "Open, honestly" list in §6.0, which already scopes the next slice for each
> item** — short version: ruler chrome paints *under* the artwork; the `.fzp` has no dirty flag of its own.
> **Link authoring is NOT on that list any more** — a place click, a terminal drag, clearing an anchor and a
> bulk `realizeAll` are all undoable as of S11 (`docs/design/pe-engine-rewrite.md` §6g):
> `PEUndo::Entry::Kind` gained `Authoring`, and `PELink` reports what it wrote as `PEDomChange` records.
> Do not restate the old "the linker writes raw DOM so it cannot be taken back" claim — grep the enum first.
> The old-stack sweep is finished (`pepath.*`,
> the last file, went 2026-12-17 with the four goldens that exercised it). The paragraphs below this banner
> are **contract + history, not a queue** — read the paragraph for the layer you are touching, because each
> one records the trap that layer closes. Golden names quoted in those historical paragraphs sometimes predate
> the S3–S6 renames, so **grep the suite for the behaviour, not for the name in the prose.**
> **Doc-currency pass (2026-12-17).** This banner used to shout "the parts editor IS BEING REWRITTEN" and
> point at "the live TODO is S8 authoring / S9 render+link" — both long false. A stale TODO at the TOP of the
> onboarding file is worse than none, because a fresh session obeys it. Re-checked against code rather than
> prose: `peundo.h` declares `Kind::{Create, Delete, MoveToLayer}`, `PEModel::domAppendChild` pushes a
> `Create` entry before `reload()` (which keeps history — only `load()` clears it), and goldens
> `editor_createGraphicIsUndoableAndRedoable` + `editor_deleteGraphicRemovesAndRestoresInPlace` prove it —
> so the claim repeated all over this file and the rewrite doc, "create/delete is not undoable, that waits on
> S8", was WRONG. I nearly wrote that wrong claim into `pesvgeditor.h` as a documentation *fix*; reading the
> enum before writing about it is the only reason it did not ship. **Rule: before you restate a capability
> claim, grep the enum / the golden that pins it, not the previous sentence.**
> `petransform2d}` (typed value parsers) + **S1** (`{pelayoutstate,penode,pedocument}`: typed DOM + `style=`-as-CSS +
> `normalizeIds`) + **S2** (`perenderstate`: the composed `PERenderState` transform chain + `PEPaintServer`;
> `pedocument` now collects an id→node map and resolves `fill/stroke/clip/mask/marker url(#id)` → node
> pointers once, and expands `<use href="#id">` into a deep clone of its target) + **S3** (`pegeom`:
> `localPath(PEGeometryElement, QPainterPath&)` per kind — rect/circle/ellipse/line/polyline/polygon/path — reusing the
> app's own `SVGPathLexer/Parser` grammar + a direct symStack fold that mirrors `SVGPathRunner::runPath`) +
> **S4** (`pescene`: `PEScene` OWNS the typed tree and turns it into SELECTABLE UNITS — `hitTest(QPointF)` walks
> the tree in document order collecting editable leaves, hit-tests each `sceneHitPath(node)` (localPath/localBounds
> mapped through `composedTransform(node)`, the SAME pre-multiply chain paint uses), returns the smallest-area leaf's
> **node handle** (a live `PEGraphicsElement*`, NO id lookup), ties broken by document order (later=on top);
> `select/selected/clearSelection` hold the handle; `isEditable` respects pointer-events:none/display:none/
> visibility:hidden and refuses paint-server/defs/symbol/marker/clipPath/mask/gradient/pattern/stop/filter as HARD
> boundaries it never descends into; `localHitPath` strokes the fill geometry by stroke-width (default 1) so
> hairlines are clickable and unions the text box) + **S5** (`peedit`: `PEEdit` editing primitives on the typed
> nodes — `moveBy` per-kind rewrites the node's OWN geometry attrs; a `<path>` composes `translate(delta)` onto the
> node's OWN transform and NEVER touches `d`; `resizeTo` per-kind with a UNIFORM-r circle (larger axis) and non-
> resizable text/path/group; `pathAnchors` flattens via `QPainterPath::toSubpathPolygons` and `editPathAnchor`
> re-encodes ABSOLUTE `M/L..Z` per subpath; `moveToLayer` reparents into a layer group found from the ROOT) +
> **S6 (this session, DONE)** (`peundo`: `PEEngine::PEUndo` — one handle-keyed `Entry` per commit (Kind ∈
> {Move, Resize, Anchor, Stroke, Property, TextContent}) + `push`/`undo`/`redo`/`clear`/`canUndo`/`canRedo`/`count`/
> `pos`/`dirty`; **undo() and redo() re-invoke the SAME `PEEdit` primitive on the stored live handle**, so the legacy
> `findById(e.id)` id-collision trap is STRUCTURALLY impossible — the entry stores the pointer, not an id. Create/
> Delete are NOT in S6 — they are S8 authoring; S6 covers every edit an EXISTING node supports.)
> are landed, headless, golden-tested in `test_peengine` (67 tests; +11 S6 goldens: `undo_moveReverseDeltaRoundTrip`
> + `undo_movePathRoundTripThroughTransform` + `undo_resizeRestoresBox` + `undo_anchorRestoresSegment` +
> `undo_strokeRestoresWidth` + `undo_propertyAndTextContentRoundTrip` + `undo_redoAfterUndoAppliesForward` +
> `undo_pushDropsRedoTail` + `undo_multipleEntriesInOrder` + `undo_clearEmptiesAndClearsDirty` +
> `undo_noIdCollisionIdenticalNodes`, all mutation-tested — the S6 mutation class "move/resize/anchor/stroke/property
> ignores the forward flag" fails its own golden, and a single move-undo mutation fails 5 of the 11).
> **CORRECTION (verified 2026-12-16, supersedes the two sentences above):** the legacy self-paint stack is
> **DELETED, not frozen** — `peselfpaintitem`, `peitemplan`, `peprimitivegeom` and `petransform` no longer exist on
> disk and are gone from `pri/partseditor.pri`. `PESvgEditor` runs on `PEEngine::PEModel` today (`m_model`,
> `pesvgeditor.h`), so **S7 / S7-wiring are DONE** and the engine is what the app ships. Everything from S6 down in
> this block is history, and so are the "next" slices: S8 authoring, the render+link slices and the per-view
> linker have ALL landed — the live status is §6.0 of `docs/design/pe-engine-rewrite.md`. Do not go looking
> for the old renderer; it is not there.
> **S6 meta-lessons:** (1) **The id-collision trap is STRUCTURALLY gone** — the entry stores a `PEGraphicsElement*`,
> never a string id, so `undo_noIdCollisionIdenticalNodes` passes for the right reason. (2) **Move/Resize/Anchor/
> Stroke/Property/TextContent are "existing-node" kinds** — they are idempotent across cycles because they rewrite
> raw attrs / compose a transform, so no clone/re-insert dance (the legacy's fragile QDomElement + parent + slot
> storage) is needed. Create/Delete are S8. (3) **The S5 `moveBy(node, delta)` already composes a translate onto the
> path's own local transform** — undo does the same call with `-delta`, so the localPath is UNCHANGED across the
> round trip (verified by `undo_movePathRoundTripThroughTransform`).
> **S7 meta-lessons (keystone + headless model DONE; widget wiring is the remaining sub-task):** (1) **The engine
> mutates typed nodes; the part svg is the RAW source of truth — so every typed node is bound to its backing
> `QDomElement` and `setRawAttribute/setAttribute/setId/setLocalTransform/setTextContent` + `moveToLayer` mirror
> onto it.** `pedocument.cpp::bindSources` runs AFTER the tree is built (not via the constructor) precisely so every
> load-time `setRawAttribute`/`setLocalTransform` runs against a null source and fills only the typed map — a source
> bound during load would make a load fill re-write the DOM (e.g. rewrite `rotate(30 5 5)` as canonical `matrix(...)`)
> = the lossy bake the rewrite forbids. Proven by 4 mutation-tested `dom_*` goldens (each pins its OWN mirror path:
> setRawAttribute / setLocalTransform / appendChild-reparent / text node). (2) **`PEModel` is the headless editor
> model** — a thin composition of `PEScene`+`PEUndo`+`PEEdit`: `hitSelect(point)`→handle (id mirrors it), per-kind
> commits are no-op-safe (an unchanged value pushes NOTHING — a seed must not look like an edit), undo is handle-keyed.
> (3) **A property the editor EDITS must be READ from the live raw attr, not the resolved `PELayoutState`** — the
> cascade is resolved ONCE at load and frozen, so a later `fill`/`font` edit writes raw; `selectedFillColor`/
> `selectedFontSize` read `rawAttribute(...)` (the frozen state would show the load value, not the edit). (4) The old
> `PEEdit::setStrokeWidth` returns false for a non-positive width, so undo cannot restore a width to 0 — the golden
> encodes that (start at a non-zero authored width). **Now 76 tests in `test_peengine`.** *(Written when S7-wiring
> was still open; it has since landed — `PESvgEditor` is now a thin shell over `PEModel`, see the correction above.)*

> **S8 meta-lessons (the "clicking another view tab hangs for ages" freeze — FOUND, FIXED, GUARDED):** the
> report was real and it was **one line**: the M3 ruler labels were painted in SCENE space with
> `f.setPointSizeF(7.5 / scale)`. At PCB fit (`scale ≈ 21` on a 15-unit viewBox) that is **0.36 pt** — a
> zero-pixel glyph run — and Qt's rasteriser spends **~3 s per label**. Measured on the exact reported part
> (`sparkfun-connectors-rj45-8-pth-fix2.fzp`, 6 tabs): first PCB visit **51 048 ms** → after the fix **4 ms**;
> every other tab was always ≤ 171 ms, which is why "only one tab hangs" and "it depends which tab I came
> from" both sounded true. Fix = paint the labels in **DEVICE space** (`resetTransform()` + `mapFromScene`) at
> a zoom-independent size behind a single seam, `PESvgEditor::rulerLabelPointSize(qreal zoomScale)`, so neither
> legibility nor cost can degenerate with zoom. Golden `rulerLabelsStayLegibleAndBoundedAtHighZoom`.
> **Now 54 tests in `test_pesvgeditor`.**
> (1) **A tiny font is a PERFORMANCE bug, not just a legibility one.** `pointSizeF < ~1` under a large
> transform does not merely "draw invisibly small" — it draws at the *correct* device height (the transform
> scales it back up) while the glyph rasterisation path degenerates. Any `size / zoom` division in a paint path
> is a smell: prefer resetting the transform and painting in device px, which the rulers now do for text while
> ticks stay in scene space (a cosmetic pen has no such cliff).
> (2) **`processEvents()`-based timing LIES.** My first rig timed a tab switch by pumping
> `processEvents(AllEvents)` and reported a 50 s "switch"; the pump parks inside `g_main_context_iteration`
> waiting on a *pending network socket* (the startup version check) while the UI is perfectly responsive — and
> the dispatcher-level event filter I used to attribute it corrupted the heap (`glibc corrupted size vs.
> prev_size`). Measure the real event loop and detect a stall with a **10 ms heartbeat timer** (a precise timer
> can only be late when its own thread is busy or blocked, so a big gap *is* user-visible stutter). Both are
> baked into the env-gated PE bench (`PE_BENCH_FZP` / `PE_BENCH_TABS` / `PE_BENCH_ROUNDS`; logs `sync` +
> `repaint` per tab plus `GAP <n>ms gui-thread starved` lines).
> (3) **`gdb -p` cannot attach here** (`/proc/sys/kernel/yama/ptrace_scope = 1`), so live stack-sampling is
> dead — but **`coredumpctl dump -o core` + `gdb <bin> <core>` works without ptrace**, and that is how the
> unrelated crash below got its stack. A non-root box still has a post-mortem path; use it before guessing.
> (4) **A second, unrelated SIGABRT was riding along and polluting every measurement**: a `QNetworkReply` is a
> **child of its `QNetworkAccessManager`**, so `networkReply->manager()->deleteLater();
> networkReply->deleteLater();` destroys the parent first, frees the reply, then delivers the reply's own
> deferred delete into freed memory (`~QNetworkAccessManager` → `_int_free` → abort). Fixed at both sites
> (`src/version/versionchecker.cpp::finished`, `src/fapplication.cpp::gotOrderFab`) by deleting the **reply
> first, then the manager**. It fired on any launch that reached the version feed, which is why some diagnostic
> runs silently produced no log line at all — a crash masquerading as a measurement flake.
> (5) **Mutation-test BOTH halves of a fix, and expect a headless harness to miss paint-COST bugs.** Mutant A
> (restore `7.5/zoom` inside the seam) fails the pure size contract. Mutant B (bypass the seam in the paint
> call) **survived** the first golden — because offscreen `QWidget::render()` does NOT reproduce the freeze
> (334 ms with the bug vs 137 ms fixed): it needs the on-screen paint engine. So I dropped a tempting
> `chrome(21x)/chrome(1x)` ratio assertion — it measured an *assumption* (chrome ink legitimately varies,
> measured 314 px at 21x vs 1220 px at 1x with the fix) and the margin over the broken value (216 px) was a
> guaranteed flake — and left the COST guarded by the app-bench numbers, documented in-place in the test.
> Do not claim a timing golden you cannot make fail.
> (6) **`QSettings` in a test binary resolves to `~/.config/Unknown Organization/test_pesvgeditor.conf`** (no
> org/app names set — the AGENTS §5 trap) and that file OUTLIVES the process: my ruler test wrote
> `partsEditorShowRulers=false` and permanently broke `rulerToggle_roundTripsPreference`'s "default is on"
> assert in every *later* run. Any golden that toggles a persisted preference must **pin it on entry** (remove
> the key so the real default applies) and **restore exactly what it found** (an unset value stays unset). The
> suite is now run-state independent — verified green twice with the polluted conf left in place.
> (7) **Separate open defect found while proving the fix, NOT yet fixed: ruler chrome is painted in
> `drawBackground`, i.e. UNDER the artwork.** Measured with a 400×300-unit doc: chrome A/B-diffs 688 px at
> zoom 1.5 and 645 px at 3, then **0 px from zoom 6 up** — once the art covers the viewport edge the rulers are
> simply hidden, so at high zoom the user sees no ruler at all (the same "I see no measurement system" family of
> reports). The honest fix is to move the tick marks + labels to `drawForeground`, but note AGENTS §5:
> `grab()`/`render()` do NOT capture `drawForeground`, so the headless presence check has to move with it. The
> new golden therefore uses a **part-sized** document (a real pcb viewBox), where the strip is not covered.
> (8) **An automated run's wall-clock can be HUMAN THINK-TIME, not app cost.** I reported "startup is 5-10
> minutes on this box" and it was false: `ModelBase::loadFromFile` (src/model/modelbase.cpp ~437) reports
> unresolvable parts with a **modal `FMessageBox::exec()`**, so on this box the launch parks on that dialog
> until a person clicks OK. Proof, measured end to end: an interactive launch sat on a `_NET_WM_STATE_MODAL`
> window titled "Fritzing" from 12:11:22 to 12:14:04, and one `xdotool key Return` later (12:14:10) startup
> completed and the main window appeared. The same launch with nobody to click reaches the bench in ~7 s.
> **Fix:** `ModelBase::setModalReportsEnabled(bool)` (static, default true) — unattended runs clear it via env
> `PE_BENCH_TABS` or `FRITZING_UNATTENDED` (set at the top of `FApplication::startup()`), and the missing list
> goes to the debug log instead of a dialog, so the underlying library gap stays visible rather than being
> papered over (`unable to find 2 part(s); modal report suppressed (unattended run)`). Interactive behaviour was
> left untouched *at that point* (re-verified then: the modal still appeared and OK/Return still released it) —
> see (9) for why that dialog is now impossible for shipped content. The tab
> bench additionally sweeps strays now — `dismissStrayModals()` logs `MODAL <class> auto-dismissed: <text>` and
> closes anything modal before each timed step, because a dialog that appears mid-walk lands its wait inside the
> NEXT measured step as a huge, completely misleading cost. **Generalise: before accepting any wall-clock from
> an unattended GUI run, prove no modal is up — a GUI process waiting on a click is indistinguishable from a
> hang from the outside, and the numbers look plausible.** The ruler-fix numbers above are unaffected (they are
> per-tab *paint* measurements taken after startup, and reconfirmed post-change: PCB at zoom 21 repaints in
> 3-5 ms, 0 starvation gaps, all 18 suites green).
> (9) **The `Unable to find 2 part(s)` startup dialog was a real loader bug — fixed at the source, because an
> end user has nothing they can do about it.** Measured root cause: `PaletteModel::loadParts` skips
> `:/resources/parts` whenever `parts.db` exists ("otherwise these will already be in the database"). That holds
> for 46 of the 49 application parts shipped in the `.qrc`, but NOT for 3 that exist *only* inside the binary
> (`v5NetLabelModuleID`, `NotoSchematicLogoTextModuleID`, `NotoBreadboardLogoTextModuleID` — none of them is in
> `parts.db`, verified with sqlite). So on any box that has a `parts.db`, those ids never entered the reference
> model, and the Core Parts bin — which references them — raised the modal. **Fix:**
> `PaletteModel::loadMissingApplicationParts()` walks `:/resources/parts` and loads only module ids
> `containsModelPart()` does not already know; it is called from `FApplication::loadReferenceModel` **after** the
> db load. Placement is load-bearing twice: (a) `initParts`/`loadParts` run BEFORE `loadFromDB`, so calling it
> any earlier cannot tell what is genuinely missing (it would re-load all 49 and let file copies override db
> copies); (b) `PaletteModel::loadPart(path, /*update=*/false)` treats a repeat module id as an ERROR and raises
> yet another dialog, so the db-supplied 46 must be recognised and skipped, not handed to it. Separately
> `PaletteModel`'s constructors now set `m_reportMissingModules = false`: bins are app content, so the list goes
> to the log instead of a modal; a user's own document keeps its report (MainWindow enables it on the *sketch*
> model, which is a `ModelBase`, not a `PaletteModel`). The three dialogs inside `PaletteModel::loadPart`
> (unreadable file / parse error / duplicate module id) are gated on `modalReportsEnabled()` too — same
> click-wait-inside-a-load-loop trap. Verified on the live app rather than a unit test (no suite links the palette
> model; its link closure is the whole app): an interactive launch with **no env vars** logs
> `loaded application part 'v5NetLabelModuleID' … (absent from the parts database)` ×3, prints **zero**
> `unable to find … part(s)` lines, and reaches its titled main window with 0 modal windows up. **Keep this
> completeness probe:** diff every `moduleIdRef` in the shipped bins against (db ∪ `resources/parts/**` ∪
> `parts/**`); after the fix what remains is `__spacer__` (not a part) and the `generic_*` / `mystery_part_*` ids
> that `PartFactory::genFZP` synthesises at runtime, which resolve and never reach the report. Meta:
> **`QStringLiteral` data is UTF-16, so `strings bin | grep` only finds it via `strings -el`** — I nearly decided
> my change had not compiled.

> **S9 meta-lessons (render-correctness on the wired engine + the connector LINK layer — DONE this session):**
> two reported render bugs fixed and one missing feature built, all golden-tested in `test_pesvgeditor`
> (**66 tests**, all 17 suites green) and re-verified in the running app.
> **(1) PCB drill holes were painted over.** The layer-colour override decided *which ink exists* instead of
> only *what colour it is*: `fillVis = haveOverride || …` forced a fill onto a `fill="none"` pad, so every
> plated through-hole — which the library draws as an **annulus** (circle, `fill:none`, thick stroke; the empty
> middle IS the drill) — became a solid disc. 694 of 1455 shipped pcb svgs author `fill:none`. Fix: authored
> visibility always wins, the override only supplies colour. Golden `render_pcbPadHoleStaysSeeThrough`,
> **mutation-tested** (restoring the `haveOverride ||` fails it with `drill hole painted over with #fffdde68`).
> **(2) Schematic part labels were invisible.** SVG `font-size` is in the view's OWN user units and schematics
> are authored in millimetres (`font-size='0.881944'`); `QFont` takes an integer size, so asking for that number
> requests a ~1 px face and FreeType fails outright (`render glyph failed err=62`) — **draws literally nothing,
> silently on screen**. Fix: resolve the em as `userSize * levelOfDetail` and paint in **device space** with
> `setPixelSize` (the item has an identity transform, so the painter's world transform IS the view transform).
> Golden `render_schematicLabelPaintsInk` is an **A/B diff** (part vs same part with every `<text>` deleted) plus
> a glyph-height range and a message-handler capture of the font error — a bare ink count would have been
> satisfied by the artwork. **Mutation-tested** (reverting to `setPointSizeF` → "deleting every `<text>` changed
> 3 px"). Note this is *artwork* em sizing, not chrome labelling: guardrail **R1 still forbids dividing a chrome
> label size by the zoom** (that division is the 51 s freeze).
> **(3) The connector LINK layer — the "the old PE could tie schematic to pcb, this one can't" gap.** In
> Fritzing there is no wire between views: one connector id ties them, declared as `<p layer=".." svgId=
> "connectorNpin" terminalId="connectorNterminal"/>` and realized by a *named graphic* in each view's svg.
> `PEMainWindow::connectorCountChanged` cloned `<connector>` + rewrote `<p svgId>` and wrote **nothing** into any
> svg, so a from-scratch part with 8 pins had 8 declared-but-unrealized links. New pure unit
> `src/partseditor/pelinkstatus.{h,cpp}` (`PELink::build` → per-connector × per-view `Linked / PinMissing /
> AnchorMissing / NotInView / NoDocument`, plus `ensurePin`/`ensureTerminal`/`declareTerminal`/`clearTerminal`/
> `realizeAll`) + thin view `pelinkwidget.{h,cpp}` wired as the **Links** tab in `PEMainWindow` (refreshed from
> `reloadAllTabs`, `connectorCountChanged`, and each editor's `linkStateChanged`; status-bar nudge when a bump
> creates unrealized links). Full contract in `docs/design/pe-engine-rewrite.md` §6c.
> **S9 meta-lessons:** (a) **Terminals are a SCHEMATIC-view concept — measure before you demand them.**
> 1004/1283 core schematic svgs carry `connectorNterminal`, only 3/1455 pcb svgs do, and **no** shipped fzp
> declares a `terminalId` on copper; a dashboard that required an anchor per view would call nearly every
> shipped part broken. Drive state from *declared vs present*, never an assumed shape
> (`link_demandsAnchorsOnlyWhereDeclared`). (b) **A new `reloadFromDocument()` that only *preserved* the dirty
> flag was wrong** — a raw-DOM write from outside the editor never touches the model's dirty flag, so there is
> nothing to preserve; the reload must **set** it or the Save/Discard prompt won't fire and bulk-authored art
> is lost on close. Caught by writing the golden *for the new method* (`reloadFromDocumentKeepsDirtyAndPicksUp-
> ExternalWrites`, both halves mutation-tested) — a brand-new API gets a test before it gets trusted.
> (c) **Never misfile authored art**: write into the declared layer group; an unknown group is a recorded
> failure, never an append to `<svg>` root (root art is invisible to the layer filter — the exact bug class that
> blanked the Icon tab). Created pins are annuli so the drill survives, sized off the view's own `viewBox`
> (pcb ~17 units vs breadboard ~850 — one fixed radius is a dot in one and a blob in the other), and the batch
> placement is deterministic (two runs ⇒ byte-identical output, or it isn't reproducible). (d) **Verify the
> feature in the real app, not just headless**: `PE_BENCH_FZP` proved the Links tab is tab 6 of 7, logs
> `0 unrealized link(s)` for the shipped resistor AND the RJ45 (no crying wolf), and `3 unrealized link(s)` for a
> fixture with a declared-but-undrawn `connector2pin`; repaint 9–53 ms, no `GAP`/`MODAL`. (e) **I walked into two
> traps this file already documents**: `pkill -f '<pat>'` killed my own shell **twice** (the pattern appeared later
> in the same command line — kill by numeric PID instead), and a hand-built scratch `.fzp` blocked the parts-editor
> open path because my regex splice left it **not well-formed XML** (`svgId="connector2pin"pin"`) and earlier
> duplicated `moduleId="ResistorModuleID"` — validate a synthetic fixture (`xml.dom.minidom.parse`) before
> blaming the app, and give it a unique id.
> **S10 meta-lessons (the per-view LINKER — interactive, click-for-click; and two doc-accuracy corrections):**
> the S9 Links tab was correct but the user rejected its SHAPE: *"not intuitive to work with… each page that
> needs to link (breadboard, schematic, PCB) needs access to the linker on their tabs… click for click, similar
> to the old PE. We can keep the Links tab as a great verification page."* The lesson generalises beyond this
> feature: **verification and authoring are different jobs.** A whole-part audit table is the right tool for
> "is this part whole?" and the wrong tool for "tie THIS pin out, here" — especially when the batch action
> drops new art on a viewBox centre and makes the user drag it in afterwards (two jobs where the old tool
> asked for one). Built: `PELinkPanel` in a `QDockWidget` (retargeted to the active view tab, so all three
> views get linking without three copies of state — a **dock, not a tab, because linking happens while looking
> at the canvas you are clicking on**), `PELinkChip` (one-line per-tab "3 links need placing — click to fix",
> hidden at zero so it cannot decay into decoration), and `PESvgEditor` **place mode**
> (`beginPlaceConnector` → next canvas click writes pad + declared anchor at exactly that point). Full
> contract: `docs/design/pe-engine-rewrite.md` §6d. **Now 76 tests in `test_pesvgeditor`.**
> (1) **Before accepting a documented "blocked: needs an API that does not exist", GREP for it.** S9 recorded
> `connectorSelected` as unwired because "PESvgEditor has no select-by-id entry point" — but
> `setHighlightedConnector`, `connectorActivated` and `setConnectorLabels` were all already implemented and
> simply unconnected. The note was stale within one session. Both sync directions are live now.
> (2) **The same doc lied about the bigger picture.** Its stop-block still said "the engine is NOT yet wired
> into the editor, next: S7" and "the old self-paint stack is frozen" — in fact `peselfpaintitem` /
> `peitemplan` / `peprimitivegeom` / `petransform` are **deleted** (absent from disk and
> `pri/partseditor.pri`) and `PESvgEditor` runs on `PEEngine::PEModel`. Corrected in place. A stale TODO at
> the TOP of the onboarding file is worse than no TODO: a fresh session obeys it.
> (3) **My own claim "all 17 suites green" was wrong — 16 of 18.** `test_peengine` (76) and `test_pealign`
> (26) are wired in `auto.pro` and I had never run them. Re-count the suite list from `auto.pro`'s SUBDIRS
> every time; do not carry a count forward from a previous session's prose.
> (4) **Put the decision in the pure unit, then let BOTH surfaces render it.** `PELink::actionFor/actionLabel`
> (what a row offers), `PELink::problemsIn(rows, view)` (per-view count — a pcb chip reporting the
> schematic's problems sends the user hunting for a pin that is not on the page), and `PELink::pinRadius(doc)`
> (factored out of `realizeAll` so a click-placed and a batch-placed pin are the same size). If two widgets
> each re-derive `Cell::state`, they will disagree.
> (5) **A mode needs an exit before it needs anything else.** Place mode disarms on `Escape`, on
> `setDocument` (an armed placement belongs to the document it was armed on, or a pending click lands a pin
> in the wrong svg), and before the hit test in `handlePress` (the user said "put this pin here"; a shape
> under the cursor must not steal the click). `place_escapeWritesNothing` asserts the cancel is INERT — the
> next click must not be a belated pin.
> (6) **Five mutants, each killed by exactly its own test:** drop the `realizeAll(..., onlyView)` filter →
> `link_realizeOnlyViewLeavesTheOthersAlone` (which byte-compares the untouched views); drop the view filter
> in `problemsIn` → `link_problemsInCountsOneViewOnly`; never hide the chip → `chip_showsTheCountAndHidesWhenClean`;
> neuter the place branch → `place_clickWritesPinAndAnchorWherePointed`; skip the anchor write → same test.
> (7) **GUI verification with a tab-bench harness fights you.** The bench switches tabs ~1/s, so synthetic
> clicks and "what tab is showing" disagree by the time you capture; and `import -window root` fails on this
> box's 9840×3840 virtual desktop (ImageMagick 8000px limit) — grab by window id. A "stray text over the
> canvas" I chased was **the Links page's own content bleeding through** during a WM resize that raced the
> bench's tab switching (the exact same string + clipped column identified it), i.e. stale backing store, not
> a layout bug. Identify an artifact by its CONTENT before theorising about its cause.
> **Still unverified (honest):** the dock's live appearance and the literal dock→canvas place click (the
> handler `placeConnectorAt` is driven directly by goldens through `handlePress`). ~~Undo still waits on S8:~~
> **[Superseded 2026-12-18 by S11 — `docs/design/pe-engine-rewrite.md` §6g.]** It no longer waits. The claim
> above was right about the symptom and half right about the cause: `reloadFromDocument` really did call
> `m_model.load()`, which clears the stack (and dropped the selection), and it now calls `reload()` — but a
> non-clearing reload alone still records nothing, so Ctrl+Z would have jumped back to the last *typed* edit
> instead of the last placement. Both halves landed: place click, terminal drag, clearing an anchor and a bulk
> `realizeAll` each push one `Entry::Kind::Authoring` (per view for the batch), pinned by the `place_*`,
> `clearTerminalFor_*` and `realizeAll_batch*` goldens in `test_pesvgeditor`.

> **S10b meta-lessons (first real user drive of the linker: two reported defects, both fixed, 79 tests):**
> the user opened the PE, and reported (a) *"I had to toggle linker in view — set those on by default"*, and
> (b) *on the PCB tab, the linker's right-click "highlight on canvas" — I don't see it highlight the
> connection/shape it's linked to*. Both were real and both were one-line-class bugs:
> (1) **The highlight drew literally nothing in the default state of every view.** It was drawn from inside
> `drawTerminalHandles()`, which opens `if (!m_terminalEditing || !m_scene) return;` — Terminal Mode is OFF by
> default, so the amber "highlighted" styling it applies was unreachable and `setHighlightedConnector()` had
> no other drawing path. Fixed by lifting the highlight into its own `drawConnectorHighlight()`, called from
> `drawTerminalHandles()` BEFORE that early return, and making it ring **the graphic the connector is linked
> to** (`connectorNpin`, else the `connectorNterminal` locator rect, resolved with
> `PEScene::sceneHitPath(node).boundingRect()`) instead of a marker dot of the editor's own invention — the
> user asked to see the linked shape, so the ring must land on the art the fzp names. A connector with no
> graphic in this view gets NO ring (that is `PinMissing`; the honest answer is the row's "Place pin here").
> (2) **A second, older bug sat underneath it:** `updateSelectionVisual()` returned early when nothing was
> selected, before repainting ANY chrome — and `rebuildScene()` ends in that function, so **every** tab load
> or edit silently dropped the terminal handles as well as the ring. Any "chrome vanishes after I switch
> tabs / finish an edit" report is this shape: chrome refresh parked behind a selection guard.
> (3) **Both halves of the new golden are load-bearing, proven by mutants.** Mutant "don't call
> `drawConnectorHighlight()`" died on the geometry assert; mutant "create the ring but `setVisible(false)`"
> PASSED the geometry check (Qt's `items()` still lists an invisible item) and was caught **only** by the
> A/B pixel diff — so keep the ink check even though it looks redundant. Mutant "revert the selection guard"
> died on `highlight_survivesRebuildAndIgnoresMissingPin`, mutant "flip the dock default" died on
> `linkerDock_defaultsToShowAndRemembersAHide`. **Now 79 tests in `test_pesvgeditor`.**
> (4) **A default-on panel needs a hide-guard, or the default silently dies.** `QDockWidget` fires
> `visibilityChanged(false)` when the MAIN WINDOW is hidden or closed, so persisting that signal wrote
> `false` into the preference on every normal shutdown and the panel would have come back hidden forever.
> Guard: persist only `if (isVisible())`. The read lives in one pure place (`PELinkPanel::dockShownByDefault`,
> key `partsEditorShowConnectorLinker`, default true) so the shell cannot invent a second opinion; the golden
> pins/restores the key (AGENTS §5 pollution trap).
> (5) **A feature the user cannot find is a feature that does not exist.** The dock was hidden "so a panel
> nobody needs doesn't tax every part" — but the thing it taxes is the user's attention on the ONE panel
> that acts on the canvas in front of them, and the cost of finding it is paid on every part, finished or
> not. Default-on + remember an explicit hide is the cheaper bargain for any tool panel.

> **S10c meta-lessons (the PCB half of the highlight: a connector graphic's NAME is not a convention):**
> the user came back with *"I see the highlight working on the schematic tab. I still dont see it
> highlighting on the PCB tab."* One assumption caused it — `cid + "pin"`. `PESvgEditor::connectorGraphicBox()`
> resolved the ring target as `connectorNpin` / `connectorNterminal` and never consulted the fzp, and
> **measured over the 1456 shipped core pcb svgs, 943 author `connector0pad` while only 253 author
> `connector0pin`.** So the ring landed on about a third of the pcb library and on nothing for the rest,
> while breadboard and schematic (which really do use `pin`) looked fine — the view asymmetry *was* the
> tell. The same assumption sat in **three** places: the highlight box; the place-mode authoring
> (`ensurePin(..., cid + "pin", ...)`, which drew a graphic no declaration points at, so the panel kept
> saying "pin missing" *after* the user's click); and the terminal-handle seed. Fix: pure
> `PELink::graphicIdsForView(fzpRoot, connectorId, view)` (reuses `pForView`'s view scoping — refactored to
> `psForView` returning terminals-then-others, which preserves `pForView`'s exact old ordering — and dedupes
> the copper0/copper1 pair that share one svgId), fed into each editor by
> `PEMainWindow::updateConnectorGraphicIds()` on every load and every dashboard refresh. The editor stays
> fzp-agnostic (it owns one view's svg); the shell translates the declaration; `connectorGraphicCandidates()`
> and `authoredGraphicIdFor()` are the only two consumers, so highlight, handles and authoring cannot drift.
> `pin` survives only as the fallback for a from-scratch connector with no declaration yet.
> (1) **"Works on one view, not another" is a DATA assumption, not a rendering bug.** Same code, same
> chrome, different library naming. Measure the library first
> (`grep -rlE "id=['\"]connector0pad" parts/svg/core/pcb | wc -l`) — it answered in one command what would
> otherwise have been another round of paint-path spelunking.
> (2) **I reproduced against the wrong part AGAIN — the third time this file has written that lesson down.**
> My first headless probe used the shipped resistor and reported "the ring exists in all three views, so this
> must be live-app-only" — true of the fixture, false of the user's part. The app's own debug log
> (`~/.local/share/Fritzing/Fritzing/debug.txt`, lines `PE loadViewDocument: … resolving '<svg>'`) names the
> exact fzp and per-view svgs of the last real session; read it before hand-building anything. The reported
> part was `sparkfun-connectors-rj45-8-pth-fix2.fzp` ("RJ45 Jack"), whose copper is `connector0pad`.
> (3) **`strings` has TWO encodings and a zero from one proves nothing.** I "proved" the app binary predated
> the linker with `strings -el build/Fritzing | grep -c 'Connector linker'` → 0. Plain `strings` finds every
> one of those literals: `tr("…")` is stored as UTF-8 char data, only `QStringLiteral` is UTF-16 (the
> inverse of the note elsewhere in this file). Check both; the honest staleness signal was mtime vs HEAD
> (binary 00:56, commit 01:21 — older than HEAD, but it did contain the feature).
> (4) **Restore mutations with absolute paths and verify AFTER the restore.** My mutation script `cd`'d into
> the build dir mid-run, so its `cp backup src/partseditor/…` restore resolved against the wrong directory,
> failed with "No such file or directory", and left the tree MUTATED — the exact `cd`-leak trap this file
> already documents. `grep -c MUTANT` after the restore (and `git status`) is now part of the loop, not an
> afterthought.
> (5) **Three mutants, each killed by exactly its own test:** ignore the declared map in the highlight →
> `highlight_ringsTheLinkedGraphicInEveryView` fails as `pad-named copper / pcbView: highlighting connector0
> drew no ring around 'connector0pad'` (the user's sentence, machine-checked); ignore it in
> `placeConnectorAt` → only `place_createsTheGraphicTheFzpDeclares`; make the resolver return empty → all
> three. The golden drives **both** naming families (resistor = pin, RJ45 = pad) across all three linkable
> views through the app's real load shape (`loadViewTheAppsWay`: declared layers → doc → connector ids →
> declared graphic ids). **Now 82 tests in `test_pesvgeditor`.**
> (6) **General rule to apply before writing any connector-graphic code:** never derive a graphic id from a
> connector id by concatenation. Read `<p svgId>` through `PELink::graphicIdsForView`. The fzp is the source
> of truth, and the library proves the name varies by view as often as not.





> **Round-three meta-lessons (the review asked for four goldens; they found two shipped bugs):** its §5 items
> 13/14/15 named four missing proofs — heterogeneous-footprint blend-mode packing, polygon closure, `S`/`T`
> smooth-curve reflection, and the phantom `save_roundTripsThroughDisk`. All four are now written and
> mutation-tested in the tree, plus a fifth (`realizeAll_reportCountsUndoStepsPerAffectedView`) that closes
> item 12 (a whole-part batch now says "created 8 pins, 8 anchors (2 undo steps)" instead of eating N undo
> steps silently). Writing them found two REAL defects, both fixed:
> **(1) `foldCommand`'s `case 'S'` had its two argument pairs swapped** — it read SVG's `S x2,y2 x,y` as
> (endpoint, control) instead of (control, endpoint), so every smooth cubic drew its control point where its
> endpoint belonged. `path_smoothCubicReflectsPriorControl` failed on its first run; `case 'T'` was already
> correct, which is exactly why the swap survived review — a reader pattern-matches S against Q's
> `Q cx,cy x,y` shape and sees the wrong thing. Blast radius measured, not guessed: **1,909 shipped svgs
> contain 70,356 `S`/`s` commands**. Verified against the real engine rather than my spec reading — a scratch
> `QSvgRenderer` probe rendered `S 20,-10 20,0` next to both candidate `C` expansions and found the fixed
> decode **0 px different from Qt** while the shipped one was 20,218 px off. The arc lesson, restated: a
> spec-faithful re-implementation must be diffed against Qt's output, never against the spec paragraph.
> **(2) `PESvgEditor::isDirty()` read only `m_dirty`, and no typed edit ever set `m_dirty`** — a numeric X/Y
> edit, a drag, a thickness or text change pushed undo and rewrote the DOM while the editor still reported
> CLEAN, so `confirmClose()`'s `if (!m_dirty) return true;` closed the tab and lost the edit with no prompt.
> The header comment claimed "every mutation sets it" — a capability claim in prose with nothing behind it,
> the same shape as the phantom golden. Fixed at the one point of truth: `isDirty() { return m_dirty ||
> m_model.dirty(); }` — typed edits raise the undo stack's flag, raw-DOM authoring raises `m_dirty`, save
> clears both, and both clears are now load-bearing (deleting either one fails `save_roundTripsThroughDisk`).
> **The harness is where this class of error lives, so here is what it got wrong:** (1) **a mutation anchor
> that is not unique mutates the wrong site** — `m_dirty = false;` followed by `emit dirtyChanged(false);`
> appears in BOTH the load path and `saveToPath`, so `replace(a, b, 1)` "mutated" the load path twice and I
> nearly wrote up the save-path guard as dead code; assert `count(old) == 1` before replacing, always. (2) **A
> fixture that never enters the code path makes the assert vacuous** — my first save golden used the view
> label `"pcbView.svg"`, but the editor recognises the bare `"pcbView"`, so the PCB recolour never ran and
> every "no view colour was baked into the file" assert passed on a document with nothing to bake; mutation
> exposed it because the mutant was killed by a DIFFERENT test, which is the tell that your own assert is not
> the guard you believe. (3) **Put BOTH kinds of unsaved change in the fixture** — a typed edit alone never
> sets `m_dirty`, so the code that clears it was unobservable until the test also made an out-of-band raw-DOM
> write. (4) **Restore before rebuild, then re-check the binary** — after a restore I read a mutant's failure
> as a regression; the binary was still the mutant build. (5) In `test_pesvgeditor.cpp` the **file-static
> helpers are interleaved with the test bodies** (`parseFileToDom`/`loadViewDocs` sit ~500 lines below
> `QTEST_MAIN`), so a new test using them must be placed after them; my two blind re-slices damaged the file's
> tail, and the honest repair was `git checkout HEAD -- <test file>` plus re-inserting the two blocks I had
> snapshotted first — snapshot before any checkout, even of a test file, and prove the diff is additions-only
> afterwards (195 insertions, 0 deletions). (6) **Recompute aggregates from per-suite numbers**: the
> reconciled totals were **253 test functions / 271 runner passes** (was 247/265, +6 new goldens), and my first
> script's 246 was simply `test_peviewwriter` falling into the bare-Boost loop and out of the sum. **Round four put
> the tree at 255 / 273** (the `confirmClose` pair), and it also found that the round-three `isDirty()` fix had not
> fixed the close prompt -- see the round-four block below.
>
>
> **Round-four meta-lessons (GUI-verify the fix; the flag fix was not a fix).** The reviewer's last outstanding condition
> was "relink and GUI-drive it", and doing so found a live bug that the round-three work had *claimed* to close.
> (1) **Correcting a flag is not correcting its consumers.** `isDirty()` became `m_dirty || m_model.dirty()`, while the
> gate `closeEvent` actually calls -- `PESvgEditor::confirmClose()` -- went on reading `m_dirty` directly. A numeric edit
> dirtied the model, passed `save_roundTripsThroughDisk` (which asserts the getter), and still closed the tab without a
> word. Fixed by gating on `isDirty()`; pinned by `confirmClose_promptsAfterTypedEdit`, which asserts a dialog
> **appears** (a `QMessageBox` runs a nested event loop, so a posted zero-timer can read
> `QApplication::activeModalWidget()` from inside it; keep the flag in a `QSharedPointer` or a late timer writes into a
> dead stack frame), plus `confirmClose_staysSilentWhenClean`, which survives that mutant and so pins the opposite
> over-correction. **Grep the consumers of any flag you correct, and assert at the consumer.**
> (2) **A golden that asks the getter cannot see the gate.** Every suite stayed green across a shipped data-loss bug. The
> pattern that closes the gap is an env-gated in-app probe driving production paths: `PE_BENCH_DIRTY` selects with
> `handlePress` and moves with `setSelectedBox`, and then the *harness* sends a real `_NET_WM_DELETE_WINDOW` and looks for
> `_NET_WM_STATE_MODAL`. The probe must not call the thing under test or close its own window -- a probe that prompts
> itself proves nothing.
> (3) **Pick the parts-editor window by TITLE.** The app also opens a blank "Untitled Sketch.fzz - Fritzing" window that
> is larger and correctly closes without asking; selecting the biggest window closed that one and made the fixed binary
> look broken. The PE title is the part name ("220 Ω Resistor"), and `wmctrl -lpG`'s title begins at field 9, not 8 (8 is
> the host) -- the same off-by-one handed the wrong window twice.
> (4) **Detach GUI runs.** A foreground GUI verification exceeds the shell tool's ~30 s cap, gets killed mid-run, and
> leaves an orphaned app holding windows that pollute the next measurement: use `setsid nohup ... &` and read the log
> afterwards, and clean up by numeric PID with a `[b]uild-verify/Fritzing` bracket class so the pattern cannot match your
> own shell.
> (5) **Re-derive a number with a sound method, or not at all.** Re-measuring the `S` blast radius gave 4,271 files /
> 41,540 commands, contradicting the published 1,909 / 70,356 -- because `re.findall(r'd="..."')` also matches the tail of
> `id="..."`, so it had been counting letters in layer names; the same script's `re.match(r'.svg$')` matched zero files
> and reported a clean scan of nothing. With a real attribute boundary and the path-command alphabet, 1,909 / 70,356 and
> 9 / 215 reproduce exactly. A "correction" from a broken probe is worse than no recheck: it arrives wearing the
> authority of having been measured.
> (6) **An A/B needs a zero row.** Diffing fixed-vs-mutant captures of `screwshield-v15.fzp` (897 `S` commands) gave
> breadboard 3,704 differing px and icon 5,335 -- and **0 px** on schematic and pcb, whose svgs contain no `S` at all (this
> fzp's icon layer points at the breadboard svg, which is why icon moves too). The zeros were predicted from the sources
> before the diff ran, and they are what make the non-zeros read as "surgical change" rather than "the rebuild shifted
> everything". Pin the same zoom in both captures or the comparison is noise.
>
>
> The self-paint / sole-renderer / integration-plan docs below are **historical** — they describe the
> architecture being replaced. Everything in §1b below is **frozen legacy context** (it documents the
> old stack's traps; it is still the most current record of *why* the old stack is broken, which is
> exactly the motivation for the rewrite — but nothing here is a TODO list anymore; the TODO is the
> rewrite doc).

## 1b. Parts Editor deal-breaker UX (newest, this session)

Mandatory "frosting" wired across the editor, the standalone tool, and golden-tested (81 tests):
- **Text is fully editable.** A `<text>` you can only read back as "text" was the called-out deal-breaker.
  `PESvgEditor` now has `selectedKind/Text/FontSize/FontFamily/TextColor` + `setSelectedText/FontSize/FontFamily/setTextColor`,
  all written as one generic undoable **`UndoEntry::Kind::Property`** (stores raw before/after strings; a
  sentinel `attrName` `#text#` means "the child text node", otherwise a real attribute -- so content/size/face/
  colour replay through ONE undo path). A no-op (value unchanged) pushes NO undo step (fields fire on focus-out).
  The status bar hosts content+size+face+colour controls (app `initTextControls`/`updateTextControls`, mirrored
  in `tools/peditor`) shown only when the selection is a `<text>`. **Silkscreen top/bottom**: silkscreen
  top=`silkscreen`(#000)/bottom=`silkscreen0`(#444) are real layers (src/viewlayer.cpp:139,148); text reaches
  them through the existing **Move-selected-to-layer** + per-layer create menu (both fed by `availableLayers()`).
- **Unsaved-close prompt.** `PESvgEditor::isDirty()` + `confirmClose(parent)` (Save/Discard/Cancel; Save falls
  back to Save-As when no path). `PEMainWindow::closeEvent` was a bare passthrough (and used `QMainWindow::closeEvent`
  with only a forward-declared `QCloseEvent` -- a latent wild-pointer crash); it now gates on **every** view tab's
  editor (each tab is a separate editor with its own dirty flag, so saving only the active tab would silently
  discard another tab's edits). The standalone tool already gated close; it reuses the same editor API.
- **Save As defaults to a de-collided sibling** via the pure static `PESvgEditor::uniquePartFile`
  (`name.svg` -> `name-01.svg`, STRIPPING a trailing `-NN` so re-saving a variant advances it rather than
  stacking `-01-01`); golden `uniquePartFile_decollides`. File ▸ Save as New Part copies every view svg to
  such a sibling (non-destructive). File ▸ Import SVG clones a raw svg root into the active view (insertGraphic).
- **Meta-lessons:** (1) `QDomNode` has no `operator bool`/`operator!` -- `while (QDomNode n = el.firstChild())`
  does NOT compile ("could not convert 'n' from QDomNode to bool"); use
  `for (QDomNode n = el.firstChild(); !n.isNull(); n = el.firstChild()) el.removeChild(n)`.
  (2) A **0-byte `.o` from an earlier timed-out build** made the whole app fail to link with hundreds of
  `undefined reference to MainWindow::*` -- none of them your symbols; diagnose with
  `stat -c%s release/mainwindow.o` (0 bytes) and remove the truncated objects, don't chase your own code.
  (3) `pkill -f <pat>` kills your OWN shell if the command line contains `<pat>` -- recover by checking
  `ps`/sizes, never re-issue the self-matching pkill. (4) The app log at
  `~/.local/share/Fritzing/Fritzing/debug.txt` showed the live `planned=17 -> 18` create the user clicked,
  confirming the render path end-to-end (not just unit tests).
  (5) **A property field must commit on `editingFinished` (spin/line-edit) or `activated` (combo), NEVER
  `valueChanged`/`currentFontChanged`** -- those fire while the field is being SEEDed on selection, so merely
  clicking a shape would push an undo step and mark the document dirty (the setters are no-op-safe, but
  `pushUndo` sets `m_dirty` even for a no-op). This is the same principle as the `QSignalBlocker` around
  seeding: a seed must not look like an edit.
  (6) **`QDomDocument` copies SHARE one node tree -- they are NOT copy-on-write.** `QDomDocument out = doc;`
  then `out.documentElement().setAttribute(...)` MUTATES `doc` too. `buildNewPartFzp` initially did exactly this
  and silently rewrote the caller's template fzp; the `tmpl`-stays-untouched assertion caught it. To get an
  independent editable tree, round-trip through bytes: `QDomDocument out; out.setContent(doc.toString());`
  (this is also the cheapest deep clone). QDom's value-ness is a handle to shared nodes, not a snapshot.
  (7) **The canonical FZP id is the `moduleId` ATTRIBUTE on `<module>`, not a `<moduleID>` child element.**
  All 1547 shipped parts and `palettemodel.cpp` use the attribute; renew a new part's id there
  (`root.setAttribute("moduleId", …)`). `PEMainWindow::saveAs()` still reads/writes a **child** `<moduleID>`
  (a latent duplicate-id/empty-svg-name bug) -- align it to the attribute in the B slice. (8) **The PE's
  pure authoring logic goes in a window-free unit, not `PEMainWindow`:** the fzp transform now lives in
  `src/partseditor/pefzputil.cpp` (`PEFzpUtil`) so `test_pesvgeditor` can golden-test it -- that suite links
  ONLY pure units and CANNOT link `pemainwindow.cpp` (it pulls the whole `MainWindow` spine), exactly as it
  refuses `pesvgeditor.cpp`'s widget stack. When you want a golden for PE window logic, extract it to a pure
  unit first. (9) **Don't drag a heavy converter into a headless suite:** `KicadModule2Svg`'s `convert()` pulls
  an unbounded link closure (`fsvgrenderer→SvgIdLayer→PointRect` + `svgfilesplitter→svgpath*` + viewlayer)
  because it merely *includes* `fsvgrenderer.h`; golden-test the converter via the standalone `tools/peditor`
  build instead, not a Boost/QtTest suite. A `find` that lists a header is not proof it's cheap to link.

## 1. What this repo is

`landracer/fritzing-app` is a **fork-of-record** of the Fritzing EDA application (C++/Qt
electronic-design tool with a real-life "breadboard" view). It is the canonical, actively-maintained
line. Upstream `fritzing/fritzing-app` is a **read-only** remote we cherry-pick from — never push
to it (its push URL is disabled locally on purpose).

State-of-record at the time of writing:
- **Toolchain:** floating **Qt 6** (floor `QT_LEAST=6.5.3`; last full verification on this box ran
  **Qt 6.12.0**, 18/18 suites green). The old `QT_MOST=6.5.10`
  ceiling was removed; only a floor (`QT_LEAST=6.5.3`) remains. The build keys off Qt *major*
  version, so it tracks modern Qt without a hard top-end cap.
- **Parts Editor (the engine is shipped; it is NOT the current product front — multi-layer production is,
  owner decision 2026-12-31, see `docs/design/multilayer-pcb.md` and `docs/design/pe-capability-audit.md`):**
  renders and edits on the **typed-tree engine**
  `src/partseditor/peengine/*` — `PEDocument` (typed DOM + one-pass cascade + `style=`-as-CSS) ->
  `PERenderState` (transform chain, paint servers, clip/mask/marker/`use`) -> `PEScene` (hit-test -> live node
  handle) -> `PEEdit` -> `PEUndo`, composed by `PEModel`. `PESvgEditor` is the widget shell; `PEMainWindow`
  drives it per view tab, and the standalone `tools/peditor` shares the same editor. The connector LINK layer
  (`pelinkstatus`/`pelinkpanel`/`pelinkchip`/`pelinkwidget`) ties breadboard/schematic/pcb through the fzp
  declaration, which is the source of truth for which graphic represents a connector in which view.
  **Status, slices, verification numbers and the honest open list: `docs/design/pe-engine-rewrite.md` section 6.0.**
  Hands-on QA for a person (what to click, and which known gaps not to file as bugs):
  `docs/internal/pe-qa-checklist.md`.
  The three bullets further down tagged "(newest ...)" that describe a "sole-renderer / self-paint" stack
  (`peselfpaintitem`/`peitemplan`/`peprimitivegeom`/`petransform`) are **HISTORICAL** — that stack is
  deleted; keep their lessons, do not treat them as the current architecture or as a TODO list.
- **BRANCH TRUTH (re-measured and CHANGED 2026-12-31 — verify it, do not trust this bullet either way).**
  This bullet has been wrong in two opposite directions, which is the whole reason it tells you how to
  measure. The paragraph it replaced claimed "both lines landed on `develop` on 2026-12-18"; on 2026-12-31
  that was false — `develop` sat at `28bf1848` (2026-10-29) with **no parts-editor engine at all**
  (`git ls-tree develop -- src/partseditor/peengine` empty; `pesvgeditor.cpp`, `peengine/pescene.cpp`,
  `pelinkstatus.cpp` absent) while the engine plus the round-three/four review work lived on
  **`rehearsal/merge-a-b`**, 118 commits ahead. **The owner then said promote, and it is done** (2026-12-31:
  `develop` was a strict ancestor, so a fast-forward, `28bf1848..dafa973f`, pushed to `landracer` and
  tagged `backup/develop-pre-promotion-20261231`). Today:
  - **`develop` is the canonical line and carries everything** — the parts-editor engine (25 files under
    `src/partseditor/peengine`), the panelizer, the gerber preview, the welcome tab, the fab-data fixes.
  - `rehearsal/merge-a-b` still exists and is now identical to `develop`. New work: `develop` or a
    `feature/*` branch off it (§7).
  - **Local `develop` used to track the READ-ONLY upstream** (`origin/develop` = fritzing/fritzing-app), so a
    plain `git push` on the fork's canonical branch aimed at someone else's repository. Retargeted
    (`git config branch.develop.remote landracer`); check yours with `git branch -vv`.
  - Measure instead of believing: `git ls-tree -r --name-only develop -- src/partseditor/peengine | wc -l`
    (25 today) and `git rev-list --count develop..rehearsal/merge-a-b` (0 today). The lesson that produced
    this bullet survives the promotion: **a branch claim must be re-measured, because prose outlives the
    merge that made it true — or the merge that never came.**
- **Feature line:** `feature/qt6-modern-fixed` was promoted (fast-forward) into **`develop`** —
  the canonical line. It carries the Qt-6 float, the **panelizer** wizard + engine, the opt-in
  **Gerber preview**, and a fully green test suite.
- **Welcome landing page:** the app now opens on a Welcome tab (`src/sketch/welcomeview.*`)
  — recents list on the left, a live SVG-rendered **board preview** + gerber-production status on the
  right, and recents housekeeping (Remove / Purge-all). Opening a file loads into the *current* blank
  window (second file → new window). Full arc + learnings: `docs/internal/panelizer-progress.md`,
  Session 9.
- **Parts Editor sole-renderer (newest, main app and standalone):** a clean vector render/edit surface —
  `src/partseditor/pesvgeditor.*` (`PESvgEditor`), `pesvgpartloader.*` (loads a part via `.fzp`, raw source of truth;
  nested-copper confined), `peprimitivegeom.*` (per-kind move/resize geometry),
  `peitemplan.*` (`PEItemPlan::plan` — the pure, headless-tested itemization decision) — driven by both
  `PEMainWindow` and the standalone `tools/peditor` app. It renders via a **self-paint** model (Slices A–D, `peselfpaintitem.*`):
  each planned unit from `PEItemPlan::plan` is flattened (absolute geometry, identity transform) and bound to one
  `PESelfPaintItem` (a `QGraphicsObject`) that paints ONLY its own primitive(s) via `PETransform::shapeFromElement`
  — a group of editable id'd primitives is descended so each pad/pin is its own selectable item (`data(0)=id`);
  a group of opaque id-less art is rendered whole as one non-selectable item — never both, so no element is painted
  twice. `PESelfPaintItem::hitTestId(scene, point)` is the smallest-area selection. Editing is **attribute-level**
  via `PEPrimGeom`: body-drag → `moveBy(el,delta)`; a selected **resizable** primitive (rect/ellipse/line/polyline/
  polygon — `isResizable(el)`) shows a dashed marquee + **8 grips** (corners + edge midpoints) → the drag live-writes
  the resized box via generic `resizeTo(el, from, to)` (growing from the grabbed edge, not translating); a `<circle>`
  is **not** resizable (a single `r` has no honest per-axis box resize, so it shows no grips and only moves); a selected
  `<path>` shows each decoded **anchor as a node grip** → `editPathAnchor(el,i,point)` (a `<path>` is editable iff its
  anchors decode — `isEditableGraphic` fixed in Slice D so paths are selectable). Grip/node size is zoom-independent
  (`kGripPx / viewScale`). Undo is a tagged
  `UndoEntry` (Move/Resize/Anchor) replayed/reversed exactly. Select / drag-move / resize / node-edit / undo,
  bypassing (and, in Slice E, deleting) the legacy `ItemBase`/`PEGraphicsItem` double-renderer. This surface is now
  wired into the Parts Editor app shell (`PEMainWindow::init` creates one `PESvgEditor` per view tab). Design + status:
  `docs/design/pe-selfpaint-renderer.md` (current, §2b/§3b/§4) / `docs/design/pe-sole-renderer.md` (original);
  engine + interaction golden-tested in `tests/auto/test_pesvgeditor`. Original MainWindow-wiring context:
  `docs/design/pe-integration-plan.md`.
- **Parts Editor save + raw-source-of-truth (newest, Slice F):** the standalone `peditor` now has **File ▸ Save**
  (Ctrl+S, writes back to the opened file) / **Save As…** (Ctrl+Shift+S) and a **closeEvent** that prompts
  Save/Discard/Cancel when dirty. The editor exposes `PESvgEditor::saveToPath(path)` (serialises the owned
  `QDomDocument` via `toString(0)` and writes UTF-8 through `TextUtils::writeUtf8`, then clears dirty and emits
  `saved(path)`) and a `saved()` signal. **Raw-source-of-truth:** `PESvgPartLoader::loadPart` now returns the svg
  in its **raw on-disk bytes** — it does *not* recolour on load. Library svgs already author each layer's colour
  per layer-group (e.g. copper authored `stroke:#f7bd13`), so the raw DOM already displays correctly and
  `PEItemPlan`'s per-view layer filter selects what is shown. That is what makes Save a **lossless** round-trip:
  geometry edits persist in full and **no view colour is ever baked into the file** (the whole point — the raw file
  is the single source of truth; colourisation was only ever a display transform). The old `colouriseForView`
  display helper is retained (still golden-tested) but is no longer applied on the load path. Save's failure path is
  golden-tested in `test_pesvgeditor` (`save_failsWithoutFilepath`). **The round-trip golden this paragraph used to
  cite, `save_roundTripsThroughDisk`, does not exist on any branch** — a false capability claim found on 2026-12-18
  by `python3 docs/internal/check-doc-goldens.py` while answering an external review, and cited in two docs at once.
  **CLOSED 2026-12-29:** the sentence is now true -- `save_roundTripsThroughDisk` exists in `test_pesvgeditor` and
  asserts the whole claim (a typed edit reaches the bytes; the PCB display colour stays out of both DOM and file; an
  out-of-band raw write survives; reload+re-save is byte-identical). It also found the `isDirty()` data-loss bug.
- **Parts Editor TOOLING roadmap (newest, the active front — read this to continue):** the sole-renderer spine
  (render/select/move/undo/save) is DONE and **committed + pushed** to `feature/vector-editor`; **R1**
  resize-that-actually-resizes is DONE: generic `resizeTo` live-writes the selected box from the grabbed edge, and
  `<circle>` is intentionally move-only with no resize grips. **R2** measurement/units is DONE (status-bar
  readout + px/in/mm/mil selector, persisted as `partsEditorDisplayUnits`). **R3** alignment guides / snapping
  is DONE *and now visible*: drag-in guides + grid snap, and `PESvgEditorView::drawBackground` paints the grid
  lattice itself -- previously the grid was a coordinate lattice with nothing drawn, so choosing a pitch changed
  nothing on screen and read as "the grid doesn't work". Pitch is never scaled up to a comfortable spacing (a
  grid that snaps at 10 mil but draws at 100 mil would lie about where art lands); it goes quiet below 4 device
  px of real spacing instead, and `editor_gridPaintsWhenReadableAndStaysSilentWhenNot` pins both halves.
  The PE window also now has a File/Edit menu (Save / Save As / Close / Undo / Redo) -- it previously had no
  menu bar and no context menu at all, leaving those slots unreachable.
  **R4** zoom is DONE: `PESvgEditor::setZoom/zoomBy/zoomActualSize` plus a cursor-anchored `wheelEvent` and
  View-menu Zoom In/Out/Fit/100% in both shells, with the scale kept as an explicit member (`zoom()`) because
  `fitInView` picks its own factor and the view has an identity transform before first show. **R5** create/
  delete is DONE for the kinds the renderer can draw AND `PEPrimGeom` can measure (rect, circle, ellipse,
  line, polyline, polygon -- deliberately NOT path/text, which cannot yet be moved or resized, so offering
  them would create unselectable art); new art is routed through `PEViewLayerMap::resolveParent` into the
  part's layer group, never appended at the `<svg>` root.
  Measured on a real part at a 10-mil grid (painted px vs the same view with the grid off): pcb 0 at fit ->
  66k at 2x -> 478k at 8x, i.e. zoom is what makes a metric grid usable on a large view; breadboard and
  schematic already paint at fit and drop out when you zoom past the art. That asymmetry is the whole point:
  the same metric pitch is ~2 screen px on a 475-unit pcb viewBox and ~38 on a 10-unit schematic one.
  Also fixed here, because it was the actual cause of "changing the grid size doesn't refresh unless you
  change tab and come back": `setGridPx()` never repainted, so the cached background was reused. A change
  to the pitch or the zoom now calls `viewport()->update()`.
  **Blank Schematic / Icon tab -- root cause, and it was NOT zoom or path math.** Two independent defects,
  both in the shared renderer rather than in any shell, which is why the app and the standalone tool showed
  the same blank tab: (1) `PEItemPlan::plan` itemized only *id'd* leaves, and a large amount of real library
  art is **id-less** -- the reference resistor's schematic body is nine id-less `<line>`s, so nine of its
  thirteen primitives were silently discarded and the tab showed only two zero-sized terminal rects, while
  breadboard looked fine purely because its art happens to carry ids. A nested group holding a *mix* of
  id'd and id-less children fell through every branch of the walk. Fix: a container that holds id-less art
  is rendered WHOLE (under a synthetic marker id, `PEItemPlan::syntheticPrefix()`, when it has no id of its
  own); only a group whose whole subtree is editable art is descended. Id-less art is therefore painted but
  deliberately not selectable -- there is nothing to select it by -- and synthetic ids are refused by the
  edit path. (2) `paintOne` read `stroke`/`fill`/`stroke-width` **only off the leaf**, ignoring SVG
  inheritance from the enclosing `<g>`; art that declares colour on the layer group (ordinary SVG, and what
  `colouriseForView` leaves untouched for non-pcb views) resolved to NoPen+NoBrush and drew literally
  nothing. Now resolved by walking ancestors (`styleOf`). Both had to be fixed: with only (1), ink stayed
  at zero.
  **Icon view was worse than blank -- it was showing the wrong svg.** `PESvgPartLoader::View` had no
  `IconView` enumerator and the view-tag selection was a ternary chain with no arm for it, so an icon
  request fell through to `schematicView`: the app's Icon tab was labelled Icon and displayed the
  schematic. Any icon report was untestable through the loader because it could not ask for icon. `View`
  now has `IconView`, and `loader_eachViewSelectsItsOwnSvg` asserts the four views resolve to four
  *distinct* files -- asserting only that icon "loads" would have passed on the schematic's own svg.
  **A verification-rig trap that cost several rounds:** `applyViewName` had no `icon` branch and returned
  silently, so `peditor part.fzp icon` captured the *PCB* view under the name "icon" -- a capture that
  looked perfectly plausible and measured the wrong view every time. An unrecognised view name is now a
  visible status message. Generalise: **a capture tool that silently ignores an argument is worse than one
  that crashes**, because the output looks like data.
  **Layer filter blanked whole views -- the Icon tab specifically.** `PEItemPlan::plan(root, visibleLayers)`
  dropped every top-level child whose id was not in the fzp-declared layer list. The fzp declares
  `<layer layerId="icon"/>`, but a large number of shipped icon svgs have NO `<g id="icon">` -- the art sits
  directly under `<svg>` or under a tool-generated group (Inkscape g20/g22, "Layer_1"). The filter discarded
  all of it, so the Icon tab was empty while breadboard/pcb/schematic happened to name their group after the
  layer and looked fine. Fix: the filter hides ONLY a group whose id is a KNOWN canonical layer (copperN,
  silkscreen, schematic, module, icon, ...) that is NOT declared for this view; an unrecognised group id is
  never hidden. The RJ45 icon went 0 -> 208 primitives planned.
  **A "why is PCB affected / I can't select" report was NOT a selection bug -- measure it.** `PESvgEditor::
  viewID()` used `ViewLayer::idFromXmlName(m_label)`, which walks a static table ViewLayer fills lazily; in a
  parts-editor launch path that has not run that init it returns UnknownView for a real "pcbView" label, so
  `PEViewLayerMap` came up empty, `availableLayers()` was blank (an empty layer menu), and every explicit
  copper create target was refused. `viewID()` now maps the four stable fzp xml names locally, so the PE no
  longer depends on the main window's init order. On the real RJ45 pcb svg, 18 id'd features plan as 18
  selectable before and after -- the reported PCB breakage did not reproduce; what changed visibly on PCB was
  `styleOf` (inherited group colour now applied), which made previously-invisible `fill="none"` art appear.
  That is correct SVG, but it is the "artifact": verify by counting planned/selectable units, not by eye.
  **Actual Size was ~90x too small, because scale 1.0 is NOT actual size.** A part-svg user unit is 1/90
  inch (Fritzing's SVGDPI; PEUnits already uses it). `zoomActualSize()` set scale 1.0 = one user unit per
  device pixel, so an RJ45 came out a fraction of its real footprint. The app's own `MainWindow::actualSize()`
  is `absoluteZoom(dpi*100.0/SVGDPI)`, i.e. matrix scale `physicalDpiX()/90`; PE now matches it. A test that
  asserted `zoom()==1.0` had pinned the wrong behaviour -- a golden that agrees with the bug is a golden that
  hides it. Circle is now resizable UNIFORMLY (r from the larger axis; it stays round), which is why
  `geom_resizeToCircle` was rewritten rather than left asserting the old "not resizable".
  **Create can target a named layer** (`createGraphic(kind, box, targetLayer)` + `availableLayers()`): a
  shape can be authored onto copper0/copper1/silkscreen, the prerequisite for a via/hole (a via is a copper
  pad). An unknown target is refused, never appended at the root. The Tools ▸ New <kind> submenu repopulates
  the layer list per active view on aboutToShow because layers are view-dependent.
  **PCB "can't select / adding a shape eats an original / artifacts" was a REAL regression, and the
  root cause was NOT where the report pointed.** My icon-blank fix had reused the schematic-blank fix's
  `!subtreeHasIdLessArt` gate, so a mixed group (id'd pads + id-less outline) like the RJ45 `<g id=copper1>`
  painted as ONE non-selectable unit -- pads unclickable, and a new shape repainted the whole group bbox (the
  "artifact"). Fix: a group with ANY editable descendant is descended; id-less art still paints via `styleOf`
  inheritance. Then a second, older bug surfaced while proving it: `isEditableGraphic` gated on
  `QRectF::isValid()`, which is FALSE for a rect with width==0 OR height==0. A horizontal or vertical line
  (a resistor edge, a wire, most PCB/schematic pins/pads) is exactly that, so every axis-aligned line was
  silently unselectable. "Computable box" must mean `width()>0 || height()>0`, NOT `isValid()`. Verified on
  the user's real saved part: 10 selectable before create, 11 after, nothing removed.
  **Never conclude a bug is "not reproducing" because YOUR fixture is flatter than the user's.** I first
  tested a different, flat pcb svg (all leaves at top level) and wrongly reported "PCB selection fine, the
  artifact is just inherited-colour showing up." The user's actual file nested the pads inside an id-less
  mixed group, and only there did the whole-unit rule bite. When a user reports a concrete file breaking,
  run the real planner/editor code against THAT file (local_parts copy), not a tidy hand-written fixture --
  an unrepresentative fixture is how a confirmed-sounding diagnosis ships a regression.
  **QRectF::isValid() is width>0 AND height>0 (strict).** It is false for any zero-width or zero-height box,
  which makes it the wrong "is there geometry here" test for line-like primitives. This is not documented
  where you'd expect it and it silently drops axis-aligned art from selection.
  **A golden that asserts the buggy behaviour hides the bug.** `geom_resizeToCircle` pinned "circle is not
  resizable", `editor_zoomClampsAndPinsThePivot` pinned `zoom()==1.0` for actual-size (which is ~90x too
  small), and `plan_idLessArtIsPaintedWhole_notDropped` pinned "mixed group -> one non-editable unit" (which
  is exactly what killed PCB selection). All three GREEN tests were concealing defects. When you change
  behaviour, grep the suite for tests that encode the OLD contract and rewrite them to the new one with a
  comment saying why -- do not leave a passing-but-wrong golden.
  **`style="..."` was the blank icon/schematic all along -- the renderer read attributes only.** A
  large share of shipped library art (the ENTIRE core icon set, 325+ core svgs) declares colour ONLY in the
  CSS `style` attribute (`style="fill:none;stroke:#000;stroke-width:1px"`), not as `fill=`/`stroke=`
  attributes. The app's own loader lifts `style=` into attributes before rendering
  (`TextUtils::fixStyleAttribute`), but the sole-renderer works on the **raw source-of-truth DOM**, so it had
  to read `style=` itself. `styleOf` read `e.attribute("fill")` and nothing else -> NoPen+NoBrush -> the art
  "planned fine" (208 units) yet drew literally nothing. This, NOT the planner or the layer filter, is why the
  Icon tab stayed blank after the filter fix. Fix: `styleOf`/`propFromStyle` (peselfpaintitem.cpp) and
  `styleAttrOrInherited` (pesvgeditor.cpp) lift the property out of `style=` (real attribute still wins per the
  SVG cascade). Golden: `selfPaint_readsColorFromStyleAttribute` (a style=-filled rect must produce ink).
  **Lesson: when art "loads and plans" but renders blank, check the STYLE SOURCE, not the geometry** -- a raw-
  DOM renderer that skips CSS `style=` silently blanks every style-authored part.
  **PCB layer colour is now a PAINT transform, never baked in.** The library pcb svg authors copper in
  arbitrary colours and Fritzing recolours on display (`ItemBase::setUpImage`: copper1 `#fdde68`, copper0
  `#f9a435`, silkscreen `#000000`/`#444444`); breadboard/schematic/icon are NOT recoloured (authored colours).
  `rebuildScene` computes the enclosing canonical layer per element (`enclosingLayerId`, walking ancestors --
  copper0/copper1 share one document so the colour is keyed off the GROUP, not the view) and hands it to
  `PESelfPaintItem::setDisplayColor`, which overrides fill+stroke at paint time. The DOM is never mutated, so
  Save stays lossless and no view colour leaks into the file. Golden: `displayColor_overridesAuthoredColor`.
  **Undo enablement was reading the wrong stack -- "undo doesn't work".** `PESvgEditor` keeps its OWN undo
  history (`m_undo`/`m_undoPos`, emitted via `undoRedoChanged()`); it never touches the inherited MainWindow
  `QUndoStack` (`m_undoStack`, still used for metadata/connector edits). The Edit menu bound undo/redo enablement
  to `m_undoStack::indexChanged`, so the items stayed permanently greyed and Ctrl+Z looked dead even though
  `PESvgEditor::undo()` works. Fix: `updateEditActions()` reads the ACTIVE editor's `canUndo()/canRedo()`, called
  from each editor's `undoRedoChanged` signal and on tab switch (`setCurrentViewId`). **A shell that owns several
  per-view editors must drive toolbar/menu state from the per-editor signal, not an app-global stack it doesn't use.**
  **Stroke-width (thickness) control (R5b):** `PESvgEditor::setSelectedStrokeWidth(double)`/
  `selectedStrokeWidth()` read/write the selected element's `stroke-width` (attr or `style=`) and push a
  `UndoEntry::Kind::Stroke` (stores from/to doubles; undo/redo set the attribute directly -- stroke width is an
  independent attribute, no geometry replay). The PE status bar hosts a `QDoubleSpinBox` seeded on `elementSelected`
  and committed on `editingFinished`. Golden: `strokeWidth_setReadBackAndUndo`. Now 67 tests in `test_pesvgeditor`.
  **Measurement system M1/M2/M3 (newest -- the "make R2/R3 actually usable" arc; roadmap `pe-editor-roadmap.md`
  §Measurement).** The prior system was "mostly blind": R2 only READ a status-bar string, nothing SET a
  coordinate, and there were no rulers. Three slices fixed it, all green + goldens in `test_pesvgeditor`:
  (1) **M1 numeric X/Y/W/H entry.** `PESvgEditor::setSelectedBox(QRectF box, bool resize)` is the ONE write
  path, composed from the proven `PEPrimGeom::moveBy` (translate) + `resizeTo` (size) -- so a typed value
  behaves exactly like a drag and replays on undo (a `Move` entry for position, a `Resize` for size; two
  steps when both change). Works for EVERY editable kind INCLUDING `<text>` (`localBounds` gives text an
  honest font-metric box, so a typed X/Y repositions a label precisely -- the "shapes AND text need an
  editable x/y" ask); a move-only kind (circle/text/path) moves but IGNORES a size change rather than
  distorting it, and `selectionResizable()` reports that so the shell greys W/H for it. A new
  `selectionResized()` signal (emitted by setSelectedBox AND by the move/resize commits) re-seeds the fields
  live mid-drag. Hosted as four unit-aware `QDoubleSpinBox` in the app status bar (`initPositionControls`/
  `updatePositionControls`) and the standalone tool, seeded via `QSignalBlocker`, unit-converted with
  `PEUnits`. Goldens `numericBox_moveResizeAndUndo`, `numericBox_textMovesOnly` (assert position to a TOLERANCE
  -- moveBy advances x/y by `desired - current`, a double within a hair of the target but not bit-exact, so a
  bit-exact `QCOMPARE` on a moved coordinate is a golden that hides the arithmetic it pins).
  (2) **M2 on-canvas dimension labels.** A transparent `PEDimOverlay` (a `QWidget` child of the view,
  mouse-transparent, translucent) paints the selection's W/H chips + an origin crosshair, reading the view
  transform each paint so text is a fixed size at any zoom; never touches the DOM. (3) **M3 on-canvas rulers**
  (top/left strips, tick marks + labels on PEUnits "nice" steps, unit badge, origin crosshair at svg (0,0),
  live cursor tick), driven by ONE persisted preference `partsEditorShowRulers` (View ▸ Show Rulers, default
  on) in both shells; golden `rulerToggle_roundTripsPreference`.
  **Measurement meta-lessons (the traps that cost rounds):** (a) **`QWidget::grab()` does NOT paint
  `QGraphicsView::drawForeground`** (it renders the widget tree, not the viewport paint-engine layer) but it
  DOES capture `drawBackground` (the grid proved it) + opaque child widgets -- so rulers that must be diffable
  headlessly paint their tick marks in scene coords via `drawBackground` + an opaque BAND child widget, NOT
  in `drawForeground` device space (the first draft did and was invisible to the capture harness). (b) **Don't
  couple ruler visibility to the selection** -- bands/badge show with no selection; only the W/H chips are
  selection-scoped (hiding the whole overlay when nothing was selected hid the rulers). (c) **Bands are opaque
  device-pinned child widgets** (re-pinned in the overlay's `resizeEvent`) so they hug the viewport edge
  regardless of fit letterboxing, while tick marks stay in scene coords. (d) `QAbstractScrollArea::
  viewportMargins()` is protected -- expose via a public accessor on the view subclass (`viewFrameMargins()`),
  and `mapToScene(QRect)` returns `QPolygonF` (needs `.boundingRect()`). (e) **Offscreen `grab()` layout is
  flaky** (fit letterboxing shifts the art between runs), so a fixed-pixel ruler A/B diff is noisy for the TOP
  ruler -- the LEFT ruler + a code-level toggle golden are the honest signals; a golden that "passes" on a
  device-space ruler a grab can't see is a golden that hides the feature. Now 92 tests in `test_pesvgeditor`.
  **Measurement chrome invisible in the APP -- `m_statusBar` was null (the real "I see no measurement
  system").** `PEMainWindow::init()` OVERRIDES `MainWindow::init()` and skips the base window chrome, so
  `m_statusBar` (assigned only at `mainwindow.cpp:361`) is `nullptr` in every PE window. All five PE
  status-bar builders (`initUnitsReadout`/`initSnapControls`/`initTextControls`/`initPositionControls` + the
  stroke control) begin `if (m_statusBar == nullptr) return;` -- so EVERY measurement control (units readout,
  snap/grid, text, the M1 X/Y/W/H fields, thickness) silently no-op'd, and the PE showed none of it, even
  though the code was present and unit-tested in the standalone tool (which uses `statusBar()` directly, so
  it always worked). Fix: `if (m_statusBar == nullptr) m_statusBar = statusBar();` once in `init()` before
  the builders (`QMainWindow::statusBar()` lazily creates the bar -- confirmed in Qt docs). **META-LESSON:
  a `nullptr` guard is a silent feature-killer, and a tool that wires a control differently from the app
  HIDES an app-only wiring bug -- "unit-tested + works in the tool" is NOT proof the user sees it in the app;
  always rebuild + launch the real app and look.** The PE subclass that skips the base init must create any
  base chrome it relies on (status bar, etc.) itself.
  **Stale-binary trap (this is what "spinning wheels" actually was).** `build/Fritzing` was a day old while
  the source was edited today, yet `make` said "Nothing to be done" because that `build/` tree had no `.o`
  files (a degenerate/partial tree) -- so `make` no-op'd and never relinked, and the user kept running a
  binary that predated M1/M2/M3 entirely. Before concluding a change "did nothing": check the binary's mtime
  AND `strings <bin> | grep <new-symbol>` (e.g. `setSelectedBox`) to confirm it actually contains your code;
  if it doesn't, rebuild from a FRESH dir (the app root Makefile exposes `make release`, not `make Fritzing`;
  the binary lands at `<builddir>/Fritzing`, not `<builddir>/release/Fritzing`). `ln -s build-fresh/Fritzing
  build` (gitignored) is a cheap way to stop `./build` from being stale.
  **A golden that passes WITHOUT its fix is documentation, not a regression guard.** I "fixed" `hitTestId` to
  rank by painted area (perimeter×stroke) instead of bbox so a hollow outline loses to a shape inside it, then
  mutation-tested by restoring the OLD bbox ranking -- and BOTH new selection goldens still PASSED. So the
  ranking was never the bug and my change was unproven; I REVERTED it rather than ship an unverifiable
  behaviour change. The truth (now pinned by `interaction_hollowOutlineYieldsToShapeInsideIt` +
  `interaction_realRj45SquareIsSelectable`, which drive the real `RJ45_TRXCOM.fzp` pcb through the production
  loader + `handlePress`): the RJ45 `<rect id=square>` (5.2x5.2) and `connector0` (a pad r~2.55 centred inside
  it) GENUINELY OVERLAP, so the bbox ranking already selects the square on its bare edge and the pad where
  they overlap -- which is CORRECT (the pad is what's visually on top). The "can't pick the square up" report
  is therefore either the stale binary, or a request for click-through CYCLING among exactly-overlapping
  shapes (a UX addition, not a fix) -- confirm with the user before building it. **Run the real-planner/
  editor code against the EXACT reported part (a real-part golden, no hand-picked coords), and mutation-test
  every claimed fix; a fix that survives its own mutation test is not a fix.** Now 94 tests.
  **Per-tab layer workspace + polygon-close + boundingRect style fix (newest):** (a) **Tabs are now real
  workspaces.** `PEMainWindow::loadViewDocument` parsed the fzp `<layers>` but called `setDocument` WITHOUT
  ever seeding the editor's `m_visibleLayers`, so every app tab rendered with an EMPTY (show-all) filter --
  the tool was always correct because `PESvgPartLoader` returns `visibleLayers` and `tools/peditor` calls
  `setVisibleLayers` first. Fix: added `PESvgEditor::setDefaultVisibleLayers()` (sets `m_visibleLayers` with
  NO rebuild) and `loadViewDocument` now feeds it the fzp-declared layer ids BEFORE `setDocument` (which does
  not touch `m_visibleLayers`, so the seed survives). On a pcb doc whose copper0/copper1 share one file this
  finally gives the pcb tab {silkscreen,copper0,copper1} with no bleed. (b) **`<polygon>` now CLOSES.**
  `PETransform::shapeFromElement` built polyline AND polygon as an OPEN move+line-to chain (the old
  "Qt6 has no close-segment type" limitation), so a created polygon drew as a square missing one side and a
  fill had nothing to close on. Fix: polygon additionally does `lineTo(first)` + `closeSubpath()`; polyline
  stays open by definition. Golden `geom_polygonShapeIsClosed` proves it with a pixel A/B (closed polygon
  inks strictly more than the identical open polyline) -- a `QPainterPath::Element`-type probe does NOT work
  (Qt6 `closeSubpath()` is not reliably observable that way, so an element-type golden passes on broken code).
  **CORRECTION (2026-12-18), CLOSED (2026-12-29):** that golden was deleted with the self-paint stack and closure
  went unproven on the typed-tree engine until `test_peengine`'s `geom_polygonClosesAndPolylineStaysOpen` re-pinned
  it: polygon and polyline are decoded from the SAME three points, so the closing side is the diagonal, and a
  `QPainterPathStroker` (closure is a stroke fact -- an open subpath is implicitly closed for FILLING) must contain
  the diagonal's midpoint for the polygon and must NOT for the polyline. Mutation-tested: deleting the
  `lineTo(firstX,firstY)`/`closeSubpath()` pair in `decodePoly` fails it. Honest limit: what `closeSubpath()` adds
  on top of the closing line (the join at the shared vertex) is still not observable with a containment probe, so
  the golden pins the missing SIDE, which is the bug that was reported.
  (c) **`PESelfPaintItem::boundingRect` now reads stroke-width through `styleOf` (attribute OR CSS `style=`)**,
  matching `paintOne`. boundingRect previously read only the `stroke-width` ATTRIBUTE; for style=-authored art
  the dirty-rect was smaller than the painted pixels, so a changed thickness left stale paint / bled into a
  neighbour's refresh until a later select/move forced a rebuild -- the likely cause of "changing thickness
  does odd things until I select or move". A latent bug of this class: **any geometry the renderer reads for
  bookkeeping must go through the same `styleOf` resolution as the paint, or the raw-DOM renderer's
  attribute-only shortcut silently under-covers.** (d) **Blank Schematic -- ROOT CAUSE FOUND AND FIXED (it was
  the render path all along; the earlier "proven not the render path / need a user log line" note was WRONG
  because its own ink metric was lying).** The schematic resistor body is 9 id-less `<line>`s. `PEItemPlan::plan`
  itemized each as a whole (non-editable) unit, but gave every id-less element the SAME synthetic id per tag
  (`syntheticPrefix()+tagName`, e.g. all nine = `§synthetic§line`). `rebuildScene` then resolved each unit with
  `findById(root, p.id)`, which returns the FIRST match -- so nine planned units collapsed onto the one first
  line and eight of nine body lines never painted; the tab showed only the two id'd `connectorNpin` stubs (the
  "two floating pins" picture the user kept seeing). The Icon view survived only because its art happens to be
  id'd (so no id collision) -- which is exactly why icon looked fine and schematic did not, and why reports
  varied by part: ANY view with id-less art (paths, groups, repeated lines) was hit. **Fix:** `PEItemPlan::Planned`
  now carries a direct `QDomElement el` handle; `rebuildScene` paints `p.el` directly and NEVER re-resolves a
  synthetic unit by id. (Id-less art stays non-selectable on purpose -- the id, not the handle, is the selection
  key -- but it now always RENDERS.)
  **The trap that hid it for rounds: the ink metric measured the WIDGET, not the ARTWORK.** `QWidget::render` over
  the editor paints the dark theme background, so a "count non-white pixels" test saturated to ~180000 for a
  near-empty scene and GREEN-LIT a visibly-blank schematic. `QCOMPARE`s that pass on broken output are worse than
  no test. The honest golden (`app_loadDefaultPart_allViewsRenderArt`) renders the SCENE alone
  (`PESvgEditor::scene()`, a permanent accessor) onto WHITE, counts DARK (`qGray<128`) pixels, replicates
  `PEMainWindow::loadViewDocument` verbatim on the real shipped resistor fzp, and asserts each view clears a floor
  far above the two-pin-only count. Lesson, and the meta-lesson: **a mutation/ink check that the background
  satisfies is dead code that hides regressions -- measure the thing under test (dark artwork on white), never a
  signal the chrome already saturates.** Now 71 tests in `test_pesvgeditor` (full suite green on a fresh build).

  **The RJ45 Jack's square-with-hole and black outline could not be selected or moved -- because they had no
  `id`, and `PEItemPlan` only made an element editable if it carried one.** The user moved the 8 copper rings
  and was left with a copper `<path>` (a square with a round drill-hole, the non-electrical mechanical pad) and
  a black silkscreen outline that simply refused every click. Root-caused by running the REAL planner against
  the EXACT file from the screenshot (`sparkfun-connectors_rj45-8_pcb_fix.svg`, resolved title->fzp->`<pcbView>`
  image): the planner emitted 10 selectable pads + 1 id-less `<path>` + 4 id-less silkscreen `<line>`s (the
  whole outline group, one synthetic id). So two distinct things were wrong, both fixed:
  (1) **id-less *leaf* primitives are now selectable.** `isEditableGraphic` no longer requires an `id`;
  `PESvgEditor::setDocument` calls `normalizeIds()` BEFORE the first rebuild, minting a stable unique id onto
  every editable leaf that lacks one (same proven finder `createGraphic` uses). A content-derived synthetic id
  can NOT work here: the four outline `<line>`s are identical (same coords/style), so any derived id collides
  -- only a per-element id keeps "click THIS edge" resolving to exactly this edge across select->move->rebuild->
  re-select->undo. The ids are additive and persist on Save (the raw svg is the source of truth); they are inert
  to the app's render path (SvgFileSplitter only mints its own under a superTransform). An id-less *group* of
  opaque art is still painted whole + non-selectable. (2) **Hit-testing was fill-only, so a `<line>` was
  unclickable even with an id.** `PESelfPaintItem::hitTestId` tested `boundingRect().contains()`, but a
  horizontal `<line>` has a zero-height bbox that `contains()` never satisfies. Added `PESelfPaintItem::shape()`
  = the union of each sub's path STROKED at its `stroke-width` (via `QPainterPathStroker`; `<text>` contributes
  its font-metric box), and hit-test against `shape()` not `boundingRect()`, still smallest-area. **Both fixes
  were required and neither alone is enough** -- the id makes it a selectable unit, the shape() makes a hairline
  actually clickable. `PESvgEditor`'s undo/redo/delete/move-by-id all resolve the leaf by its real id now.
  **Meta-lessons:** (a) a `QPainterPath` has NO `QRectF` constructor -- use `addRect()`; there is also no
  `QPen::toStrokePath` -- use `QPainterPathStroker::createStroke`. (b) `PEItemPlan::plan` gates "descend a
  group to per-leaf units" on `subtreeHasEditableGraphic && !subtreeHasNonEditableGraphic` -- a MIXED group
  (some id'd pads, some id-less art) is painted WHOLE so the id-less art never double-paints the artifact; a
  canonical LAYER group is ALWAYS descended. `descendGroup()` is the single shared rule (was duplicated inline).
  (c) goldens that pinned the OLD rule 2 ("a `<path>`/`<text>`/`<g>` is opaque whole") had to be rewritten --
  path/text are first-class editable leaves now, and an `<image>`/`<defs>`/comment-only group is NOT emitted
  as a plan unit at all (no selectable, self-paintable primitive). (d) When a build is killed mid-compile by a
  tool timeout it leaves a **0-byte `.o`** that the next `make` treats as current -- here `textutils.o`=0 bytes
  gave a fake `undefined reference to main`/`TextUtils::*`; `find . -name '*.o' -size 0 -delete` then relink.
  (e) **`pkill -f <pat>` still matches your own shell** if the shell's command line contains `<pat>` -- use a
  bracket class (`[b]uild/Fritzing`) in the pgrep/pkill pattern. Now 89 tests in `test_pesvgeditor`.

  **PCB "lightning bolt" artifact = `<rect rx/ry>` ignored by `shapeFromElement`.** The RJ45 Jack PCB tab drew a
  solid copper-yellow quadrilateral at the footprint's top-left corner -- and the same view's `id="square"` pad
  rendered as a *filled hard-cornered blob* instead of a thin rounded outline. Root cause: `PETransform::shapeFromElement`
  built every `<rect>` with `addRect()` and silently dropped `rx`/`ry`, so a **rounded** pad lost its corner radius;
  with the rounding gone the recoloured copper read as a flat filled quad (the "bolt"). The app's own loader does it
  right (`SvgFileSplitter` svgfilesplitter.cpp:282 calls `addRoundedRect` when `rx||ry`). Fix: read `rx`/`ry`
  (per SVG, if one is given and the other isn't, the missing one takes the given value) and `addRoundedRect` when
  either is > 0. **Two traps that hid it:** (1) `rx`/`ry` are SVG *geometry attributes*, NOT CSS properties -- a test
  that sets `style="rx:4"` fails to round and looks like the code is broken; the raw-DOM renderer must read the
  attribute (real library pads author `rx="..."`). (2) `bakeIntoPoints` leaves `rx`/`ry` untouched on a rect, so they
  survive `flatten()` and the new path reads them -- the bake is still lossless. Golden `geom_roundedRectHonoursRxRy`
  renders a rounded vs a square rect 10:1 and asserts the rounded shape leaves its square corner pixel white (a
  square fills it) -- at 1:1 the corner pixel is filled for both, so the test scale is load-bearing.
  **Lesson: when an SVG element renders with the WRONG SHAPE (not blank), diff `shapeFromElement`'s per-kind decode
  against `SvgFileSplitter`'s same-kind decode** -- the PE renderer is a re-implementation and drifts on optional
  attributes (`rx`/`ry` was the first; anything the app reads and `shapeFromElement` doesn't is the same class of bug).
  `rx`/`ry` was a REAL latent rect decode bug, but it was NOT the user's bolt.

  **The RJ45 Jack "lightning bolt" (the ACTUAL one) = two bugs in `PEPathShapeAdapter::onCommand`, NOT rect/`rx`.**
  I first mis-diagnosed this as `rx`/`ry` and shipped that change -- it had zero effect on the user's bolt because
  **I reproduced against the WRONG PART**: the user's tab is titled "RJ45 Jack" = `sparkfun-connectors-rj45-8-pth`
  (image `sparkfun-connectors_rj45-8_pcb_fix_bottom.svg`), but I had been rendering `RJ45-TRXCOM` -- a different
  file with a plain rounded-`<rect>`. Lesson: reproduce against the EXACT file the user is looking at (title ->
  fzp -> `<layers image>` -> svg), not a plausible neighbour. The real bolt is the copper **pad-with-drill-hole**
  `<path>` at the footprint's top-left, which is **id-less** and reads:
  `d='m2.3368,2.8118 1.8796,0 0,1.8796 -1.8796,0 0,-1.8796z M2.7766,3.7516a0.5,0.5 0 1 0 1,0 0.5,0.5 0 1 0 -1,0z'`
  (an outer square drawn as an implicit-lineto chain, plus a round drill hole drawn as two half-circle arcs).
  The `SVGPathRunner` folds a command plus all its implicit repeats into ONE `commandSignal` -- the square arrives
  as `command='m' relative=true` with **10 args** `[2.33,2.81 | 1.88,0 | 0,1.88 | -1.88,0 | 0,-1.88]`. Two decoder
  bugs, both in `onCommand`:
  (1) **SVG implicit-repeat not handled for `m`/`M`.** Per SVG, after a moveto the FIRST pair is the start and
  EVERY LATER pair is an implicit **lineto relative to the RUNNING pen position**. `onCommand` treated every pair
  after the first as another `moveTo` -- so the whole square was DROPPED (only the last moveTo left a stray point),
  and it never advanced the running cursor. The curve branches (`C/S/Q/T`) had the mirror bug: each repeated group
  reused the single entry `const QPointF c` snapshot, so points 2+ resolved against the pre-segment cursor instead
  of the advancing one. Fix: `M` case emits `moveTo` only for the first pair, `lineTo` after, advancing `c` each
  pair; curve cases carry a `base` that advances to each new anchor.
  (2) **`A`/`a` (elliptical arc) had NO case** -- the runner emits `'A'` (svgpathrunner.cpp:92) and the adapter's
  switch silently no-op'd, DROPPING the drill hole. With the hole gone, the outer square's NON-ZERO fill filled the
  whole box = a solid yellow quad at the top-left (the "bolt"). Fix: a new `arcToCubics` helper (SVG 1.1 F.6
  endpoint->centre parameterisation, split into <=90-degree cubics, tangent handles per Qt's `arcTo`). **The two
  bugs were coupled:** fixing only (1) still painted a solid square, because the hole (2) is what cancels the
  square's winding; and the arc hole renders correctly only once the square also decodes. `fillRuleOf` already
  defaulted correctly (WindingFill), so this was never a fill-rule issue. Golden
  `geom_relativePathWithArcDecodes` pins the exact `d`: outer-square bbox + curve elements + a rendered
  white-in-the-hole / copper-in-the-body check (the copper `#f7bd13` is LIGHT by qGray, so the render check tests
  for the WHITE background in the hole, not `qGray<128`). Now 74 tests, green.
  **Lessons: (a) when a path renders with the wrong SHAPE, dump the signal stream (`command`,`relative`,`args`)
  AND the decoded `QPainterPath` elements -- the bolt was obvious the moment I saw the 10-arg `m` and the missing
  arcs; (b) a re-implementation that reuses one coordinate-base snapshot across a whole emitted command is wrong
  for ANY multi-coordinate command once you understand the runner's folding; (c) `QPainterPath::Element::isCurveTo()`
  flags only the endpoint of a cubic (2 elements/segment), and `QRectF::operator|=` ignores zero-size rects, so
  both mislead a hand-rolled geometry golden -- render and count pixels instead.**

  **PCB see-saw + schematic text (the "fix one tab, break another" loop) -- now resolved AND pinned.** Fixing
  the schematic (id-less art) made the PCB tab regress; here is why it kept flip-flopping and the rule that
  finally satisfies every tab at once. Two independent defects, both in the shared renderer:
  (A) **PCB artifact + wrong pad/hole colour.** The planner's "paint an id-less/leaf-less group whole" rule
  fired on `<g id="copper0">` even though it only wraps a nested `<g id="copper1">` that holds the real pads
  -- so copper0 painted its whole bounding box (the artifact) and `enclosingLayerId` walked to the OUTER layer
  so copper1's pads got copper0's colour. Fix: in `PEItemPlan` a **canonical layer group is a hard boundary
  that is DESCENDED into even when nested** (`isLayerGroup` -> `walkOne`, not paint-whole), so each pad becomes
  its own unit whose enclosing layer is the INNERMOST one it truly lives in; and `enclosingLayerId(el,
  m_visibleLayers)` now keys off the **view's declared layer set**, not a fixed canonical list (walking the
  fixed list mis-resolved copper1 pads under a silkscreen sibling to "silkscreen" -> painted them BLACK, which
  the dark-ink metric then scored as dark=0). This mirrors the app exactly: `ItemBase::setUpImage` recolours by
  `layerAttributes.viewLayerID` (the layer being drawn), never by walking to an outer ancestor.
  (B) **Schematic missing text.** `PETransform::shapeFromElement` has no `QPainterPath` for `<text>` (returns
  false), so `paintOne`'s `drawPath` drew nothing -- the `1`/`2` pin labels vanished while the body drew. Fix:
  `PESelfPaintItem` now keeps a path-less `Sub` for each `<text>` and renders it via a new `paintText`
  (`QPainter::drawText` at baseline x/y, honouring `text-anchor` middle/end by measured advance, `font-size`,
  `font-family`, `fill` default black). `boundingRect` unions `textBoundsFor` so a text-only unit still repaints.
  Related SVG-correctness fix in `styleOf`: when a property resolves nowhere, return the SVG **initial value**
  (fill=black, stroke=none, stroke-width=1) instead of empty -- empty resolved to NoBrush+NoPen and drew
  nothing for any shape that declares neither (the same "geometry fine, renders blank" trap). With stroke
  defaulting to none, `paintOne` now guards `drawPath` behind `pen!=NoPen || brush!=NoBrush` so a stroke-less,
  fill-less primitive is not stroked black.
  **Meta-lesson for the whole saga: a dark-only ink metric has a FALSE NEGATIVE on recoloured copper.** The PCB
  view's top-copper #fdde68 is LIGHT (qGray>128), so counting `qGray<128` pixels rates a fully-drawn PCB as
  "blank" (dark=0). The honest check counts dark OR clearly-non-neutral colour (`max-min channel > 30`); neither
  is satisfiable by the white scene background. `plan_pcbNestedCopperResolvesToInnerLayer` pins rule A;
  `app_loadDefaultPart_allViewsRenderArt` (scene-only, dark+colour, the app's real loadViewDocument math on the
  shipped resistor fzp) pins all four tabs rendering art. When a user says "fixing X broke Y" on this renderer,
  RE-RENDER ALL FOUR TABS as images before shipping -- do not trust any single number. Now 72 tests, green.

  **The "RJ45 Jack" square-with-hole would not move (the real cause -- NOT the lightning-bolt/decode saga).**
  A user screenshotted the app's "RJ45 Jack" tab: three objects (dot/circle/square), the square "stays locked"
  when the others move, and reads as a solid blob. Two hard facts, both MEASURED against the EXACT shipped
  asset (title -> fzp -> `<layers image>` svg): (1) the window title "RJ45 Jack" is
  `sparkfun-connectors-rj45-8-pth-fix2.fzp` (pcb svg `sparkfun-connectors_rj45-8_pcb_fix_bottom.svg`), NOT
  the `RJ45_TRXCOM` part a prior session had been golden-testing -- a wrong-asset fixture. (2) The "square" is
  a copper **`<path>`** `d='m2.33,2.81 1.88,0 0,1.88 -1.88,0 0,-1.88z M2.77,3.75 a0.5,0.5 0 1 0 1,0 0.5,0.5 0
  1 0 -1,0z'` (outer square + drill-hole arcs), and it RENDERS FINE in isolation (drill hole punched, verified
  by scene-render pixel probe = white at the hole centre). The reported lock has TWO real bugs: (a) **path
  `moveBy` returned `true` WITHOUT moving it.** `PEPrimGeom::moveBy` for `Kind::Path` skipped every relative
  segment as "translation invariant" -- but an ALL-relative path (this one starts with lowercase `m`, every
  segment relative) had nothing to shift, so `d` was rewritten identically and the shape stayed put while the
  editor still marked it "moved". (b) **`bakeIntoPath` CORRUPTED a relative path on every flatten.** It
  uppercased the command letter and emitted `points(startCursor)` as one absolute `M` -- but `points()` of a
  folded `m x,y dx,dy ...` returns the raw delta numbers mis-resolved against a single cursor, so baking (which
  `rebuildScene` runs on EVERY element, and a moveBy must survive) smeared the square and, worse, silently
  destroyed the `a`-arc drill hole (it had NO arc case). Fix: path `moveBy` now composes a `translate(dx,dy)`
  onto the element's OWN `transform` (the SVG idiom; lossless, encoding-agnostic -- never touches `d`), and
  `bakeIntoPath` now DECODES via `shapeFromElement` (which folds implicit-lineto and turns `A`/`a` into cubics)
  then re-encodes the `QPainterPath` as absolute `M`/`L`/`C` (`encodePainterPathAbsolute`) -- geometry-exact,
  arcs survive, nothing re-folds. `localBounds` for a `Path` also folds the element's own `transform` (a move
  must move the box before the next rebuild flattens it). Undo reverses the translate cleanly because
  `flatten` folds `translate(+d)`/`translate(-d)` to identity and removes the attribute. **Meta-lessons:**
  (a) **a move-by that returns `true` without relocating anything is worse than one that returns `false`** --
  the editor commits an undo entry and the user sees a no-op; verify a move by the DECODED geometry
  (`localBounds`/`shapeFromElement`), not the returned bool nor the raw `d`. (b) **`bakeIntoPath`'s
  segment-by-segment rewrite was a latent corruption of ANY transformed relative/arc path, but only surfaced
  once path-moveBy produced a transform** -- a "fine because nobody hits it" code path is a loaded gun; the
  first feature that makes it reachable (path move) also exposes it. (c) **re-encode through a normalized
  intermediate (`QPainterPath`: no arcs, no implicit pairs, no relative) beats re-emitting the source
  encoding** -- the whole class of folding bugs is bypassed. (d) **Qt6 `QPainterPath::Element` has NO close
  element** (`isMoveTo`/`isLineTo`/`isCurveTo` only; a cubic is 3 elements, `isCurveTo` flags the FIRST of
  the 3, not the endpoint -- earlier notes here were wrong), so a path-encoder that scans elements must
  skip `i+=3` on a curve and cannot re-emit `Z`. Rewrote the stale `geom_movePath` golden (pinned the old
  d-editing contract, verified via transform-ignorant `pathAnchors`) to assert the decoded-shape contract;
  added the end-to-end real-asset golden `interaction_realRj45SquareIsSelectable` (real drag through
  handlePress/handleMove/handleRelease -> moved by delta -> undo restores -> hole still punched). Now 94 tests.
  Also (user UX asks, same surface): the selection marquee is now a THICK SOLID BLACK cosmetic outline (was a
  thin dashed cyan "tracking box"), and the ruler band strip is TRANSPARENT (was an opaque `0x33` strip that
  covered the tick marks) with only the unit badge keeping a translucent backdrop -- a solid band over a ruler
  hides the very marks it is supposed to frame.

  **R5 SCOPE DECISION (product owner, 2026): this IS the full-blown parts editor -- full old-PE parity + new.**
  Do NOT scope down to "edit-existing only." The definitive gap inventory + build plan is
  **`docs/design/pe-feature-gap-audit.md`** (read it before scoping any PE work). KEY FINDING there: the old
  authoring machinery (connector/terminal writers `addConnectorsIfNeeded`/`addRectToSvg`/`addNewTerminalPoints`,
  `addDefaultLayerIfNotInSvg`, `createSvgFromImage`) was ALWAYS **pure QDomDocument** -- only its *display* used
  `ItemBase`/`ModelPart` (`createFakeModelPart`), which the self-paint rewrite correctly replaced. So full
  authoring is built by **porting the DOM logic + a native terminal-drag handle on the self-paint surface**, NOT
  by resurrecting ItemBase -- no double-render regression. Import converters (Geda/Kicad/raster) already exist in
  `src/svg/`. Build order (audit §4): R5c layer-move → text/path first-class → library-at-hand → import →
  create-new-part → save-as-variant → **terminal/authoring layer last** (the one novel/risky front). Missing pieces
  all existed in the deleted `PEToolView`/`PESvgImport`/`PEBlankPart` cluster (4,912 lines, recovered from git
  `bbb9f60d^`) and have NOT been rebuilt on the new renderer.
  **B+C (terminal authoring) DONE (newest).** Netlist-correct authoring is now on the self-paint surface. The
  contract a part must satisfy (verified against the shipped `resistor.fzp`): fzp `<p svgId="connectorNpin"
  terminalId="connectorNterminal" layer="..."/>` + svg `<rect id="connectorNterminal">` on the view layer group.
  (1) **The FZP side was ALREADY live** -- `PEMainWindow::connectorCountChanged` clones `<connector>` elements and
  stamps `svgId="connectorNpin"`, so it was NOT re-ported from the obsolete cluster; only the **svg terminal-rect**
  side was missing. (2) **B** = new pure unit `src/partseditor/peterminal.{h,cpp}` (`PETerminal::setTerminalRect`
  upserts the tiny locator rect into the layer group located by id -- like the old `addRectToSvgAux` -- repositions
  in place, refuses an unknown layer rather than misfiling on the `<svg>` root; `terminalCenter`;
  `terminalIdForConnector`). (3) **C** = `PESvgEditor::setConnectors/setTerminalEditing/terminalHandlePos` draw a
  draggable handle per connector (seeded from the stored terminal, else the `connectorNpin` pad centre); the drag
  live-writes the rect + commits a new `UndoEntry::Kind::Terminal`. **Terminal undo MUST rewrite the
  `connectorNterminal` rect directly** -- the shared undo id-lookup keys on `e.id` = `connectorN` (the pad), which
  is a different node than the terminal, so a generic id-replay silently misses it (handled before the id block).
  (4) **Terminal handles are scene chrome** -- `rebuildScene()` calls `m_scene->clear()`, so the dot pointers must
  be dropped there AND the dots re-asserted from `updateSelectionVisual()` (which `rebuildScene` calls at its end);
  a forgotten clear = dangling-pointer delete crash on the next rebuild. (5) `PEMainWindow::loadViewDocument` seeds
  each view editor via the new `connectorIdsForView(viewID)` (connector ids whose `<p>` declares a layer this view
  owns), and **View > Show Terminal Handles** toggles every editor. **Fixed during B: the saveAs child-vs-attribute
  moduleId bug (see below) and confirmed `saveAs()` now stamps the `moduleId` ATTRIBUTE.** REAL-app sketch/route/DRC
  verification is the remaining manual step. (6) **`makeSvgFileName`/`saveAs` must key off the `moduleId`
  ATTRIBUTE, not a `<moduleID>` child** -- 0 of 1794 shipped `.fzp` carry the child; every reader
  (`textutils.cpp`/`fzpinfo.cpp`/`palettemodel.cpp`/`modelpartshared.cpp`) reads the attribute. The old writer read
  the child for the svg filename AND wrote the child back for the stamped id, so they silently disagreed; it now
  reads + stamps the attribute (legacy child kept in sync only if present). `PEFzpUtil::buildNewPartFzp` was
  simplified to renew only the attribute (dead child write removed).
  **R6** Metadata/Icon
  blank + Schematic-not-showing (root cause: the no-palette-item fallback
  `retrieveModelPart("generic_ic_dip_8_300mil")` names a moduleId that **does not exist** in the bundled tree → blank
  default launch). Note separately that `PESvgPartLoader::View` has **no `IconView`**, so the standalone
  `tools/peditor` cannot open the icon view at all (the app can: `PEMainWindow` goes through
  `ViewLayer::IconView`, not that loader) -- don't debug an "icon is blank" report against the tool.
- **Icon "pac-man" disc + blank Breadboard = degenerate elliptical ARCS (the shared `arcToCubics`).** Same-class,
  two cases (full detail in `docs/design/pe-selfpaint-renderer.md` §8.5): a gem/pin icon disc authored as one
  self-closing arc whose **endpoint == startpoint** was treated as a zero-length no-op and dropped (only the facet
  wedges floated → pac-man); a breadboard body drawn as a **near-full arc** (chord ≈ 0) made raw F.6.5.3 ill-conditioned,
  resolving the centre to x=-5.6e7 → whole view blank. **Fix:** exact `start==end` → draw a full ellipse as four
  quadrant cubics; a near-full arc whose resolved centre sits >1.5r from the endpoint midpoint → reject the spurious
  root and use the midpoint. Proven by a headless probe that rendered the raw svg BOTH through the app's
  `QSvgRenderer` (correct) and the PE path (buggy) and diffed. Full-ellipse and near-full are DIFFERENT branches
  (`chord < rmax` never hits the exact branch). Goldens `geom_fullCircleArcIsDiscNotPacMan` +
  `geom_nearFullCircleArcStaysAtEndpoints`, each mutation-tested. **Meta: a re-implementation that is *spec-faithful*
  can still be wrong where the real engine (Qt) is numerically robust -- reproduce against Qt's output, don't trust
  the spec derivation; a tiny-chord arc is the same class as a zero-length one.**
- **Icon tab "half the SVG shows" (the ACTUAL icon-tab cause) = H/V implicit-repeat RUNS truncated by the path
  decoder.** NOT the arc, NOT the planner/filter/colour. `PEPathShapeAdapter::onCommand` handled `H`/`V` with a
  SINGLE value (`args.value(0)`), but an SVG `H`/`V` command can carry an implicit-repeat RUN of coordinates
  (`H4.581 12 20` = three line-tos, each advancing only x). It dropped every value after the first → any icon/breadboard
  shape chaining `H`/`V` ran with half its outline missing. The authoring half had the mirror bug: `PEPathSegment::anchor()`
  checked the `>=2`-arg pair branch BEFORE its `H`/`V` branch, so `H`/`V` never matched and fell through to the pair
  branch → garbage node. **Root: the PE path decoder is a re-implementation of SVG path semantics and was missing
  the implicit-repeat continuation for `H`/`V`** (M/L/C/S/Q/T/A already looped their runs correctly). Fix: loop the
  whole run in `onCommand` (advance the running cursor per value) and in `anchor` (an H/V run resolves to its last
  single value on the held axis); set `m_lastCurve='L'` after an M/L/H/V run so a stray `S`/`T` reflects a line.
  Goldens `geom_pathHVRunDecodesFully`/`geom_pathAnchorsHVRun`/`geom_pathSmoothCurveReflects`/`geom_pathArcRunDecodes`,
  all mutation-tested. **Rename map + gap (2026-12-18):** the H/V-run decode survives as `path_implicitRepeatChainDecodes`,
  but as of 2026-12-29 it IS pinned again -- `test_peengine`'s `path_smoothCubicReflectsPriorControl` +
  `path_smoothQuadReflectsPriorControl` feed `S`, chained `S`, an implicit-repeat `S` run, `S`-after-`L` (must NOT
  reflect), relative `s`, `T`, `T`-after-`L` and relative `t`, comparing element-by-element against a hand-built
  `QPainterPath`. **Feeding an `S` at all is what found the swapped-pair decode bug** (see the round-three block at
  the top). Names in this paragraph are historical; grep for the behaviour. **Meta (the real lesson the user kept driving at): every tab hit "the same class" because the
  SHARED decoder skipped a command's continuation; per-tab symptoms are one bug. Make the shared `onCommand`/`anchor`
  honour EVERY command's implicit-repeat run and the whole class goes away — don't chase per-tab symptoms.**

  the spec derivation; a tiny-chord arc is the same class as a zero-length one.**
- **Tests:** all wired test suites build and pass on Qt 6.11.2 (see §5). `test_folderutils` was wired

  into `auto.pro` and the Boost-suite `.pro` files were converted to all-explicit `$$absolute_path()`
  source/headers (the path-keying hazard that made the aggregate `-j` build fail nondeterministically).
  `test_pesvgeditor` (QtTest, `QTEST_MAIN` — it links the widget/path-decode stack to raster-render the
  self-paint item) was added for the sole-renderer engine + interaction.

## 2. How the project is laid out

Top-level:
- `phoenix.pro` — the single qmake root. `TEMPLATE = app`, `TARGET = Fritzing`. Pulls in every
  `pri/*.pri` subsystem and sets the Qt floor / dependency detection.
- `pri/` — one `.pri` per subsystem (items, model, svg, simulation, dock, autoroute, gerberpreview,
  sketch, connectors, …) plus dependency-detection files (`quazipdetect.pri`, `boostdetect.pri`,
  `svgppdetect.pri`, `libgit2detect.pri`, `openssl3.pri`, `spicedetect.pri`, `clipper1detect.pri`).
- `src/` — application logic. Subsystem dirs mirror `pri/*.pri`:
  `src/autoroute` (PCB autorouter + the ported breadboard autorouter: `breadboard*.cpp`), `src/gerberpreview`, `src/svg`, `src/simulation`, `src/items`,
  `src/model`, `src/mainwindow`, `src/sketch`, `src/dialogs`, `src/referencemodel`,
  `src/partseditor`, `src/eagle`, `src/ipc`, `src/program`, `src/utils`, …
- `parts/` — the part library (metadata `.fzp` + `.svg`). **An embedded git repository** (not a
  submodule) pointing at `fritzing/fritzing-parts`.
- `tests/auto/` — the automated test suites, wired through `tests/auto/auto.pro` (see §5).
- `docs/` — the living documentation (this is the source of truth beyond this file):
  - `docs/panelizer.md` — user-facing panelizer guide.
  - `docs/design/panelizer-v2.md`, `docs/design/gerbview-port-reference.md` — design references.
  - `docs/design/part-migration.md` — the obsolete-part swap feature.
  - **`docs/design/pe-engine-rewrite.md`** — **THE LIVE parts-editor plan.** Replaces the whole
    self-paint stack with a proper typed-tree + inherited-`LayoutState` + transform-chain `RenderState`
    engine (`src/partseditor/peengine/*`), modeled on lunasvg/ThorVG/nanosvg. **Start any parts-editor
    task here.** The three docs below are the *historical* stack it replaces.
  - **`docs/design/pe-performance-guardrails.md`** — **binding before touching any parts-editor paint
    path.** The measured tab-switch freeze (**51 048 ms → 4 ms**) and the rules that keep it fixed: never
    derive a font size from the zoom (single seam `PESvgEditor::rulerLabelPointSize`), paint chrome in
    device space, never block on the user inside a load/paint loop, and keep `boundingRect()` covering
    what `paint()` emits. Carries the app-bench command, the current per-tab repaint baseline, and the
    measurement traps (`processEvents` timing lies, a modal looks exactly like a hang, detached GUI
    processes get reaped by the harness).
  - **`docs/design/multilayer-pcb.md`** — the scoped plan for upstream #4065 (>2 copper layers). Planned,
    zero code. Read it before any layer work: it has the measured cost (266 side-addressed
    `ViewLayerPlacement` sites, 296 `Copper0/Copper1` refs in 37 files), the one architectural decision
    (layers are addressed by **side**, not index), the slice sequence P0–P8, and the honest reason nobody
    has done it (the parts library, not the code). **P0 in that plan is panelizer work we owe anyway**:
    the fab bundle's copper is currently a `header + M02` stub.
    **Revised 2026-12-31 (owner): layers are the MAIN priority**, ahead of the parts editor, and the build
    order is now **standards-first** — §15 records the industry standard and measures our gap against it
    (no X2 layer attributes anywhere, no `Stackup` in our `.gbrjob`, two competing layer tables, nine
    `if (boardLayers() == 2)` guards that are the real shape of "two layers"), §16 re-orders the slices
    S0–S9 and **supersedes §6's ordering**, §17 records the doc correction that came out of it
    (`docs/panelizer.md` claimed the bundle's gerbers came from `GerberGenerator`; only Edge_Cuts and
    Drill do).
  - **`docs/design/pe-capability-audit.md`** — the parts editor's **capability audit and build plan**
    (2026-12-31, measured): what the PE *is* (12,602 shell + 4,020 engine lines, 234 goldens across 7
    suites), what it cannot do (each row names its probe: no path booleans, no clipboard, no library
    browser UI, no layer panel, no raster import, no `<textPath>`), and the ranked plan PE-1..PE-10. It
    supersedes the *status* claims of the three older PE docs and keeps them as history and as the parity
    map. Read it before scoping PE work — the R1–R6 roadmap's "definition of done" is already satisfied,
    so the remaining gaps are beyond old-PE parity.
  - **`docs/internal/pe-issue-list-2027-01.md`** — the user's 2027-01-01 drive: nine reported PE gaps with a
    screenshot (`docs/internal/images/pe-labelissue-2027-01.png`, versioned because it was invisible in
    `~/Pictures`), each mapped to the code that produces it and to a slice (PE-11a/11b chrome repaint on
    tab switch, PE-12 creation dialog, PE-13 the footprint toolbox dock, PE-14 persistent alignment bars).
    **Start PE work here**, then `pe-capability-audit.md` for the ranked backlog.
  - **`docs/internal/upstream-giveback.md`** — what we owe upstream and how to send it, with the
    pick-and-place PR built and **verified against upstream's own tree** (branch `upstream/cpl-contract`).
    `docs/internal/outreach/ken-4350.md` is the send-ready accessibility outreach. Both are blocked on the
    same thing: this box's `gh` token is invalid.
  - `docs/internal/upstream-watch.sh` — the staying-current habit, one command with a memory (upstream
    commits we lack by **patch-id**, PRs merged upstream since the last look, everything updated). Run it
    weekly and before a release; `--record` stores the marker. Upstream sat frozen for five months, which
    is exactly when a fork stops looking.
  - `docs/design/vector-editor.md` — *(historical; superseded by `pe-engine-rewrite.md`)* spec that
    scoped the editor's feature surface (library-at-hand + in-app vector editing + SVG round-trip;
    svgedit/Inkscape as references). Keep its feature list as what-to-build; the *how* is the rewrite.
  - `docs/design/pe-integration-plan.md` — *(historical)* wired the legacy self-paint `PESvgEditor`
    into `PEMainWindow`. Replaced by the rewrite.
  - `docs/design/pe-selfpaint-renderer.md` — *(historical)* root-caused the old double-draw; the
    self-paint stack it documents is being **replaced**.
  - `docs/internal/panelizer-progress.md` — newest-first working log for the panelizer/gerber effort.
  - `docs/internal/external-review-2026-12-17.md` — an outside review of the panelizer/gerber/test
    hygiene, kept because we are working through it rather than arguing with it. Findings it raised
    that are now fixed are marked in `panelizer-progress.md` Session 13; anything still unaddressed
    there is fair game. Scratch notes (`homerun*.md`, `pr-*.md`) are gitignored on purpose — if a
    scratch file holds a fact the repo needs, promote it into `docs/internal/` like this one.
  - `docs/internal/issue-triage-log.md` — newest-first log of upstream issues we investigated and **shot
    down** (closed as FIXED / NOT REPRODUCIBLE / USER ERROR / WONTFIX / DESIGN LIMITATION), with root cause
    + evidence. Read this before assuming a reported issue is a real bug.
  - `docs/internal/feature-backlog.md` — decision-grade triage of deferred upstream feature PRs (what we
    landed vs ditched, and why).
  - **`docs/internal/upstream-sweep-2026-12.md`** — the standing disposition of the upstream backlog
    (468 open issues / 41 open PRs) against this tree, tiered, each row naming the measurement behind
    it. Regenerate the inventory with `bash docs/internal/upstream-sweep.sh` (it counts; it does not
    decide). Re-run before any release and after any upstream activity — check with
    `git rev-list --count 5aa56a51..origin/develop` whether there is any.
  - `docs/internal/accessibility-4350-assessment.md` — upstream #4350 (Ken Perry's accessibility
    branch) reviewed against our tree: what the 114-file/+16,274/−61 branch really is, the merge
    friction per seam, and the S0→S7 slice plan. Read before answering that thread or touching
    accessibility work; the one-placement-engine question in §5.3 is a decision, not a merge artifact.

## 3. Build & run (out-of-tree, always)

```sh
mkdir build && cd build
qmake6 ../phoenix.pro
make -j"$(nproc)"
./Fritzing
```

**Build-dir layout: two directories, on purpose.** `build/` is the application and `build-tests/` is the
test suites; anything else is scratch and is deleted when the session ends. This tree had accumulated
**eight** `build*` directories (331 MB) across sessions, and the one being *run* held a 13-day-old binary —
the stale-binary trap in its longest-lived form, because `make` in a fresh dir says nothing while an old
dir says "up to date". So before concluding a change did nothing: `stat -c '%y' build/Fritzing` against
`git log -1 --format=%cd`; if the binary is older, `rm -rf build && mkdir build && qmake6 ../phoenix.pro &&
make -j"$(nproc)"`. **A clean build is the only honest baseline here** — a half-written object tree has
produced both 0-byte `.o` files and a `make` that no-ops, and neither announces itself.

Runtime libs that must be present: Qt 6 (base/svg/serialport/5compat/tools), QuaZip-Qt6, Boost, libgit2,
OpenSSL 3, **ngspice shared lib** (searched in standard dirs like `/usr/lib64`, `/usr/lib`), svgpp. See
`README.md` (per-distro: Ubuntu/Debian, Fedora/RHEL, macOS, Windows) and `INSTALL.txt` for the package list.

## 4. Conventions on this fork (follow these)

- **Root-cause before editing.** When a test fails or behavior looks wrong, check `git log` for the
  code path first. Two of our three historical test "failures" were *stale goldens* (deliberate
  behavior changes where the test lagged) and only one was a real bug. The fix differs completely
  depending on which it is. Do not blindly regenerate a golden to green.
- **Feature toggles are real preferences.** e.g. gerber improvements are gated on
  `QSettings` `gerberExportImprovementsEnabled`; tests must **pin** such settings to be deterministic.
- **Golden-test the engine logic**, not just smoke tests (gerber bytes, SVG parse geometry).
  A test that re-implements the production loop and asserts its own arithmetic proves nothing —
  assert a property of the data, or call the production function. If a golden cannot fail, delete
  it or say so in the comment (see the `autoFitPicksSmallestFittingPreset` rewrite).
- **A `success` flag means "what was asked for is on disk", not "the function finished."** Report
  failure when the artifact is a placeholder or a fallback, and surface warnings on the SUCCESS
  path too — a warning nobody sees is a warning that did not happen. Both panelizer export paths
  shipped this wrong (see `fix(panelizer)` 809a4711): a frame plus empty copper layers reported
  success, and valid-but-empty RS-274X is accepted silently by every fab ingest.
- **Never invent a default for a physical dimension.** A substituted board/panel size lays out a
  plausible-looking job at the wrong geometry, and a wrong-size panel that reaches a fab costs
  real money. Propagate "unknown" (an empty `QSizeF`) and refuse with a message naming the file.
- **Commit style:** Conventional Commits (`feat(scope):`, `fix(scope):`, `test(scope):`, `docs(scope):`).
  Small, landable, reviewable slices — reviewable diff size is the maintainer bottleneck.
- **Never destroy uncommitted work.** Before any destructive Git command (`git checkout --`, `git restore`,
  `git reset`, `git clean`, patch reversals), commit the current work or save a snapshot/patch to the backup
  location. A path-level `git checkout --` on uncommitted code permanently erases the only copy. Use
  `git clean -fd` only for ignored scratch; do not use `-fdx` unless scratch is backed up.
- **New feature work:** prefer a new `feature/*` branch from `develop`, land as its own slice, and
  open a PR into `develop`. Update the relevant `docs/design/*` and append to `docs/internal/*`.

## 5. Tests — how to build & run (all must stay green)

`tests/auto/auto.pro` builds these suites. Boost suites run headless; QtTest suites need
`-platform offscreen`.

```sh
mkdir build-tests && cd build-tests
qmake6 -o Makefile ../tests/auto/auto.pro boost_root=/usr
make -j"$(nproc)"
# Boost suites:
./test_svg/test_svg
./test_textutils/test_textutils
./test_gerber/test_gerber
./test_svg2gerber/test_svg2gerber
./test_ngspice_simulator/test_ngspice_simulator
./test_project_properties/test_project_properties
./test_breadboard_routing_score/test_breadboard_routing_score
./test_breadboard_route_graph/test_breadboard_route_graph
./test_folderutils/test_folderutils
# QtTest suites (headless):
./test_panelizer/test_panelizer         -platform offscreen
./test_gerberpreview/test_gerberpreview -platform offscreen
./test_peviewlayermap/test_peviewlayermap -platform offscreen
./test_peunits/test_peunits             -platform offscreen
# test_pesvgeditor is now QTEST_MAIN (widgets raster render), so it also takes -platform offscreen.
./test_pesvgeditor/test_pesvgeditor     -platform offscreen
# test_peviewwriter uses QTEST_GUILESS_MAIN (core-only, no gui platform plugin registered), so it takes
# NO -platform arg -- pass it one and it prints its help and exits. Run it bare:
./test_peviewwriter/test_peviewwriter
./test_pedfault/test_pedfault           -platform offscreen
./test_peengine/test_peengine           -platform offscreen
./test_pealign/test_pealign             -platform offscreen
# test_pickandplace is also QTEST_GUILESS_MAIN (QtCore + QtTest, QTransform is Gui *math* and needs
# no window system), so like test_peviewwriter it takes NO -platform arg. Run it bare:
./test_pickandplace/test_pickandplace
```

**19 suites** total (9 Boost + 10 QtTest) as of 2026-12-31, when `test_pickandplace` (the pick-and-place
file contract) was added. Re-count from `auto.pro`'s
`SUBDIRS` every time rather than trusting any list — including the one above, and including a count carried
forward in prose: `test_peengine` and `test_pealign` sat in `SUBDIRS` but off this list once, and went unrun for
a whole session because of it. Prose elsewhere in this file says "18 suites green" — that was the count at the
time it was written, not the current total; the same trap as trusting a carried-forward number. On
`fix/panelizer-truth` (pre-merge) `auto.pro` lists **10**; a green run there is
"green for everything that exists there", not "18 green" — say which you ran.

- **Boost suites:** "no assertion failures were found" == pass (run bare, no `-platform offscreen`; that arg
  is QtTest-only). Note: `test_pedocument` was **deleted** in Slice E (it tested the now-removed legacy
  `PEElement`/`PEDocument` model); its live `PEPath` round-trip goldens were ported into `test_pesvgeditor`.
- **QtTest suites:** print a `Totals: N passed, 0 failed` line, and all take `-platform offscreen`
  (headless raster). `test_pesvgeditor` is `QTEST_MAIN` because the renderer rasterises via the widget stack.
- **A QtTest `Totals:` number counts `initTestCase` + `cleanupTestCase`.** The inherited pair is in the test
  database and is counted even when the class never declares it, so **runner total = test functions + 2**
  (verified 2026-12-19: `test_panelizer` prints 16 for 14 functions; `test_peengine` 86 for 84). Quote the
  function count when comparing growth, or a rename looks like progress. Authoritative count:
  `grep -c '^PASS   : [A-Za-z]*::[a-zA-Z_0-9]*()'` on the run output, minus 2.
- **Re-count the suite list from `auto.pro`'s `SUBDIRS` every session.** It is the cheapest way to "verify" a
  subset and report green.
- **Build out of source, always — in-source artifacts silently disable tests.** Proven 2026-12-17:
  stale June build artifacts left inside `tests/auto/test_panelizer/` (all git-ignored, therefore
  invisible to `git status`) made `#include "test_panelizer.moc"` resolve to the *stale in-source*
  moc instead of the generated one. Ten new test slots compiled, linked, and **never ran** — the
  suite reported `6 passed` while the binary contained no trace of them. Two checks:
  `ls tests/auto/test_*/*.moc tests/auto/test_*/*.o tests/auto/test_*/Makefile` must find nothing
  (fix with `git clean -fdX tests/`), and after adding a test,
  `strings <builddir>/<suite>/<suite> | grep -c <newSlotName>` must be >= 1.
- **Check that the goldens named in the docs still exist: `python3 docs/internal/check-doc-goldens.py`.** It pulls
  every backticked `verb_camelCase` token out of `AGENTS.md` and the PE design docs and reports the ones no
  `void NAME()` defines. Triage rules are in its docstring: historical sections legitimately name tests of the
  deleted self-paint stack (the rename map lives in `docs/design/pe-engine-rewrite.md`, "Golden names drift"), so a
  hit there is a naming problem; a **present-tense** claim naming a missing test is a real defect. The first run found
  three: `save_roundTripsThroughDisk` (cited twice, defined nowhere), polygon closure and `S`/`T` smooth-curve
  reflection (both implemented in `pegeom.cpp`, both silently unpinned by the rewrite). **All three are closed as of
  2026-12-29** -- the probe's first three findings are now real goldens, and two of them (`save_roundTripsThroughDisk`,
  `path_smoothCubicReflectsPriorControl`) turned out to be guarding shipped bugs, not just prose. A drift probe that
  finds only naming problems is working; one that finds none while two bugs ship is not, so keep running it.
- **A reproduction command is a test with no runner -- pin it to a SHA and re-run it at the coordinate you publish.**
  The round-three reviewer ran `git rev-parse HEAD^1 HEAD^2` out of the "reproduce everything" appendix of
  `docs/internal/external-review-2026-12-18-response.md` and it **failed**: the tip had moved past the merge (three
  commits at the reviewer's fetch, seven by the time we fixed it -- and the first draft of this bullet said "seven"
  for the wrong coordinate, the same disease)
  merge and is linear, so `HEAD^2` is no revision at all. The commands had been run -- on the day they were written,
  when the tip still *was* the merge. Pattern that fixes it: derive it once (`MERGE=$(git log --merges -1 --format=%H
  <branch>)`), use `$MERGE^1` / `$MERGE^2` after that, and publish `git rev-list --count $MERGE..<branch>` so "the tree
  I reviewed" is unambiguous. Auditing the whole appendix instead of patching the reported line found three more of the
  same class: a `refs/heads/*panelizer*` glob that matches two unrelated branches (a false mismatch handed to a careful
  reader), a `grep -c 'void '` that returns 15 where the published count is 4 test functions, and three table rows
  pasted twice. A fourth came only from **extracting the fenced block and running it in order** instead of
  re-reading lines: item 2's bare `cd build-tests` left items 3b/3c/4 running from the wrong directory, failing
  on paths that do exist -- fixed by subshelling the build/run group and anchoring paths to
  `git rev-parse --show-toplevel`. A block meant to be pasted top to bottom must not leak its cwd, and a
  per-line re-read cannot see a per-block bug; `bash -n` on the extracted block costs nothing (and catches the
  mirror mistake -- a `# comment` after a trailing backslash silently kills the continuation). The two-way lesson: when checking a claim against a doc, **grep the file's wording, not your
  paraphrase** -- this file says "runner total = **test** functions + 2", so searching for "runner total = functions +
  2" produces a false gap that reads like a finding.
- **When you correct a flag, grep for its consumers and assert at the consumer.** `PESvgEditor::isDirty()` was fixed
  to union in the model's dirty bit while `confirmClose()` -- the gate `closeEvent` consults -- kept reading the raw
  member, so a numeric edit was discarded on close with no prompt and all 18 suites stayed green. The golden that
  catches this shape asks whether a *dialog appeared*, not whether a getter returned true (see §11.1 of
  `docs/internal/external-review-2026-12-18-response.md`). Corollary: a claim of the form "fixed X, therefore the
  user sees Y" is not finished until something has driven Y.
-- **When a bug is really a contract between two columns of an output file, fix every writer of that format and land a guard that fails if anyone re-derives the rule.** The pick-and-place rotation bug (upstream #4351) is the case study: the defect was mirrored-Y coordinates next to an un-mirrored `atan2(m12, m11)` angle, and that exact shape had been copied — with a comment saying `// from GerberGenerator::exportPickAndPlace` — into our own panelizer CPL writer and into the IPC-D-356 exporter, where nothing tested it. Fixing only the reported site leaves the bug in the tree. The guard is a test that greps the shipped writers for the forbidden derivation (`noFabWriterDerivesRotationOutsideThisUnit`); it must strip comments before matching, because a guard that trips on the prose explaining the bug gets deleted, and it must hard-fail rather than `QSKIP` when it cannot find the repo root, because a silently opted-out guard is the trap above.
- **A give-back is not a `git cherry-pick` in the right direction: build it against the other tree.**
  Before offering anything upstream, `git worktree add /tmp/ub origin/develop`, apply the change there,
  and **run the tests in that tree** — then say in the PR body what you could not verify (e.g. "upstream
  caps `QT_MOST=6.10.10`, my box runs 6.12, so CI is the verifier for the app target"). Doing this found
  two real problems that reading the diff could not: our rotation-guard test *fails* on upstream unless the
  `ipc_d_356.cpp` fix ships in the same PR (their copy still hand-rolls the angle), and the guard itself
  hard-failed on a writer that legitimately does not exist upstream (`src/svg/fabexporter.cpp` is
  fork-only). Related and general: **a guard that scans shipped files must skip a file that is absent and
  still hard-fail when the repo root cannot be found** — an absent file cannot contain the pattern, while
  an unresolved root is the silent-opt-out trap this file already documents.
 **Grep for a constant in BOTH cases before claiming a behaviour is untested.** `grep 'fdde68' tests/` finds nothing
  and the nested-copper recolour looks unpinned; the tests spell it `#FDDE68`. Case-sensitive greps produce false
  gaps, which are worse than no gaps because they read like findings. Break the line you fixed, rebuild, and
  name the golden that fails. If nothing fails, the test does not cover the fix (and if the mutant
  "survives" an unverified rebuild, suspect a stale binary — `make` says nothing when a 0-byte or
  up-to-date object is lying).
- `test_qsysinfo` is **intentionally not wired** into `auto.pro` — its golden hardcodes one specific
  machine (OS/kernel/arch), so it can only ever pass on that host. Do not wire it in; if revived,
  rewrite it to assert behavior, not a machine-specific golden.
- **qmake path-keying hazard:** in test `.pro` files use explicit `$$absolute_path()` entries for ALL
  sources/headers. Mixing `$$files(*.h)` globs (which key rules differently) with absolute entries emits
  *duplicate* moc object rules and breaks the link. Concretely: a relative `$$files(*.h)` self-glob of a
  suite dir *plus* absolute `$$absolute_path(../../../src/…/x.h)` entries for Q_OBJECT headers (e.g.
  `debugdialog.h`) makes qmake emit both a relative- and an absolute-keyed rule for each `moc_<x>.o`, so
  the meta-object TU compiles to an **empty** object only under the aggregate `-j` build — link then fails
  with `undefined reference to main` / missing `TextUtils::*` / `vtable for SvgFileSplitter`. Each suite
  passes in isolation, which hides it. **Fix (now applied to every suite):** drop the `$$files(*.h)`/
  `$$files(*.cpp)` self-globs and list each source with a single `$$absolute_path()` entry (name the
  suite's own `test_*.cpp`(s) explicitly). Verify with a fresh clean `-j` aggregate build, not isolation.
- **A standalone tool that uses bare `QSettings()` must call `setOrganizationName`/`setApplicationName`.**
  `QSettings()` with no arguments resolves against the org/app names, which the *application* sets
  (`fapplication.cpp` sets `Fritzing`/`Fritzing`). A separate `main()` that never sets them resolves to
  `~/.config/Unknown Organization/<target>.conf` -- a completely different file, silently. Every preference
  the app saved is invisible to the tool and vice versa, so a preference-driven feature you just verified
  end-to-end in the app reads as broken in the tool (and a preference you seeded for the tool does nothing
  in the app). This produced a false negative on a grid-painting check: the code was correct, the capture
  tool simply could not see the setting. `tools/peditor/main.cpp` now sets both names. When adding any
  `tools/*` binary that reads a preference, set the same two names as `fapplication.cpp`, and check
  `~/.config/Unknown Organization/` exists as the tell that you have hit this.
- **Do not measure "did it render" with a dark-pixel count.** The desktop theme here paints the canvas a dark
  grey, so `a.sum(axis=2) < 600` reports the *background* as content and returns ~850k pixels for a blank
  canvas and for a fully drawn one -- the metric saturates and every comparison is meaningless. It sent a
  real "schematic renders blank" investigation off the rails until the metric was replaced. Use either
  (a) an A/B diff against the same scene rendered with the feature off (what `test_pesvgeditor`'s grid test
  does), or (b) a non-uniform-colour count (`a.std(axis=2) > 8`). An A/B diff is strictly better: artwork,
  chrome and fit-zoom cancel out, so any remaining difference can only be the thing under test.
- **A mutation test that "survives" may be testing a stale binary.** Two of mine survived, and one of them
  was wrong: the source edit had been reverted by a restore step while the previously-built test binary was
  still on disk, so I nearly concluded a load-bearing guard was dead code and deleted it. Before believing
  a surviving mutant, (a) confirm the edit is still in the file, (b) confirm `make` actually relinked (check
  the binary's mtime against `date`), and (c) re-run. A mutant that fails is proof; a mutant that survives
  an unverified build is nothing. Corollary: keep a `cp` backup per mutation and restore *before* rebuilding,
  never after measuring.
- **`QGraphicsView` has no `invalidateSceneGraphCache()` in Qt 6.** To make `drawBackground()` re-run after a
  preference change (grid pitch, zoom), call `viewport()->update()`. The background is re-read from the model
  each paint, so nothing needs tearing down; an invented cache-invalidation API is a compile error, not a
  silent no-op, so this one fails loudly.
- **`QDomNode`/`QDomElement` comparison and const-ness are both traps.** `el.parentNode() == root` (a
  `QDomNode` against a `QDomElement`) does not express "is a direct child of the root" -- it reads false for
  every element, so a guard written that way silently never fires. Walk the root's own children and compare
  elements instead. Separately, `appendChild` is non-const: a `const QDomElement` parent will not compile,
  and QDomElement's const-ness is a value-type convenience, not a promise about the document.
- **An element stored for undo must be removed BY ID, not by its captured handle.** An undo entry is replayed
  on every step the user takes, and a redo that re-inserts a clone leaves a *different* node carrying the
  same unique id; removing the captured handle then misses that clone and duplicates the graphic into the
  saved file (my first version produced 3 copies after two undo cycles). Ids are unique by construction, so
  the id is the only identity that survives the whole cycle. `rebuildScene()` does NOT copy the document --
  it walks `m_doc`'s live tree and `PETransform::flatten()` bakes transforms into those nodes -- which makes
  the handle *look* safe, right up until a clone is involved.

  The meta-Makefile generates `sub-<name>`, `sub-<name>-make_first` and `sub-<name>-qmake_all` per
  subproject -- `make test_pesvgeditor` dies with `No rule to make target`, and there is no
  `<builddir>/test_<name>/` directory to `cd` into until that `sub-` rule has run its own qmake step. To
  build one suite: `make sub-<suite-name> -j"$(nproc)"` from the build root.
- **A `MainWindow` subclass that overrides `init()` gets uninitialized inherited members.** `MainWindow`
  assigns many of its raw pointers inside the menu/action builders (`createEditMenuActions()` and friends)
  that its own `init()` calls; a subclass that overrides `init()` and skips them never assigns them, but
  `MainWindow::~MainWindow()` still deletes them. This is how closing any parts-editor window segfaulted:
  `m_undoShortcut` was created only in `createEditMenuActions()` and deleted unconditionally in the
  destructor (wild-pointer `delete`). Inherit from `MainWindow` and you must null-initialise every raw
  pointer you might not construct -- check the destructor's `delete` list against your `init()` path.
  Diagnose with `coredumpctl list` + `coredumpctl dump <PID> --output=/tmp/x.core`, then
  `gdb -batch -ex bt <binary> /tmp/x.core` against a build that is not stripped: systemd keeps cores here,
  so a user-reported crash is usually already on disk with full frames.
- **`-debug <logfile>` is one of TWO reliable logs.** `qWarning()`/`qDebug()` never reach a terminal here (see
  below), and the DebugDialog console is not capturable headlessly. `./Fritzing -debug /tmp/fz.txt` writes a
  real file via `DebugDialog::setLogFilename`. **There is also a default route that needs no flag:** with the
  Help ▸ "Enable debugging log" toggle on (persisted as `enableDebugLog`), `DebugDialog::debug()` derives its
  own path -- `~/.local/share/Fritzing/Fritzing/debug.txt`, appended, surviving restarts. Do not tell a user
  "the console is your only option" and do not conclude "no log file exists, therefore no log was written":
  check that AppData path first. `QStandardPaths::AppDataLocation` is a *directory*, so the file name must be
  appended to it -- an earlier version of this code set it as the file name, every `open()` failed silently,
  and all debug output was discarded (fixed; the failure now `qWarning()`s rather than swallowing itself).
  Note `~/.config/Fritzing/` holds *settings* (`Fritzing.conf`), not the debug log.
- **"Tab X is blank" -- count the planned units before touching zoom, colours, or path math.** Three
  rounds went to the log, the fzp `<layers image>` path resolution and the fit-zoom scale before one probe
  that printed what the planner emitted for each view told more than all of them. The one-line diagnostic
  ("planned=2, of which two are 0.0001-wide rects") is decisive, and it is cheap. Related trap: a blank
  render has *several* independent causes that must ALL be fixed before ink appears -- here, art dropped by
  the itemizer and style unresolved off the leaf -- so "still zero" after a plausible fix does **not** mean
  that fix was wrong. Do not revert a correct fix because the symptom survived it; measure again instead.
- **A capture tool that silently ignores an argument is worse than one that crashes.** A view-name mapper
  with no `icon` branch returned quietly and kept the previously-selected view, so every "icon" screenshot
  was really the PCB view -- plausible-looking output measuring the wrong thing, which is how a wrong
  conclusion survives several verification passes. Make an unrecognised argument loud (status message,
  non-zero exit), and when comparing two captures, assert they are *not byte-identical* before drawing any
  conclusion from their difference.
- **`QGraphicsScene::render()` installs its own transform, so scaling the `QPainter` you hand it is
  ignored.** Pass target/source rects (`scene.render(&p, targetRect, sourceRect)`) instead -- sub-pixel
  strokes otherwise round to zero width and ink nothing, which reads as "the renderer is broken" when it is
  the test harness.
- **QtTest `QVERIFY` / `QVERIFY2` / `QCOMPARE` / `QFAIL` cannot be used in a non-`void` function.** They
  expand to a bare `return;`, so a helper that returns `QDir` / `QString` / `QStringList` fails to compile
  with `error: return-statement with no value, in function returning 'QDir' [-fpermissive]`, reported against
  `qtestcase.h:39` -- which points at the *macro*, not at your helper, so the message sends you to Qt's
  headers instead of the one line that is wrong. Have value-returning helpers report failure through an
  out-param or a sentinel and assert on that in the `void` test slot. Hit adding `test_pedfault`.
- **A sandbox may swallow `qWarning()` / `qDebug()` output entirely.** Here even a trivial standalone Qt
  program emits **0 bytes** on stderr while still running to completion, so "my log line never printed"
  proves nothing about whether the code ran -- it nearly sent me chasing a dead code path that was fine.
  Probe with an explicit file write (`fopen`/`fprintf`) or a rendered-pixel diff instead of a log line.
- **Never let a shell helper `cd` leak into the caller's directory.** A `run(){ cd somewhere && ...; }`
  leaves the shell there afterwards, so the *next* `cp`/`sed`/`mv` in the same script silently targets the
  wrong tree ("No such file or directory"), and if the script uses `set -e` the cleanup/restore step is
  skipped -- which is how a mutation test left a source file sitting in its deliberately-broken state. Use
  `make -C <dir>` and `( cd <dir> && cmd )` subshells, and re-verify the restored state at the end.
- **QtTest `CONFIG += testcase` requires the test class to live IN the `test_*.cpp` source.** The
  in-source `test_<name>.moc` rule is generated by moc'ing the *test source*; a `Q_OBJECT` that exists
  only in a sibling `test_<name>.h` is **not** scanned, so no `.moc` rule is emitted and the build dies
  with `No rule to make target 'test_<name>.moc'` — in the aggregate build *and* standalone. This is
  **not** a path-keying problem (copying `test_panelizer`'s `.pro` verbatim, renamed to the new suite,
  fails identically), so debugging it through `.pro` paths is a dead end — check where `Q_OBJECT` is
  declared. Declare the test class inside the `.cpp` (as `test_panelizer` does) and list that source
  relatively (`SOURCES += test_<name>.cpp`) so the `.moc` rule keys correctly; keep every *other* source
  absolute per the hazard above. `tests/auto/test_peviewlayermap/` is the worked example.
- **Toolchain drift — check `qmake6 -query QT_VERSION` before trusting "suite green".** AGENTS.md
  recorded Qt 6.11.2 as the tested floor; the box has since moved to **Qt 6.12.0** (all 14 suites are
  green on it). Do not conclude that a Qt bump broke the Boost suites from one failing build: the
  `TextUtils::*` / `vtable for ...` link failures above have been observed with `textutils.o` compiling
  to **0 bytes**, then reproduced fine on the very same toolchain. That empty-object outcome is the
  hazard in the bullet above, not a Qt-version defect, and attributing it to the toolchain sends you
  down the wrong path. A **second** way to get a 0-byte `.o` (seen adding `test_pesvgeditor`): a
  `make` that is killed mid-compile (e.g. a foreground build hitting a tool/exec timeout) leaves a
  truncated 0-byte object that a later `make` treats as up-to-date, so the *next* aggregate build links
  with `undefined reference to main` / missing `TextUtils::*` even though nothing in the sources is
  wrong. Diagnose by `stat -c%s …/textutils.o` (0 bytes vs the real ~780 KB) and, crucially, the
  reliable discipline either way: **always rebuild from scratch in a new directory** — a stale or
  half-written object, or a stale prebuilt binary, keeps reporting PASS (or FAIL) after relinking and
  will mislead you.

## 6. Domain knowledge: copper "ground fill" (mass fill) & the DRC

Subtle; subject of upstream issue #4338 (closed as not-reproducible — see gameplan 8.19). These are DESIGN
LIMITATIONS to be aware of, NOT open defects. Knowing them cold saves a future session hours.

- **Two separate "keepout" settings** (do not conflate them):
  - `DRC::KeepoutSettingName` (`"Keepout"`, default via `DRC::KeepoutDefaultMils`) - read by
    `PCBSketchWidget::getKeepout()`; the *netlist* clearance DRC enforces.
  - `GroundPlaneGenerator::KeepoutSettingName` (`"GPG_Keepout"`, default `KeepoutDefaultMils = 10`) -
    read by `PCBSketchWidget::getKeepoutMils()`; the *clearance the pour keeps* from foreign copper.
- **Seeded ground fill** (`fillType="ground"`) flow: `PCBSketchWidget::groundFill()`
  (`src/sketch/pcbsketchwidget.cpp:1411`) -> `collectGroundFillSeeds` + `ConnectorItem::collectEqualPotential`
  expand each user-picked seed connector to its whole net -> `GroundPlaneGenerator::generateGroundPlaneFn`
  (`src/svg/groundplanegenerator.cpp:257`) rasterizes the whole copper layer, keeps copper inside the
  ground-seed zones, and carves everything else out as the keepout -> result merged onto the
  `groundplane`/`groundplane1` layer as new `GroundPlane` items (`src/items/groundplane.cpp`).
- **CRITICAL (root of #4338):** `GroundPlane` carries **no net**, and `DRC::startAux`
  (`src/autoroute/drc.cpp`) builds its per-net raster from `ViewLayer::copperLayers()` then explicitly
  `.removeOne(GroundPlane0/1)` (drc.cpp:392-393 and 488-489). So the poured copper is **not** part of any
  net and is **excluded from every DRC clearance/short check** -> a pour that bridges two nets is invisible
  to DRC by design. A fix that "makes DRC see the fill" must stop stripping those layers AND give the fill
  a net (or treat it as a foreign-net obstacle in `splitNet`).

## 7. How to pick up this project in a new session


1. `git fetch landracer && git checkout develop && git pull` (canonical line).
2. Skim `docs/panelizer.md`, `docs/internal/panelizer-progress.md`, and `docs/internal/issue-triage-log.md`
   for current feature state and which reported issues we already shot down (so you don't re-debug a closed one).
3. Pick your slice → `git switch -c feature/<thing>`.
4. Implement, add/extend tests under `tests/auto/`, keep the suite green (§5), commit small (§4).
5. PR into `develop`.

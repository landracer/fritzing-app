# Parts Editor — feature-gap audit (old `PartsEditorView` → new sole-renderer)

> **⛔ STATUS (2026-12-17): the §4 build order has been walked.** Nearly everything this audit listed as
> missing now exists — on the typed-tree engine (`src/partseditor/peengine/*`), not on the "sole-renderer" the
> title names: New Part, CAD/SVG import, terminal authoring (B+C), `<text>`/`<path>` as first-class (F),
> layer-move (R5c), insert + duplicate (G), the R1–R6 tooling, and the connector link layer (§6c–§6f).
> **Live status and the real open list: `pe-engine-rewrite.md` §6.0.**
> What is still genuinely not ported: the old **font-fix dialog** (no equivalent anywhere in
> `src/partseditor/`), and mismatch-validation in its original one-shot-dialog form — its modern replacement is
> the Links dashboard, which reports per-connector × per-view `Linked / PinMissing / AnchorMissing /
> NotInView / NoDocument` continuously instead. Keep this file as the inventory of *what the old editor could
> do*: it is still the best map of the parity target, and the §3 finding (the old authoring machinery was
> always pure `QDomDocument`, so porting it never meant resurrecting `ItemBase`) is the reason the rewrite was
> possible at all.

> **Purpose.** A definitive, evidence-based inventory of what the DELETED parts editor could do that the
> current sole-renderer (`PEMainWindow` + `PESvgEditor`) cannot, so R5+ is scoped once and we never
> "come back" to a missing feature by surprise. Old cluster recovered from git commit `bbb9f60d^`
> (`src/partseditor/obsolete/*`, `pegraphicsitem`, `pesvgview`, `petoolview`; ~4,900 lines). Current
> surface: `src/partseditor/*`. Roadmap slices R1–R6: `docs/design/pe-editor-roadmap.md`.

## 0. The one architectural fact that drives the whole gap

The OLD editor rendered the part **through the real app view stack** (`ItemBase`/`PaletteItem` +
`QSvgRenderer`, `createFakeModelPart`, `addDefaultLayers`), so it could **author the SVG DOM that the app
needs**: it injected `<g id="connectors">` with per-view terminal-point primitives (`addConnectorsIfNeeded`,
`updateTerminalPoints`, `showTerminalPoints`), and could create a part **from nothing** (a `.img` → `createSvgFromImage`).

The NEW editor is a **raw SVG editor** (raw-source-of-truth load, no recolour) and, as it stands, edits art that is
ALREADY there — it does not yet mint the connector-terminal geometry that netlist/DRC depend on. **But this is a
GAP TO FILL, not a limitation of the architecture** — see §3: the terminal/connector writers are pure-DOM and
portable onto the self-paint surface. This is the biggest functional gap and what gates the authoring slices.

## 1. What the NEW editor HAS (parity or better — do NOT rebuild)

| Capability | New owner | Notes |
|---|---|---|
| Render all 4 views (bb/sch/pcb/icon) via self-paint | `PESvgEditor`+`PEItemPlan`+`PESelfPaintItem` | the multi-week-fixed render path |
| Select / move / resize / path-node-edit / undo-redo | `PESvgEditor`, `PEPrimGeom` | |
| Save / Save As (lossless raw round-trip) | `PESvgEditor::saveToPath`, `PEViewWriter` | |
| Units readout px/in/mm/mil (display-only) | `peunits`, R2 | |
| Zoom (wheel+menu) / fit / actual-size | R4 | |
| Create primitives rect/circle/ellipse/line/polyline/polygon, layer-targeted | R5a | **not path/text** (not yet move/resize-able) |
| Delete selected | `PEMainWindow::deleteInCurrentView` | |
| Alignment guides + grid snap | R3 | |
| Stroke-width edit | status-bar spinbox | |
| **Metadata editing** (title/family/tags/properties/history) | `PEMetadataView`+`pemainwindow` | RETAINED from old PE |
| **Connectors metadata editing** (name/type/SMD/count/remove) | `PEConnectorsView`+`pemainwindow` | metadata only — see gap #2 |

## 2. MISSING vs the old editor (the real list)

| # | Feature (old owner) | Status | Severity | Blocks |
|---|---|---|---|---|
| M1 | **Create new part from scratch** (blank; `createFakeModelPart`, from-`.img` `createSvgFromImage`) | absent | HIGH | the whole "author new parts" use case |
| M2 | **Terminal-point authoring / `connectors` layer injection** (`addConnectorsIfNeeded`/`updateTerminalPoints`/`showTerminalPoints`) | absent | HIGH | correctness of any NEW/modified part for netlist & DRC |
| M3 | **Import external SVG / raster image as a view** (`createSvgFromImage`) | absent | MED | M1 |
| M4 | **Library-at-hand browser / pull existing part graphics in** (`setPaletteModel`/`addFixedToBottomRight`) | absent | MED | R5 toolbox richness |
| M5 | **Create `<text>` / `<path>` primitives** | absent (created-but-uneditable kinds excluded) | MED | real symbol authoring |
| M6 | **New-variant flow** (`makeNewVariant`+`makeDirName`+`makeSvgFileName`) | partial (helpers exist; no UI flow) | MED | non-destructive "save as new part" |
| M7 | **Fix-unavailable-fonts dialog** (`fixFontsDialog`, `fixFonts`, `removeFontFamilySingleQuotes`) | absent | LOW | text parts with missing fonts |
| M8 | **Copy svg to destination / friendlier filename / temp-rename** (`copySvgFileToDestiny`, `setFriendlierSvgFileName`, `copyToTempAndRenameIfNecessary`) | absent | MED | M1/M6 |
| M9 | **Mismatching-connector cross-view validation** (`mismatchingconnectorwidget`, `checkConnectorLayers`, `setMismatching`) | absent | MED | connector correctness UX |

## 3. THE KEY FINDING (corrected) — full-blown authoring IS viable WITHOUT regressing the renderer

DECISION (2026, product owner): the target is a **full-blown parts editor** — full parity with the old PE plus the
new surface. Do NOT scope down. The earlier "edit-existing only" recommendation was WRONG and is retracted here.

Why full scope is safe (evidence, not optimism — this is what de-risks the "will this resurrect the double-render
weeks" fear):

**The old authoring machinery was ALWAYS pure-DOM; only its DISPLAY used ItemBase.** Reading the deleted source
(`bbb9f60d^:src/partseditor/obsolete/partseditorview.cpp`) line by line:
- `addConnectorsIfNeeded` → computes a rect → `addRectToSvg(svgDom, svgId, svgRect, connectorsLayerId)` — writes
  `<g id="connectors">` terminal primitives into the **QDomDocument**. No `ModelPart` in the serialization path.
- `addDefaultLayerIfNotInSvg` → builds `<g id=...>` and moves children — pure DOM.
- `updateTerminalPoints` → `removeTerminalPoints` + `addNewTerminalPoints` into `svgDom` — the **output** is DOM;
  only the **input** (where the user dragged a terminal handle) came from the old `ConnectorItem` overlay.
- `createSvgFromImage` → delegates to converters that are **still in the tree today**: `GedaElement2Svg`
  (`.fp`), `KicadSchematic2Svg`/`KicadModuleDialog` (`.lib`), `Kicad2Svg`/`KicadModule2Svg`, `x2svg` (raster).
- `createFakeModelPart` + `ItemBase`/`PaletteItem`/`QSvgRenderer` — this was the old **display + terminal-drag
  overlay ONLY**. That is exactly the layer the self-paint rewrite correctly replaced, and it must NOT come back.

**Therefore:** full authoring = port the pure-DOM authoring/serialization logic into `PESvgEditor` and build a
**native terminal-drag affordance on the self-paint surface** (a selectable handle bound to a `ConnectorItem`-free
model), rendering through the *same* self-paint item that already fixed the bolt/blank/see-saw bugs. We keep the
correct renderer and gain authoring — **no double-render, no ItemBase regression.** The rewrite was NOT wasted;
it gave us the render foundation the full editor needs.

What actually has to be built (each lands green + golden, no circles):
- **A. Create-new-part from scratch** (M1): seed blank/four-view svg (reuse a shipped part as the template since
  no `generic*` dir exists — see `pemainwindow.cpp:681` note), then edit. Entry point: currently only
  `Edit (new parts editor)` exists (`mainwindow_menu.cpp:993`); add a "New part" path.
- **B. Authoring serialization, ported from DOM logic** (M2/M8): `addRectToSvg`, `addConnectorsIfNeeded`,
  `addNewTerminalPoints`/`removeTerminalPoints`, `addDefaultLayerIfNotInSvg`, temp/filename logic — as pure
  functions over `QDomDocument` (reusable verbatim from git).
- **C. Terminal-handle editing on the self-paint surface** (M2 UI): the one genuinely new interaction — a draggable
  connector-terminal grip per view, no `ConnectorItem`.
- **D. Import** (M3): wrap the existing converters (`GedaElement2Svg`/`Kicad*`/raster) behind File ▸ Import.
- **E. Save-as-new-variant** (M6/M8): the `makeNewVariant`/`makeDirName`/`makeSvgFileName` helpers already exist;
  wire the flow.
- **F. `<text>`/`<path>` first-class create+edit** (M5): text now renders; give path box-resize (or accept
  node-edit-only) so both are created AND editable.
- **G. Library-at-hand browser** (M4): pick an existing part's graphic → insert into the current view's DOM.
- **H. fix-unavailable-fonts** (M7): port `fixFontsDialog` (self-contained).

## 4. Proposed sequencing (full-blown editor; each = green slice + golden + manual check)

Ordered so each slice is independently valuable and the risky/novel work (terminal handles) is isolated:

1. **R5a (DONE):** create rect/circle/ellipse/line/polyline/polygon, layer-targeted.
2. **R5b (DONE):** stroke-width control.
3. **R5c (DONE):** move an existing selected object to another layer (re-parent via a MoveToLayer undo
   entry that restores the exact FROM group+slot; refuses a layer group / id-less art / unknown layer /
   no-op). `PESvgEditor::moveSelectedToLayer` + Tools ▸ "Move selected to layer". Golden: `editor_moveSelectedToLayer`.
4. **F (M5) (DONE):** `<text>` + `<path>` are first-class -- `localBounds` decodes a path (flattened-shape
   bbox) and text (font-metric box, mirroring `textBoundsFor`); `moveBy` translates a path (absolute pairs
   shift, relative verbatim); both are creatable. Golden: `editor_pathAndTextAreFirstClass`, `geom_movePath`.
5. **G (M4) (DONE — engine + duplicate):** `PESvgEditor::insertGraphic` clones a foreign part's graphic into
   the current view with recursive id de-collision + layer routing + one undoable Create (the non-destructive
   "pull a part in" primitive; copy renders through self-paint, no new importer). `duplicateSelected` is the
   in-document case, wired to Edit ▸ Duplicate (Ctrl+D). Goldens: `editor_insertGraphicFromForeignDocument`,
   `editor_duplicateSelected`. (Full GUI library-at-hand *browser* — a parts-tree list widget — is the
   remaining UI shell on top of this proven insert; deferred as pure presentation.)
6. **D (M3) (DONE):** File ▸ **Import SVG into View** clones a raw `.svg` root into the active view via the
   proven `insertGraphic` (id de-collision + layer routing + one undoable Create) — golden via
   `editor_insertGraphicFromForeignDocument`. **CAD-converter import also shipped:** File ▸ **Import CAD into
   View** ▸ {KiCad Footprint `.kicad_mod`, KiCad Symbol `.lib`, GEDA Element `.e`} runs the existing
   `KicadModule2Svg`/`KicadSchematic2Svg`/`GedaElement2Svg` converters (pure file→svg-string, already linked into
   the app) then clones the result through the *same* `insertGraphic` path (`PEMainWindow::importCadIntoCurrentView`
   + a `parseCadSvg` helper). Caveat kept honest: the converters target the LEGACY `$MODULE`/`.e` formats, throw
   on malformed input (caught → status message), and a multi-item file imports the first entry only (a richer
   picker is a later refinement via the converters' `listModules`/`listDefs`). The imported graphic is geometry
   only — its connector terminals are minted correctly only after the B/C authoring layer (see 9), exactly as
   the original note predicted; importing art is useful on its own, netlist-authoring is not implied.
7. **A (M1) (DONE — template-based; from-blank terminal-minting deferred to B/C):** File ▸ **New Part… (Ctrl+N)**
   starts a fresh, unsaved part from the always-shipped resistor template (the same `kBlankLaunchDefaultModuleID`
   the blank launch falls back to, so all four tabs render with real layer groups). The fzp identity transform
   is a NEW pure window-free unit `src/partseditor/pefzputil.{h,cpp}` (`PEFzpUtil::buildNewPartFzp`) — renewed
   `moduleId`/title/date/author/referenceFile + de-duplicated family/variant, KEEPING the template's connectors +
   `<layers>` so every tab has a target layer. Golden: `newPartFzp_renewsIdentityKeepsLayers`. The new part starts
   unsaved (no original path), so File ▸ Save becomes a complete standalone-part Save-As via the existing
   `saveAs(false)`; the template file is never touched (the transform deep-clones — see the QDom lesson in
   AGENTS.md). What is STILL deferred: a from-*nothing* part has only the template's pins until the B/C handle
   adds real terminals, so from-blank terminal/connector authoring (M2) remains the one open authoring front.
8. **E (M6/M8) (DONE):** the variant flow already routed through `saveAs(false)` (fresh moduleID, copy to
   the user folder); now surfaced as File ▸ **Save as New Part…**, and the Save-As default name is
   `name-01.svg` (suffix-reset, de-collided) via the new pure, golden-tested `PESvgEditor::uniquePartFile`
   (`uniquePartFile_decollides`).
9. **B + C (M2) (DONE — writers + drag handle + shell wiring; REAL-app verification pending):** the
   authoring/terminal layer that makes new/modified parts netlist- and DRC-correct. Two halves:
   - **(B) DONE — pure-DOM terminal writer.** New window-free unit `src/partseditor/peterminal.{h,cpp}`
     (`PETerminal::setTerminalRect` / `terminalCenter` / `terminalIdForConnector`): upserts the tiny
     `<rect id="connectorNterminal">` locator into the view's declared layer group (located by id exactly as
     the old `addRectToSvgAux`), repositions in place (never stacks a duplicate), and **refuses an unknown
     layer** rather than misfiling onto the `<svg>` root. Golden-tested in `test_pesvgeditor`
     (`terminal_setReadBackCenter`, `terminal_repositionUpdatesInPlaceNoDuplicate`,
     `terminal_unknownLayerIsRefused`). The FZP `<connector>`/`<p>` side was ALREADY live
     (`PEMainWindow::connectorCountChanged` clones `<connector>` elements + stamps `svgId="connectorNpin"`),
     so it was not re-ported; the netlist contract (`terminalId="connectorNterminal"`) was already declared by
     the shipped template (e.g. `resistor.fzp` schematic `<p ... terminalId="connector0terminal"/>`).
   - **(C) DONE — native terminal-drag handle on the self-paint surface.** `PESvgEditor` gained
     `setConnectors(ids)` + `setTerminalEditing(bool)` + public `terminalHandlePos(cid,&pos)`; in Terminal Mode
     it draws a red handle per connector (seeded from the stored terminal, else the `connectorNpin` pad centre),
     and `handlePress/Move/Release` drag it — committing through `PETerminal::setTerminalRect` and a new
     `UndoEntry::Kind::Terminal` (undo/redo rewrite the `connectorNterminal` rect exactly). Handle is scene
     chrome re-asserted from `updateSelectionVisual` and its freed pointers dropped in `rebuildScene`.
     Golden: `terminal_handleSeedsFromPadThenReadsStored`. Shell wiring: `PEMainWindow::loadViewDocument`
     seeds each view editor via `connectorIdsForView(viewID)` (the connector ids whose `<p>` declares a layer
     this view owns), and **View ▸ Show Terminal Handles** toggles every editor at once.
   - **PENDING (manual, per the guardrail):** verify against the REAL app — a part authored here connects +
     routes in a sketch and DRC sees its terminals. Unit + render goldens prove the round-trip and the netlist
     geometry contract; the end-to-end sketch/route/DRC check is the remaining confidence step for C.
   **Fixed during B:** `PEMainWindow::saveAs()` read the svg name from + wrote back a **child** `<moduleID>`
   element that **no shipped part carries** (verified: 0 of 1794 core `.fzp` use it; `textutils.cpp`,
   `fzpinfo.cpp`, `palettemodel.cpp`, `modelpartshared.cpp` all read the `moduleId` **attribute**). It now reads
   + stamps the `moduleId` attribute (legacy child kept in sync if present), and `makeSvgFileName` takes the id
   string. `PEFzpUtil::buildNewPartFzp` was simplified to renew only the attribute (the dead child write removed).
10. **H (M7):** fix-unavailable-fonts on open.

Do R5c → F → G → D → A → E first (DONE — all low-risk reuse/ports), then **B+C as the single remaining front**.
Nothing in 3–8 requires ItemBase or risks the renderer; only C touches new interaction, and even it renders
through the fixed self-paint path.


## 5. Guardrails carried from the render saga
- Reproduce against the EXACT file (title→fzp→`<layers image>`→svg); re-render all four tabs after any shared-render change.
- Don't trust a single dark-pixel number; render the scene on white and count dark-or-non-neutral.
- Don't reintroduce the QtSvg-isolation double-render; keep self-paint per planned unit.
- Nested copper confinement: a leaf edit under copper0/copper1 must not disturb the sibling layer group.

# PE issue list — the user's drive, 2027-01-01

Source: a hands-on run of the Parts Editor on `RJ45 Jack` (PCB tab), reported as a list, with one
screenshot. **The screenshot is versioned here** — `docs/internal/images/pe-labelissue-2027-01.png` —
because it lived only in `~/Pictures` and therefore was invisible to every later session and to every
golden. A defect you cannot see is a defect you cannot guard.

What the screenshot proved (each point corrects a guess I would otherwise have made):

1. **The top strip shows content from pages past.** A light box with the Metadata page's placeholder
   text, a *second, coarse* ruler (`0 1 2 3 5 7`) painted over the current PCB ruler, and a white
   segment of the left band — all in the top ~400 px, with the normal dark canvas below. The user's own
   words: *"will change to normal look on window resize, but will regress to prior state after changing
   tabs."* That is a **tab-switch repaint/stacking** bug, not a zoom, font or path-math bug — the same
   family as the S10 "Links page bleeding through" stale-backing-store lesson.
2. **The "vertical black link on the part" is the selection marquee, not a guide.** The thick black
   rectangle around the pads is `m_selection` (the documented "thick solid black cosmetic outline"), and
   the small **blue** cross at its top-left corner is the origin marker (`QColor(0x2a,0xa0,0xff)`,
   `pesvgeditor.cpp:372-377`, drawn at the *selection's* (x,y) — which is exactly why it "follows the
   part if clicked"). So the user is reading selection chrome as measurement chrome; the fix is to make
   it track and clear reliably, not to redraw a guide.
## The list, mapped to code and to a slice

| # | Item (user's words, condensed) | What the code shows | Slice | Exit criterion |
|---|---|---|---|---|
| 1 | Top few inches don't render; show past pages; resize fixes; regresses on tab change | `PEDimOverlay` bands are transparent children re-laid-out only from `setBands`' deferred 0 ms timer and `resizeEvent` (`pesvgeditor.cpp:243-314`); `setCurrentViewId` (`pemainwindow.cpp:1460`) switches the page and calls `fitToWindow()` but never forces the incoming editor's chrome/viewport to re-lay-out | **PE-11a** | After a tab switch the top strip holds no pixels from the previous page: A/B diff of the top band region, fresh-show vs post-switch, **0 differing px** |
| 2 | Vertical black thing on the part that follows it when clicked, sometimes leaves an artifact | the marquee (`m_selection`, `pesvgeditor.cpp:1057+`) + the blue origin crosshair at the selection's origin (`:372`); both are rebuilt in `updateSelectionVisual`/`rebuildScene` — the exact place the S10b early-return bug lived | **PE-11b** | Select → move → deselect → reselect: the marquee is present once, on the right box, gone on deselect; the golden pins presence AND absence |
| 3 | Labeling placement | the duplicated ruler (item 1); pin/terminal labels draw only in Terminal Mode (`setTerminalLabels`, `:321`) | **PE-11a** + confirm with the user whether pin labels are also meant | one ruler, one scale, legible at the tab's own zoom |
| 4 | Missing dialog boxes for parts creation — "items in the tool menus, but one click in a dialog/equivalent box" | `Tools ▸ New <kind>` calls `createGraphic(kind, QRectF(), targetLayer)` (`pemainwindow.cpp:1037`) — an **empty box, no dialog**; `QInputDialog` is in the file but only for the save-as prefix | **PE-12** | A creation box (kind, W/H, X/Y, layer) places the shape at the typed size in one click; cancel writes nothing |
| 5 | Footprint **toolbox** with SVG previews, drag-in import | does not exist (`pe-capability-audit.md` PE-4: `insertGraphic` is done, the browser UI is not) | **PE-13** | A dock lists the active view's footprints, each row an SVG preview; dragging one onto the canvas places it at the drop point |
| 6 | Toolbox embedded in the paneling like the connector linker, right side | the linker is exactly that precedent: `QDockWidget` + `Qt::RightDockWidgetArea` + `dockShownByDefault()` (`pemainwindow.cpp:845-874`) | **PE-13** | same dock mechanics, same persistence-key pattern |
| 7 | Toolbox must work **on the tab it resides on** — PCB footprints on PCB, schematic SVGs on schematic | the linker dock already retargets to the active view tab (S10: "a dock, not three copies of state"); the toolbox needs the same retarget, fed by per-view graphic-id resolution | **PE-13** | switch tabs → the toolbox content changes with it; a golden drives both views |
| 8 | Linker and toolbox **on screen by default**, View toggle, on by default | the linker already defaults on (`PELinkPanel::dockShownByDefault`, S10b lesson 5); the toolbox must match, or "a feature the user cannot find is a feature that does not exist" repeats | **PE-13** | default-on + remembers an explicit hide + a View-menu toggle; golden pins the default |
| 9 | **Draggable alignment/construction bars** from the x/y axis, very thin, black; objects snap to them | `PEAlign` exists but its guides are **transient snap feedback** ("the guide line for a winning snap … spanning the moving box", `pealign.cpp:128-135`) — not user-placed persistent bars. A new feature on top of it | **PE-14** | drag a bar in from the ruler edge; it stays; a selected object snaps to it; deletable; persisted per document; golden pins persistence + snap |

## Priority

**PE-11 first** (items 1-3). One family — chrome repaint/stacking on tab switch — it is what the
screenshot shows, and it is the cheapest because the golden writes itself as an A/B diff of the top band.
**PE-14** second (small, user-visible; alignment bars are the difference between a measurement system and
a measurement system you can trust). **PE-12** third (a dialog is a day, not a sprint). **PE-13** last and
biggest — the toolbox is a feature, not a fix, and it reuses two proven patterns (the linker dock and
`insertGraphic`), which is why it is safe to leave until the others land.

## PE-11c — the crash, found in the core dump (same day)

The user crashed the editor; `coredumpctl` had it: **SIGSEGV, `build/Fritzing`, 2027-01-01 21:11**, stack
`__dynamic_cast` ← `PELeafItem::boundingRect()` ← `QGraphicsView::paintEvent`. Root cause, three sites,
one class:

- `recordAuthoring()` **reloads the typed tree internally** (`pemodel.cpp:234`), and the terminal-drag and
  clear-anchor paths also called `m_model.reload()` directly — **without `rebuildScene()`**. `reload()`
  frees the old nodes; every `PELeafItem` in the scene was left pointing at freed memory, and the next
  paint's `dynamic_cast` in `localHitGeometry()` died on it.
- The gesture that triggered it was **dragging a terminal anchor with Terminal Mode on** — which the
  screenshot above shows checked. Three sites had the bug: `clearTerminalFor`, the drag's no-op rollback,
  and the drag's settle.

Fix: `PESvgEditor::reloadTree()` (`reload()` + `rebuildScene()` in that order) is now the only way an
authoring path re-reads the tree, and all three sites go through it or an explicit `rebuildScene()`.
Guard: `sceneStaleNodeCount()` counts scene leaf items whose node the model no longer owns; golden
`terminalAuthoring_leavesNoDanglingLeafNodes` drives the real press/move/release and the clear, asserts
zero stale nodes, then forces a scene render. **Mutation-tested by a crash**: removing the rebuild makes
the test segfault — the reproduction, not a proxy for it.

## Standing note: the give-back is blocked, permanently

There is no token for `fritzing/fritzing-app` and none is coming: the fine-grained PAT covers
`landracer/fritzing-app` only (`push:false, triage:false` on upstream), and git works over SSH regardless.
So the PR, the #4350 comment and the #4344 comment stay **staged, not sent** — see
`docs/internal/upstream-giveback.md`. Do not re-diagnose this every session; the bodies are reproducible
from that file in one command.
3. **The labeling problem is the duplicated ruler**, i.e. item 1 — two rulers painted at once, at two
   y-positions, at two scales. One bug, two symptoms.
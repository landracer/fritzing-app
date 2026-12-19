# Parts Editor — hands-on QA checklist

> **Refreshed 2026-12-17** against the typed-tree engine (`src/partseditor/peengine/*`) and the connector
> linker. The previous version tested the *self-paint* stack (`PEItemPlan` / `PESelfPaintItem`) that has since
> been deleted, and its "17 suites" baseline is obsolete. Current status and open list:
> **`docs/design/pe-engine-rewrite.md` §6.0.**
>
> Work top to bottom; Q1 gates the rest. Report each line `PASS / FAIL / can't tell`, and for FAIL add what you
> saw plus the debug log. **Anything under "Known gaps" is expected — do not file it as new.**

## 0. Build & run — read this before you spend an hour on a phantom

```sh
cd /home/sysadmin/Documents/git/fritzing-app
mkdir -p build && cd build && qmake6 ../phoenix.pro && make -j"$(nproc)"
./Fritzing -debug /tmp/fz.txt
```

- **Run `./build/Fritzing`, not `/usr/bin/Fritzing` and not a desktop launcher.** The system package here
  predates the whole parts-editor line, and a stale binary has already produced several false reports.
  Sanity check: `nm -C ./Fritzing | grep -c graphicIdsForView` must be >= 1.
- `-debug <file>` writes a real log (`qWarning()` does not reach a terminal here). There is also a default
  route with no flag: with Help ▸ "Enable debugging log" on, the app appends to
  `~/.local/share/Fritzing/Fritzing/debug.txt`, which records the exact `.fzp` and per-view svgs of the last
  session — that is how a "on my part" report gets identified.

## 1. Open the Parts Editor

Two entrances, both opening a **separate window** titled after the part (nothing changes in the main window,
so it can feel like the click did nothing):

| # | Where | Exact label |
|---|-------|-------------|
| A | Parts bin dock → right-click a part | `Edit Part (new parts editor)...` |
| B | Sketch canvas → select a part → right-click ▸ Part | `Edit (new parts editor)` |

> **Q1.** Open `parts/core/sparkfun-connectors-rj45-8-pth-fix2.fzp` (RJ45 Jack). → *PASS if a window appears
> with 7 tabs:* `Breadboard  Schematic  PCB  Icon  Metadata  Connectors  Links`, **and a dock titled
> `Connector Linker` is visible without you asking** (default-on; an explicit hide is remembered).

## 2. Render sanity (tab by tab, editing nothing)

| # | Check | PASS looks like |
|---|-------|-----------------|
| **Q2** | Every view tab | Each draws artwork — none blank. |
| **Q3** | **PCB drill holes** | Plated through-holes are **annuli with a see-through middle**, not solid discs (recolouring once forced a fill onto `fill="none"` pads). |
| **Q4** | **Schematic text** | Reference/label text is visible. Schematics are authored in mm (`font-size='0.88'`), and this used to draw *nothing*, silently. |
| **Q5** | Copper colour | Top copper reads `#fdde68`-ish, bottom `#f9a435`-ish — recoloured for display only. Breadboard/schematic/icon keep authored colours. |
| **Q6** | Open, change nothing, Ctrl+S | The file on disk is byte-identical (no colour bake, no geometry rewrite). |

## 3. Measurement chrome

| # | Check | PASS looks like |
|---|-------|-----------------|
| **Q7** | Rulers | Top + left strips with ticks, numbers, a unit badge, an origin crosshair at svg (0,0), and a thin **black** cursor tick that does not fatten with zoom. |
| **Q8** | View ▸ Show Rulers off/on | Vanishes / reappears; survives a restart. |
| **Q9** | Select a shape | Status-bar **X / Y / W / H** show its box; type a new X → it moves exactly that far; one Ctrl+Z puts it back. |
| **Q10** | Units selector (px / in / mm / mil) | Readout, fields and ruler numbers change together; persisted. |
| **Q11** | `grid: 10 mil` | A lattice is actually **drawn** at that pitch (it used to be invisible) and drag-snaps to it. Zoom past ~4 device px of real spacing and it goes quiet instead of smearing. |

## 4. Select and edit (all of this is undoable)

| # | Check | PASS looks like |
|---|-------|-----------------|
| **Q12** | Click a **thin line** (resistor edge, outline) | It selects — hairlines are clickable. |
| **Q13** | Click a **`<text>`** label | Status bar shows content / size / face / colour, and all four are editable. |
| **Q14** | Drag; then resize grips; then a `<path>`'s node grips | Each works; **one Ctrl+Z reverts a whole drag as one step**, not incrementally. |
| **Q15** | Stroke width field | Thickness changes live; undo restores the authored width; no stale repaint left behind. |
| **Q16** | Move selection to another layer (silkscreen ↔ copper) | Colour and electrical role change with it; undo restores the original parent group **and** index. |

## 5. Authoring

| # | Check | PASS looks like |
|---|-------|-----------------|
| **Q17** | Tools ▸ New … onto a named layer (e.g. copper0) | The shape lands **in that layer group**, never at the `<svg>` root; an unknown layer is refused, not mis-filed. |
| **Q18** | Delete / Duplicate / Insert SVG | Each works and each is **undoable** — Ctrl+Z removes exactly what was added; a duplicate restores in place with no stray copies left in the saved file. |
| **Q19** | File ▸ New Part | Starts from the shipped template, marked unsaved; File ▸ Save falls through to Save-As. |
| **Q20** | File ▸ Save As… on an existing name | Defaults to a de-collided sibling `name-01.svg`; re-saving advances the counter instead of stacking `-01-01`. |
| **Q21** | File ▸ Save as **New Part** | Copies every view svg to de-collided siblings and renews the `moduleId` **attribute**; the original on disk is untouched. |
| **Q22** | Edit something, click the window **X** | Save / Discard / Cancel prompt — consulted per tab, so another tab's edits cannot be silently dropped. |

## 6. The connector linker (the part most worth your eyes)

| # | Check | PASS looks like |
|---|-------|-----------------|
| **Q23** | **Highlight on every view** | Right-click a connector row → an amber ring on **Breadboard, Schematic and PCB**. On the RJ45 the PCB ring must land on the copper **`connectorNpad`** graphic, not on an invented dot. |
| **Q24** | A part whose copper is `pin`-named | Open `parts/core/resistor.fzp`: the ring lands on `connectorNpin`. **Both naming families must work** — that asymmetry was the bug. |
| **Q25** | A connector with no graphic in this view | The row offers **"Place pin here"** and the canvas draws **no** ring — an honest missing, not a made-up marker. |
| **Q26** | "Place pin here" → click the canvas | Cursor becomes a crosshair; the click writes the pad **and** the declared anchor exactly there; the row clears; the ring lands on what was just drawn. |
| **Q27** | Press **Escape** while armed | Placement cancels, and the **next** click must not be a belated pin. |
| **Q28** | The per-tab chip ("N links need placing") | Counts that view only, and is hidden at zero. |
| **Q29** | Links tab → realize/fix all | Pins are placed apart (never stacked on one pixel), only the requested view is touched, and the two copper declarations sharing one svgId collapse to one graphic. |
| **Q30** | Add a connector (Connectors tab ▸ +) | New rows appear in the linker as unrealized, the status bar nudges you, and the declared `<p svgId>` is stamped. |

## 7. App-wide fixes carried by this branch

| # | Check | PASS looks like |
|---|-------|-----------------|
| **Q31** | Launch with a `parts.db` present | **No** "Unable to find N part(s)" modal blocking startup. The log instead shows `loaded application part 'v5NetLabelModuleID' … (absent from the parts database)` ×3. |
| **Q32** | Core Parts bin after that launch | No missing-part symptoms for those three ids. |
| **Q33** | Open and close several PE windows | No crash (a real wild-pointer `delete` in `~MainWindow`, found and fixed). |
| **Q34** | Switch tabs on the RJ45 | Tens of milliseconds per tab — no multi-second freeze (the PCB tab once took 51 s). |

## 8. Machine-checkable numbers, if you'd rather not eyeball it

```sh
PE_BENCH_FZP=$PWD/parts/core/sparkfun-connectors-rj45-8-pth-fix2.fzp \
PE_BENCH_TABS=/tmp/bench.txt PE_BENCH_ROUNDS=1 ./build/Fritzing
# plus PE_BENCH_HIGHLIGHT=1 PE_BENCH_SHOTS=/tmp/hl  -> OFF/ON grab pair per view tab; diff the pair
```

Expect per-tab repaint 0–44 ms, **no `GAP` lines, no `MODAL` lines**, and a non-zero PCB diff. Diff the pair;
never count amber in a single shot (pcb copper sits within a few channel units of the ring colour).

## 9. Known gaps — expected, please do not file as new

1. **Placing / realizing links is not undoable.** Ctrl+Z will neither add nor remove a placed pin. Every
   other authoring operation *is* undoable.
2. **Rulers can vanish under the artwork** at high zoom — the chrome paints in `drawBackground`, so art
   covering the viewport edge hides the ruler there.
3. **A `.fzp`-only edit** (metadata, connector count, with no svg left dirty) has no save prompt of its own;
   `closeEvent` consults the per-view svg editors.
4. The dock's exact live appearance and the literal dock → canvas gesture have not been eyeballed by a human;
   both are verified at the handler level only.

## 10. Already proven headlessly — don't re-check these

18/18 suites green, 4,636 lines of parts-editor goldens alone (`test_peengine` 76, `test_pesvgeditor` 78,
`test_pealign` 26, …) — including the highlight across both naming families
(`highlight_ringsTheLinkedGraphicInEveryView`), declared-id authoring
(`place_createsTheGraphicTheFzpDeclares`), undo round-trips for every existing-node and structural kind, and
the ruler sizing contract (`rulerLabelsStayLegibleAndBoundedAtHighZoom`).

**Only a human can say** whether it *feels* right: a ring that is geometrically correct but easy to miss, a
snap that fires too eagerly, a dock that is in the way. Those are the Q7–Q11 and Q23–Q30 rows with a person in
the loop.

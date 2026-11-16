# Parts Editor — hands-on QA checklist (R3 + R6)

Run the app, then work **top to bottom** — Q1 gates everything else. Report each line as
`PASS / FAIL / can't tell`, and for FAIL add what you saw plus the debug log (see "Getting a log").

## 0. Build & run

```sh
cd /home/sysadmin/Documents/git/fritzing-app
mkdir -p build-run && cd build-run
qmake6 ../phoenix.pro && make -j"$(nproc)"
./Fritzing -debug /tmp/fz.txt
```

`-debug <file>` writes a **real log file** — use it every session. (`qWarning` output is swallowed on
this machine, so the dialog/console is not enough; the `-debug` file is.)

## 1. Getting the Parts Editor open ← the thing that was "missing"

There is **no toolbar button and no main-menu entry.** The new editor has exactly two entrances:

| # | Where | Exact label |
|---|-------|-------------|
| A | **Parts bin** (the dock with the part tabs) → right-click a part | `Edit Part (new parts editor)...` |
| B | **Sketch canvas** → click a part to select it → right-click the **Part** menu | `Edit (new parts editor)` |

Both open a **separate window** titled after the part — it does not open in the current window, and
nothing in the main window changes, which is why it can feel like the click did nothing.

The parts bin is the dock with the tabbed part palettes (Mine / Core /_contrib …) — usually docked on the
left. If you cannot see it, **View ▸ Show Parts Bin Icon View** makes it icon-shaped and easier to spot.
Note the label difference between the two entrances (one has `...`, one does not) — that is real, both
reach the same editor.

> **Q1.** Open a part in the new editor. → *PASS if a new window appears with tabs:*
> `Breadboard  Schematic  PCB  Icon  Metadata  Connectors`.

## 2. R6 — Metadata / Icon / Schematic were blank

| # | Do this | PASS looks like |
|---|---------|-----------------|
| **Q2** | Click the **Metadata** tab, immediately, without editing anything | Fields are **already filled in** (title, author, family, tags…). Before this fix the tab was *completely empty* until you edited a field. |
| **Q3** | Click the **Icon** tab | A vector graphic is drawn (not a blank page). |
| **Q4** | Click the **Schematic** tab | The schematic graphic is drawn. |
| **Q5** | Click the **PCB** and **Breadboard** tabs | Both draw. Copper is in the part's authored colour, not a recoloured one. |
| **Q6** | **Close** the editor window | **The app does not crash.** (This was the reported crash — root cause found & fixed.) |

If **Q4 alone** fails while Q3/Q5 pass, that is a *new* bug — say so, it is not the old one.

## 3. R3 — drag-in alignment guides

Status bar of the editor window now has a **`Snap`** button (checked = on) and a **`grid: …`** box.

| # | Do this | PASS looks like |
|---|---------|-----------------|
| **Q7** | PCB tab, drag one pad near the edge of another pad | A **thin red line** appears while dragging, and the dragged pad **clicks into alignment**. The line is gone when you release. |
| **Q8** | Drag so a pad's **centre** lines up with another pad's centre | Red line at the centre, snaps. |
| **Q9** | Set `grid: 10 mil`, drag a pad | Pad **also** snaps to a 10-mil lattice (red line even with no other pad nearby). |
| **Q10** | Set `grid: off`, uncheck **Snap** | No red lines, pad follows the cursor freely. Re-check → guides return. |
| **Q11** | Mid-drag (button held down), flip **Snap** off | The red line **disappears at once** — it must not linger showing a stale position. |
| **Q12** | Zoom in/out (if available) or resize the window, then drag | The red line stays **thin** (it should not fatten with zoom). |
| **Q13** | Drag something, then **Ctrl+Z** | The move (and only the move) is undone. |
| **Q14** | Restart the app, reopen the editor | `Snap` / `grid:` come back **as you left them** (they are saved preferences). |

## 4. Also worth a look while you're in there

- **Q15** Drag a pad off-canvas / onto another, then **Ctrl+S**: does the file survive reopening?
- **Q16** Two PE windows open at once — do the Snap/grid toggles behave sanely in both?
- **Q17** Anything that crashes: note **what you clicked immediately before**.

## 5. What I already know vs. what I need from you

**Proven here** (so don't spend time re-checking): the crash's exact line (`delete m_undoShortcut` in
`MainWindow::~MainWindow`) was reproduced and the fix A/B-tested — SIGSEGV without it, clean exit with it.
Snap guides + grid were pixel-verified headless against a real part. All 17 test suites green.

**Only you can say:** whether the guides *feel* right — snapping that is technically correct but fires
too eagerly is a real usability bug that no headless test will catch, and Q7–Q9 are the ones I most want
your judgement on.

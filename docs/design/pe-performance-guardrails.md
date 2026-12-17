# Parts-editor performance guardrails — never regress the tab-switch freeze

> **Binding for anyone (human or agent) touching a paint path in `src/partseditor/`.**
> Every rule here was bought with a measurement, not opinion. The numbers below are reproducible.
> Origin: the S8 investigation of "clicking another view tab hangs for ages" (see
> `docs/design/pe-engine-rewrite.md` and the AGENTS.md S8 banner). The renderer has since been
> rewritten (`src/partseditor/peengine/*`), and these guardrails were re-verified as still standing.

---

## 1. The incident, measured

Reported symptom: switching to the PCB tab of the parts editor froze the UI "for ages"; it seemed
tab-dependent and intermittent, and only on some parts.

Measured on the exact reported part (`parts/core/sparkfun-connectors-rj45-8-pth-fix2.fzp`, 6 tabs):

| | first PCB-tab visit | every other tab |
|---|---|---|
| before the fix | **51 048 ms** | ≤ 171 ms |
| after the fix | **4 ms** | ≤ 171 ms |

It was **one line**, not general tab-switch cost:

```cpp
f.setPointSizeF(7.5 / scale);      // ruler labels, painted in SCENE space
```

At the PCB fit zoom (`scale ≈ 21` for a 15-unit viewBox) that is **0.36 pt** — a zero-pixel glyph run.
Qt's rasteriser spends roughly **3 s per such label run**. That is also why "only one tab hangs" and
"it depends which tab I came from" both sounded true: the tab with the smallest viewBox gets the
largest fit zoom, so only that tab produced sub-pixel text.

**The mechanism to internalise:** a font size below about 1 pt under a large scene transform does not
merely "draw invisibly small". It draws at the *correct* device height (the transform scales it back
up) while the glyph rasterisation path degenerates. A tiny font is a **performance** bug, not only a
legibility one.

---

## 2. The rules

### R1 — Never derive a font size from the zoom
No `size / zoom`, `size / scale`, or `pointSizeF(x / anything)` inside a paint path. A zoom-derived
font can always degenerate to sub-pixel at one end of the zoom range, and the cost cliff is
catastrophic and invisible in review.

**Enforced by:** the single seam `PESvgEditor::rulerLabelPointSize(qreal zoomScale)`
(`src/partseditor/pesvgeditor.h`), deliberately independent of zoom, plus golden
`test_pesvgeditor::rulerLabelsStayLegibleAndBoundedAtHighZoom`. If a label needs to change size,
change it in that seam and update the golden — never at the call site.

### R2 — Geometry divisions by zoom are fine; text divisions are not
These two are legitimate and stay (listed so you do not "fix" them):

```cpp
const qreal band = kRulerPx / scale;   // a scene-unit distance (~20 device px)
const qreal c    = 5.0   / scale;      // a tick length in scene units
```

Why the asymmetry: a hairline's rasterisation cost is O(pixels on screen), and a sub-pixel line simply
draws nothing. A sub-pixel **glyph run** costs seconds. Converting a device-pixel chrome thickness into
scene units, dividing is correct; sizing **type**, stop.

### R3 — Paint chrome in device space
Ruler ticks/labels reset the painter transform (`resetTransform()`) and map coordinates with
`mapFromScene`, so cost and legibility cannot vary with zoom. Body geometry stays in scene space.

### R4 — Never block on the user inside a load or paint loop
A modal inside a load path is indistinguishable from a hang to everyone else (see §4). Reports the user
cannot act on must not be modals:
* `ModelBase::setModalReportsEnabled(bool)` / `modalReportsEnabled()` — unattended runs
  (`FRITZING_UNATTENDED`, `PE_BENCH_TABS`) log instead of `exec()`.
* `PaletteModel` sets `m_reportMissingModules = false`: bins are app content.
* The three dialogs in `PaletteModel::loadPart` (unreadable / parse error / duplicate module id) route
  through `reportPartLoadProblem()`, which honours the same flag.

### R5 — The dirty rect must cover what the paint emits
A bookkeeping path that reads geometry more narrowly than the paint under-covers the update region and
leaves stale pixels. Whatever the paint resolves, `boundingRect()` must resolve identically. (Bought on
the legacy stack as "changing thickness does odd things until I select something else"; still true of
`PELeafItem::boundingRect`, which must keep returning the same geometry `paint()` draws.)

### R6 — Not measured, flagged as reasoning only
Per-paint allocation, and the cost of `QPainterPath` construction per leaf per frame, have **not** been
profiled here. Do not "optimise" them on the strength of this document; measure first (§4).

---

## 3. Enforcement

**Unit golden (size contract):** `test_pesvgeditor::rulerLabelsStayLegibleAndBoundedAtHighZoom` —
asserts a legible, bounded point size across the whole zoom range, paints a real widget at the zoom
that used to hang, and A/B-checks chrome presence against rulers-off.

**The honest caveat, learned the hard way:** offscreen `QWidget::render()` does **not** reproduce the
freeze — measured 334 ms with the bug vs 137 ms fixed — because it does not exercise the on-screen
paint engine. An earlier draft of this test asserted a pixel ratio and was deleted: it measured an
assumption, not the bug. So: **legibility/size is guarded by the unit test; cost is guarded by the app
bench below.** Never claim a timing golden you cannot make fail.

**App bench (cost):** env-gated, inert on a normal launch.

```sh
DISPLAY=:0 PE_BENCH_FZP=$PWD/parts/core/sparkfun-connectors-rj45-8-pth-fix2.fzp \
PE_BENCH_TABS=/tmp/bench.txt PE_BENCH_ROUNDS=1 ./build/Fritzing
```

It drives the real `PEMainWindow` tab widget through the real event loop and logs per tab
`sync` / `repaint` / `items` / `zoom`, plus `GAP <n>ms gui-thread starved` from a 10 ms heartbeat, and
`MODAL <class> auto-dismissed: <text>` for stray dialogs.

**Highlight probe (`PE_BENCH_HIGHLIGHT=1 PE_BENCH_SHOTS=<dir>`):** the same bench plus, on every view tab,
an **OFF/ON pair** of `QWidget::grab()` shots taken around `highlightConnector(<first connector of that
view>)`. Diff the pair — the changed pixels can only be the ring. This is how the S10c "no highlight on the
PCB tab" fix was verified on the user's own part (`sparkfun-connectors-rj45-8-pth-fix2.fzp`):

| tab | A/B changed pixels, before the fix | after the fix |
|---|---|---|
| Breadboard | 674 (140 amber) | 674 (140) |
| Schematic | 1421 (325) | 1421 (325) |
| **PCB** | **0 — nothing was drawn** | **1100 (352 amber)** |
| Icon | 0 | 0 (correct: this view carries no connectors) |

**Diff the pair; never count amber in a single shot.** PCB copper is recoloured to `#fdde68` / `#f9a435`
and authored `#f7bd13`, all within a few channel units of the ring's `#ffc400`, so a colour match on a pcb
tab is a coin toss. The A/B diff cancels artwork, chrome and fit-zoom, so anything left is the ring
(AGENTS §5: "an A/B diff is strictly better"). Same run, no `GAP` lines, repaints 0–44 ms — the ring is a
couple of `QGraphicsRectItem`s with a cosmetic pen and no font, so it cannot cost anything (R1/R3).

**Baseline to compare against** (Qt 6.12, this box, 2026-12-15, after the engine rewiring):

| tab | repaint | zoom |
|---|---|---|
| Breadboard | 0 ms | 0.47 |
| Schematic | 66 ms | 15.9 |
| **PCB** | **17 ms** | **21.0** |
| Icon | 90 ms | 8.7 |
| Metadata | 10 ms | — |
| Connectors | 20 ms | — |

with **0 starvation gaps**. A change that adds a `GAP` line or moves a tab by an order of magnitude is
a regression.

**Mutation-test the guard, and expect the harness to be blind to cost.** Restoring `7.5/zoom` inside the
seam fails the size golden; bypassing the seam at the paint call survived the first golden and only the
bench caught it.

---

## 4. Measurement discipline (so the numbers mean what you think)

* **`processEvents()`-based timing lies.** Pumping `QCoreApplication::processEvents(AllEvents)` parks
  inside `g_main_context_iteration` waiting on a pending network socket (the startup version check)
  while the UI is perfectly responsive — it reported a 50 s "switch" that did not exist. Use the
  heartbeat timer: a precise 10 ms timer can only be late when its own thread is busy, so a big gap
  *is* user-visible stutter.
* **A modal is indistinguishable from a hang from the outside.** A GUI process waiting on a click looks
  exactly like a frozen one and the timings still look plausible. Before accepting any wall-clock from
  an unattended GUI run, prove no modal is up (`_NET_WM_STATE_MODAL` across `_NET_CLIENT_LIST`). The
  bench sweeps strays before every timed step for exactly this reason: a mid-walk dialog parks its wait
  inside the *next* step's measurement.
* **This harness reaps detached GUI processes.** `setsid nohup ./Fritzing &` and then polling in a later
  command shows `procs=0` even though the app is fine — it nearly got logged as a crash. Keep the app
  inside one command's lifetime (`app & pid=$!; sleep; kill -0 $pid; …; kill $pid`) whenever liveness or
  timing matters.
* **`gdb -p` cannot attach here** (`/proc/sys/kernel/yama/ptrace_scope = 1`), but
  `coredumpctl dump -o core` + `gdb <bin> <core>` works without ptrace.
* **`QSettings()` in a test binary resolves to `~/.config/Unknown Organization/<target>.conf`** and that
  file outlives the process. Any golden that toggles a persisted preference must pin it on entry and
  restore exactly what it found (an unset value stays unset).
* **A stale binary or a 0-byte `.o` keeps reporting PASS after relinking.** Check the binary mtime and
  rebuild in a fresh directory before believing a result.
* **`QStringLiteral` data is UTF-16** — `strings bin | grep` misses it; use `strings -el`.
* **The sandbox swallows `qDebug()`/`qWarning()`.** Use `-debug <file>`, or the default
  `~/.local/share/Fritzing/Fritzing/debug.txt`.

---

## 5. Before you touch a paint path — checklist

1. Is a **font size** computed from anything zoom- or viewport-dependent? Move it into
   `rulerLabelPointSize` (or an equivalent seam) and extend the golden. Dividing *geometry* is fine.
2. Are you painting in scene space where device space belongs (chrome, overlays, rulers)?
3. Does `boundingRect()` still cover every pixel `paint()` emits?
4. Any dialog, `exec()`, or blocking call reachable from a paint or load loop? Gate it on
   `modalReportsEnabled()`.
5. Re-run the golden suite **and** the bench; paste before/after numbers into the commit or this doc.
   A perf change without numbers is not done.
6. Do not trust a single number for "does it render": paint cost, ink, and presence are three different
   measurements and offscreen capture only sees some of them.

---

## 6. Known open items at the time of writing

* **Ruler chrome can end up under artwork.** Ticks and labels are painted in `drawBackground`, so once
  art covers the viewport edge the rulers vanish (measured: 688 px of chrome diff at zoom 1.5, 0 px from
  zoom 6 up). The honest fix is `drawForeground` — but `grab()`/`render()` do **not** capture
  `drawForeground`, so the headless presence check has to move with it.
* **PCB drill holes painted over — FIXED 2026-12-15** (`render_pcbPadHoleStaysSeeThrough`). The layer-colour
  override forced fill visible, so the library's `fill="none"` annular pads rendered as solid discs. A
  recolour override must never decide which ink exists. See
  `docs/design/pe-engine-rewrite.md` §6b — and note this was a *correctness* bug, never a cost one.
  **Mutation-tested:** restoring `haveOverride ||` in `fillVis` fails the golden with the exact reported
  symptom (`drill hole painted over with #fffdde68`), so this cannot silently come back.
* **Part labels missing on the schematic tab — FIXED 2026-12-15** (`render_schematicLabelPaintsInk`). Text em
  was resolved in the wrong space (authored user-unit size handed to `setPointSizeF` → a ~1 px face → FreeType
  `render glyph failed` → nothing drawn). The paint now resolves the em against the view's level of detail in
  device space, using the same mapping the metrics box uses (R5). This is artwork sizing, not chrome labelling:
  R1 still forbids dividing a chrome label size by the zoom.
  **Mutation-tested:** reverting to `setPointSizeF(textUserFontSize(...))` fails with "deleting every `<text>`
  changed 3 px" — i.e. the golden measures the lettering, not the background.
* **Both fixes share one root hazard worth remembering:** a text/em or ink decision must be resolved in the
  SAME space the geometry uses. A raw-DOM renderer that re-derives anything (colour visibility, font em) in a
  different space from the paint path produces art that "loads and plans" but renders wrong or not at all.
* **The Links dashboard (added 2026-12-16) costs nothing on a paint path — keep it that way.** It is a
  `QTreeWidget` that re-reads `PELink::build` on load / connector-count-change / `linkStateChanged`, never on
  paint, and it derives no size from the zoom. Measured after it landed (RJ45, 7 tabs, 3 rounds): every tab
  repaint ≤ 61 ms, Links itself 9–53 ms, zero `GAP`/`MODAL` lines. If a future change puts link state into
  `paintLeaf`/`drawBackground`, it re-enters the R1–R5 hazard class.
* **The per-view linker (S10, 2026-12-16) also stays off every paint path — the chip is the only canvas
  element and it must stay a plain child widget.** `PELinkChip` is an ordinary `QLabel` child of the view with
  a **fixed point size**, positioned in device px by `PESvgEditor::relayoutLinkChip()` (called from
  `resizeEvent`); it derives nothing from the zoom. It does offset downward by `kRulerPx` when the rulers are
  on, which is a constant, not a scale. `PELinkPanel` lives in a `QDockWidget` and re-reads `PELink::build` on
  tab switch / `linkStateChanged` / placement — never in a paint function. Measured after it landed (resistor,
  `PE_BENCH_TABS`, this box): every tab repaint **22–56 ms**, no `GAP` and no `MODAL` lines, and
  `PE link dashboard: 0 unrealized link(s)` for the real part — i.e. the chip costs nothing and does not cry
  wolf. **The trap to avoid here is the obvious one: making the chip's font or size follow the zoom so it
  "stays readable" at any scale. That division is exactly what cost 51 seconds per tab switch (§1).** If the
  chip ever needs to scale, it scales in device space like the rulers do, never as `size / zoom`.
* **The connector highlight ring (S10b, 2026-12-16) is chrome too, so the same rules hold: a cosmetic pen and
  a device-px offset, never a zoom-derived size.** `PESvgEditor::drawConnectorHighlight()` strokes a
  `setCosmetic(true)` pen and converts its `kHighlightPadPx` gap into scene units by dividing by the view
  scale -- a LENGTH, not a font, so there is no degenerate-size path (R1 is about fonts; a cosmetic pen has
  no cliff, as noted for the ruler ticks). It emits one rect item and rebuilds only when the highlight, the
  terminal chrome, or the scene changes -- never per paint. Worth repeating for anyone tempted to optimise
  the golden: a mutant that created the ring but `setVisible(false)` SURVIVED the geometry assert (Qt lists
  invisible items) and died only on the A/B pixel diff, so a highlight must be proven with ink, not with
  scene membership.


  `paintLeaf`/`drawBackground`, it re-enters the R1–R5 hazard class.
* None of the above reintroduces R1: they are correctness bugs, and fixing them must not put a
  zoom-derived chrome font size back into a paint path.

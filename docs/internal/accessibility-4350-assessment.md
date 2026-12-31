# Upstream #4350 — accessibility: review and integration plan

> **Status: reviewed, not yet integrated. §7 is the decision the owner has to make.**
> Subject: <https://github.com/fritzing/fritzing-app/issues/4350> — Ken Perry (krperry), "Beta
> version of Fritzing with Accessibility Built in", opened 2026-12-28, still active.
> Branch reviewed: `krperry/fritzing-app:accessible-breadboard`, fetched locally as of 2026-12-31
> (`c5bb595b` "Update the release notes for beta 3", 2026-12-30).

## 0. What the branch actually is, measured

Read the numbers before the argument in §1 — the public discussion argues about "16k lines in 114
files", and the shape of the diff is not what that phrase suggests.

| measured | value |
|---|---|
| diff vs upstream `develop` (`5aa56a51`, which is still upstream's tip) | **114 files, +16,274 / −61** |
| new subsystem `src/accessibility` | **54 files, 397 KB** — the bulk of the + |
| lines added to *existing* files | ~1,290 (top twelve seams alone: 1,288) |
| **existing lines removed or replaced** | **61** |
| commits on top of upstream develop | 40 (upstream itself: 0 since 2026-07-17) |
| tests shipped | `tests/auto/test_breadboardlayout` (Boost, 8 cases), `tests/auto/test_boardarranger` (arranges a real 555 light-detector circuit by nets and pin geometry), both wired into `tests/auto/auto.pro`; plus `tests/speech/speechtest.cpp` (38 KB) |
| specification | a 415-line numbered spec posted in the issue on 2026-12-30: `ALL-1..ALL-17`, `GRID-1..GRID-10`+, each tagged Must/Should and Built/Not-built, §13 lists WCAG/Section 508 |

Biggest new files, which is another way of saying where the knowledge is:
`breadboardgridpanel.cpp` 76 KB, `circuittext.cpp` 23 KB, `quietaccessible.cpp` 23 KB,
`breadboardgridmodel.cpp` 16 KB, `partmaker.cpp` 16 KB, `timedreadings.cpp` 15 KB,
`simulatorreader.cpp` 15 KB, `boardarranger.cpp` 14 KB, `pcbtext.cpp` 14 KB,
`partarrangement.cpp` 12 KB.

It is also **not only accessibility**. The same branch fixes upstream #4351/#4353/#4355 (the
pick-and-place trio, filed by the same author as PRs #4352/#4354/#4356 and landed here independently
in §3 of `upstream-sweep-2026-12.md`), and it adds a `QStringList *problems` out-parameter to
`GerberGenerator::exportToGerber` so a *partially failed* gerber export is reported instead of
reported as success. That is this repository's rule ("surface warnings on the SUCCESS path too")
arriving independently from the outside.

## 1. The dispute, and where this fork stands

Kjell Morgenstern's reply (2026-12-28): a 16k-line PR cannot be reviewed by hand, an automated
review "will uncover several hundreds of issues", so — "instruct our own AI to build something
similar, taking your specification into account", i.e. rebuild it in their own factory from the spec.

Ken's answer (same day, and then the spec on 2026-12-30) is the part worth keeping: there is no
standard that says *how a breadboard should sound*. A program can satisfy WCAG and still be unusable.
He settled most of the speech rules by listening to each step and fixing what was wrong — things read
twice, or not at all — and "an AI or a programmer who does not use a screen reader will not notice
most of those problems."

**Both halves are right, and that is why the upstream thread is stuck.** The review-capacity
constraint is real: two volunteers cannot read 397 KB of new subsystem. The epistemic point is also
real, and it is the one with teeth: what a spec cannot carry is the *negative* knowledge — the reason
a status message must NOT be spoken here, or why the section name comes before the hole name. That
knowledge is not in the prose; it is in `quietaccessible.cpp` (23 KB of Qt accessibility-event
suppression and ordering) and in `breadboardgridpanel.cpp`, and it was paid for in listening.

This fork's position, because it has done this exact move before:

- **The working branch is the behavioural oracle; the spec is the contract; neither is the merge
  unit.** We re-derive the seams onto our tree and take the pure subsystem as-is. That is how #4323
  (breadboard autorouter, 29 files/+6,458) landed — the recorded reason it got an exception to
  "re-derive, don't port" was exactly this hygiene: additive files, existing seams, own tests.
- **A rebuild from spec alone is the expensive option here.** It re-pays the discovery cost that
  produced those files, and it produces an artifact nobody who uses a screen reader has validated.
- **We can give Ken what upstream cannot:** a test gate. His own `tests/speech` harness is the seed
  of a green/red signal per slice, and our line is the one with a suite that runs.

One more measured fact that reframes "is it safe to take": of the 397 KB, `QAccessible` appears 141
times, `QAccessibleInterface` 42, `QAccessibleEvent` 3 — it is written against **Qt's own
accessibility bridge**, not against hand-rolled UIA/AT-SPI, with `#ifdef Q_OS_WIN` around the few
Windows-specific calls. The portable-then-tested shape is right.

## 2. What the subsystem does, and why the shape matters

- **`announce.{h,cpp}`** — one place that decides *whether Fritzing speaks at all*, with
  `Accessibility::pretendScreenReader(bool)` / `screenReaderRunning()` as an explicit test seam. A
  seam like that is what makes the behaviour assertable instead of anecdotal.
- **`quietaccessible.cpp`** (23 KB) — the suppression layer: it intercepts Qt's own accessibility
  events so that a keyboard move announces **one** thing, once (spec `ALL-7`/`ALL-8`: "only the
  control it lands on is read, once. Steps on the way, panel names and the window title are not
  read"). This is the file an AI rebuild would most confidently get wrong, because the correct
  behaviour is mostly *events not sent*.
- **`breadboardgridmodel` + `breadboardgridpanel`** (16 KB + 76 KB) — the breadboard as a navigable
  named structure: `E12`, `Rail Z 16`, "no hole" where a rail position is empty, section announced
  only when it changes, **not** exposed as a table cell (so no "row 4 column 12" noise) — spec
  `GRID-1..GRID-9`, which Ken flags as "the rules that matter most and are easiest to get wrong".
  Rows/strips/rails are read from the breadboard actually in the sketch, not hardcoded to one part.
- **`circuittext` / `pcbtext` / `timedreadings` / `simulatorreader` / `tone`** — verbalisations of the
  netlist, the board, and the simulation (speaking LED state instead of beeping when there are many
  LEDs). `partmaker`/`partmakerdialog` and `boardarranger`/`arrangedialog`/`boardfiles` extend it to
  authoring a part and producing board files by keyboard.
- **`focusoutline.cpp`** — the visible keyboard cursor (`ALL-5`), which upstream's own reply concedes
  they wanted anyway (their planned "insert at mouse cursor" UX note).

Quality verdict, on the evidence a reviewer can check without running it: GPL headers present on
every file; new code isolated in its own directory behind its own `pri/accessibility.pri`; edits to
existing files land on seams that already exist; **it ships tests, including a speech-regression
harness** (`tests/speech/README.md` describes starting the program, pressing keys, and failing if a
move is read twice or if extra text is read — plus a control copy that proves sighted behaviour is
unchanged, and a third copy that drives the simulator). That is the same bar we hold a ported
feature to (see the #4323 write-up in `feature-backlog.md`), and it clears it.

## 3. Merge friction against *our* tree (this is the real cost)

His base is upstream's current tip, so his seam edits do not know about our 74 commits. Per seam:
`ours_since_base` = commits we have on that file since `5aa56a51`; his = his change size.

| seam | ours | his | expectation |
|---|---|---|---|
| `src/mainwindow/mainwindow_dock.cpp` | 0 | +381/−2 | applies clean |
| `src/infoview/htmlinfoview.cpp` | 0 | +26/−5 | applies clean |
| `src/sketch/sketchwidget.cpp` | 4 | +65/−10 | small hand-merge |
| `src/mainwindow/mainwindow_menu.cpp` | 10 | +93/−1 | hand-merge |
| `src/sketch/welcomeview.cpp` | 10 | +100/−0 | hand-merge (our Welcome tab) |
| `src/simulation/simulator.cpp` | 2 (+ today's empty-circuit guard) | +161/−29 | hand-merge, and the transient-sim fork must agree |
| `src/mainwindow/mainwindow_export.cpp` | **17** | +283/−0 | real conflict — our panelizer/fab-export work lives here |
| `src/partseditor/**` | — | **untouched** | his accessibility does not reach the Parts Editor at all |

Two structural notes. The **Parts Editor gap is ours to own**: the rewritten engine
(`peengine/*`, `PESvgEditor`) post-dates his branch, so the canvas a part author works on has no
keyboard model in his tree — and the grid-model pattern he proved out on the breadboard is exactly
how that would be built. And `boardarranger`/`boardfiles` overlap our **panelizer**; landing both
would give us two placement engines, which is the exact mistake recorded for #4076 in
`feature-backlog.md`. Choose one, deliberately, before any merge.

## 4. Integration plan — one slice per behaviour, each independently landable

Every slice is small enough to review, keeps the suite green on its own, and names who can prove it.
Nothing here requires merging his branch; the pieces arrive as our commits with his authorship kept.

| slice | what lands | exit criterion | who proves it |
|---|---|---|---|
| **S0 contact** | a reply on #4350: we will land it in slices, we want him as the acceptance tester, and we ask which readers/platforms he can test on | a yes, and an agreed per-slice check | owner |
| **S1 pure core** | `breadboardlayout`, `partarrangement`, `boardarranger`+`boardfiles` (decide vs panelizer first), `circuittext`, `pcbtext` + his two `tests/auto` suites into our `auto.pro` | both suites green on our Qt 6.12 aggregate; **no application behaviour change** | CI |
| **S2 speech plumbing** | `announce`, `quietaccessible`, `focusoutline`, the `screenReaderRunning()` gate, `ALL-1` ("nothing changes for mouse users") | app behaviour byte-identical with no screen reader (the control half of his harness), plus a QtTest that asserts the accessible tree does **not** gain table-cell semantics (`GRID-8`) | CI + Ken |
| **S3 breadboard grid** | `breadboardgridmodel` + `breadboardgridpanel` + Ctrl+Shift+B; `GRID-1..GRID-9` | goldens for hole naming, missing-hole speech, section-changes-only, rail colour naming; then a JAWS pass | Ken (ears), CI (tree) |
| **S4 export honesty** | his `exportToGerber(..., QStringList *problems)` seam re-derived onto **our** export path (panelizer + fab exporter live there) | a partial gerber export names what failed, in the log and the UI — our rule, his mechanism | CI + owner |
| **S5 simulation speech** | `simulatorreader`, `timedreadings`, `tone` against our transient-sim fork | the simulator's third harness copy runs on our tree; a non-simulatable sketch says so (pairs with the crash fix, upstream #4344) | Ken |
| **S6 our surfaces** | a keyboard model for the Parts Editor canvas, the Welcome tab and the panelizer, using the grid-model pattern | each view answers "what is here, what is selected, what changed" | Ken + us |
| **S7 back upstream** | each slice re-offered to `fritzing/fritzing-app` as its own small PR with its tests | upstream can review 300-line PRs instead of 16,000 | us |

**Attribution rule for all of it:** land as cherry-picks or as commits that name him, never as an
anonymous squash. He wrote 40 commits' worth of work and asked for one thing in return — that blind
people be kept in the loop. Erasing the authorship while taking the work would be the exact thing
the thread is arguing about.

## 5. Risks and honest limits

1. **We cannot verify speech here.** This box is Linux with no JAWS/NVDA/Orca in the loop, and his
   speech harness is Windows-shaped (hidden desktop, `windows.h`). What CI *can* assert is the
   accessible tree and the event stream — enough to stop regressions, not enough to call it usable.
   Any plan that does not budget for a real listener is self-deceiving; `ALL-10` ("works the same in
   every screen reader") is only answerable by a person.
2. **Qt 6 forward-compat.** His base is upstream's Qt5-era tree. Expect the same class of fixups we
   already handle (`QStringBuilder` ternaries, deprecated calls) — cheap, but it means S1 must
   actually build on our toolchain before anything else is scheduled.
3. **Two engines risk.** `boardarranger` vs the panelizer (§3). Decide, don't discover.
4. **A mode needs an exit.** Place-mode lesson applies here: keyboard navigation must be fully
   ignorable for mouse users (`ALL-1`), and the S2 control copy is what proves it.
5. **Scope drift.** The branch also carries part-maker and board-file workflows. They are good; they
   are not required for "a blind user can build a circuit and export it". Slice them separately.

## 6. What this fork should say publicly

Two things fall out of the sweep that are worth saying out loud, because they are measured and
datable rather than aspirational: upstream `develop` has not taken a commit since 2026-07-17 while
this line carries 74 on that same base; and the fab-data fixes shipped here this week
(#4351/#4353/#4355/#4344) are covered by 13 goldens, where the upstream PRs for the same bugs ship
none. That is the argument for taking the accessibility line seriously: the one thing this fork can
offer Ken that upstream currently cannot is a gate that goes red.

## 7. Decisions needed from the owner

1. **Land it?** Recommend: yes, S0→S4, in that order (S4 is the cheapest trust-builder and touches
   our own rules, so it can run in parallel with S1).
2. **Who is the acceptance tester?** Recommend: ask Ken directly in S0 and offer our build; recruit a
   second reader (NVDA/Orca) before S6.
3. **`boardarranger` vs panelizer** — which is the one placement engine? (§3, §5.3.)
4. **Do we push S7 back upstream** even while the maintainer relationship is cold? Recommend yes, in
   small slices with tests — it is the only answer to "this cannot be reviewed" that is not a fork
   quarrel.
## 8. Draft outreach (S0) — paste-ready, edit to taste

Written so it can go on the upstream thread or as a direct message. It concedes the review-capacity point
(the thing the maintainer is actually right about), states what we can offer that upstream currently cannot
(a gate that goes red, and a build he can run), and asks the one question only he can answer: which readers
and platforms he can test on.

> Ken — I read #4350 and your spec (ALL-1..ALL-17, GRID-1..GRID-10), and I went through the
> `accessible-breadboard` branch in detail rather than skimming the diffstat. Two things worth saying
> publicly: the shape is good — the subsystem is self-contained behind its own `.pri`, it is written against
> Qt's accessibility bridge rather than hand-rolled UIA, it removes 61 lines of existing code in total, and
> it ships tests including a speech harness that runs a control copy to prove sighted behaviour is
> unchanged. And your point about what a spec cannot carry is correct: the reason a step must *not* be read
> is knowledge, and it lives in `quietaccessible.cpp`, not in prose.
>
> I have taken the three pick-and-place fixes you filed (#4351/#4353/#4355) and the empty-circuit ngspice
> crash (#4344) into my fork — re-derived rather than cherry-picked, with 14 goldens, and every fix
> mutation-tested (break it, watch the specific test fail). Your authorship is credited in the commits. In
> the process your rotation bug turned out to be in two more writers than the one you reported, which the
> guard test caught.
>
> What I would like to do is land the accessibility line the same way, one behaviour per slice, so no one
> has to review 16,000 lines at once: pure layout/arranger logic first, then the speech plumbing behind a
> `screenReaderRunning()` gate, then the breadboard grid, then simulation speech. Each slice green on its
> own, and **you as the acceptance tester**, because I am on Linux with no JAWS/NVDA/Orca in the loop and
> I am not going to pretend otherwise — CI can prove the accessible tree and the event stream; only a
> person can prove `ALL-10`.
>
> Two questions: (1) which screen readers and platforms can you test on, so I can tell you what a slice
> needs before I ship it to you? (2) is `boardarranger`/`boardfiles` intended as a workflow, or as a
> placement engine? I have a panelizer and I would rather pick one engine than ship two.
>
> If you want to poke at my build first to see whether the slices would even land on a Qt 6.12 tree, say
> the word and I will get you a branch.

Tone check before sending: it is deliberately not a recruitment pitch and it does not mention the
maintainer quarrel. The fork argument is not worth the thread; the work is the argument.

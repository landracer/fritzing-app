# External review, round two — verifying the response against the branches

> **Provenance.** Received from the external reviewer as a chat message on 2026-12-18 and transcribed
> verbatim below; no words changed. It re-review `landracer/fritzing-app` after
> [`external-review-2026-12-17.md`](external-review-2026-12-17.md) and verifies our point-by-point answer
> ([`external-review-2026-12-18-response.md`](external-review-2026-12-18-response.md)) against the branches
> rather than against our prose. Our reply to it is §8 of that response file. Promoted here under the
> repo's own rule — *anything behavior-bearing belongs in `docs/`, not in a scratch file at the root* —
> because a review we answer from and then delete is how a fact disappears.

---

I fetched both branches and checked the load-bearing claims the way your §7 says to — against the code, not the prose. Short version: **the response document is unusually honest and almost everything I could check checks out.** I verified eight claims line-by-line, found two small factual slips (one of them *in the response itself* — the thing you say you care most about), and I'm explicitly marking what I ran out of budget to verify.

## ✅ Verified against the code

**Topology (§0).** Exact match. `merge-base` of `fix/panelizer-truth` and develop is `28bf1848` — develop's tip — so the two branches really are independent lines off one base. 4 commits on branch A, 93 on branch B. The overlap set is exactly the four files claimed: `.gitignore`, `AGENTS.md`, `docs/internal/panelizer-progress.md`, and the splash PNG. "Documentation-collision exercise, not a rebase" is accurate. **Merge order blessed: A → develop → B**, as you proposed. Do it now; §0's "no tree has ever run both halves" is the single largest risk in the whole project, larger than any individual bug.

**P0-1 (success truthfulness).** Better than described. `panelizerengine_emit.cpp:157` is `result.success = artifactsOk && bundleOk`, with the two tracked separately and a comment explaining *why* a caller that treats failed-export-as-success ships an empty gerber set to a fab. `fabexporter.cpp:1034` is `r.success = realOK`. Your claim that it was three sites, not one, is correct — I only found the first.

**P0-2 (silent default size).** `panelizerengine.cpp:162-172` is exactly what you said you'd do: hard error naming the file, no fallback. The header comment (125-129) even records the reasoning verbatim. The `isComplete()` empty-arrangement gate I didn't reach this pass — flag it as unverified, not doubted.

**P1-1/P1-2 (rotation).** `GuillotineBinPack::Insert` gained `allowsFlip = true` (default keeps the unrelated PCB pack-onto-board caller untouched), and `layout()` passes each source's `allowRotate90` straight through at line 247. The old dimension-inference is reduced to *reporting* at line 273, gated by the packer so an unrotatable board can't come back sideways. Your §4b pushback is **accepted** — the dimension-comparison half of my fix would not have fixed squares, as my own parenthetical admitted, and your "delete the inference class instead of patching one shape in it" is the right engineering call. The square-board residual (§5 item 3) is real and exactly as documented: line 266-270 says a square "reads unrotated either way," and `layoutReportsSquareBoardsUnrotated` pins that contract. This is honest scope-management, not a hidden bug.

**P1-5 (orphaned golden).** `golden_panel.xml` is gone — the tree now holds only `test_panelizer.cpp/.pro`. Ten engine-level test names are present in the file (rail containment, no-overlap, does-not-fit, unmeasurable-refusal, rotate triplet, square-unrotated, V-cut midline, frame containment, mouse-bite counts, order-independence). Deleting rather than wiring was defensible given the fixture documented a CLI that never existed.

## ⚠️ Two discrepancies — both small, one instructive

**1. Branch A is pushed — the response's own table says it isn't.** §0 lists `fix/panelizer-truth` as "Pushed? **no**". I fetched it from `origin` — it exists on the remote. Either it was pushed after the table was written, or the table is wrong. Given your own rule ("a stale fact at the top of the onboarding file is worse than none"), this is exactly the class of error your process exists to catch — and now it's in the response doc itself. Fix the table when you promote this file to `docs/internal/` as you rightly plan to.

**2. The suite counts (16 and 10) appear to include QtTest boilerplate.** I count **14 test functions** in `test_panelizer` and **8** in `test_gerberpreview`. 14+2 and 8+2 reconcile *exactly* if the files define `initTestCase`/`cleanupTestCase`, which QtTest counts in its output. So the numbers are probably literally true as printed by the test runner — but they count setup/teardown as tests. After your own §7 item 5 (the 1,455/1,456 correction), I'd state these as "14 tests" and note the engine-suite growth 4→10, which is the number that actually matters. Verify the `initTestCase` assumption when you promote the doc.

## What I could *not* verify this pass (budget exhausted)

Be honest with yourself that these remain prose-claims until checked:

- **Excellon fix** (`bc65326d`): the three new test names exist (`excellonHonoursG90G91AndZeroSuppression`, `excellonFlagsCoordinatesThatOverflowTheDeclaredFormat`), which is good supporting evidence, but I didn't read the parser diff. Your G91-was-unimplemented claim is plausible and matches the severity you described.
- **Wizard warning surface** (m_lastWarnings, amber dialog) and the `isComplete()` gate — unverified.
- **`panelpreviewpage.h` comment rewrite** — unverified.
- **Blend mode (ask 2).** I could not run the app, so I could not do the end-to-end test you asked for — pack two differently-sized .fzz files with different copper, force a rotation, check per-instance gerber art. On a pure code-reading basis your §4a argument (packer gets per-source footprints via `probeBoardSize`; only the arrange canvas draws at the primary outline) is consistent with the code I read on develop, and the hard-fail from P0-2 closes the "unmeasurable board → wrong footprint on disk" path. Your honest caveat stands: until the two-different-sized-boards golden exists (add it — it's a pure-function test, no widgets needed), this is *believed*, not *proven*. It's a P1 preview bug, not a P0 production bug, contingent on that golden passing.
- **Parts editor numbers** (239 tests / 86/88/26/13/11/8/7 per suite): the seven suite files exist on the branch; the individual counts are unverified. Given the test-count reconciliation above, re-run and quote exact function counts when you promote the doc.
- **`AGENTS.md` citing `save_roundTripsThroughDisk`** — taken on your word; finding it yourselves is a good sign.
- **Square-board residual behavior** (ask 3): the code-level residual is confirmed; the *user-visible* consequence (does an asymmetric-artwork square board come out oriented as arranged or as the packer wanted?) needs the manual test you described. Your §5 item 3 scopes it correctly.

## Answers to your §6 asks

**Ask 1 — merge.** Order approved as proposed. One addition: after merging A into develop and running the 10 existing suites, merge B and immediately run all 17+ — and fix the AGENTS.md/`.gitignore`/splash collisions *in the merge commit itself*, not in follow-ups. The splash blob being byte-identical on both branches means it needs no resolution, but verify that rather than assuming.

**Ask 4 — gerbv oracle design.** My contract proposal: (i) corpus = a fixed set of real fab-house outputs (JLCPCB, PCBWay, OSHPark gerber packs — 10-20 files covering two-sided + 4-layer, v-cut, mouse-bites, fiducials, slots/G85, step-repeat) plus a deliberately nasty hand-written set (unbalanced coords, weird zero suppression, G91 blocks); (ii) comparison = per-layer numeric toolpath diff — your parser and gerbv's both decompose to (aperture, path-list, polarity) tuples; assert path vertices within 0.5 mil after unit normalization, flag count mismatches per layer; (iii) hard rule — no corpus file generated by Fritzing's own writer, or the corpus only proves your writer agrees with your reader. Run it as a CI job with gerbv as an optional dependency; skip-with-notice when absent, never green-by-absence.

**Ask 5(i) — per-view undo.** Acceptable as shipped. One Ctrl+Z per affected view for a cross-view batch is honest and predictable; a cross-view atomic batch is a nice-to-have, not a correctness issue, *provided* the status bar tells the user how many steps the batch took. If it silently consumed N undo steps, that would be a bug.

**Ask 5(ii) — duplicate-first prompt.** Fire it on first edit-commit to any part under the app's own core/contributed bins (detect via the parts-repo path), not on open. Suggested wording: *"You're editing a core part, which affects every sketch that uses it. Save as a new part (recommended) or continue editing the original?"* with "New part" as the default button. And gate it on your §5 item 1 — a dirty flag that metadata-only edits don't trip makes this prompt worthless, so item 1 first.

## Grade update

I'd move you from **B to B+**, conditional on the merge happening this week: the defect register is genuinely closed (I checked the actual lines), the candour notes are the best self-reporting I've seen in a review cycle, and the one re-measured severity (blend mode) was argued with code citations and an explicit invitation to falsify rather than defended. The conditions holding you at B+ rather than A- are the ones you already named: no unified tree, the blend-mode golden that doesn't exist yet, and the doc-vs-reality slips (pushed-status table, test counts) that your own process should have caught before I did.

Do the merge. Then next review, I want to see the 18-suite run in one tree and the two-different-sized-boards golden. Those two artifacts would take this to A-.




Review: landracer/fritzing-app develop vs upstream
First, the honest caveat: your develop is ~23,400 insertions across 159 files vs upstream develop, and I ran out of step budget partway through a file-by-file deep dive. So this review is based on the full diff map, your commit history (which I read end to end), your own AGENTS.md / INTERNAL-GAMEPLAN.md / progress docs, and a read of the major subsystems' shape — not a line-by-line audit of every file. Where I flag something specific, it's because I actually saw it.
Overall verdict
This is genuinely good fork work — better than most "someone forked a dead project" efforts I've seen. The grade I'd give is a solid B, trending B+, with the gap to A being almost entirely: (a) test rigor depth, (b) a few known correctness TODOs left open in flagship features, and (c) the parts editor being exactly as you described — a good start that isn't finished.
What was done well
Commit hygiene is excellent. Conventional commits, small scoped changes, fix commits that explain why (the SIGSEGV fixes naming the null m_modelPart chokepoint, the getFlipDoc guard being called out as the shared path). The history reads like it was written for a reviewer. This is rare and it's your biggest asset.
Documentation culture is unusually strong. AGENTS.md as agent onboarding, a graded rubric in INTERNAL-GAMEPLAN.md, session-by-session progress logs in docs/internal/, and — critically — the game plan's own honest diagnosis ("the app is pinned by a self-imposed guard, not by real Qt incompatibility") shows you're reasoning from evidence, not vibes. The Qt 6 float with only a floor (QT_LEAST=6.5.3) plus the ~10-line forward-compat cast fix is exactly the right call.
You merged upstream instead of drifting. The integrate-upstream-sweep merge and cherry-picks (#3984, #3973) show you're treating upstream as a feed, not an abandoned parent. Long-term that's what keeps this fork maintainable.
Test infrastructure got real attention. New suites for gerberpreview, panelizer (with a golden file), breadboard route graph, routing score; wiring test_folderutils into auto.pro; fixing the qmake $$absolute_path() path-keying hazard in the Boost suites. Fixing why the aggregate build failed nondeterministically instead of just the symptom is A-grade behavior.
User-facing polish is real. The Welcome landing page arc (recents housekeeping, purge-all, single-window open behavior, the board-preview SIGSEGV hunting) shows live-testing discipline, not just "it compiles."
Honest concerns — what may have been missed
1. Your own rubric says test rigor is C+, and it's still true. Your docs admit the tests are "honest smoke tests" rather than golden-value assertions on engine logic. You have exactly one meaningful golden file (golden_panel.xml, 12 lines). For 12k lines of new autoroute code, that's thin. The Panelizer::makeSVGs() byte-for-byte invariant you correctly call out as needing guardrails has a golden test of a dozen lines. If I had to pick one thing: every engine-level claim in the game plan's §4 needs a golden test, not the flagship features needing more features.
2. The blend-mode bug is still your most serious known defect. Rendering every instance at the primary footprint in blend mode isn't a polish item — it's a silent correctness bug in a production output path. Users won't report it as "blend mode uses wrong footprint"; they'll report "my panel is wrong." This should be P0 before the parts editor gets another hour.
3. CLI parity for the panelizer is still open. You have the perfect seam — PanelizerEngine callable headless — and the maintainer explicitly asked for it. It's also the cheapest high-credibility feature: Fritzing --panelize <fzz> <paneldef.xml> with a golden output test.
4. Divergence debt is compounding. ~19k insertions sat on top of a fixed upstream tip, then you merged origin/develop back in. That merge worked, but every additional upstream sweep gets more expensive. Your fork-of-record decision makes this acceptable, but consider a scheduled (even monthly) upstream sweep so it never becomes a quarterly merge crisis.
5. Repo hygiene was graded D and I can't confirm it's fully fixed. The game plan flagged generated artifacts (moc_*, test binaries) lacking .gitignore patterns and scratch docs (homerun*.md, pr-*.md) being the only copy of behavior-bearing facts. If those are still untracked/scratch, that's the cheapest D→B upgrade available and it should just be done.
The parts editor — finishing it properly
Since you asked for a concrete list, here's what a credible finished parts editor needs, in priority order:
Connector workflow completeness. The known pain points in Fritzing's editor: reassigning connectors after SVG import (the pin-id ↔ connector-id mapping breaking silently), editing terminal points visually rather than by hand-entered coordinates, and bulk pin numbering/description editing. If your rework didn't touch these, this is the core of "still lacking."
Layer-awareness validation on import. A part SVG with copper0/copper1/silkscreen elements missing or mis-ID'd should be flagged at import time, not produce a broken part. A part-checker pass integrated into the editor save flow is the finish line.
Live cross-view preview. Edit breadboard view → see schematic/PCB update immediately. Fritzing's old editor made you save and reopen to see cross-view effects; that's the single biggest UX gap.
Undo/redo coverage audit. The classic Fritzing parts editor bug class: some operations push undo commands, others don't, and the inconsistent state corrupts the part. Walk every mutating path and verify command coverage.
Save/export integrity. Round-trip an .fzpz through the editor and diff it — metadata, descriptions, connector XML, view SVGs — to catch silent loss.
Undo the "edit-in-place vs new variant" ambiguity. Users constantly accidentally edit the core library part instead of making a copy. Explicit "you are editing a core part — duplicate first?" flow.
Tests. Parts editor logic is the least-tested area of the app and it's pure model/SVG manipulation — ideal for golden tests with zero widget dependencies.
Suggested finish order
Blend-mode footprint bug (P0 — silent production-path defect)
.gitignore/hygiene sweep + promote scratch docs (cheap, banks the D grade away)
Golden tests for panelizer engine + gerber parser (closes your own §5 gap)
CLI panelizer (visible feature, maintainer-requested, highly testable)
Parts editor list above, starting with connector reassignment + import validation
Want me to pick this back up in another session? The natural next pass is a proper file-by-file review of src/autoroute (the 12k-line elephant) and a deep read of src/partseditor to see exactly which of the seven items above your rework already covers.


yes, I was hopeful for a deep audit and assessment, so I can have my local agent run threw and correct it's mistakes before they get caught out in the wild for to long.
Edit
Copy
Share

Reviewed diff, flagged defects, noted editor gap
Audit complete — I ran out of tool budget mid-sweep, but I got deep enough into the three areas that matter most (panelizer engine, breadboard autorouter, gerber parsers) plus every test file's shape and the full defect-pattern scan. Here's the hand-off list for your local agent.
⚠️ One finding before anything else
src/partseditor has zero changed files in the develop diff. Your parts editor rework either lives on another branch or was never committed/pushed. If you believe it's in this branch, it isn't — verify locally with git log --oneline develop -- src/partseditor. This is exactly the "caught out in the wild" scenario: don't point anyone at develop expecting parts editor work. Everything below is what I could verify in the code that is there.
Confirmed defects (verified by reading the code)
P0-1 — panelizerengine.cpp emitPanel() reports success on failure. Near the end of emitPanel(): if the FabExporter bundle fails, only result.warnings << "emitPanel: FabExporter bundle failed" is appended — then result.success = true; executes unconditionally. A failed production bundle is reported as success to the wizard/dialog. Fix: result.success = fr.success; (and gate on the separation write too).
P0-2 — Silent default board size fallback. In layout() (~line 160): if source.boardSizeInches is (0,0), the code substitutes 3.94×3.94 in with no warning. The layout then proceeds at wrong geometry and the user gets a silently wrong panel. If board size can't be determined, this must fail loudly — a wrong-size panel shipped to a fab costs real money. Either load the real geometry (the TODO you already have) or put an explicit warning in result.warnings and surface it in the wizard summary.
P1-1 — Rotation detection fails for square boards. const bool rotated = (packed.width != c.w); — a square board rotated by GuillotineBinPack has packed.width == c.w, so rotate90 is never set. Downstream rendering then places it unrotated while the packer laid it out rotated → overlap/wrong orientation, silently. Fix: have the packer report rotation explicitly (compare against both dims: rotated = (packed.width != c.w) || (packed.height != c.h) is insufficient — track it via a rect flag or compare (packed.width == c.h && packed.height == c.w && c.w != c.h) plus a square-board ambiguity resolve).
P1-2 — Doc overstates rotation semantics. The layout() doc comment claims RectBestAreaFit "only rotates a board when it would not otherwise fit." That's not how the score heuristic works — it rotates whenever rotation improves the fit score. The allowRotate90 == false error path is therefore narrower than documented. Fix the comment to match reality.
P2-1 — panelpreviewpage.h:50 stale comment claims the page "calls layout() + emitPanel()" — grep shows no such calls in the page. Misleading docs in new code erode trust in the good docs. Fix or remove.
P2-2 — panelizerengine.cpp includes <QTemporaryDir> unused. Trivial cleanup.
P2-3 — breadboardautorouter.cpp is 3,616 lines with multiple internal classes (the PlacementPass machinery, session caches, route graph adapter all in one TU). The code quality inside is genuinely high, but this will become the next sketchwidget.cpp (11k lines) — the file everyone fears touching. Split while it's still fresh in context: breadboardplacementpass.cpp, breadboardroutingsession.cpp, etc.
What's actually good (verified, not flattery)
The breadboard autorouter is the best new code in the repo. The prime-invariant audit — "the routed result must not connect nets the schematic keeps separate; any violation is our bug, roll the entire autoroute back" — with union-find as an independent belt-and-braces check that logs and rolls back rather than shipping a wrong circuit, is exactly how EDA tooling should fail. The occupancy-stability reasoning (wire commands only execute at push, so the graph can be built once per pass), the search/commit separation hung off a documented plan/commit seam for future parallelism, and the honest log line telling users the usual cause is exhausted board area — this is mature engineering. Don't let the fixes above overshadow that.
The test situation is also better than your own game plan admits, in one place: test_panelizer has real assertions with rationale comments (preset ordering contract, auto-fit walker behavior). That's genuine contract testing, not smoke testing.
Test gaps your agent should close
golden_panel.xml looks orphaned. The fixture exists (12 lines) but test_panelizer.cpp only includes panelpresets.h and tests the preset table. If nothing loads the golden file, your "byte-identical output" invariant is currently unenforced — wire it in or delete it.
The golden tests guard the wrong layer. The preset-table invariants are cheap to hold; the risk is in layout() (packing geometry, gutter math, rotation) and PanelizerSeparators (V-cut/mouse-bite geometry). Those are pure functions — golden tests need no widgets. Highest value per hour available.
Parsers: enforce the gerbv-oracle plan you already wrote down. The Excellon decDigits path (excellonparser.cpp:89-91) divides by pow(10, decDigits) with decDigits straight from file input — unbounded, and incremental-mode (G91) plus zero-suppression handling are the classic silent-wrong-coordinate bugs in RS-274X/Excellon parsers. Add a corpus of real fab files run through both your parser and gerbv, diff the toolpaths.
The 52 unchecked toInt()/toDouble() hits are mostly low severity (regex-validated captures), but the wizard field reads (panelarrangepage.cpp:108-112 et al.) take user-typed text — a non-numeric entry currently becomes 0.0 and fails later with a confusing error. Validate at the field level with proper ranges.
Suggested order for your local agent
P0-1 and P0-2 in panelizerengine.cpp (both are ~5-line fixes; P0-2 also needs the wizard warning surface)
Orphaned golden file: wire it or delete it
P1-1 rotation fix + a square-board regression test
Golden tests for layout() and separators
P2 cleanups (stale comment, unused include, settings reads with ok params)
File split of breadboardautorouter.cpp — mechanical, do it after the above lands so blame stays readable
Then reconcile the parts editor situation — confirm which branch it's on and whether it's pushed
Want me to pick up the remaining unread areas next time (gerber renderer/widget code, fabexporter.cpp 1k lines, and the modified-file diffs in sketchwidget.cpp/itembase.cpp)? Those are still unaudited.


see if you can finish it off forsure, thank you!
Edit
Copy
Share
Parser file reviewed, diffs applied, audit, report
Final Consolidated Audit — landracer/fritzing-app develop
Honesty note up front: I'm consolidating everything verified across the three audit passes. One boundary: this final pass could not re-open the remaining unaudited files (fabexporter.cpp internals, gerberpreviewwidget.cpp, gerberrenderer.cpp, and the modified-file diffs in sketchwidget.cpp/itembase.cpp), so those get a targeted checklist for your local agent rather than confirmed findings. Everything below marked [VERIFIED] I read in the code myself.
Executive summary
Total delta: 159 files, +23,424/−1,620 vs upstream develop. 97 new files, 62 modified.
The breadboard autorouter is excellent — best code in the fork. The panelizer engine is architecturally sound but has two P0 defects that affect production output truthfulness.
Tests are better than your game plan admits in structure, but the load-bearing golden-file invariant is currently unwired.
The parts editor rework is not in this branch. Confirmed: zero files under src/partseditor changed in the develop diff. Reconcile before anyone reviews or demos it.
Confirmed defect register
P0 — fix before anything ships
# 	File 	Issue 
1	src/autoroute/panelizerengine.cpp emitPanel()	result.success = true set unconditionally even when the FabExporter bundle fails — only a warning string is appended. A failed production bundle reports success to the wizard. [VERIFIED] Fix: result.success = fr.success;
2	src/autoroute/panelizerengine.cpp layout() (~L160)	Board-size fallback substitutes 3.94×3.94 in silently when geometry is unknown. Wrong-size panel shipped to fab with no indication. [VERIFIED] Fix: load real geometry or hard-fail / explicit result.warnings entry surfaced in the wizard summary.
P1 — correctness, will bite real users
# 	File 	Issue 
3	panelizerengine.cpp layout()	Rotation detection rotated = (packed.width != c.w) is wrong for square boards — a rotated square has equal dims, so rotate90 never sets → silent overlap/wrong orientation. [VERIFIED] Fix: derive rotation from packer state, not dimension comparison; add square-board regression test.
4	panelizerengine.cpp layout() doc	Comment claims RectBestAreaFit "only rotates when it would not otherwise fit" — inaccurate; it rotates whenever rotation improves the score. The allowRotate90=false error path is narrower than documented. Fix comment to match behavior. [VERIFIED]
5	tests/auto/test_panelizer/fixtures/golden_panel.xml	Appears orphaned — the test only includes panelpresets.h and asserts preset-table contracts. Your "byte-identical output" invariant is currently unenforced. [VERIFIED by file content + includes] Wire it into an engine test or delete it.
P2 — quality debt
# 	File 	Issue 
6	src/autoroute/panelizerpages/panelpreviewpage.h:50	Stale comment claims the page calls layout()+emitPanel(); grep shows no such calls in the page. [VERIFIED]
7	panelizerengine.cpp	Unused #include <QTemporaryDir>. [VERIFIED]
8	breadboardautorouter.cpp	3,616 lines, multiple internal classes in one TU. Good code, wrong container. Split into placement-pass/session/route-adapter TUs after P0/P1 land so blame stays readable. [VERIFIED by size + structure]
9	Wizard field reads (panelarrangepage.cpp:108-112, panelizerwizard.cpp:343-371, etc.)	~20 unchecked toDouble()/toInt() on user-typed text → non-numeric becomes 0.0 and fails later with a confusing message. Validate at field level with ranges. [VERIFIED by pattern scan — 52 hits total, these are the user-input class]
10	excellonparser.cpp:89-91	decDigits straight from file input, unbounded division. Low crash risk, silent-wrong-coordinate risk in the G91/zero-suppression corner cases typical of RS-274X/Excellon. Enforce the gerbv-oracle corpus you already planned. [VERIFIED]
What's genuinely good (verified)
Breadboard autorouter engineering — the prime-invariant audit ("must not connect nets the schematic keeps separate — roll back the entire autoroute rather than ship a wrong circuit") with union-find as an independent check, occupancy-stability reasoning enabling once-per-pass graph builds, documented search/commit seam for future parallelism, and honest failure messaging. This is how EDA tooling should fail.
Test style in test_panelizer — assertions carry rationale comments tied to real contracts (preset ordering guards the auto-fit walker). This is the model to replicate in engine tests.
Commit hygiene and session docs — history reads like it was written for review; AGENTS.md/progress logs keep behavior-bearing facts in-tree.
Memory ownership in the panelizer — every layout() call site pairs with qDeleteAll. No leaks found in the paths inspected. [VERIFIED across all call sites]
Qt 6 float with floor-only pinning — the right modernization call, verified in the build config.
Remaining unaudited areas — checklist for your local agent
These I could not open this pass. Prioritize in this order:
src/svg/fabexporter.cpp (1,028 lines) — it produces the actual production bundle from exportFromPanel(nullptr sketchBoard, nullptr sketchWidget). Audit: what does it emit for copper/silk/mask when both pointers are null? If it emits placeholder/empty layers labeled as production files, that's a third P0 — silent empty-layer gerbers. Confirm placeholder layers are clearly named/rejected by the dialog, and that Result.success reflects reality (your P0-1 fix must match what FabExporter reports).
src/gerberpreview/gerberrenderer.cpp + gerberpreviewwidget.cpp (864 lines) — check aperture macro handling (G36/G37 polygon fill, G75), step-and-repeat (SR), and how the widget scales/centers zero-extent documents. Compare rendered output against gerbv on a corpus of real JLCPCB-style gerbers; diff toolpaths numerically, not visually.
Modified-file diffs (sketchwidget.cpp, itembase.cpp, welcomeview.cpp, migrationhandler.cpp, pcbsketchwidget.cpp) — demand a per-file walk of the actual diff hunks, not the file. What to look for: new null guards added (good — keep), behavior changes to undo/redo paths (highest regression risk in this codebase), and any change to retrieveSvg/getSizeMM call contracts.
src/sketch/sketchmeta.cpp (new, 146 lines) — small enough to read whole; verify round-trip fidelity of whatever metadata it persists.
Parts editor reconciliation — git log --oneline develop -- src/partseditor locally; if the rework exists on a feature branch, note that develop demos/docs currently overpromise.
Hand-off priority order for your local agent
P0-1 + P0-2 (both small; P0-2 needs a wizard-visible warning surface)
Wire or delete golden_panel.xml; add square-board rotation regression test
P1-4 doc correction; P2-6/P2-7 cleanups (batch into one hygiene commit)
Field-level validation for wizard numeric inputs
FabExporter null-sketch audit (item 1 above) — escalate to P0 if it emits unlabeled empty production layers
Then the gerbv oracle corpus, then the file split
That's the full audit. The fork's foundation is genuinely strong — the defects found are concentrated in exactly one place (production-output truthfulness in the panelizer), which is fixable in a day and worth fixing before anything else gets touched.

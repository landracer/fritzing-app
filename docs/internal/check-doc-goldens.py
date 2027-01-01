#!/usr/bin/env python3
"""Check that golden-test names cited in the docs actually exist in the code.

Why this exists: an external reviewer's most useful finding was that our docs described
parts-editor work as landed when the branch they were reading did not contain it, and while
answering that review we found AGENTS.md citing a golden (`save_roundTripsThroughDisk`) that
does not exist under any name. A doc that names a test is making a capability claim; the claim
is only worth as much as the test.

Golden names in this repo follow `verb_camelCase` (`place_clickWritesPinAndAnchorWherePointed`).
The probe collects every backticked token of that shape from the docs and reports the ones no
`void NAME()` defines.

Reading the output -- NOT every hit is a defect:

  * Present-tense claims ("Save is golden-tested by `x`") that name a missing test are real
    bugs. Fix the sentence or write the test.
  * Historical sections legitimately name tests of the deleted self-paint stack (`plan_*`,
    `geom_*` on PEItemPlan/PEPrimGeom/PESelfPaintItem). Those files are gone; the renames are
    recorded in docs/design/pe-engine-rewrite.md ("Golden names drift"). Grep for the
    BEHAVIOUR before calling any historical name stale.
  * docs/internal/*-progress.md is a dated log. Do not rewrite history in it -- annotate.

Usage:  python3 docs/internal/check-doc-goldens.py [doc ...]
Exit code is 1 when any cited name is missing, so it can gate CI once the hits are triaged.
"""
import glob
import io
import re
import sys

CITED = re.compile(r"`([a-z][a-z0-9]*(?:_[A-Za-z0-9]+)+)`")
DEFINED = re.compile(r"void\s+([A-Za-z_][A-Za-z0-9_]*)\s*\(\s*\)\s*[;{]")
DEFAULT_DOCS = [
    "AGENTS.md",
    "docs/design/pe-engine-rewrite.md",
    "docs/design/pe-performance-guardrails.md",
    "docs/internal/pe-qa-checklist.md",
    # Added 2026-12-31: these two cite golden names in the present tense ("pinned by X"), which is
    # exactly the shape of claim this probe exists to keep honest. A doc that names a test nobody
    # wrote is the reason the probe was built, so new present-tense docs join the list.
    "docs/internal/upstream-sweep-2026-12.md",
    "docs/internal/accessibility-4350-assessment.md",
    # Added 2026-12-31 (second pass). multilayer-pcb.md is a PLAN: it deliberately writes planned golden
    # names WITHOUT backticks, so anything backticked in it claims to exist today -- scanning it is what
    # keeps that convention true. The other two cite real goldens in the present tense.
    "docs/design/multilayer-pcb.md",
    "docs/internal/upstream-giveback.md",
    "docs/internal/outreach/ken-4350.md",
    # Added 2026-12-31 (third pass): the two plan docs from the layers/PE deep-dive session. Both are
    # plans, so they cite goldens only in the past/present tense for things that exist -- which is
    # exactly what the probe checks.
    "docs/design/pe-capability-audit.md",
    "docs/panelizer.md",
]


def defined_names():
    names = set()
    for pattern in ("tests/auto/*/*.cpp", "src/**/*.cpp", "tools/*/*.cpp"):
        for path in glob.glob(pattern, recursive=True):
            src = io.open(path, encoding="utf-8", errors="replace").read()
            names.update(DEFINED.findall(src))
    return names


def looks_like_a_golden(name):
    """verb_camelCase: an underscore AND an uppercase letter after it.

    Keeps settings keys (partsEditorShowRulers), paths, and member names (m_statusBar) out of
    the report -- none of those are capability claims about a test.
    """
    if "_" not in name or not re.search(r"[A-Z]", name):
        return False
    if name.startswith(("m_", "s_", "k_")):
        return False
    return bool(re.match(r"^[a-z][a-z0-9]*(_[a-z0-9]+)*(_[A-Za-z0-9]*)$", name))


# A document may declare a whole region frozen history; AGENTS.md does, above the self-paint
# paragraphs. Citations inside such a region name tests of the deleted stack on purpose -- the
# banner says so and docs/design/pe-engine-rewrite.md carries the rename map.
HISTORICAL_REGION = ("docs below are **historical**", "frozen legacy context")

# Tokens that look like goldens but are placeholders or QtTest plumbing, never capability claims.
SKIP = {"verb_camelCase", "newSlotName", "initTestCase", "cleanupTestCase", "initTestCase", "test_name"}


def historical_region(lines):
    """(start, end) of the block a document declares to be frozen history.

    AGENTS.md marks the self-paint era "historical" above section 1b and the legacy paragraphs run
    through section 1; the live sections (2 onward) are NOT exempt, so a new false claim there is
    still caught. Bounding the region is what keeps the tool useful as history grows.
    """
    start = len(lines)
    for i, line in enumerate(lines):
        if any(m in line for m in HISTORICAL_REGION):
            start = i
            break
    for j in range(start, len(lines)):
        if lines[j].startswith("## 2."):
            return start, j
    return start, len(lines)


def annotated(lines, idx):


    """True when this citation is already marked as historical or retracted.

    The probe cannot tell "this test exists" from "this test does not exist" by name alone, and
    the docs legitimately cite deleted-stack goldens to explain what used to pin a behaviour. A
    nearby marker is how a human records that; without this rule a correction reads as a defect
    and the tool stops being usable as a gate.
    """
    markers = (
        "does not exist", "not defined", "no current test", "never re-pinned", "was deleted",
        "Retracted", "retracted", "Rename map", "rename map", "CORRECTION", "historical",
        "unpinned", "gone with", "deleted with",
    )
    window = " ".join(lines[max(0, idx - 3):idx + 1])
    return any(m in window for m in markers)


def main(argv):
    docs = argv[1:] or DEFAULT_DOCS
    have = defined_names()
    stale = 0
    for doc in docs:
        try:
            text = io.open(doc, encoding="utf-8").read()
        except OSError as exc:
            print("skip %s: %s" % (doc, exc))
            continue
        lines = text.split("\n")
        hist_start, hist_end = historical_region(lines)

        hits = []
        resolved = 0
        marked = 0
        for idx, line in enumerate(lines):
            for name in CITED.findall(line):
                if not looks_like_a_golden(name) or name in SKIP:
                    continue
                if name in have:
                    resolved += 1
                elif hist_start <= idx < hist_end or annotated(lines, idx):

                    marked += 1
                else:
                    hits.append((idx + 1, name))
        if not hits:
            print("%-46s clean (%d resolve, %d annotated as historical/retracted)"
                  % (doc, resolved, marked))
            continue

        print("%s -- %d citation(s) name a test that is not defined:" % (doc, len(hits)))
        for lineno, name in hits:
            print("    %s:%d  %s" % (doc, lineno, name))
        stale += len(hits)
    print("\n%d stale golden citation(s); triage rules are in this file's docstring." % stale)
    return 1 if stale else 0




if __name__ == "__main__":
    sys.exit(main(sys.argv))

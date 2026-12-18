/*******************************************************************

Part of the Fritzing project - http://fritzing.org
Copyright (c) 2026 Fritzing

Fritzing is free software: you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation, either version 3 of the License, or
(at your option) any later version.

Fritzing is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with Fritzing.  If not, see <http://www.gnu.org/licenses/>.

********************************************************************/

#include <QtTest/QtTest>

#include <QRegularExpression>

#include <limits>

#include "autoroute/panelpresets.h"
#include "autoroute/panelizerengine.h"

namespace {

constexpr double kMmToIn = 1.0 / 25.4;

PanelizerEngine::SourceBoard makeSource(double wMm, double hMm, int copies = 1,
                                        bool allowRotate90 = true)
{
    PanelizerEngine::SourceBoard sb;
    // layout() never opens the file — it lays out the geometry it is given.
    sb.fzzPath         = QStringLiteral("board_%1x%2.fzz").arg(wMm).arg(hMm);
    sb.copies          = copies;
    sb.allowRotate90   = allowRotate90;
    sb.boardSizeInches = QSizeF(wMm * kMmToIn, hMm * kMmToIn);
    return sb;
}

PanelizerEngine::PanelSpec makeSpec(double wMm, double hMm,
                                    double borderMm = 5.0, double gutterMm = 2.0)
{
    PanelizerEngine::PanelSpec spec;
    spec.panelSizeInches = QSizeF(wMm * kMmToIn, hMm * kMmToIn);
    spec.borderInches    = borderMm * kMmToIn;
    spec.gutterInches    = gutterMm * kMmToIn;
    return spec;
}

// Two boards side by side inside a 100 x 60 mm panel, the left one flush
// with the right rail so exactly ONE interior gutter exists:
//   board A: (5,5)  40 x 50  -> right edge  45 mm
//   board B: (50,5) 45 x 50  -> right edge  95 mm == rail, so no rail cut
// The gutter midline is therefore 45 + gutter/2 = 46 mm.
struct TwoBoardPanel {
    QList<PanelizerEngine::PlacedBoard*> items;
    PanelizerEngine::PanelSpec spec = makeSpec(100.0, 60.0);
    double gutterMidMm = 46.0;

    ~TwoBoardPanel() { qDeleteAll(items); }

    void build() {
        PanelizerEngine::PlacedBoard * a = new PanelizerEngine::PlacedBoard();
        a->positionInches = QPointF(5 * kMmToIn, 5 * kMmToIn);
        a->source.boardSizeInches = QSizeF(40 * kMmToIn, 50 * kMmToIn);
        PanelizerEngine::PlacedBoard * b = new PanelizerEngine::PlacedBoard();
        b->positionInches = QPointF(50 * kMmToIn, 5 * kMmToIn);
        b->source.boardSizeInches = QSizeF(45 * kMmToIn, 50 * kMmToIn);
        items << a << b;
    }
};

QString fmtInchToPx(double mm)
{
    // Separators render at the Fritzing 1000 px/inch SVG resolution.
    return QString::number(mm * kMmToIn * 1000.0, 'f', 2);
}

} // anonymous namespace

class TestPanelizer : public QObject
{
    Q_OBJECT

private slots:
    // The preset table is the single source of truth shared by the
    // panel-size page and the auto-fit walker, so its invariants are
    // what actually keep panelization correct. These assert them.

    void presetListIsPopulated() {
        QVERIFY(!PanelPresets::list().isEmpty());
    }

    void presetsHavePositiveDimsAndLabels() {
        const QVector<PanelPresets::Preset> presets = PanelPresets::list();
        for (const PanelPresets::Preset & p : presets) {
            QVERIFY2(p.widthMm  > 0.0, "preset width must be positive");
            QVERIFY2(p.heightMm > 0.0, "preset height must be positive");
            QVERIFY2(!p.label.trimmed().isEmpty(), "preset label must be non-empty");
        }
    }

    void presetsAreSmallestAreaFirst() {
        // The auto-fit walker stops at the first preset that fits, so the
        // list MUST be non-decreasing by area or it would pick an
        // oversized panel. This guards that contract.
        const QVector<PanelPresets::Preset> presets = PanelPresets::list();
        double previousArea = -1.0;
        for (const PanelPresets::Preset & p : presets) {
            const double area = p.widthMm * p.heightMm;
            QVERIFY2(area >= previousArea, "presets must be ordered smallest-area first");
            previousArea = area;
        }
    }

    void autoFitPicksSmallestFittingPreset() {
        // This does NOT re-implement the wizard's walker (an earlier copy of
        // that loop tested nothing but itself). What the walker depends on is
        // a property of the DATA: because it takes the FIRST preset that
        // fits, "first fitting" must also be "smallest area fitting", or the
        // walker silently over-sizes every panel. Assert that property over
        // the whole table.
        const QVector<PanelPresets::Preset> presets = PanelPresets::list();
        QVERIFY(!presets.isEmpty());

        const double sizes[] = { 5.0, 17.0, 40.0, 62.0, 100.0, 137.0 };
        for (const double w : sizes) {
            for (const double h : sizes) {
                const PanelPresets::Preset * firstFitting = nullptr;
                const PanelPresets::Preset * smallest = nullptr;
                double smallestArea = std::numeric_limits<double>::max();
                for (const PanelPresets::Preset & p : presets) {
                    if (p.widthMm >= w && p.heightMm >= h) {
                        if (!firstFitting) firstFitting = &p;
                        if (p.widthMm * p.heightMm < smallestArea) {
                            smallestArea = p.widthMm * p.heightMm;
                            smallest = &p;
                        }
                    }
                }
                if (!firstFitting) continue;   // larger than the whole table
                QVERIFY2(smallest != nullptr, "first fitting without a smallest");
                QVERIFY2(firstFitting->widthMm * firstFitting->heightMm <= smallestArea + 1e-9,
                         qPrintable(QStringLiteral("first fitting preset is not the smallest "
                                                   "fitting one for a %1 x %2 mm board")
                                    .arg(w).arg(h)));
            }
        }
    }

    // ==================================================================
    // PanelizerEngine::layout — the maths a wrong panel is made of.
    // These link the pure engine TU (panelizerengine.cpp + the bin
    // packer); the emitting half is app-spine and is not linkable here.
    // ==================================================================

    void layoutPlacesEveryBoardInsideTheUsablePanel() {
        const QList<PanelizerEngine::SourceBoard> sources = { makeSource(40.0, 30.0, 4) };
        const PanelizerEngine::PanelSpec spec = makeSpec(100.0, 100.0);

        QList<PanelizerEngine::PlacedBoard*> placed;
        QString err;
        const bool ok = PanelizerEngine::layout(sources, spec, placed, &err);
        QVERIFY2(ok, qPrintable(QStringLiteral("layout failed: %1").arg(err)));
        QCOMPARE(placed.size(), 4);

        const QRectF usable(spec.borderInches, spec.borderInches,
                            spec.panelSizeInches.width()  - 2 * spec.borderInches,
                            spec.panelSizeInches.height() - 2 * spec.borderInches);
        for (const PanelizerEngine::PlacedBoard * pb : placed) {
            const QRectF r = rectOf(pb);
            QVERIFY2(usable.contains(r.topLeft()),
                     qPrintable(QStringLiteral("board escapes the rail at %1,%2")
                                .arg(r.x()).arg(r.y())));
            QVERIFY2(usable.contains(r.bottomRight()),
                     qPrintable(QStringLiteral("board escapes the rail at %1,%2")
                                .arg(r.right()).arg(r.bottom())));
        }

        // The packer inflates every candidate by the gutter, so no two
        // boards may share area.
        for (int i = 0; i < placed.size(); ++i) {
            for (int j = i + 1; j < placed.size(); ++j) {
                const QRectF both = rectOf(placed[i]).intersected(rectOf(placed[j]));
                QVERIFY2(both.width() <= 1e-9 || both.height() <= 1e-9,
                         qPrintable(QStringLiteral("boards %1 and %2 overlap by %3 x %4")
                                    .arg(i).arg(j).arg(both.width()).arg(both.height())));
            }
        }
        qDeleteAll(placed);
    }

    void layoutFailsWhenABoardDoesNotFit() {
        // 120 mm wide against a 90 mm usable width.
        const QList<PanelizerEngine::SourceBoard> sources = { makeSource(120.0, 10.0) };
        const PanelizerEngine::PanelSpec spec = makeSpec(100.0, 100.0);

        QList<PanelizerEngine::PlacedBoard*> placed;
        QString err;
        QVERIFY(!PanelizerEngine::layout(sources, spec, placed, &err));
        QVERIFY2(err.contains(QStringLiteral("Failed to place")),
                 qPrintable(QStringLiteral("unhelpful error: %1").arg(err)));
        QVERIFY2(placed.isEmpty(), "a failed layout must not hand back partial placements");
        qDeleteAll(placed);
    }

    void layoutRefusesABoardItCannotMeasure() {
        // The guard that replaced the silent 3.94 x 3.94 in default. An
        // unmeasured board used to lay out a plausible, wrong-size panel;
        // it must now be a loud failure.
        PanelizerEngine::SourceBoard sb = makeSource(40.0, 30.0);
        sb.boardSizeInches = QSizeF();          // unknown, exactly as SourceBoard documents
        const PanelizerEngine::PanelSpec spec = makeSpec(100.0, 100.0);

        QList<PanelizerEngine::PlacedBoard*> placed;
        QString err;
        QVERIFY(!PanelizerEngine::layout({ sb }, spec, placed, &err));
        QVERIFY2(err.contains(QStringLiteral("size")),
                 qPrintable(QStringLiteral("the error must say WHY: %1").arg(err)));
        QVERIFY(placed.isEmpty());
        qDeleteAll(placed);
    }

    void layoutRotatesOnlyWhenTheSourceAllowsIt() {
        // A 40 x 15 mm board in a 40 x 70 mm panel with 5 mm rails leaves a
        // 30 x 60 mm usable area: it fits ONLY turned sideways.
        const PanelizerEngine::PanelSpec spec = makeSpec(40.0, 70.0);

        {   // rotation allowed -> placed, and reported as rotated
            QList<PanelizerEngine::PlacedBoard*> placed;
            QString err;
            const bool ok = PanelizerEngine::layout({ makeSource(40.0, 15.0, 1, true) },
                                                    spec, placed, &err);
            QVERIFY2(ok, qPrintable(QStringLiteral("rotation-allowed case failed: %1").arg(err)));
            QCOMPARE(placed.size(), 1);
            QVERIFY2(placed.first()->rotated90,
                     "a board that only fits sideways must come back flagged rotated");
            qDeleteAll(placed);
        }

        {   // rotation forbidden -> FAIL rather than be turned. The packer
            // used to rotate anyway and leave the caller to reject a layout
            // whose free rectangles had already been cut.
            QList<PanelizerEngine::PlacedBoard*> placed;
            QString err;
            QVERIFY(!PanelizerEngine::layout({ makeSource(40.0, 15.0, 1, false) },
                                             spec, placed, &err));
            QVERIFY2(!err.isEmpty(), "refusing to rotate must still say why");
            QVERIFY(placed.isEmpty());
            qDeleteAll(placed);
        }

        {   // fits upright -> never turned, even when it may be
            QList<PanelizerEngine::PlacedBoard*> placed;
            QString err;
            const bool ok = PanelizerEngine::layout({ makeSource(40.0, 15.0, 1, false) },
                                                    makeSpec(60.0, 60.0), placed, &err);
            QVERIFY2(ok, qPrintable(QStringLiteral("upright case failed: %1").arg(err)));
            QCOMPARE(placed.size(), 1);
            QVERIFY2(!placed.first()->rotated90, "a board that fits upright must not be rotated");
            qDeleteAll(placed);
        }
    }

    void layoutReportsSquareBoardsUnrotated() {
        // Rotating a square changes the artwork but not the footprint, so a
        // packer tie-break must never surface as a rotated instance.
        QList<PanelizerEngine::PlacedBoard*> placed;
        QString err;
        const bool ok = PanelizerEngine::layout({ makeSource(30.0, 30.0, 4) },
                                                makeSpec(80.0, 80.0), placed, &err);
        QVERIFY2(ok, qPrintable(QStringLiteral("square layout failed: %1").arg(err)));
        QCOMPARE(placed.size(), 4);
        for (const PanelizerEngine::PlacedBoard * pb : placed) {
            QVERIFY2(!pb->rotated90, "a square instance must be reported unrotated");
        }
        qDeleteAll(placed);
    }

    // ==================================================================
    // Separation geometry — what the fab actually cuts.
    // ==================================================================

    void separationNoneEmitsNothing() {
        TwoBoardPanel two; two.build();
        PanelizerEngine::SeparationSpec sep;
        sep.kind = PanelizerEngine::Separation::None;
        QVERIFY(PanelizerEngine::separationSvg(two.items, two.spec, sep).isEmpty());
    }

    void separationVcutCutsTheGutterMidlineOnce() {
        TwoBoardPanel two; two.build();
        PanelizerEngine::SeparationSpec sep;
        sep.kind = PanelizerEngine::Separation::VCut;

        const QString svg = PanelizerEngine::separationSvg(two.items, two.spec, sep);
        QVERIFY2(svg.contains(QStringLiteral("<g id=\"edge_cuts\"")),
                 "V-cuts must land on edge_cuts so they reach Edge_Cuts.gbr");
        QCOMPARE(svg.count(QStringLiteral("<line ")), 1);
        const QString px = fmtInchToPx(two.gutterMidMm);
        QVERIFY2(svg.contains(QStringLiteral("<line x1=\"%1\" y1=\"0\" x2=\"%1\"").arg(px)),
                 qPrintable(QStringLiteral("expected one V-cut on the gutter midline %1 px, got:\n%2")
                            .arg(px, svg)));
    }

    void separationStaysInsideTheFrame() {
        // Fab preflight flags geometry outside the board outline, so no
        // emitted coordinate may be negative or run past the panel extent.
        TwoBoardPanel two; two.build();
        PanelizerEngine::SeparationSpec sep;
        sep.kind = PanelizerEngine::Separation::VCut;
        const QString svg = PanelizerEngine::separationSvg(two.items, two.spec, sep);

        const QRegularExpression coord(QStringLiteral("(x1|x2|y1|y2)=\"([-0-9.]+)\""));
        const double extentX = two.spec.panelSizeInches.width()  * 1000.0;
        const double extentY = two.spec.panelSizeInches.height() * 1000.0;
        int seen = 0;
        auto it = coord.globalMatch(svg);
        while (it.hasNext()) {
            const auto m = it.next();
            const bool isY = m.captured(1).startsWith(QLatin1Char('y'));
            const double v = m.captured(2).toDouble();
            QVERIFY2(v >= -0.001, "separation geometry must not go negative");
            // Checked per axis: comparing every coordinate against the
            // larger extent would let a runaway y pass unnoticed.
            QVERIFY2(v <= (isY ? extentY : extentX) + 0.001,
                     qPrintable(QStringLiteral("%1=%2 px is outside the %3 px %4 extent")
                                .arg(m.captured(1)).arg(v)
                                .arg(isY ? extentY : extentX).arg(isY ? "vertical" : "horizontal")));
            ++seen;
        }
        QVERIFY2(seen >= 4, "no coordinates matched — the probe regex no longer fits the output");
    }

    void separationMouseBitesEmitTabsAndHoles() {
        TwoBoardPanel two; two.build();
        PanelizerEngine::SeparationSpec sep;
        sep.kind        = PanelizerEngine::Separation::MouseBites;
        sep.holesPerTab = 3;
        const QString svg = PanelizerEngine::separationSvg(two.items, two.spec, sep);

        // One gutter -> four slot segments (two slots, split by the tab
        // window) and exactly holesPerTab perforations on the centreline.
        QCOMPARE(svg.count(QStringLiteral("<line ")), 4);
        QCOMPARE(svg.count(QStringLiteral("<circle ")), 3);
        QVERIFY2(svg.contains(QStringLiteral("<g id=\"drill\"")),
                 "mouse-bite holes must land on the drill group, not on edge_cuts");
        QVERIFY2(svg.contains(QStringLiteral("<circle cx=\"%1\"").arg(fmtInchToPx(two.gutterMidMm))),
                 "holes must be centred on the gutter midline");
    }

    void separationOutputIsIndependentOfBoardOrder() {
        // The gutter lists are gathered by walking the placed boards and are
        // only meaningful once sorted. Emit them in walk order and the same
        // physical panel produces different bytes depending on the order the
        // packer happened to return — which breaks golden comparison and
        // makes a re-export look like a change.
        const PanelizerEngine::PanelSpec spec = makeSpec(140.0, 40.0);
        PanelizerEngine::SeparationSpec sep;
        sep.kind = PanelizerEngine::Separation::VCut;

        QList<PanelizerEngine::PlacedBoard*> forward, backward;
        // Three boards in a row -> two interior gutters, so ordering shows.
        // The last board sits flush with the right rail so it adds no cut.
        const double xs[3]     = { 5.0, 47.0, 90.0 };
        const double widths[3] = { 40.0, 40.0, 45.0 };
        for (int i = 0; i < 3; ++i) {
            PanelizerEngine::PlacedBoard * pb = new PanelizerEngine::PlacedBoard();
            pb->positionInches = QPointF(xs[i] * kMmToIn, 5 * kMmToIn);
            pb->source.boardSizeInches = QSizeF(widths[i] * kMmToIn, 30 * kMmToIn);
            forward << pb;
        }
        for (int i = 2; i >= 0; --i) backward << forward[i];   // shared, not copied

        const QString a = PanelizerEngine::separationSvg(forward, spec, sep);
        const QString b = PanelizerEngine::separationSvg(backward, spec, sep);
        QCOMPARE(a.count(QStringLiteral("<line ")), 2);   // two interior gutters
        QCOMPARE(a, b);
        qDeleteAll(forward);   // backward aliases the same pointers
    }

private:
    static QRectF rectOf(const PanelizerEngine::PlacedBoard * pb)
    {
        QSizeF s = pb->source.boardSizeInches;
        if (pb->rotated90) s = QSizeF(s.height(), s.width());
        return QRectF(pb->positionInches, s);
    }
};

QTEST_MAIN(TestPanelizer)
#include "test_panelizer.moc"

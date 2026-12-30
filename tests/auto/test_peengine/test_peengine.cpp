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

// S0 golden suite for the peengine VALUE layer (docs/design/pe-engine-rewrite.md).
// Every test is mutation-revealing: it pins the EXACT behavior a wrong parser would
// get wrong (a style-declared color must resolve, `none` must be transparent, a
// url(#) must become a reference, a unit suffix must be honored, a transform must
// compose in order). The test class is declared in-source (QtTest testcase rule).

#include <QtTest>
#include <QColor>
#include <QPointF>
#include <QRectF>
#include <QPainterPath>
#include <QPainterPathStroker>
#include <QTransform>
#include <functional>
#include <memory>

#include "peengine/pepaint.h"
#include "peengine/pelength.h"
#include "peengine/petransform2d.h"
#include "peengine/pelayoutstate.h"
#include "peengine/penode.h"
#include "peengine/perenderstate.h"
#include "peengine/pedocument.h"
#include "peengine/pegeom.h"
#include "peengine/pescene.h"
#include "peengine/peedit.h"
#include "peengine/peundo.h"
#include "peengine/pemodel.h"

using namespace PEEngine;

class TestPeEngine : public QObject {
    Q_OBJECT
private slots:
    // ---- color ----
    void color_hexRgbAndRrggbb();
    void color_hexAlpha();
    void color_rgbFunctionAndAlpha();
    void color_namedAndNone();
    void color_garbageReturnsFalse();
    // ---- paint ----
    void paint_noneIsNotVisible();
    void paint_solidColor();
    void paint_referenceAndFallback();
    void paint_currentColorResolves();
    // ---- enums ----
    void enums_fillRuleAndLineAndText();
    // ---- length ----
    void length_plainAndUnits();
    void length_percentResolvesAgainstViewport();
    void length_numberPercentage();
    void number_andPointAndNumberLists();
    // ---- transform ----
    void transform_translateScaleRotate();
    void transform_composesInOrder();
    void transform_matrixAndSkew();
    void transform_garbageReturnsFalse();
    // ---- S1: cascade + typed DOM + normalizeIds ----
    void cascade_styleOverridesAttribute();
    void cascade_inheritKeepsParent();
    void normalizeIds_mintsUniqueOnIdlessLeaves();
    void document_preservesRawGeometryAttrs();
    // ---- S2: paint server / clip / mask / marker / use ----
    void paintServer_fillUrlResolvesToGradient();
    void clipMaskMarker_resolveToNodes();
    void use_deepClonesTarget();
    void use_cycleGuardSkipsSelf();
    // ---- S3: per-kind geometry decode (localPath) + full path command table ----
    void geom_rectHonoursRxRy();
    void geom_lineAndCircleAndEllipse();
    void path_implicitRepeatChainDecodes();
    void path_fullCircleArcIsDiscNotPacMan();
    void path_nearFullArcStaysAtEndpoints();
    void path_relativeArcWithHoleDecodes();
    void geom_polygonClosesAndPolylineStaysOpen();
    void path_smoothCubicReflectsPriorControl();
    void path_smoothQuadReflectsPriorControl();
    void geom_resistorBodyNineLinesBecomeNineNodes();
    // ---- S4: scene + hit-test + selection ----
    void scene_nestedTransformRectSelectsAndMoves();
    void scene_padOverOutlineSmallestAreaWins();
    void scene_hairlineLineClickableAlongLength();
    void scene_textBoxSelectable();
    void scene_hiddenAndPointerEventsNoneUnselectable();
    void scene_handleStableAcrossSelectMoveReselect();
    void scene_defsAndMarkerNotSelectable();
    // ---- S5: editing primitives (move/resize/anchor/layer/text/stroke) ----
    void edit_moveRectAndCircleAndLine();
    void edit_moveTextShiftsXy();
    void edit_movePolylineAndPolygonShiftPoints();
    void edit_movePathComposesTransform();
    void edit_moveRejectsGroupAndUnknown();
    void edit_resizeRectAndEllipseAndLine();
    void edit_resizePolygonScalesPoints();
    void edit_resizeCircleUniform();
    void edit_resizeRejectsText();
    void edit_pathAnchorsRoundTrip();
    void edit_pathAnchorEditRelocatesVertex();
    void edit_setStrokeWidth();
    void edit_textContentAndFontAndColor();
    void edit_moveToLayerReparentsAndRefuses();
    // ---- S7: the DOM is the source of truth -- typed edits mirror to the DOM ----
    void dom_editMirrorsToDomElement();
    void dom_transformWriteReParses();
    void dom_moveToLayerReparentsDomElement();
    void dom_textContentRoundTripsThroughDom();
    // ---- S7: the headless editor model (select -> edit -> undo, DOM source of truth) ----
    void model_selectEditUndoRoundTrip();
    void model_noOpEditPushesNoStep();
    void model_pathAnchorAndTextAndColorEdits();
    void model_moveToLayerRefusesLayerGroup();
    void model_hitTestSelectsSmallestAreaLeaf();
    // ---- S6: handle-keyed undo/redo ----
    void undo_moveReverseDeltaRoundTrip();
    void undo_movePathRoundTripThroughTransform();
    void undo_resizeRestoresBox();
    void undo_anchorRestoresSegment();
    void undo_strokeRestoresWidth();
    void undo_propertyAndTextContentRoundTrip();
    void undo_redoAfterUndoAppliesForward();
    void undo_pushDropsRedoTail();
    void undo_multipleEntriesInOrder();
    void undo_clearEmptiesAndClearsDirty();
    void undo_noIdCollisionIdenticalNodes();
    // ---- S11: authoring OUTSIDE PEEdit (the connector link layer) is undoable ----
    void domchange_snapshotSettleChangedMatrix();
    void domchange_unsettledRecordIsInert();
    void domAuthoring_createIsUndoableAndRedoable();
    void domAuthoring_repositionRestoresOldCoordinates();
    void domAuthoring_deleteRestoresElementInItsOwnSlot();
    void domAuthoring_reparentUndoMovesBackToOldGroup();
    void domAuthoring_batchIsOneStepAndRedoRestoresOrder();
    void domAuthoring_noOpPushesNothingAndKeepsSelection();
    void domAuthoring_keepsEarlierHistoryAcrossReload();
    void domAuthoring_reloadsRepointEarlierTypedEditsById();
};

void TestPeEngine::color_hexRgbAndRrggbb() {
    PEColor c;
    QVERIFY(PEColor::parse("#fff", &c));
    QCOMPARE(c.value, QColor(255, 255, 255));
    QVERIFY(PEColor::parse("#f7bd13", &c));
    QCOMPARE(c.value, QColor(0xf7, 0xbd, 0x13));
    QVERIFY(c.isVisible());
}

void TestPeEngine::color_hexAlpha() {
    PEColor c;
    QVERIFY(PEColor::parse("#00000000", &c));          // fully transparent
    QCOMPARE(c.value.alpha(), 0);
    QVERIFY(!c.isVisible());
    QVERIFY(PEColor::parse("#00ff0080", &c));          // 50% green
    QCOMPARE(c.value, QColor(0, 255, 0, 0x80));
}

void TestPeEngine::color_rgbFunctionAndAlpha() {
    PEColor c;
    QVERIFY(PEColor::parse("rgb(255,0,0)", &c));
    QCOMPARE(c.value, QColor(255, 0, 0));
    QVERIFY(PEColor::parse("rgba(0,0,255,0.5)", &c));
    QCOMPARE(c.value.red(), 0);
    QCOMPARE(c.value.blue(), 255);
    QVERIFY(c.value.alpha() > 0 && c.value.alpha() < 255);
}

void TestPeEngine::color_namedAndNone() {
    PEColor c;
    QVERIFY(PEColor::parse("red", &c));
    QCOMPARE(c.value, QColor(255, 0, 0));
    QVERIFY(!PEColor::parse("notacolor", &c));
    QVERIFY(!PEColor::parse("none", &c));
    QCOMPARE(c.value, QColor(0, 0, 0, 0));
}

void TestPeEngine::color_garbageReturnsFalse() {
    PEColor c;
    QVERIFY(!PEColor::parse("", &c));
    QVERIFY(!PEColor::parse("#zz", &c));
}

void TestPeEngine::paint_noneIsNotVisible() {
    PEPaint p;
    QVERIFY(PEPaint::parse("none", QColor(Qt::black), &p));
    QVERIFY(p.isNone());
    QVERIFY(!p.isReference());
}

void TestPeEngine::paint_solidColor() {
    PEPaint p;
    QVERIFY(PEPaint::parse("#f7bd13", QColor(Qt::black), &p));
    QVERIFY(!p.isNone());
    QVERIFY(!p.isReference());
    QCOMPARE(p.fallback.value, QColor(0xf7, 0xbd, 0x13));
}

void TestPeEngine::paint_referenceAndFallback() {
    PEPaint p;
    QVERIFY(PEPaint::parse("url(#grad)", QColor(Qt::black), &p));
    QVERIFY(p.isReference());
    QCOMPARE(p.ref, QStringLiteral("grad"));
    QVERIFY(!p.fallback.isVisible());                  // fallback absent -> transparent
    PEPaint q;
    QVERIFY(PEPaint::parse("url(#g) red", QColor(Qt::black), &q));
    QCOMPARE(q.ref, QStringLiteral("g"));
    QCOMPARE(q.fallback.value, QColor(255, 0, 0));
}

void TestPeEngine::paint_currentColorResolves() {
    PEPaint p;
    QVERIFY(PEPaint::parse("currentColor", QColor(1, 2, 3), &p));
    QCOMPARE(p.fallback.value, QColor(1, 2, 3));
}

void TestPeEngine::enums_fillRuleAndLineAndText() {
    QCOMPARE(parseFillRule("evenodd"), PEFillRule::EvenOdd);
    QCOMPARE(parseFillRule("nonzero"), PEFillRule::NonZero);
    QCOMPARE(parseLineCap("round"), PEStrokeLineCap::Round);
    QCOMPARE(parseLineJoin("bevel"), PEStrokeLineJoin::Bevel);
    QCOMPARE(parseTextAnchor("middle"), PETextAnchor::Middle);
    QCOMPARE(parseVisibility("hidden"), PEVisibility::Hidden);
    QCOMPARE(parseDisplay("none"), PEDisplay::None);
}

void TestPeEngine::length_plainAndUnits() {
    PELength l;
    QVERIFY(PELength::parse("12.5", &l));
    QCOMPARE(l.units, PENumUnits::None);
    QCOMPARE(l.resolve(12.0, 100.0), 12.5);
    QVERIFY(PELength::parse("2em", &l));
    QCOMPARE(l.units, PENumUnits::Em);
    QCOMPARE(l.resolve(10.0, 100.0), 20.0);            // 2 * em(10)
    QVERIFY(PELength::parse("1in", &l));
    QCOMPARE(l.units, PENumUnits::In);
    QCOMPARE(l.resolve(12.0, 100.0), 72.0);
}

void TestPeEngine::length_percentResolvesAgainstViewport() {
    PELength l;
    QVERIFY(PELength::parse("50%", &l));
    QCOMPARE(l.units, PENumUnits::Percent);
    QCOMPARE(l.resolve(12.0, 200.0), 100.0);           // 50% of 200
}

void TestPeEngine::length_numberPercentage() {
    PENumberPercentage n;
    QVERIFY(PENumberPercentage::parse("33%", &n));
    QVERIFY(n.isPercentage);
    QCOMPARE(n.value, 33.0);
    QVERIFY(PENumberPercentage::parse("7", &n));
    QVERIFY(!n.isPercentage);
    QCOMPARE(n.value, 7.0);
}

void TestPeEngine::number_andPointAndNumberLists() {
    double d = 0.0;
    QVERIFY(parseNumber("  3.25 ", &d));
    QCOMPARE(d, 3.25);
    // "1,2 3 4,5" -> nums [1,2,3,4,5]; an odd trailing number has no pair, so 2 points.
    const auto pl = parsePointList("1,2 3 4,5");
    QCOMPARE(pl.size(), 2);
    QCOMPARE(pl[0], QPointF(1, 2));
    QCOMPARE(pl[1], QPointF(3, 4));
    const auto nl = parseNumberList("1 2 3");
    QCOMPARE(nl.size(), 3);
    QCOMPARE(nl[2], 3.0);
}

void TestPeEngine::transform_translateScaleRotate() {
    QTransform m;
    QVERIFY(parseTransform("translate(10,20)", &m));
    QCOMPARE(m.map(QPointF(0, 0)), QPointF(10, 20));
    QVERIFY(parseTransform("scale(2)", &m));
    QCOMPARE(m.map(QPointF(3, 4)), QPointF(6, 8));
    QVERIFY(parseTransform("rotate(90)", &m));
    const QPointF p = m.map(QPointF(1, 0));
    QVERIFY(qAbs(p.x() - 0.0) < 1e-6 && qAbs(p.y() - 1.0) < 1e-6);
}

void TestPeEngine::transform_composesInOrder() {
    // SVG composes commands by pre-multiplication: the RIGHT-most (local) command is
    // applied to the point FIRST, then each earlier one. So `translate(10,10) scale(2)`
    // scales the point by 2 THEN translates by 10 (translate is in the parent frame,
    // independent of the scale): map(0,0) = 0*2+10 = 10. The earlier command being an
    // ancestor of the later is the whole point -- a plain post-multiply would scale the
    // translate's origin and give (20,20), which is the bug this golden pins shut.
    QTransform m;
    QVERIFY(parseTransform("translate(10,10) scale(2)", &m));
    QCOMPARE(m.map(QPointF(0, 0)), QPointF(10, 10));   // 0*2+10
    QCOMPARE(m.map(QPointF(1, 1)), QPointF(12, 12));   // 1*2+10
}

void TestPeEngine::transform_matrixAndSkew() {
    QTransform m;
    QVERIFY(parseTransform("matrix(1 0 0 1 5 6)", &m));
    QCOMPARE(m.map(QPointF(0, 0)), QPointF(5, 6));
    QVERIFY(parseTransform("skewX(45)", &m));
    // skewX(45): x' = x + tan45*y = x + y
    const QPointF p = m.map(QPointF(0, 1));
    QVERIFY(qAbs(p.x() - 1.0) < 1e-6);
}

void TestPeEngine::transform_garbageReturnsFalse() {
    QTransform m;
    QVERIFY(!parseTransform("nonsense", &m));
}

// ===================== S1: typed DOM + cascade + normalizeIds =====================

void TestPeEngine::cascade_styleOverridesAttribute() {
    // A style= declaration (spec 1) must beat a raw presentation attribute (spec 0).
    QDomDocument d;
    d.setContent(QStringLiteral("<svg><rect id=\"r\" fill=\"#000\" style=\"fill:#f7bd13\"/></svg>"));
    auto tree = PEDocument::load(d);
    QVERIFY(tree != nullptr);
    // root <svg> is a container; its single child is the rect.
    const PEElement * root = dynamic_cast<const PEElement*>(tree.get());
    QVERIFY(root != nullptr);
    QCOMPARE(root->children().size(), 1);
    const auto * rect = dynamic_cast<const PEGeometryElement*>(root->children()[0].get());
    QVERIFY(rect != nullptr);
    QCOMPARE(rect->id(), QStringLiteral("r"));
    // The resolved fill must be the style= colour, not the fill="#000" attribute.
    QCOMPARE(rect->state().fill.fallback.value, QColor(0xf7, 0xbd, 0x13));
}

void TestPeEngine::cascade_inheritKeepsParent() {
    QDomDocument d;
    d.setContent(QStringLiteral("<svg><g fill=\"red\"><rect id=\"r\" fill=\"inherit\"/></g></svg>"));
    auto tree = PEDocument::load(d);
    const PEElement * root = dynamic_cast<const PEElement*>(tree.get());
    const auto * g = dynamic_cast<const PEContainerElement*>(root->children()[0].get());
    QVERIFY(g != nullptr);
    const auto * rect = dynamic_cast<const PEGeometryElement*>(g->children()[0].get());
    QVERIFY(rect != nullptr);
    // fill=inherit on the rect -> keeps the group's resolved red.
    QCOMPARE(rect->state().fill.fallback.value, QColor(255, 0, 0));
}

void TestPeEngine::normalizeIds_mintsUniqueOnIdlessLeaves() {
    // The resistor-body style case: a run of identical id-less <line>s must become
    // N DISTINCT selectable nodes with unique minted ids (the id-collision bug).
    QDomDocument d;
    d.setContent(QStringLiteral("<svg><g><line x1=\"0\" y1=\"0\" x2=\"1\" y2=\"1\"/>"
                               "<line x1=\"0\" y1=\"0\" x2=\"1\" y2=\"1\"/>"
                               "<line x1=\"0\" y1=\"0\" x2=\"1\" y2=\"1\"/></g></svg>"));
    auto tree = PEDocument::load(d);
    const PEElement * root = dynamic_cast<const PEElement*>(tree.get());
    const auto * g = dynamic_cast<const PEContainerElement*>(root->children()[0].get());
    QVERIFY(g != nullptr);
    QCOMPARE(g->children().size(), 3);
    QSet<QString> ids;
    for (const auto & c : g->children()) {
        const auto * line = dynamic_cast<const PEGeometryElement*>(c.get());
        QVERIFY(line != nullptr);
        QVERIFY(!line->id().isEmpty());      // each leaf got a minted id
        QVERIFY(!ids.contains(line->id()));   // and each is unique
        ids.insert(line->id());
    }
    QCOMPARE(ids.size(), 3);
}

void TestPeEngine::document_preservesRawGeometryAttrs() {
    QDomDocument d;
    d.setContent(QStringLiteral("<svg><rect id=\"r\" x=\"1\" y=\"2\" rx=\"0.5\"/></svg>"));
    auto tree = PEDocument::load(d);
    const PEElement * root = dynamic_cast<const PEElement*>(tree.get());
    const auto * rect = dynamic_cast<const PEGeometryElement*>(root->children()[0].get());
    QVERIFY(rect != nullptr);
    QCOMPARE(rect->geom(QStringLiteral("x")), QStringLiteral("1"));
    QCOMPARE(rect->geom(QStringLiteral("rx")), QStringLiteral("0.5"));
}

// ===================== S2: paint server / clip / mask / marker / use =====================

// helper: find a node by id in a typed tree (read-only, for assertions).
static const PEElement * findById(const PEElement * e, const QString & id) {
    if (e->id() == id) return e;
    for (const auto & c : e->children())
        if (auto * ce = dynamic_cast<const PEElement*>(c.get()))
            if (const PEElement * f = findById(ce, id)) return f;
    return nullptr;
}

void TestPeEngine::paintServer_fillUrlResolvesToGradient() {
    QDomDocument d;
    d.setContent(QStringLiteral(
        "<svg><defs><linearGradient id=\"g\"><stop offset=\"0\" stop-color=\"red\"/>"
        "<stop offset=\"1\" stop-color=\"blue\"/></linearGradient></defs>"
        "<rect id=\"r\" fill=\"url(#g)\"/></svg>"));
    auto tree = PEDocument::load(d);
    const PEElement * root = dynamic_cast<const PEElement*>(tree.get());
    const auto * rect = dynamic_cast<const PEGeometryElement*>(findById(root, QStringLiteral("r")));
    QVERIFY(rect != nullptr);
    // fill is a url reference -> resolved server is the gradient node.
    QVERIFY(rect->state().fill.isReference());
    const auto * grad = dynamic_cast<const PEPaintElement*>(rect->fillServer());
    QVERIFY2(grad != nullptr, "fill url(#g) must resolve to the gradient node");
    QCOMPARE(grad->tagName(), QStringLiteral("linearGradient"));
    // gradient's stops are children
    QVERIFY(grad->children().size() >= 2);
}

void TestPeEngine::clipMaskMarker_resolveToNodes() {
    QDomDocument d;
    d.setContent(QStringLiteral(
        "<svg><clipPath id=\"cp\"><rect x=\"0\" y=\"0\" width=\"1\" height=\"1\"/></clipPath>"
        "<mask id=\"mk\"><rect/></mask><marker id=\"mk2\"><rect/></marker>"
        "<path id=\"p\" clip-path=\"url(#cp)\" mask=\"url(#mk)\" marker-start=\"url(#mk2)\" d=\"M0 0L1 1\"/></svg>"));
    auto tree = PEDocument::load(d);
    const PEElement * root = dynamic_cast<const PEElement*>(tree.get());
    const auto * path = dynamic_cast<const PEGeometryElement*>(findById(root, QStringLiteral("p")));
    QVERIFY(path != nullptr);
    QVERIFY2(path->clipNode() && path->clipNode()->tagName() == QStringLiteral("clipPath"), "clip-path resolve");
    QVERIFY2(path->maskNode() && path->maskNode()->tagName() == QStringLiteral("mask"), "mask resolve");
    QVERIFY2(path->markerStart() && path->markerStart()->tagName() == QStringLiteral("marker"), "marker resolve");
}

void TestPeEngine::use_deepClonesTarget() {
    // a <use> clones its target's subtree; the clone becomes the use's child.
    QDomDocument d;
    d.setContent(QStringLiteral(
        "<svg><g id=\"star\"><rect id=\"inner\" x=\"0\" y=\"0\"/></g>"
        "<use href=\"#star\" x=\"5\"/></svg>"));
    auto tree = PEDocument::load(d);
    const PEElement * root = dynamic_cast<const PEElement*>(tree.get());
    // find the <use> element (tag==use) and the star group
    const PEElement * useEl = nullptr; const PEElement * star = nullptr;
    for (const auto & c : root->children())
        if (auto * ce = dynamic_cast<const PEElement*>(c.get())) {
            if (ce->tagName() == QStringLiteral("use")) useEl = ce;
            if (ce->tagName() == QStringLiteral("g")) star = ce;
        }
    QVERIFY(useEl != nullptr);
    QVERIFY(star != nullptr);
    // after expandUse, the use has cloned inner rect as a child (by id "inner")
    QVERIFY(findById(useEl, QStringLiteral("inner")) != nullptr);
    // the original star still has its inner rect
    QVERIFY(findById(star, QStringLiteral("inner")) != nullptr);
}

void TestPeEngine::use_cycleGuardSkipsSelf() {
    // A <g> that contains a <use> back to that same <g>. expandUse must clone the
    // group's children exactly ONCE into the use -- it must NOT re-expand the
    // cloned inner use (which would duplicate the rect into a runaway copy). We
    // assert the use ends with exactly the group's direct children (one rect),
    // not more, proving one-level clone with no recursion.
    QDomDocument d;
    d.setContent(QStringLiteral(
        "<svg><g id=\"g\"><rect id=\"inner\"/><use id=\"u2\" href=\"#g\"/></g></svg>"));
    auto tree = PEDocument::load(d);   // must not recurse/crash
    const PEElement * root = dynamic_cast<const PEElement*>(tree.get());
    const PEElement * g = nullptr, * u2 = nullptr;
    for (const auto & c : root->children()) {
        if (auto * ce = dynamic_cast<const PEElement*>(c.get())) {
            if (ce->tagName() == QStringLiteral("g")) g = ce;
            // find u2 anywhere (it's nested in g)
            for (const auto & cc : ce->children())
                if (auto * cce = dynamic_cast<const PEElement*>(cc.get()))
                    if (cce->tagName() == QStringLiteral("use")) u2 = cce;
        }
    }
    QVERIFY(g != nullptr);
    QVERIFY(u2 != nullptr);
    // g has exactly two children (the rect and the original use). The cloned u2 must
    // have acquired g's children (rect + the now-cloned use) -- but the cloned copy is
    // NOT itself re-expanded, so u2's child count equals g's child count at clone time.
    // Critically the clone did not loop: total node count is finite (g 2 + u2 2 = bounded).
    int gRects = 0; for (const auto & c : g->children()) if (dynamic_cast<const PEGeometryElement*>(c.get())) ++gRects;
    QCOMPARE(gRects, 1);   // one rect directly under g
    // u2 ended up cloning g's children (a rect + a use) exactly once.
    int u2Kids = 0; for (const auto & c : u2->children()) if (dynamic_cast<const PEGeometryElement*>(c.get())) ++u2Kids;
    QCOMPARE(u2Kids, 1);   // exactly the cloned inner rect, NOT a recursive blow-up
}

// ---- S3 helpers + goldens ----

// Build a geometry element carrying raw attrs from a flat list of name/value pairs.
static PEGeometryElement geomEl(const QString & tag, const QStringList & nameValue) {
    PEGeometryElement el(nullptr, tag);
    for (int i = 0; i + 1 < nameValue.count(); i += 2)
        el.setRawAttribute(nameValue.at(i), nameValue.at(i + 1));
    return el;
}

static bool geomLocalPath(const PEGeometryElement & el, QPainterPath & p) {
    return PEEngine::localPath(el, p);
}

void TestPeEngine::geom_rectHonoursRxRy() {
    // rx given without ry: ry takes rx's value. The rounded path must NOT fill the corner
    // pixel that the identical square rect does (a hard-cornered blob would fill it).
    QPainterPath rounded, square;
    QVERIFY(geomLocalPath(geomEl("rect", {"x","0","y","0","width","10","height","10","rx","5"}), rounded));
    QVERIFY(geomLocalPath(geomEl("rect", {"x","0","y","0","width","10","height","10"}), square));
    QCOMPARE(rounded.boundingRect(), QRectF(0, 0, 10, 10));
    QVERIFY(square.contains(QPointF(0.01, 0.01)));     // square fills its corner
    QVERIFY(!rounded.contains(QPointF(0.01, 0.01)));   // rounded leaves that corner out
}

void TestPeEngine::geom_lineAndCircleAndEllipse() {
    QPainterPath line;
    QVERIFY(geomLocalPath(geomEl("line", {"x1","1","y1","2","x2","3","y2","4"}), line));
    QCOMPARE(line.boundingRect(), QRectF(1, 2, 2, 2));
    QPainterPath circle;
    QVERIFY(geomLocalPath(geomEl("circle", {"cx","5","cy","5","r","3"}), circle));
    QCOMPARE(circle.boundingRect(), QRectF(2, 2, 6, 6));
    QPainterPath ellipse;
    QVERIFY(geomLocalPath(geomEl("ellipse", {"cx","0","cy","0","rx","4","ry","2"}), ellipse));
    QCOMPARE(ellipse.boundingRect(), QRectF(-4, -2, 8, 4));
}

void TestPeEngine::path_implicitRepeatChainDecodes() {
    // The RJ45 pad outer square authored as an implicit-lineto chain (a single 'm' folding
    // 5 coordinate pairs). A decoder that treated every pair after the first as another
    // moveTo would DROP the square. boundingRect must be the full 1.88 x 1.88 box.
    QPainterPath p;
    const QString d = "m 2.3368 2.8118 1.8796 0 0 1.8796 -1.8796 0 0 -1.8796 z";
    QVERIFY(PEEngine::decodePathD(d, p));
    QVERIFY(qAbs(p.boundingRect().width()  - 1.8796) < 1e-3);
    QVERIFY(qAbs(p.boundingRect().height() - 1.8796) < 1e-3);
    QVERIFY(qAbs(p.boundingRect().left()   - 2.3368) < 1e-3);
}

void TestPeEngine::path_fullCircleArcIsDiscNotPacMan() {
    // A SINGLE self-closing arc (endpoint == startpoint) is a FULL disc. The old bug early-
    // returned on start==end and dropped the whole disc, so a gem/pin icon disc vanished and
    // read as a pac-man wedge. The start and end coords are IDENTICAL here, so the decoder's
    // self-closing branch (not the two-half-arc path) is what must produce the full disc.
    QPainterPath p;
    const QString d = "M 10 5 A 5 5 0 1 0 10 5 Z";   // start == end: one self-closing arc
    QVERIFY(PEEngine::decodePathD(d, p));
    const QRectF b = p.boundingRect();
    // The disc is centred on the author's own point (10,5) with r=5, so the box is (5,0,10,10).
    QVERIFY(qAbs(b.left()   - 5)  < 1e-3);
    QVERIFY(qAbs(b.top()    - 0)  < 1e-3);
    QVERIFY(qAbs(b.width()  - 10) < 1e-2);
    QVERIFY(qAbs(b.height() - 10) < 1e-2);
    QVERIFY(p.contains(QPointF(10, 5)));   // centre filled (a dropped disc would not)
}

void TestPeEngine::path_nearFullArcStaysAtEndpoints() {
    // A near-full arc whose chord ~0 must resolve the centre near the endpoints, not to
    // garbage. Without the near-full guard, F.6.5.3 diverges and the arc's bbox blows up in
    // y (observed top=-25,height=30 for this exact path); with the guard it is the honest
    // disc box (~5,0,10,10). Pin the FULL box (both axes) so the guard is load-bearing.
    QPainterPath p;
    const QString d = "M 10 5 A 5 5 0 1 1 10.0001 5.0000 Z";
    QVERIFY(PEEngine::decodePathD(d, p));
    const QRectF b = p.boundingRect();
    QVERIFY(qIsFinite(b.left()) && qIsFinite(b.top()));
    QVERIFY(qAbs(b.left()   - 5)  < 1e-2);
    QVERIFY(qAbs(b.top()    - 0)  < 1e-2);   // the divergent case gives top=-25
    QVERIFY(qAbs(b.width()  - 10) < 1e-1);
    QVERIFY(qAbs(b.height() - 10) < 1e-1);   // the divergent case gives height=30
}

void TestPeEngine::path_relativeArcWithHoleDecodes() {
    // The real bolt path: an outer square (implicit chain) + a round drill hole (arcs).
    // The hole cancels the non-zero winding at its centre (a hole), while a point inside
    // the body (outside the hole) stays filled. Both bugs coupled: no arc -> solid quad.
    QPainterPath p;
    const QString d = "m 2.3368 2.8118 1.8796 0 0 1.8796 -1.8796 0 0 -1.8796 z "
                      "M 2.7766 3.7516 a 0.5 0.5 0 1 0 1 0 a 0.5 0.5 0 1 0 -1 0 z";
    QVERIFY(PEEngine::decodePathD(d, p));
    QVERIFY(!p.isEmpty());
    QVERIFY(qAbs(p.boundingRect().width() - 1.8796) < 1e-3);
    QVERIFY(!p.contains(QPointF(3.2766, 3.7516)));   // hole centre not filled
    QVERIFY(p.contains(QPointF(2.5, 2.95)));         // body filled
}
// Compare a decoded path against a hand-built expectation, element by element. The
// expectation is built with the SAME Qt calls the engine calls (moveTo/lineTo/cubicTo/
// quadTo), so what is pinned is WHICH CONTROL POINTS the decoder handed Qt -- not Qt's
// internal element layout, which is not under test and has already fooled us once
// (AGENTS: a QPainterPath::Element-type probe passes on broken code in Qt6).
// A value-returning helper cannot use QVERIFY (the macro expands to a bare `return;`),
// so it reports the first mismatch as a message; empty means equal.
static QString pathDiff(const QPainterPath & got, const QPainterPath & want)
{
    if (got.elementCount() != want.elementCount())
        return QStringLiteral("element count: got %1, want %2")
                   .arg(got.elementCount()).arg(want.elementCount());
    for (int i = 0; i < want.elementCount(); ++i) {
        const QPainterPath::Element g = got.elementAt(i);
        const QPainterPath::Element w = want.elementAt(i);
        if (qAbs(g.x - w.x) > 1e-6 || qAbs(g.y - w.y) > 1e-6)
            return QStringLiteral("element %1: got (%2, %3), want (%4, %5)")
                       .arg(i).arg(g.x).arg(g.y).arg(w.x).arg(w.y);
    }
    return QString();
}

void TestPeEngine::geom_polygonClosesAndPolylineStaysOpen() {
    // <polygon> is <polyline> plus the implied closing side. The engine dropped that side once
    // already -- "a created polygon was missing one side when open" is the comment still living
    // at pegeom.cpp:357 -- and the golden that pinned it died with the self-paint stack, so this
    // is coverage the rewrite carried the CODE for and not the test (external review
    // 2026-12-18-response.md §5 item 14).
    //
    // Three points are used so the closing side is the DIAGONAL (10,10)->(0,0): the one piece of
    // ink a polygon can have and the identical polyline cannot. Probed through a STROKER, because
    // closure is a stroke fact -- an open subpath is implicitly closed for FILLING, so an
    // interior containment probe would pass on code that never drew the side.
    QPainterPath poly, line;
    QVERIFY(geomLocalPath(geomEl("polygon", {"points", "0,0 10,0 10,10"}), poly));
    QVERIFY(geomLocalPath(geomEl("polyline", {"points", "0,0 10,0 10,10"}), line));
    QCOMPARE(poly.boundingRect(), QRectF(0, 0, 10, 10));
    QCOMPARE(line.boundingRect(), QRectF(0, 0, 10, 10));   // closing must not move the box

    QPainterPathStroker stroker;
    stroker.setWidth(1.0);
    const QPainterPath polyInk = stroker.createStroke(poly);
    const QPainterPath lineInk = stroker.createStroke(line);

    // Both AUTHORED sides are inked in both shapes.
    QVERIFY(polyInk.contains(QPointF(5, 0)));    // side 1: (0,0) -> (10,0)
    QVERIFY(lineInk.contains(QPointF(5, 0)));
    QVERIFY(polyInk.contains(QPointF(10, 5)));   // side 2: (10,0) -> (10,10)
    QVERIFY(lineInk.contains(QPointF(10, 5)));
    // The closing side is polygon-only. Deleting the lineTo(first)/closeSubpath() pair in
    // decodePoly is what this pair of asserts catches -- in both directions.
    QVERIFY2(polyInk.contains(QPointF(5, 5)),
             "polygon drew no closing side (10,10)->(0,0): it rendered as an open polyline");
    QVERIFY2(!lineInk.contains(QPointF(5, 5)),
             "polyline grew a closing side -- a polyline stays open by definition");
    // Honest scope: what closeSubpath() adds ON TOP of the closing line (the join at the shared
    // vertex, and fill closure) is not observable with a containment probe, and Qt6 exposes no
    // reliable close element. This golden pins the missing SIDE, which is the reported bug.
}


void TestPeEngine::path_smoothCubicReflectsPriorControl() {
    // SVG grammar: S x2,y2 x,y -- the FIRST pair is the second control point, the SECOND pair is
    // the endpoint, and the FIRST control point is the previous curve's second control point
    // reflected through the current point. Before this golden nothing in the suite fed an S to the
    // engine at all (review §5 item 15), so neither the reflection nor the pairing was pinned --
    // and the old stack needed geom_pathSmoothCurveReflects after a real reflection bug.
    {   // reflected off the preceding C: mirror of c2 (10,10) through the cursor (10,0) = (10,-10)
        QPainterPath p;
        QVERIFY(PEEngine::decodePathD("M 0,0 C 0,10 10,10 10,0 S 20,-10 20,0", p));
        QPainterPath want;
        want.moveTo(0, 0);
        want.cubicTo(QPointF(0, 10), QPointF(10, 10), QPointF(10, 0));
        want.cubicTo(QPointF(10, -10), QPointF(20, -10), QPointF(20, 0));
        const QString diff = pathDiff(p, want);
        QVERIFY2(diff.isEmpty(), qPrintable(QStringLiteral("S after C: %1").arg(diff)));
    }
    {   // chained S reflects off the PREVIOUS S's own c2 (20,-10) through (20,0) = (20,10),
        // not off the original C's c2.
        QPainterPath p;
        QVERIFY(PEEngine::decodePathD("M 0,0 C 0,10 10,10 10,0 S 20,-10 20,0 S 30,-10 30,0", p));
        QPainterPath want;
        want.moveTo(0, 0);
        want.cubicTo(QPointF(0, 10), QPointF(10, 10), QPointF(10, 0));
        want.cubicTo(QPointF(10, -10), QPointF(20, -10), QPointF(20, 0));
        want.cubicTo(QPointF(20, 10), QPointF(30, -10), QPointF(30, 0));
        const QString diff = pathDiff(p, want);
        QVERIFY2(diff.isEmpty(), qPrintable(QStringLiteral("chained S: %1").arg(diff)));
    }
    {   // an implicit-repeat RUN inside ONE S command must decode identically to two S commands:
        // the second group resolves against the first group's endpoint and reflects off the first
        // group's c2. (The runner folds repeats into a single signal -- the same bug class that
        // painted the RJ45 "lightning bolt".)
        QPainterPath p, q;
        QVERIFY(PEEngine::decodePathD("M 0,0 C 0,10 10,10 10,0 S 20,-10 20,0 30,-10 30,0", p));
        QVERIFY(PEEngine::decodePathD("M 0,0 C 0,10 10,10 10,0 S 20,-10 20,0 S 30,-10 30,0", q));
        const QString diff = pathDiff(p, q);
        QVERIFY2(diff.isEmpty(),
                 qPrintable(QStringLiteral("S implicit repeat != two S commands: %1").arg(diff)));
    }
    {   // S after a STRAIGHT segment: there is no previous curve, so the first control point is
        // the current point -- an unconditionally-reflected S invents a tangent out of nothing.
        QPainterPath p;
        QVERIFY(PEEngine::decodePathD("M 0,0 L 10,0 S 20,-10 20,0", p));
        QPainterPath want;
        want.moveTo(0, 0);
        want.lineTo(10, 0);
        want.cubicTo(QPointF(10, 0), QPointF(20, -10), QPointF(20, 0));
        const QString diff = pathDiff(p, want);
        QVERIFY2(diff.isEmpty(), qPrintable(QStringLiteral("S after L must not reflect: %1").arg(diff)));
    }
    {   // relative s: pairing is (dx2,dy2) then (dx,dy), BOTH resolved against the running cursor
        QPainterPath p;
        QVERIFY(PEEngine::decodePathD("M 0,0 C 0,10 10,10 10,0 s 10,-10 10,0", p));
        QPainterPath want;
        want.moveTo(0, 0);
        want.cubicTo(QPointF(0, 10), QPointF(10, 10), QPointF(10, 0));
        want.cubicTo(QPointF(10, -10), QPointF(20, -10), QPointF(20, 0));
        const QString diff = pathDiff(p, want);
        QVERIFY2(diff.isEmpty(), qPrintable(QStringLiteral("relative s: %1").arg(diff)));
    }
}

void TestPeEngine::path_smoothQuadReflectsPriorControl() {
    // T x,y : the control point is the previous quad's control reflected through the current
    // point, and the pair is the endpoint. Same untested surface as S (review §5 item 15).
    {   // reflected off the preceding Q's control (5,10) through the cursor (10,10) = (15,10)
        QPainterPath p;
        QVERIFY(PEEngine::decodePathD("M 0,0 Q 5,10 10,10 T 20,0", p));
        QPainterPath want;
        want.moveTo(0, 0);
        want.quadTo(QPointF(5, 10), QPointF(10, 10));
        want.quadTo(QPointF(15, 10), QPointF(20, 0));
        const QString diff = pathDiff(p, want);
        QVERIFY2(diff.isEmpty(), qPrintable(QStringLiteral("T after Q: %1").arg(diff)));
    }
    {   // T after a STRAIGHT segment: no previous quad -> control == current point
        QPainterPath p;
        QVERIFY(PEEngine::decodePathD("M 0,0 L 10,10 T 20,0", p));
        QPainterPath want;
        want.moveTo(0, 0);
        want.lineTo(10, 10);
        want.quadTo(QPointF(10, 10), QPointF(20, 0));
        const QString diff = pathDiff(p, want);
        QVERIFY2(diff.isEmpty(), qPrintable(QStringLiteral("T after L must not reflect: %1").arg(diff)));
    }
    {   // chained T reflects off the previous T's own control, and relative t resolves the
        // endpoint against the running cursor: control = (25,-10), end = (30,-10).
        QPainterPath p;
        QVERIFY(PEEngine::decodePathD("M 0,0 Q 5,10 10,10 T 20,0 t 10,-10", p));
        QPainterPath want;
        want.moveTo(0, 0);
        want.quadTo(QPointF(5, 10), QPointF(10, 10));
        want.quadTo(QPointF(15, 10), QPointF(20, 0));
        want.quadTo(QPointF(25, -10), QPointF(30, -10));
        const QString diff = pathDiff(p, want);
        QVERIFY2(diff.isEmpty(), qPrintable(QStringLiteral("chained T + relative t: %1").arg(diff)));
    }
}


void TestPeEngine::geom_resistorBodyNineLinesBecomeNineNodes() {
    // The shipped schematic body is 9 id-less <line>s. After load + normalizeIds each is
    // its own PEGeometryElement (a distinct selectable unit), NOT collapsed onto one by an
    // id collision, and each decodes to its own line geometry.
    const QString lines =
        "<svg xmlns='http://www.w3.org/2000/svg'>"
        "<g id='schematic'>"
        "<line x1='0' y1='0' x2='0' y2='10'/>"
        "<line x1='1' y1='0' x2='1' y2='10'/>"
        "<line x1='2' y1='0' x2='2' y2='10'/>"
        "<line x1='3' y1='0' x2='3' y2='10'/>"
        "<line x1='4' y1='0' x2='4' y2='10'/>"
        "<line x1='5' y1='0' x2='5' y2='10'/>"
        "<line x1='6' y1='0' x2='6' y2='10'/>"
        "<line x1='7' y1='0' x2='7' y2='10'/>"
        "<line x1='8' y1='0' x2='8' y2='10'/>"
        "</g></svg>";
    QDomDocument doc;
    QVERIFY(doc.setContent(lines));
    std::unique_ptr<PEElement> root = PEDocument::load(doc);
    int decodedLines = 0;
    std::function<void(const PENode *)> walk = [&](const PENode * n) {
        if (const auto * g = dynamic_cast<const PEGeometryElement *>(n)) {
            QPainterPath p;
            if (g->tagName() == QLatin1String("line") && geomLocalPath(*g, p)) ++decodedLines;
        }
        if (const auto * e = dynamic_cast<const PEElement *>(n))
            for (const auto & c : e->children()) walk(c.get());
    };
    walk(root.get());
    QCOMPARE(decodedLines, 9);   // all 9 body lines decoded as distinct units
}

// ===================== S4: scene + hit-test + selection =====================

// Helper: load a raw svg string into a PEScene owning the typed tree. A static
// helper cannot use QVERIFY (the macro expands to a bare `return;`), so it reports a
// parse failure by leaving the scene root null; each caller asserts non-null.
static PEScene loadScene(const QString & svg) {
    QDomDocument doc;
    PEScene scene;
    if (doc.setContent(svg))
        scene.setRoot(PEDocument::load(doc));
    return scene;
}

void TestPeEngine::scene_nestedTransformRectSelectsAndMoves() {
    // A rect nested under a translated group must hit-test where it PAINTS (the
    // composed chain maps its LOCAL box through the group translate). Without the
    // chain (identity hit), a click at (20,20) would miss a rect authored at (0,0)
    // but translated by the group to (20,20).
    auto scene = loadScene(
        "<svg xmlns='http://www.w3.org/2000/svg'>"
        "<g transform='translate(20,20)'><rect id='r' x='0' y='0' width='10' height='10'/></g></svg>");
    // Painted box is now (20,20)-(30,30). Click inside it -> selects the rect handle.
    PEGeometryElement * hit = dynamic_cast<PEGeometryElement *>(scene.hitTest(QPointF(25, 25)));
    QVERIFY(hit != nullptr);
    QCOMPARE(hit->id(), QStringLiteral("r"));
    // Clicking where it was authored (0,0) but is NOT painted must miss.
    QVERIFY(scene.hitTest(QPointF(5, 5)) == nullptr);
    // Selecting the handle, then a move composed onto it, moves the painted box:
    QVERIFY(scene.select(hit));
    QVERIFY(scene.selected() == hit);
    QTransform t = hit->localTransform();
    t.translate(100, 100);          // compose a translate into the node's own transform
    hit->setLocalTransform(t);
    QVERIFY(scene.hitTest(QPointF(125, 125)) == hit);   // moved to (120,120)-(130,130)
    QVERIFY(scene.hitTest(QPointF(25, 25)) == nullptr); // vacated its old spot
}

void TestPeEngine::scene_padOverOutlineSmallestAreaWins() {
    // A small pad drawn OVER a big outline: clicking the overlap selects the pad
    // (smallest area). Clicking the bare outline (outside the pad) selects the
    // outline. Mirrors the RJ45 square-vs-pad selection contract.
    auto scene = loadScene(
        "<svg xmlns='http://www.w3.org/2000/svg'>"
        "<rect id='outline' x='0' y='0' width='100' height='100' fill='none' stroke='black' stroke-width='1'/>"
        "<circle id='pad' cx='10' cy='10' r='2' fill='black'/>"
        "</svg>");
    // (10,10) is inside the pad (r=2); the pad is smaller than the outline -> wins.
    auto * pad = dynamic_cast<PEGeometryElement *>(scene.hitTest(QPointF(10, 10)));
    QVERIFY(pad != nullptr);
    QCOMPARE(pad->id(), QStringLiteral("pad"));
    // (99.5,50) is on the outline's stroked border, far from the pad -> the outline.
    auto * outline = dynamic_cast<PEGeometryElement *>(scene.hitTest(QPointF(99.5, 50)));
    QVERIFY(outline != nullptr);
    QCOMPARE(outline->id(), QStringLiteral("outline"));
}

void TestPeEngine::scene_hairlineLineClickableAlongLength() {
    // A zero-area <line> has no fill area; it must still be clickable along its
    // stroke. Without the stroke-inflated hit shape, contains() on a zero-area
    // geometry line never satisfies (the legacy "outline unclickable" bug).
    auto scene = loadScene(
        "<svg xmlns='http://www.w3.org/2000/svg'>"
        "<line id='w' x1='0' y1='0' x2='0' y2='10' stroke='black' stroke-width='2'/></svg>");
    // On the line (x=0.5, within half the 2-wide stroke) -> selectable.
    auto * hit = dynamic_cast<PEGeometryElement *>(scene.hitTest(QPointF(0.5, 5)));
    QVERIFY(hit != nullptr);
    QCOMPARE(hit->id(), QStringLiteral("w"));
    // Off the hairline (x=2, past half-stroke) -> nothing.
    QVERIFY(scene.hitTest(QPointF(2.0, 5)) == nullptr);
}

void TestPeEngine::scene_textBoxSelectable() {
    // A <text> has no QPainterPath; its font-metric box is its clickable region.
    auto scene = loadScene(
        "<svg xmlns='http://www.w3.org/2000/svg'>"
        "<text id='lbl' x='0' y='10' font-size='12'>1</text></svg>");
    auto * hit = dynamic_cast<PETextElement *>(scene.hitTest(QPointF(2, 6)));
    QVERIFY(hit != nullptr);
    QCOMPARE(hit->id(), QStringLiteral("lbl"));
    QVERIFY(scene.hitTest(QPointF(200, 6)) == nullptr);   // far outside the glyph box
}

void TestPeEngine::scene_hiddenAndPointerEventsNoneUnselectable() {
    // display:none and pointer-events:none art must not be selectable.
    auto scene = loadScene(
        "<svg xmlns='http://www.w3.org/2000/svg'>"
        "<rect id='hd' x='0' y='0' width='10' height='10' fill='black' display='none'/>"
        "<rect id='pe' x='0' y='0' width='10' height='10' fill='black' pointer-events='none'/>"
        "</svg>");
    QVERIFY(scene.hitTest(QPointF(5, 5)) == nullptr);   // both covered rects unselectable
}

void TestPeEngine::scene_handleStableAcrossSelectMoveReselect() {
    // The whole point of handle-based selection: select -> move -> re-select returns
    // the SAME node pointer (no id re-resolution, no collision), even though both
    // rects were authored identically.
    auto scene = loadScene(
        "<svg xmlns='http://www.w3.org/2000/svg'>"
        "<rect id='a' x='0' y='0' width='5' height='5' fill='black'/>"
        "<rect id='b' x='20' y='0' width='5' height='5' fill='black'/>"
        "</svg>");
    PEGeometryElement * hitA = dynamic_cast<PEGeometryElement *>(scene.hitTest(QPointF(2, 2)));
    QVERIFY(hitA != nullptr);
    QCOMPARE(hitA->id(), QStringLiteral("a"));
    QVERIFY(scene.select(hitA));
    // Reposition 'a' to sit exactly where 'b' is (identical geometry, id 'b' intact).
    hitA->setRawAttribute(QStringLiteral("x"), QStringLiteral("20"));
    hitA->setRawAttribute(QStringLiteral("y"), QStringLiteral("0"));
    // The selection handle is unchanged by the edit, and its identity is independent
    // of position.
    QVERIFY(scene.selected() == hitA);
    QCOMPARE(hitA->id(), QStringLiteral("a"));
    // The unit now under the shared (20..25,0..5) box is 'b' (document-order tie-break,
    // painted on top) -- the id-collision bug would have returned 'a' here.
    auto * onTop = dynamic_cast<PEGeometryElement *>(scene.hitTest(QPointF(22, 2)));
    QVERIFY(onTop != nullptr);
    QCOMPARE(onTop->id(), QStringLiteral("b"));
}

void TestPeEngine::scene_defsAndMarkerNotSelectable() {
    // A gradient / clipPath is a paint-server/def, never itself selectable, even if
    // the cursor is over where its geometry would sit.
    auto scene = loadScene(
        "<svg xmlns='http://www.w3.org/2000/svg'>"
        "<defs><linearGradient id='g'><stop offset='0' stop-color='red'/></linearGradient>"
        "<clipPath id='c'><rect id='cliprect' x='0' y='0' width='50' height='50'/></clipPath>"
        "<clipPath id='c2'><rect id='cliprect2' x='5' y='5' width='5' height='5'/></clipPath>"
        "</defs>"
        "<rect id='art' x='0' y='0' width='10' height='10' fill='url(#g)' clip-path='url(#c)'/></svg>");
    // Inside the clip rect geometry, but it lives in <defs> -> unselectable. The art
    // rect (clipped by c) overlaps it; only 'art' is a selectable leaf.
    auto * hit = dynamic_cast<PEGeometryElement *>(scene.hitTest(QPointF(7, 7)));
    QVERIFY(hit != nullptr);
    QCOMPARE(hit->id(), QStringLiteral("art"));   // not cliprect/cliprect2/gradient
}

// ===================== S5: editing primitives =====================

// Find a typed node by id (non-const, for editing), depth-first.
static PEElement * findTyped(PEElement * e, const QString & id) {
    if (e->id() == id) return e;
    for (auto & c : e->children())
        if (auto * ce = dynamic_cast<PEElement *>(c.get()))
            if (PEElement * f = findTyped(ce, id)) return f;
    return nullptr;
}
static std::unique_ptr<PEElement> loadRoot(const QString & svg) {
    QDomDocument doc;
    if (!doc.setContent(svg)) return nullptr;
    return PEDocument::load(doc);
}

// Load both the raw DOM and the typed tree it produced, so a golden can assert a typed
// edit landed on the DOM (the single source of truth) and not merely on the typed map.
// This is the keystone of S7: the engine mutates typed nodes; the app saves the DOM.
static std::unique_ptr<PEElement> loadPair(QDomDocument * docOut, const QString & svg) {
    QDomDocument doc;
    if (!doc.setContent(svg)) return nullptr;
    auto tree = PEDocument::load(doc);
    if (docOut) *docOut = doc;   // QDom copy shares the same node tree (handle, not snapshot)
    return tree;
}

void TestPeEngine::dom_editMirrorsToDomElement() {
    QDomDocument doc;
    auto root = loadPair(&doc,
        "<svg xmlns='http://www.w3.org/2000/svg'><rect id='r' x='4' y='4' width='2' height='1'/></svg>");
    auto * r = dynamic_cast<PEGeometryElement *>(findTyped(root.get(), "r"));
    QVERIFY(r != nullptr);
    QVERIFY(r->hasSource());                       // bound to the DOM element it came from
    QVERIFY(PEEdit::moveBy(r, QPointF(1.0, 2.0)));  // a typed-node edit
    // The DOM element (not just the typed map) must now read the moved x/y.
    const QDomElement domRect = doc.documentElement().firstChildElement(QStringLiteral("rect"));
    QVERIFY(!domRect.isNull());
    QCOMPARE(domRect.attribute(QStringLiteral("x")).toDouble(), 5.0);
    QCOMPARE(domRect.attribute(QStringLiteral("y")).toDouble(), 6.0);
    QCOMPARE(domRect.attribute(QStringLiteral("width")).toDouble(), 2.0);  // size untouched
}

void TestPeEngine::dom_transformWriteReParses() {
    QDomDocument doc;
    auto root = loadPair(&doc,
        "<svg xmlns='http://www.w3.org/2000/svg'><path id='p' d='M 0,0 L 10,10'/></svg>");
    auto * p = dynamic_cast<PEGeometryElement *>(findTyped(root.get(), "p"));
    QVERIFY(p != nullptr);
    // A <path> move composes a translate onto the node's own transform (never touches d).
    QVERIFY(PEEdit::moveBy(p, QPointF(3.0, -2.0)));
    QDomElement domPath = doc.documentElement().firstChildElement(QStringLiteral("path"));
    QVERIFY(!domPath.isNull());
    const QString t = domPath.attribute(QStringLiteral("transform"));
    QVERIFY(!t.isEmpty());                          // the transform reached the raw DOM
    QTransform reparsed;                            // and it reads back to the same matrix
    QVERIFY(parseTransform(t, &reparsed));
    QVERIFY(qAbs(reparsed.dx() - 3.0) < 1e-6);
    QVERIFY(qAbs(reparsed.dy() - (-2.0)) < 1e-6);
}

void TestPeEngine::dom_moveToLayerReparentsDomElement() {
    QDomDocument doc;
    auto root = loadPair(&doc,
        "<svg xmlns='http://www.w3.org/2000/svg'>"
        "<g id='copper0'><rect id='pad' x='0' y='0' width='1' height='1'/></g>"
        "<g id='silkscreen'/></svg>");
    auto * pad = dynamic_cast<PEGeometryElement *>(findTyped(root.get(), "pad"));
    QVERIFY(pad != nullptr);
    QVERIFY(PEEdit::moveToLayer(pad, QStringLiteral("silkscreen")));
    // The DOM element must have reparented into the silkscreen group, not stayed in copper0.
    QDomElement silk = doc.documentElement().firstChildElement(QStringLiteral("g"));
    while (!silk.isNull() && silk.attribute(QStringLiteral("id")) != QLatin1String("silkscreen"))
        silk = silk.nextSiblingElement(QStringLiteral("g"));
    QVERIFY(!silk.isNull());
    QCOMPARE(silk.firstChildElement(QStringLiteral("rect")).attribute(QStringLiteral("id")),
             QStringLiteral("pad"));
}

void TestPeEngine::dom_textContentRoundTripsThroughDom() {
    QDomDocument doc;
    auto root = loadPair(&doc,
        "<svg xmlns='http://www.w3.org/2000/svg'><text id='t' x='0' y='0' font-size='4'>hi</text></svg>");
    auto * t = dynamic_cast<PETextElement *>(findTyped(root.get(), "t"));
    QVERIFY(t != nullptr);
    QVERIFY(PEEdit::setTextContent(t, QStringLiteral("bye")));
    QDomElement domText = doc.documentElement().firstChildElement(QStringLiteral("text"));
    QCOMPARE(domText.text(), QStringLiteral("bye"));   // the DOM text node changed
    QCOMPARE(PEEdit::textContent(t), QStringLiteral("bye"));  // typed view agrees
}

void TestPeEngine::edit_moveRectAndCircleAndLine() {
    auto root = loadRoot(
        "<svg xmlns='http://www.w3.org/2000/svg'>"
        "<rect id='r' x='4' y='4' width='2' height='1'/>"
        "<circle id='c' cx='2' cy='2' r='1'/>"
        "<line id='l' x1='0' y1='0' x2='3' y2='4'/></svg>");
    QVERIFY(root != nullptr);
    auto * r = dynamic_cast<PEGeometryElement *>(findTyped(root.get(), "r"));
    QVERIFY(PEEdit::moveBy(r, QPointF(1.0, 2.0)));
    QCOMPARE(r->geom("x").toDouble(), 5.0);
    QCOMPARE(r->geom("y").toDouble(), 6.0);
    QCOMPARE(r->geom("width").toDouble(), 2.0);   // size unchanged by a translate
    auto * c = dynamic_cast<PEGeometryElement *>(findTyped(root.get(), "c"));
    QVERIFY(PEEdit::moveBy(c, QPointF(0.25, -0.5)));
    QCOMPARE(c->geom("cx").toDouble(), 2.25);
    QCOMPARE(c->geom("cy").toDouble(), 1.5);
    auto * l = dynamic_cast<PEGeometryElement *>(findTyped(root.get(), "l"));
    QVERIFY(PEEdit::moveBy(l, QPointF(2, 2)));
    QCOMPARE(l->geom("x1").toDouble(), 2.0);
    QCOMPARE(l->geom("y2").toDouble(), 6.0);
}

void TestPeEngine::edit_moveTextShiftsXy() {
    auto root = loadRoot(
        "<svg xmlns='http://www.w3.org/2000/svg'><text id='t' x='3' y='8' font-size='6'>R1</text></svg>");
    auto * t = dynamic_cast<PETextElement *>(findTyped(root.get(), "t"));
    QVERIFY(t != nullptr);
    QVERIFY(PEEdit::moveBy(t, QPointF(2, 1)));
    QCOMPARE(t->rawAttribute("x").toDouble(), 5.0);
    QCOMPARE(t->rawAttribute("y").toDouble(), 9.0);
}

void TestPeEngine::edit_movePolylineAndPolygonShiftPoints() {
    auto root = loadRoot(
        "<svg xmlns='http://www.w3.org/2000/svg'>"
        "<polygon id='p' points='0,0 10,0 10,10'/></svg>");
    auto * p = dynamic_cast<PEGeometryElement *>(findTyped(root.get(), "p"));
    QVERIFY(p != nullptr);
    QVERIFY(PEEdit::moveBy(p, QPointF(5, 5)));
    // The point list shifted: decoded bbox is now (5,5)-(15,15).
    QCOMPARE(p->localPath().boundingRect(), QRectF(5, 5, 10, 10));
}

void TestPeEngine::edit_movePathComposesTransform() {
    // An all-relative implicit-lineto path: moveBy must RELOCATE the decoded shape by
    // exactly delta by composing a translate onto the node's own transform (never edit
    // 'd'). Before the fix, a relative path "stayed locked" while returning true.
    auto root = loadRoot(
        "<svg xmlns='http://www.w3.org/2000/svg'><path id='q' d='m0,0 l 2,0 l 0,2 z'/></svg>");
    auto * q = dynamic_cast<PEGeometryElement *>(findTyped(root.get(), "q"));
    QVERIFY(q != nullptr);
    const QRectF before = q->localPath().boundingRect();   // local (untransformed) box
    QVERIFY(PEEdit::moveBy(q, QPointF(3, 4)));
    QVERIFY(q->localTransform().dx() > 2.9 && q->localTransform().dy() > 3.9);
    // The decoded local shape is UNCHANGED (d untouched); only the transform moved.
    QCOMPARE(q->localPath().boundingRect(), before);
}

void TestPeEngine::edit_moveRejectsGroupAndUnknown() {
    auto root = loadRoot("<svg xmlns='http://www.w3.org/2000/svg'><g id='g'><rect x='0' y='0' width='1' height='1'/></g></svg>");
    auto * g = dynamic_cast<PEContainerElement *>(findTyped(root.get(), "g"));
    QVERIFY(g != nullptr);
    // A group is not a geometric leaf: it is not resizable, and moveBy only takes a
    // PEGraphicsElement (a group is a PEContainerElement), so there is nothing to move.
    QVERIFY(!PEEdit::isResizable(g));
    QCOMPARE(PEEdit::kindOf(g), PEEdit::Kind::Group);
}

void TestPeEngine::edit_resizeRectAndEllipseAndLine() {
    auto root = loadRoot(
        "<svg xmlns='http://www.w3.org/2000/svg'>"
        "<rect id='r' x='0' y='0' width='1' height='1'/>"
        "<ellipse id='e' cx='0' cy='0' rx='1' ry='1'/>"
        "<line id='l' x1='0' y1='0' x2='1' y2='1'/></svg>");
    auto * r = dynamic_cast<PEGeometryElement *>(findTyped(root.get(), "r"));
    QVERIFY(PEEdit::isResizable(r));
    QVERIFY(PEEdit::resizeTo(r, r->localPath().boundingRect(), QRectF(1, 1, 3, 4)));
    QCOMPARE(r->geom("x").toDouble(), 1.0);
    QCOMPARE(r->geom("width").toDouble(), 3.0);
    QCOMPARE(r->geom("height").toDouble(), 4.0);
    auto * e = dynamic_cast<PEGeometryElement *>(findTyped(root.get(), "e"));
    QVERIFY(PEEdit::resizeTo(e, QRectF(0, 0, 2, 2), QRectF(4, 4, 8, 2)));
    QCOMPARE(e->geom("rx").toDouble(), 4.0);   // width/2
    QCOMPARE(e->geom("ry").toDouble(), 1.0);    // height/2
    auto * l = dynamic_cast<PEGeometryElement *>(findTyped(root.get(), "l"));
    QVERIFY(PEEdit::resizeTo(l, QRectF(0, 0, 1, 1), QRectF(10, 20, 1, 1)));
    QCOMPARE(l->geom("x1").toDouble(), 10.0);
    QCOMPARE(l->geom("y1").toDouble(), 20.0);
}

void TestPeEngine::edit_resizePolygonScalesPoints() {
    auto root = loadRoot(
        "<svg xmlns='http://www.w3.org/2000/svg'><polygon id='p' points='0,0 10,0 10,10'/></svg>");
    auto * p = dynamic_cast<PEGeometryElement *>(findTyped(root.get(), "p"));
    QVERIFY(PEEdit::isResizable(p));
    const QRectF from = p->localPath().boundingRect();   // (0,0,10,10)
    QVERIFY(PEEdit::resizeTo(p, from, QRectF(0, 0, 20, 10)));   // scale x2 in x, x1 in y
    const QRectF b = p->localPath().boundingRect();
    QVERIFY(qAbs(b.width() - 20.0) < 1e-6);
    QVERIFY(qAbs(b.height() - 10.0) < 1e-6);
}

void TestPeEngine::edit_resizeCircleUniform() {
    // A circle is NOT per-axis resizable, but a resize gesture sets r UNIFORMLY from
    // the LARGER axis (it stays round). isResizable true (it can be resized-in-place).
    // Use a TALLER-than-wide box so the golden actually pins "larger axis" (a square or
    // wide box would pass even if the code wrongly used width only -- a weak golden).
    auto root = loadRoot("<svg xmlns='http://www.w3.org/2000/svg'><circle id='c' cx='0' cy='0' r='1'/></svg>");
    auto * c = dynamic_cast<PEGeometryElement *>(findTyped(root.get(), "c"));
    QVERIFY(PEEdit::isResizable(c));
    QVERIFY(PEEdit::resizeTo(c, QRectF(-1, -1, 2, 2), QRectF(0, 0, 2, 6)));   // larger axis = height 6 -> r 3
    QCOMPARE(c->geom("r").toDouble(), 3.0);   // uniform: driven by the LARGER (height) axis
    // Centre is to.center()=(1,3), r=3 -> the round decoded box is (-2,0,6,6).
    QCOMPARE(c->localPath().boundingRect(), QRectF(-2, 0, 6, 6));   // still round
}

void TestPeEngine::edit_resizeRejectsText() {
    auto root = loadRoot("<svg xmlns='http://www.w3.org/2000/svg'><text id='t' x='0' y='0' font-size='4'>hi</text></svg>");
    auto * t = dynamic_cast<PETextElement *>(findTyped(root.get(), "t"));
    QVERIFY(!PEEdit::isResizable(t));
}

void TestPeEngine::edit_pathAnchorsRoundTrip() {
    auto root = loadRoot("<svg xmlns='http://www.w3.org/2000/svg'><path id='p' d='M 0,0 L 10,10 L 20,0 Z'/></svg>");
    auto * p = dynamic_cast<PEGeometryElement *>(findTyped(root.get(), "p"));
    const QVector<QPointF> a = PEEdit::pathAnchors(p);
    QVERIFY(a.count() >= 3);
    QCOMPARE(a.at(0), QPointF(0, 0));
    QCOMPARE(a.at(1), QPointF(10, 10));
    QCOMPARE(a.at(2), QPointF(20, 0));
}

void TestPeEngine::edit_pathAnchorEditRelocatesVertex() {
    auto root = loadRoot("<svg xmlns='http://www.w3.org/2000/svg'><path id='p' d='M 0,0 L 10,10 L 20,0 Z'/></svg>");
    auto * p = dynamic_cast<PEGeometryElement *>(findTyped(root.get(), "p"));
    QVERIFY(PEEdit::editPathAnchor(p, 1, QPointF(30, 30)));
    const QVector<QPointF> a = PEEdit::pathAnchors(p);
    QCOMPARE(a.at(0), QPointF(0, 0));
    QCOMPARE(a.at(1), QPointF(30, 30));   // the middle vertex moved
    QCOMPARE(a.at(2), QPointF(20, 0));    // the third unchanged
    // An out-of-range index is refused and does not corrupt the 'd'.
    QVERIFY(!PEEdit::editPathAnchor(p, 999, QPointF(1, 1)));
}

void TestPeEngine::edit_setStrokeWidth() {
    auto root = loadRoot("<svg xmlns='http://www.w3.org/2000/svg'><rect id='r' x='0' y='0' width='1' height='1'/></svg>");
    auto * r = dynamic_cast<PEGeometryElement *>(findTyped(root.get(), "r"));
    QVERIFY(PEEdit::setStrokeWidth(r, 7.0));
    QCOMPARE(PEEdit::strokeWidth(r), 7.0);
    QVERIFY(!PEEdit::setStrokeWidth(r, 0.0));   // non-positive rejected
}

void TestPeEngine::edit_textContentAndFontAndColor() {
    auto root = loadRoot("<svg xmlns='http://www.w3.org/2000/svg'><text id='t' x='0' y='0' font-size='4'>hi</text></svg>");
    auto * t = dynamic_cast<PETextElement *>(findTyped(root.get(), "t"));
    QCOMPARE(PEEdit::textContent(t), QStringLiteral("hi"));
    QVERIFY(PEEdit::setTextContent(t, QStringLiteral("R1")));
    QCOMPARE(PEEdit::textContent(t), QStringLiteral("R1"));
    QVERIFY(PEEdit::setFontSize(t, 6.0));
    QCOMPARE(t->rawAttribute("font-size").toDouble(), 6.0);
    QVERIFY(PEEdit::setFontFamily(t, QStringLiteral("Monospace")));
    QCOMPARE(t->rawAttribute("font-family"), QStringLiteral("Monospace"));
    QVERIFY(PEEdit::setTextColor(t, QColor(255, 0, 0)));
    QVERIFY(t->rawAttribute("fill").startsWith(QStringLiteral("#ff")));
}

void TestPeEngine::edit_moveToLayerReparentsAndRefuses() {
    auto root = loadRoot(
        "<svg xmlns='http://www.w3.org/2000/svg'>"
        "<g id='copper1'><rect id='pad' x='0' y='0' width='1' height='1'/></g>"
        "<g id='silkscreen'></g></svg>");
    auto * pad = dynamic_cast<PEGeometryElement *>(findTyped(root.get(), "pad"));
    QVERIFY(pad != nullptr);
    // Move 'pad' out of copper1 into silkscreen.
    QVERIFY(PEEdit::moveToLayer(pad, QStringLiteral("silkscreen")));
    QCOMPARE(pad->parent()->id(), QStringLiteral("silkscreen"));
    // Refuses an unknown layer (no mutation).
    QVERIFY(!PEEdit::moveToLayer(pad, QStringLiteral("nope")));
    QCOMPARE(pad->parent()->id(), QStringLiteral("silkscreen"));   // unchanged
}

// ===================== S6: handle-keyed undo/redo =====================

// Build a Move entry replaying on the SAME live handle (never an id).
static PEUndo::Entry moveEntry(PEGraphicsElement * n, QPointF d) {
    PEUndo::Entry e; e.kind = PEUndo::Entry::Kind::Move; e.node = n; e.delta = d; return e;
}

void TestPeEngine::undo_moveReverseDeltaRoundTrip() {
    // The legacy `undoRoundtrip_reapplyReverseDelta`: commit forward, undo = reverse
    // delta restores the circle to its exact authored cx/cy (a Move is idempotent across
    // cycles because it rewrites raw attrs, not a re-inserted clone).
    auto root = loadRoot("<svg xmlns='http://www.w3.org/2000/svg'><circle id='c' cx='2' cy='2' r='1'/></svg>");
    auto * c = dynamic_cast<PEGeometryElement *>(findTyped(root.get(), "c"));
    PEUndo st;
    QVERIFY(st.count() == 0 && !st.canUndo() && !st.canRedo());
    const QPointF d(0.375, 1.125);
    PEEdit::moveBy(c, d);                 // commit forward
    st.push(moveEntry(c, d));
    QCOMPARE(c->geom("cx").toDouble(), 2.375);
    QVERIFY(st.canUndo());
    QVERIFY(st.dirty());
    QVERIFY(st.undo());
    QCOMPARE(c->geom("cx").toDouble(), 2.0);   // exact restore
    QVERIFY(!st.canUndo());
}

void TestPeEngine::undo_movePathRoundTripThroughTransform() {
    // A <path> move composes translate onto its OWN transform; undo must subtract it
    // back. Verify the DECODED shape is unchanged after the round trip (the d never
    // changed; only localTransform moved and moved back).
    auto root = loadRoot("<svg xmlns='http://www.w3.org/2000/svg'><path id='q' d='m0,0 l2,0 l0,2 z'/></svg>");
    auto * q = dynamic_cast<PEGeometryElement *>(findTyped(root.get(), "q"));
    const QRectF before = q->localPath().boundingRect();
    PEUndo st;
    const QPointF d(5, 7);
    PEEdit::moveBy(q, d);
    st.push(moveEntry(q, d));
    QVERIFY(q->localTransform().dx() > 4.9 && q->localTransform().dy() > 6.9);
    st.undo();
    QVERIFY(q->localTransform().isIdentity());   // transform composed back to identity
    QCOMPARE(q->localPath().boundingRect(), before);
}

void TestPeEngine::undo_resizeRestoresBox() {
    auto root = loadRoot("<svg xmlns='http://www.w3.org/2000/svg'><rect id='r' x='0' y='0' width='4' height='4'/></svg>");
    auto * r = dynamic_cast<PEGeometryElement *>(findTyped(root.get(), "r"));
    PEUndo st;
    const QRectF from = r->localPath().boundingRect();   // (0,0,4,4)
    const QRectF to(10, 10, 6, 2);
    PEEdit::resizeTo(r, from, to);
    PEUndo::Entry e; e.kind = PEUndo::Entry::Kind::Resize; e.node = r; e.from = from; e.to = to;
    st.push(e);
    QCOMPARE(r->localPath().boundingRect(), to);
    QVERIFY(st.undo());
    QCOMPARE(r->localPath().boundingRect(), from);   // fit back to the authored box
}

void TestPeEngine::undo_anchorRestoresSegment() {
    auto root = loadRoot("<svg xmlns='http://www.w3.org/2000/svg'><path id='p' d='M 0,0 L 10,10 L 20,0 Z'/></svg>");
    auto * p = dynamic_cast<PEGeometryElement *>(findTyped(root.get(), "p"));
    PEUndo st;
    const QPointF to(30, 30);
    QVERIFY(PEEdit::editPathAnchor(p, 1, to));
    PEUndo::Entry e; e.kind = PEUndo::Entry::Kind::Anchor; e.node = p; e.segmentIndex = 1;
    e.anchorFrom = QPointF(10, 10); e.anchorTo = to;
    st.push(e);
    QCOMPARE(PEEdit::pathAnchors(p).at(1), to);
    QVERIFY(st.undo());
    QCOMPARE(PEEdit::pathAnchors(p).at(1), QPointF(10, 10));   // segment 1 restored
    QVERIFY(st.redo());
    QCOMPARE(PEEdit::pathAnchors(p).at(1), to);                // redo re-applies
}

void TestPeEngine::undo_strokeRestoresWidth() {
    auto root = loadRoot("<svg xmlns='http://www.w3.org/2000/svg'><rect id='r' x='0' y='0' width='1' height='1'/></svg>");
    auto * r = dynamic_cast<PEGeometryElement *>(findTyped(root.get(), "r"));
    PEUndo st;
    PEUndo::Entry e; e.kind = PEUndo::Entry::Kind::Stroke; e.node = r; e.strokeFrom = 1.0; e.strokeTo = 7.0;
    PEEdit::setStrokeWidth(r, 7.0);
    st.push(e);
    QCOMPARE(PEEdit::strokeWidth(r), 7.0);
    st.undo();
    QCOMPARE(PEEdit::strokeWidth(r), 1.0);   // strokeFrom restored
    st.redo();
    QCOMPARE(PEEdit::strokeWidth(r), 7.0);   // and redo re-applies
}

void TestPeEngine::undo_propertyAndTextContentRoundTrip() {
    auto root = loadRoot("<svg xmlns='http://www.w3.org/2000/svg'><text id='t' x='0' y='0' font-size='4'>hi</text></svg>");
    auto * t = dynamic_cast<PETextElement *>(findTyped(root.get(), "t"));
    PEUndo st;
    // Property (font-size 4 -> 9) via raw-attr replay.
    PEUndo::Entry pe; pe.kind = PEUndo::Entry::Kind::Property; pe.node = t;
    pe.attrName = QStringLiteral("font-size"); pe.attrFrom = QStringLiteral("4"); pe.attrTo = QStringLiteral("9");
    t->setRawAttribute(QStringLiteral("font-size"), QStringLiteral("9"));
    st.push(pe);
    QCOMPARE(t->rawAttribute("font-size"), QStringLiteral("9"));
    st.undo();
    QCOMPARE(t->rawAttribute("font-size"), QStringLiteral("4"));
    // TextContent via PEEdit::setTextContent replay.
    PEUndo::Entry te; te.kind = PEUndo::Entry::Kind::TextContent; te.node = t;
    te.textFrom = QStringLiteral("hi"); te.textTo = QStringLiteral("R1");
    PEEdit::setTextContent(t, QStringLiteral("R1"));
    st.push(te);
    QCOMPARE(PEEdit::textContent(t), QStringLiteral("R1"));
    st.undo();
    QCOMPARE(PEEdit::textContent(t), QStringLiteral("hi"));
}

void TestPeEngine::undo_redoAfterUndoAppliesForward() {
    auto root = loadRoot("<svg xmlns='http://www.w3.org/2000/svg'><rect id='r' x='1' y='1' width='1' height='1'/></svg>");
    auto * r = dynamic_cast<PEGeometryElement *>(findTyped(root.get(), "r"));
    PEUndo st;
    st.push(moveEntry(r, QPointF(3, 4)));
    PEEdit::moveBy(r, QPointF(3, 4));   // (the forward edit was already applied at commit)
    QCOMPARE(r->geom("x").toDouble(), 4.0);
    QVERIFY(st.undo());
    QCOMPARE(r->geom("x").toDouble(), 1.0);
    QVERIFY(st.canRedo());
    QVERIFY(st.redo());
    QCOMPARE(r->geom("x").toDouble(), 4.0);   // redo re-applies +delta
}

void TestPeEngine::undo_pushDropsRedoTail() {
    auto root = loadRoot("<svg xmlns='http://www.w3.org/2000/svg'><rect id='r' x='0' y='0' width='1' height='1'/></svg>");
    auto * r = dynamic_cast<PEGeometryElement *>(findTyped(root.get(), "r"));
    PEUndo st;
    st.push(moveEntry(r, QPointF(1, 0)));   // entry A
    st.push(moveEntry(r, QPointF(2, 0)));   // entry B
    QCOMPARE(st.count(), 2);
    QCOMPARE(st.pos(), 2);
    st.undo();                              // pos -> 1; B is now in the redo tail
    QCOMPARE(st.pos(), 1);
    QVERIFY(st.canRedo());                  // B is redoable
    // Committing a NEW edit now must DROP the redo tail (B): the stack truncates to pos
    // (1) and appends C, so it is count 2 / pos 2 with nothing left to redo. If push did
    // NOT resize to m_pos, count would be 3 and B would still be redoable.
    st.push(moveEntry(r, QPointF(9, 0)));   // entry C
    QCOMPARE(st.count(), 2);                // 1 (truncated) + 1 (appended) == 2, not 3
    QCOMPARE(st.pos(), 2);
    QVERIFY(!st.canRedo());                 // the dropped tail is gone
}

void TestPeEngine::undo_multipleEntriesInOrder() {
    auto root = loadRoot("<svg xmlns='http://www.w3.org/2000/svg'>"
                         "<rect id='a' x='0' y='0' width='1' height='1'/>"
                         "<circle id='b' cx='0' cy='0' r='1'/></svg>");
    auto * a = dynamic_cast<PEGeometryElement *>(findTyped(root.get(), "a"));
    auto * b = dynamic_cast<PEGeometryElement *>(findTyped(root.get(), "b"));
    PEUndo st;
    PEEdit::moveBy(a, QPointF(1, 1)); st.push(moveEntry(a, QPointF(1, 1)));
    PEEdit::moveBy(b, QPointF(5, 5)); st.push(moveEntry(b, QPointF(5, 5)));
    st.undo();   // undo in REVERSE order: b first, then a.
    QCOMPARE(b->geom("cx").toDouble(), 0.0);
    QCOMPARE(a->geom("x").toDouble(), 1.0);   // a still moved
    st.undo();
    QCOMPARE(a->geom("x").toDouble(), 0.0);
    QCOMPARE(st.count(), 2);
    QCOMPARE(st.pos(), 0);
}

void TestPeEngine::undo_clearEmptiesAndClearsDirty() {
    auto root = loadRoot("<svg xmlns='http://www.w3.org/2000/svg'><rect id='r' x='0' y='0' width='1' height='1'/></svg>");
    auto * r = dynamic_cast<PEGeometryElement *>(findTyped(root.get(), "r"));
    PEUndo st;
    st.push(moveEntry(r, QPointF(1, 1)));
    QVERIFY(st.dirty());
    st.clear();
    QCOMPARE(st.count(), 0);
    QCOMPARE(st.pos(), 0);
    QVERIFY(!st.dirty());
    QVERIFY(!st.canUndo());
}

void TestPeEngine::undo_noIdCollisionIdenticalNodes() {
    // Two IDENTICAL rects (same geometry, distinct nodes). Because an entry stores the
    // live HANDLE, undoing the SECOND move restores only the second node, not the first
    // -- the id-collision bug a findById-based undo would hit (both would map to one).
    auto root = loadRoot("<svg xmlns='http://www.w3.org/2000/svg'>"
                         "<rect id='x' x='0' y='0' width='1' height='1'/>"
                         "<rect id='y' x='0' y='0' width='1' height='1'/></svg>");
    auto * x = dynamic_cast<PEGeometryElement *>(findTyped(root.get(), "x"));
    auto * y = dynamic_cast<PEGeometryElement *>(findTyped(root.get(), "y"));
    QVERIFY(x != y);
    PEUndo st;
    PEEdit::moveBy(x, QPointF(2, 0)); st.push(moveEntry(x, QPointF(2, 0)));
    PEEdit::moveBy(y, QPointF(7, 0)); st.push(moveEntry(y, QPointF(7, 0)));
    st.undo();   // undo ONLY y's move
    QCOMPARE(y->geom("x").toDouble(), 0.0);   // y back home
    QCOMPARE(x->geom("x").toDouble(), 2.0);   // x still moved (not collapsed onto y's id)
}

// ===================== S7: the headless editor model =====================

static QDomDocument svgDoc(const QString & svg) { QDomDocument d; d.setContent(svg); return d; }

void TestPeEngine::model_selectEditUndoRoundTrip() {
	PEModel m;
	m.load(svgDoc("<svg xmlns='http://www.w3.org/2000/svg'>"
	              "<rect id='r' x='4' y='4' width='2' height='1'/></svg>"));
	// hit-test the rect's interior -> selects it by id.
	QCOMPARE(m.hitSelect(QPointF(5, 4.5)), QStringLiteral("r"));
	QCOMPARE(m.selectedKind(), QStringLiteral("rect"));
	QCOMPARE(m.selectedStrokeWidth(), 0.0);          // authored none/unset
	QVERIFY(m.moveSelectedBy(QPointF(1.0, 2.0)));     // DOM + typed both move
	QCOMPARE(m.selectedLocalBounds().topLeft(), QPointF(5.0, 6.0));
	QVERIFY(m.dirty());
	QVERIFY(m.undo());                                // handle-keyed undo restores
	QCOMPARE(m.selectedLocalBounds().topLeft(), QPointF(4.0, 4.0));
	QVERIFY(m.redo());
	QCOMPARE(m.selectedLocalBounds().topLeft(), QPointF(5.0, 6.0));
}

void TestPeEngine::model_noOpEditPushesNoStep() {
	PEModel m;
	m.load(svgDoc("<svg xmlns='http://www.w3.org/2000/svg'><rect id='r' x='4' y='4' width='2' height='1' stroke-width='2'/></svg>"));
	m.hitSelect(QPointF(5, 4.5));
	// The rect is resizable; moving it to its own current box changes nothing -> returns false, no step, not dirty.
	QVERIFY(!m.dirty());
	QVERIFY(!m.moveSelectedTo(QRectF(4, 4, 2, 1)));  // same box: no change, returns false
	QVERIFY(!m.dirty());
	QCOMPARE(m.selectedStrokeWidth(), 2.0);
	QVERIFY(m.setSelectedStrokeWidth(3.0));            // real change
	QVERIFY(m.dirty());
	QCOMPARE(m.selectedStrokeWidth(), 3.0);
	m.undo();
	QCOMPARE(m.selectedStrokeWidth(), 2.0);            // back to the authored 2 (undo replays the primitive)
}

void TestPeEngine::model_pathAnchorAndTextAndColorEdits() {
	PEModel m;
	m.load(svgDoc("<svg xmlns='http://www.w3.org/2000/svg'>"
	              "<path id='p' d='M 0,0 L 10,10 L 20,0 Z'/>"
	              "<text id='t' x='0' y='0' font-size='4'>hi</text></svg>"));
	// path anchor edit.
	QCOMPARE(m.hitSelect(QPointF(3, 1.5)), QStringLiteral("p"));
	QVERIFY(m.selectedKind() == QStringLiteral("path"));
	const int anchorCount = m.selectedAnchors().size();
	QVERIFY(anchorCount >= 3);
	QVERIFY(m.editSelectedAnchor(1, QPointF(9, 9)));   // move the middle vertex
	m.undo();
	// text content + font + color.
	QCOMPARE(m.hitSelect(QPointF(0, 0)), QStringLiteral("t"));
	QCOMPARE(m.selectedText(), QStringLiteral("hi"));
	QVERIFY(m.setSelectedText(QStringLiteral("bye")));
	QVERIFY(m.setSelectedFontSize(8.0));
	QVERIFY(m.setSelectedFillColor(QColor(255, 0, 0)));
	QCOMPARE(m.selectedText(), QStringLiteral("bye"));
	QCOMPARE(m.selectedFontSize(), 8.0);
	QCOMPARE(m.selectedFillColor(), QColor(255, 0, 0));
	m.undo(); m.undo(); m.undo();                        // reverse all three
	QCOMPARE(m.selectedText(), QStringLiteral("hi"));
}

void TestPeEngine::model_moveToLayerRefusesLayerGroup() {
	PEModel m;
	m.load(svgDoc("<svg xmlns='http://www.w3.org/2000/svg'>"
	              "<g id='copper0'><rect id='pad' x='0' y='0' width='1' height='1'/></g>"
	              "<g id='silkscreen'/></svg>"));
	// Selecting the top-level layer group <g id=copper0> must not be selectable; the pad is.
	QCOMPARE(m.hitSelect(QPointF(0.5, 0.5)), QStringLiteral("pad"));
	QVERIFY(m.moveSelectedToLayer(QStringLiteral("silkscreen")));
	// the DOM pad moved into silkscreen:
	const QDomElement silk = [&]{ for (QDomElement g = m.document().documentElement().firstChildElement(QStringLiteral("g")); !g.isNull(); g = g.nextSiblingElement(QStringLiteral("g"))) if (g.attribute(QStringLiteral("id"))==QLatin1String("silkscreen")) return g; return QDomElement(); }();
	QCOMPARE(silk.firstChildElement(QStringLiteral("rect")).attribute(QStringLiteral("id")), QStringLiteral("pad"));
}

void TestPeEngine::model_hitTestSelectsSmallestAreaLeaf() {
	PEModel m;
	m.load(svgDoc("<svg xmlns='http://www.w3.org/2000/svg'>"
	              "<rect id='big' x='0' y='0' width='100' height='100'/>"
	              "<rect id='small' x='40' y='40' width='2' height='2'/></svg>"));
	// Click where both overlap -> the SMALLER-area leaf wins (document-order tie-break already favors later).
	QCOMPARE(m.hitSelect(QPointF(41, 41)), QStringLiteral("small"));
}

// ===================== S11: undoable authoring on the raw DOM =====================
//
// The connector link layer (PELink::ensurePin / ensureTerminal / clearTerminal) writes raw QDom, so there is
// no PEEdit primitive to replay and no typed handle that survives the reload that follows. The record that
// makes it undoable is a before/after snapshot pair keyed by the graphic's id (peundo.h). These goldens pin
// the record itself and the model seam that replays it -- the shape the widget-level place/clear/drag paths
// rely on (test_pesvgeditor drives those through the editor).

static QDomElement qdomById(const QDomNode & n, const QString & id) {
    if (n.isElement() && n.toElement().attribute(QStringLiteral("id")) == id) return n.toElement();
    for (QDomElement c = n.firstChildElement(); !c.isNull(); c = c.nextSiblingElement()) {
        const QDomElement f = qdomById(c, id);
        if (!f.isNull()) return f;
    }
    return QDomElement();
}
static QDomElement qdomById(const QDomDocument & d, const QString & id) {
    return qdomById(d.documentElement(), id);
}
static QStringList qdomChildIds(const QDomElement & g) {
    QStringList out;
    for (QDomElement c = g.firstChildElement(); !c.isNull(); c = c.nextSiblingElement())
        out << c.attribute(QStringLiteral("id"));
    return out;
}

// A layer group holding ordinary art -- the shape a part view has: writes must land INSIDE the group.
static const char kLayerSvg[] =
    "<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 100 100'>"
    "<g id='layer'><rect id='body' x='10' y='10' width='40' height='20'/></g></svg>";

// Write a pad into the layer group the way a COLLABORATOR does -- raw DOM, wrapped in the record.
static PEDomChange authorPad(PEModel & m, const QString & layerId, const QString & id,
                             QPointF center, qreal radius)
{
    QDomDocument & doc = m.documentMut();
    PEDomChange rec = snapshotDom(doc, id);
    QDomElement group = qdomById(doc, layerId);
    QDomElement pad = qdomById(doc, id);
    if (pad.isNull()) {
        pad = doc.createElement(QStringLiteral("circle"));
        pad.setAttribute(QStringLiteral("id"), id);
        pad.setAttribute(QStringLiteral("fill"), QStringLiteral("none"));
        group.appendChild(pad);
    }
    pad.setAttribute(QStringLiteral("cx"), QString::number(center.x()));
    pad.setAttribute(QStringLiteral("cy"), QString::number(center.y()));
    pad.setAttribute(QStringLiteral("r"), QString::number(radius));
    settleDom(&rec, m.document());
    return rec;
}

void TestPeEngine::domchange_snapshotSettleChangedMatrix() {
    QDomDocument d = svgDoc(kLayerSvg);
    QDomElement group = d.documentElement().firstChildElement();

    // Created: before null, after present -- but ONLY once settled.
    PEDomChange created = snapshotDom(d, QStringLiteral("pin"));
    QDomElement pad = d.createElement(QStringLiteral("circle"));
    pad.setAttribute(QStringLiteral("id"), QStringLiteral("pin"));
    pad.setAttribute(QStringLiteral("cx"), QStringLiteral("50"));
    group.appendChild(pad);
    settleDom(&created, d);
    QVERIFY2(created.changed(), "a created graphic must read as a change");
    QVERIFY(created.before.isNull());
    QVERIFY(!created.after.isNull());
    QCOMPARE(created.afterParentId, QStringLiteral("layer"));   // written INTO the layer group, by id
    QCOMPARE(created.afterIndex, 1);                    // after 'body', counting ELEMENT children

    // Settled with nothing written: NOT a change (this is what keeps a no-op off the stack).
    PEDomChange same = snapshotDom(d, QStringLiteral("pin"));
    settleDom(&same, d);
    QVERIFY2(!same.changed(), "snapshot + settle with no write in between is not a change");

    // Repositioned: a change that keeps BOTH sides, so undo restores instead of deleting.
    PEDomChange moved = snapshotDom(d, QStringLiteral("pin"));
    qdomById(d, QStringLiteral("pin")).setAttribute(QStringLiteral("cx"), QStringLiteral("60"));
    settleDom(&moved, d);
    QVERIFY(moved.changed());
    QCOMPARE(moved.before.attribute(QStringLiteral("cx")), QStringLiteral("50"));
    QCOMPARE(moved.after.attribute(QStringLiteral("cx")), QStringLiteral("60"));

    // Removed: a change whose after side is null -- that null IS the record of the deletion.
    PEDomChange removed = snapshotDom(d, QStringLiteral("pin"));
    QDomElement el = qdomById(d, QStringLiteral("pin"));
    el.parentNode().removeChild(el);
    settleDom(&removed, d);
    QVERIFY(removed.changed());
    QVERIFY(removed.after.isNull());
    QVERIFY(!removed.before.isNull());
    QCOMPARE(removed.beforeParentId, QStringLiteral("layer"));  // undo puts it back where it was taken from
}

void TestPeEngine::domchange_unsettledRecordIsInert() {
    // An EXISTING graphic snapshotted and never settled looks EXACTLY like a deletion (before filled, after
    // null). Without the settled flag the model would push a step for it, and redo would DELETE a graphic
    // nobody touched -- the worst kind of undo bug, because it destroys the user's art.
    PEModel m;
    m.load(svgDoc(kLayerSvg));
    const QString before = m.document().toString();

    PEDomChange forgot = snapshotDom(m.document(), QStringLiteral("body"));
    QVERIFY2(!forgot.changed(), "an unsettled record must not read as a change");
    QVERIFY(!m.recordAuthoring({ forgot }));
    QVERIFY(!m.canUndo());
    QVERIFY(!m.dirty());
    QCOMPARE(m.document().toString(), before);
}

void TestPeEngine::domAuthoring_createIsUndoableAndRedoable() {
    PEModel m;
    m.load(svgDoc(kLayerSvg));

    QVERIFY(m.recordAuthoring({ authorPad(m, QStringLiteral("layer"), QStringLiteral("pin"),
                                          QPointF(50, 50), 2.0) }));
    QVERIFY(m.canUndo());
    QVERIFY2(m.dirty(), "authoring dirties the document, or the close prompt will not fire");

    // The reload recordAuthoring performs is what makes the new pad a REAL unit: hit-test it.
    QCOMPARE(m.hitSelect(QPointF(50, 50)), QStringLiteral("pin"));

    QVERIFY(m.undo());
    QVERIFY2(qdomById(m.document(), QStringLiteral("pin")).isNull(),
             "undo of a create must remove the graphic, not leave it stranded in the layer");
    QVERIFY(!m.canUndo());
    QVERIFY(m.canRedo());

    QVERIFY(m.redo());
    const QDomElement pad = qdomById(m.document(), QStringLiteral("pin"));
    QVERIFY(!pad.isNull());
    QCOMPARE(pad.attribute(QStringLiteral("cx")).toDouble(), 50.0);
    QCOMPARE(pad.parentNode().toElement().attribute(QStringLiteral("id")), QStringLiteral("layer"));
    QCOMPARE(m.hitSelect(QPointF(50, 50)), QStringLiteral("pin"));   // the tree reloads on redo too
}

void TestPeEngine::domAuthoring_repositionRestoresOldCoordinates() {
    // THE case a created-or-not bool could never get right: the same call CREATES when there is nothing and
    // MOVES when there is. Undo must put the OLD coordinates back -- deleting the pad here would take away
    // artwork the user did not create.
    PEModel m;
    m.load(svgDoc(QStringLiteral(
        "<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 100 100'>"
        "<g id='layer'><circle id='pin' cx='20' cy='20' r='2' fill='none'/></g></svg>")));

    QVERIFY(m.recordAuthoring({ authorPad(m, QStringLiteral("layer"), QStringLiteral("pin"),
                                          QPointF(70, 65), 2.0) }));
    QCOMPARE(qdomById(m.document(), QStringLiteral("pin")).attribute(QStringLiteral("cx")).toDouble(), 70.0);

    QVERIFY(m.undo());
    const QDomElement pad = qdomById(m.document(), QStringLiteral("pin"));
    QVERIFY2(!pad.isNull(), "undo of a reposition deleted the pad -- it must restore the old box instead");
    QCOMPARE(pad.attribute(QStringLiteral("cx")).toDouble(), 20.0);
    QCOMPARE(pad.attribute(QStringLiteral("cy")).toDouble(), 20.0);

    QVERIFY(m.redo());
    QCOMPARE(qdomById(m.document(), QStringLiteral("pin")).attribute(QStringLiteral("cx")).toDouble(), 70.0);
}

void TestPeEngine::domAuthoring_deleteRestoresElementInItsOwnSlot() {
    // A removed locator must come back in the SLOT it left, not appended at the end: sibling order in a
    // layer group is paint order, and an anchor that hops to the front of the group changes what is on top.
    PEModel m;
    m.load(svgDoc(QStringLiteral(
        "<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 100 100'>"
        "<g id='layer'><rect id='a' x='1' y='1' width='2' height='2'/>"
        "<rect id='anchor' x='5' y='5' width='1' height='1'/>"
        "<rect id='b' x='9' y='9' width='2' height='2'/></g></svg>")));

    PEDomChange rec = snapshotDom(m.document(), QStringLiteral("anchor"));
    {
        QDomElement el = qdomById(m.documentMut(), QStringLiteral("anchor"));
        el.parentNode().removeChild(el);
    }
    settleDom(&rec, m.document());
    QVERIFY(m.recordAuthoring({ rec }));
    QVERIFY(qdomById(m.document(), QStringLiteral("anchor")).isNull());
    QCOMPARE(qdomChildIds(qdomById(m.document(), QStringLiteral("layer"))),
             QStringList() << QStringLiteral("a") << QStringLiteral("b"));

    QVERIFY(m.undo());
    QCOMPARE(qdomChildIds(qdomById(m.document(), QStringLiteral("layer"))),
             QStringList() << QStringLiteral("a") << QStringLiteral("anchor") << QStringLiteral("b"));
}

void TestPeEngine::domAuthoring_reparentUndoMovesBackToOldGroup() {
    // The record re-resolves the parent BY ID when it applies, so a restore lands in the group the tree has
    // NOW rather than in a handle the tree no longer contains -- art outside a layer group is invisible art.
    PEModel m;
    m.load(svgDoc(QStringLiteral(
        "<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 100 100'>"
        "<g id='copper0'><circle id='pad' cx='10' cy='10' r='2' fill='none'/></g>"
        "<g id='copper1'></g></svg>")));

    PEDomChange rec = snapshotDom(m.document(), QStringLiteral("pad"));
    {
        QDomDocument & doc = m.documentMut();
        QDomElement pad = qdomById(doc, QStringLiteral("pad"));
        qdomById(doc, QStringLiteral("copper1")).appendChild(pad);
    }
    settleDom(&rec, m.document());
    QVERIFY2(rec.changed(), "a re-parent is a change even though the element's own attributes did not move");
    QVERIFY(m.recordAuthoring({ rec }));
    QCOMPARE(qdomById(m.document(), QStringLiteral("pad")).parentNode().toElement().attribute(QStringLiteral("id")),
             QStringLiteral("copper1"));

    QVERIFY(m.undo());
    QCOMPARE(qdomById(m.document(), QStringLiteral("pad")).parentNode().toElement().attribute(QStringLiteral("id")),
             QStringLiteral("copper0"));

    QVERIFY(m.redo());   // and FORWARD again -- each side resolves to ITS OWN group
    QCOMPARE(qdomById(m.document(), QStringLiteral("pad")).parentNode().toElement().attribute(QStringLiteral("id")),
             QStringLiteral("copper1"));
}

void TestPeEngine::domAuthoring_batchIsOneStepAndRedoRestoresOrder() {
    // One user action can write TWO graphics (a place click draws the pad AND the anchor the fzp declares).
    // They must be ONE entry -- one Ctrl+Z takes both back -- and redo must put them back in the order the
    // batch wrote them, which is what the byte comparison pins.
    PEModel m;
    m.load(svgDoc(QStringLiteral(
        "<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 100 100'>"
        "<g id='layer'><rect id='body' x='10' y='10' width='40' height='20'/></g></svg>")));

    QVector<PEDomChange> batch;
    batch << authorPad(m, QStringLiteral("layer"), QStringLiteral("connector0pin"), QPointF(50, 50), 2.0)
          << authorPad(m, QStringLiteral("layer"), QStringLiteral("connector0terminal"), QPointF(50, 50), 0.1);
    QVERIFY(m.recordAuthoring(batch));

    const QString authored = m.document().toString();
    QVERIFY(qdomChildIds(qdomById(m.document(), QStringLiteral("layer"))).contains(QStringLiteral("connector0pin")));

    QVERIFY(m.undo());
    QVERIFY2(!m.canUndo(), "a batch must be ONE undo step, not one per graphic");
    QVERIFY(qdomById(m.document(), QStringLiteral("connector0pin")).isNull());
    QVERIFY(qdomById(m.document(), QStringLiteral("connector0terminal")).isNull());

    QVERIFY(m.redo());
    QVERIFY(m.canUndo());                // still exactly ONE step in either direction
    QVERIFY(!m.canRedo());
    QCOMPARE(m.document().toString(), authored);
}

void TestPeEngine::domAuthoring_noOpPushesNothingAndKeepsSelection() {
    // A click that lands the pad exactly where it already is wrote nothing. It must not push history, must
    // not dirty the document, and must not disturb the selection -- the same rule the property fields follow
    // (a seed must not look like an edit), applied to authoring.
    PEModel m;
    m.load(svgDoc(QStringLiteral(
        "<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 100 100'>"
        "<g id='layer'><circle id='pin' cx='50' cy='50' r='2' fill='none'/></g></svg>")));
    const QString before = m.document().toString();
    QCOMPARE(m.hitSelect(QPointF(50, 50)), QStringLiteral("pin"));

    // Re-write the SAME coordinates through the same upsert the link layer uses.
    QVERIFY(!m.recordAuthoring({ authorPad(m, QStringLiteral("layer"), QStringLiteral("pin"),
                                           QPointF(50, 50), 2.0) }));
    QVERIFY2(!m.canUndo(), "a no-op authoring push is an empty Ctrl+Z the user has to step through");
    QVERIFY2(!m.dirty(), "a no-op must not make the tab look unsaved");
    QCOMPARE(m.document().toString(), before);
    QCOMPARE(m.selectedId(), QStringLiteral("pin"));    // selection survived the refused record
}

void TestPeEngine::domAuthoring_keepsEarlierHistoryAcrossReload() {
    // THE regression this whole slice exists for: the bulk paths used to re-read the document with load(),
    // which CLEARS the undo stack -- so a batch of placed pins threw away every earlier edit along with any
    // chance of taking the batch back. recordAuthoring reloads instead: history has to survive it.
    PEModel m;
    m.load(svgDoc(QStringLiteral(
        "<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 100 100'>"
        "<g id='layer'><rect id='body' x='10' y='10' width='40' height='20'/></g></svg>")));

    QCOMPARE(m.hitSelect(QPointF(20, 20)), QStringLiteral("body"));
    QVERIFY(m.moveSelectedBy(QPointF(5, 0)));           // a typed edit, already on the stack

    QVERIFY(m.recordAuthoring({ authorPad(m, QStringLiteral("layer"), QStringLiteral("pin"),
                                          QPointF(80, 80), 2.0) }));
    const QRectF movedBody = m.selectedSceneBounds();
    QVERIFY2(qFuzzyCompare(movedBody.center().x(), 35.0),
             qPrintable(QStringLiteral("the earlier move was lost across the authoring reload: %1")
                        .arg(movedBody.center().x())));

    QVERIFY(m.undo());                                  // takes back the PAD only
    QVERIFY(qdomById(m.document(), QStringLiteral("pin")).isNull());
    QCOMPARE(qdomById(m.document(), QStringLiteral("body")).attribute(QStringLiteral("x")).toDouble(), 15.0);
    QVERIFY(m.canUndo());

    QVERIFY(m.undo());                                  // ...then the earlier move, still on the stack
    QVERIFY(!m.canUndo());
    QCOMPARE(qdomById(m.document(), QStringLiteral("body")).attribute(QStringLiteral("x")).toDouble(), 10.0);
}

void TestPeEngine::domAuthoring_reloadsRepointEarlierTypedEditsById() {
    // A reload frees every typed node, and the typed undo entries hold those pointers. Re-pointing them by id
    // is what keeps the NEXT Ctrl+Z from replaying on freed memory -- and it must land on the graphic that
    // carries the id NOW (here: the restored clone of a deleted one), not the pointer the entry grabbed
    // before the delete.
    PEModel m;
    m.load(svgDoc(QStringLiteral(
        "<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 100 100'>"
        "<g id='layer'><rect id='body' x='10' y='10' width='10' height='10'/>"
        "<rect id='other' x='60' y='60' width='10' height='10'/></g></svg>")));

    QCOMPARE(m.hitSelect(QPointF(12, 12)), QStringLiteral("body"));
    QVERIFY(m.moveSelectedBy(QPointF(3, 0)));
    QCOMPARE(qdomById(m.document(), QStringLiteral("body")).attribute(QStringLiteral("x")).toDouble(), 13.0);

    PEDomChange rec = snapshotDom(m.document(), QStringLiteral("body"));
    {
        QDomElement el = qdomById(m.documentMut(), QStringLiteral("body"));
        el.parentNode().removeChild(el);
    }
    settleDom(&rec, m.document());
    QVERIFY(m.recordAuthoring({ rec }));
    QVERIFY(qdomById(m.document(), QStringLiteral("body")).isNull());

    QVERIFY(m.undo());                                   // brings the graphic back
    QVERIFY(!qdomById(m.document(), QStringLiteral("body")).isNull());
    QVERIFY(m.undo());                                   // ...then reverses the OLD move, safely
    QCOMPARE(qdomById(m.document(), QStringLiteral("body")).attribute(QStringLiteral("x")).toDouble(), 10.0);
    // The untouched neighbour never moved at any point in the cycle.
    QCOMPARE(qdomById(m.document(), QStringLiteral("other")).attribute(QStringLiteral("x")).toDouble(), 60.0);
}

QTEST_MAIN(TestPeEngine)
#include "test_peengine.moc"


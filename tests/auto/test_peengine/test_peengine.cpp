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
    void geom_resistorBodyNineLinesBecomeNineNodes();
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

QTEST_MAIN(TestPeEngine)
#include "test_peengine.moc"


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

#include "petransform.h"

#include <QTransform>
#include <QStringList>
#include <QRegularExpression>
#include <QtMath>   // M_PI, qTan
#include <cmath>    // std::sin/cos/acos/atan2/sqrt/hypot for the arc->cubic conversion
#include <QPainterPath>
#include <QVariant>
#include <QObject>

#include "pepath.h"
#include "../svg/svgpathlexer.h"
#include "../svg/svgpathparser.h"
#include "../svg/svgpathrunner.h"

// P10: the app's path decode is signal-driven (SVGPathRunner::commandSignal is a SIGNAL, connected via
// the SIGNAL/SLOT string form -- see svgfilesplitter.cpp). This QObject adapter receives each decoded
// command and fills a QPainterPath; it is the receiver for that connect inside shapeFromElement. It lives
// here (the .cpp) so moc keys on this source file -- a Q_OBJECT class declared in a header wired into the
// aggregate build trips the qmake path-keying hazard in AGENTS.md section 5.
class PEPathShapeAdapter : public QObject {
    Q_OBJECT
public:
    explicit PEPathShapeAdapter(QPainterPath * out) : m_out(out) {}
    QPainterPath * m_out = nullptr;
    QPointF m_cursor{0, 0};
    QPointF m_subpathStart{0, 0};
    QChar m_lastCurve;      // 'C'/'S'/'Q'/'T' (upper) for S/T reflection; null otherwise
    QPointF m_lastControl{0, 0};

public Q_SLOTS:
    void onCommand(QChar command, bool relative, QList<double> & args, void * userData);
};

// A number in canonical path/geometry form: trailing-zero-stripped decimal, no exponent, matching
// the QString::number(double) the rest of the pe* plumbing emits.
static QString fmtNum(double d) {
    return QString::number(d);
}

// SVG elliptical arc (A/a) -> a sequence of cubic Beziers appended to `path`. This is Fritzing's PE
// re-implementation of the SVG arc command; the renderer previously had NO 'A' case, so every arc
// silently dropped -- which turned a pad-with-drill-hole (`...M..a..a..z`, an outer square plus a round
// hole) into a solid filled quad (the "lightning bolt"). The endpoint-parameterisation -> centre-
// parameterisation conversion and the cubic subdivision follow the SVG 1.1 F.6 spec (and the canonical
// Qt QPainterPath::arcTo construction, which Fritzing itself relies on elsewhere).
static void arcToCubics(QPainterPath * path, QPointF start, QPointF end,
                        double rx, double ry, double xAxisRotDeg, bool largeArc, bool sweepFlag)
{
    rx = std::fabs(rx); ry = std::fabs(ry);
    if (rx == 0.0 || ry == 0.0) { path->lineTo(end); return; } // degenerate radii -> straight line

    // F.6.5.6 -- an arc whose endpoint EQUALS its startpoint is a FULL ELLIPSE, not a zero-length no-op. The
    // old code early-returned (`if (start == end) return;`) and dropped the whole disc, so a single self-closing
    // arc (how a gem/pin icon disc is authored) vanished and the pin read as a "pac-man". A self-closing arc has
    // no defined chord/rotation to recover a centre from, so the disc is the r=rx×ry ellipse centred on the
    // author's own point (= the start). Emit it as 4 axis-aligned quadrant cubics (right->bottom->left->top,
    // CCW under y-down for sweep=0 and CW for sweep=1) with the quarter-circle magic number k.
    if (QLineF(start, end).length() < 1e-6) {
        const double k = 0.5522847498307936;
        const QPointF C = start;                          // centre of the self-closing arc's disc
        const QPointF R(C.x() + rx, C.y());
        const QPointF B(C.x(), C.y() + ry);
        const QPointF L(C.x() - rx, C.y());
        const QPointF T(C.x(), C.y() - ry);
        const double kx = rx * k, ky = ry * k;
        // c1 leaving `a` toward `b`: along a's tangent (horizontal at a side point, vertical at top/bottom),
        // signed toward b. c2 of the same arc at `b`: the tangent at b back from a.
        auto c1of = [&](const QPointF & a, const QPointF & b) {
            return (a.y() == C.y()) ? QPointF(a.x(), a.y() + (b.y() >= a.y() ? ky : -ky))
                                    : QPointF(a.x() + (b.x() >= a.x() ? kx : -kx), a.y());
        };
        auto c2of = [&](const QPointF & a, const QPointF & b) {
            return (b.y() == C.y()) ? QPointF(b.x() + (a.x() >= b.x() ? kx : -kx), b.y())
                                    : QPointF(b.x(), b.y() + (a.y() >= b.y() ? ky : -ky));
        };
        QVector<QPointF> order = sweepFlag ? (QVector<QPointF>{R, B, L, T}) : (QVector<QPointF>{R, T, L, B});
        path->moveTo(R);
        for (int i = 0; i < 4; ++i) {
            const QPointF a = order[i];
            const QPointF b = order[(i + 1) % 4];
            path->cubicTo(c1of(a, b), c2of(a, b), b);
        }
        path->closeSubpath();
        return;
    }

    const double phi = qDegreesToRadians(xAxisRotDeg);
    const double cosPhi = std::cos(phi), sinPhi = std::sin(phi);

    // F.6.5.1 -- transform the midpoint into the unit circle frame.
    const QPointF d((start.x() - end.x()) / 2.0, (start.y() - end.y()) / 2.0);
    const double x1 =  cosPhi * d.x() + sinPhi * d.y();
    const double y1 = -sinPhi * d.x() + cosPhi * d.y();

    double lambda = (x1 * x1) / (rx * rx) + (y1 * y1) / (ry * ry);
    if (lambda > 1.0) { const double s = std::sqrt(lambda); rx *= s; ry *= s; }   // F.6.5.2 -- scale radii

    // F.6.5.3 -- centre in the unit circle frame.
    double sign = (largeArc != sweepFlag) ? 1.0 : -1.0;
    double num = rx * rx * ry * ry - rx * rx * y1 * y1 - ry * ry * x1 * x1;   // (rx^2 ry^2 - rx^2 y1^2 - ry^2 x1^2)
    if (num < 0.0) num = 0.0;
    const double co = sign * std::sqrt(num / (rx * rx * y1 * y1 + ry * ry * x1 * x1));
    const double cxp = co * ( rx * y1);
    const double cyp = co * (-ry * x1);

    // F.6.5.4 -- centre in user space.
    QPointF C((cosPhi * cxp - sinPhi * cyp) + (start.x() + end.x()) / 2.0,
              (sinPhi * cxp + cosPhi * cyp) + (start.y() + end.y()) / 2.0);

    // Near-full-arc guard: raw F.6.5.3 is ill-conditioned as the chord ->0 (numerator and denominator both ->0),
    // so a tiny chord resolves the centre to garbage (this part resolved to x=-5.6e7, blanking the tab). When the
    // endpoints nearly coincide (near-full arc) but the resolved centre sits absurdly far (>1.5r) from the endpoint
    // midpoint, reject the spurious root and use the midpoint -- which is the intended centre for a (near-)full disc.
    const double rmax = qMax(rx, ry);
    const QPointF mid((start.x() + end.x()) / 2.0, (start.y() + end.y()) / 2.0);
    if (std::hypot(start.x() - end.x(), start.y() - end.y()) < rmax &&
        QLineF(mid, C).length() > 1.5 * rmax) {
        C = mid;
    }

    auto angle = [](double ux, double uy, double vx, double vy) {
        const double dot = ux * vx + uy * vy;
        const double len = std::hypot(ux, uy) * std::hypot(vx, vy);
        double a = std::acos(qBound(-1.0, dot / len, 1.0));
        if (ux * vy - uy * vx < 0.0) a = -a;
        return a;
    };
    const double theta1 = angle(1.0, 0.0, (x1 - cxp) / rx, (y1 - cyp) / ry);
    double dTheta = angle((x1 - cxp) / rx, (y1 - cyp) / ry, (-x1 - cxp) / rx, (-y1 - cyp) / ry);
    if (!sweepFlag && dTheta > 0.0)      dTheta -= 2.0 * M_PI;
    else if (sweepFlag && dTheta < 0.0)  dTheta += 2.0 * M_PI;

    // Subdivide into <=90 degree arcs, each cubic's control handles from the tangent (Qt's arcTo formula).
    const int segs = qMax(1, static_cast<int>(std::ceil(std::fabs(dTheta) / (M_PI / 2.0))));
    const double delta = dTheta / segs;
    const double alpha = std::sin(delta) * (std::sqrt(4.0 + 3.0 * std::tan(delta / 2.0) * std::tan(delta / 2.0)) - 1.0) / 3.0;
    const double rot = phi;
    QPointF pt = start;
    for (int i = 0; i < segs; ++i) {
        const double t1 = theta1 + delta * i;
        const double t2 = theta1 + delta * (i + 1);
        const double cos1 = std::cos(t1), sin1 = std::sin(t1);
        const double cos2 = std::cos(t2), sin2 = std::sin(t2);
        auto toUser = [&](double rx_, double ry_, double ca, double sa) {
            return QPointF(C.x() + cosPhi * rx_ * ca - sinPhi * ry_ * sa,
                           C.y() + sinPhi * rx_ * ca + cosPhi * ry_ * sa);
        };
        Q_UNUSED(rot);
        const QPointF e2 = toUser(rx, ry, cos2, sin2);
        const QPointF d1(-rx * sin1, ry * cos1);            // tangent at t1 in ellipse frame
        const QPointF d2(-rx * sin2, ry * cos2);            // tangent at t2
        const QPointF c1 = toUser(rx, ry, cos1, sin1) + QPointF(cosPhi * d1.x() - sinPhi * d1.y(),
                                                                sinPhi * d1.x() + cosPhi * d1.y()) * alpha;
        const QPointF c2 = e2 - QPointF(cosPhi * d2.x() - sinPhi * d2.y(),
                                        sinPhi * d2.x() + cosPhi * d2.y()) * alpha;
        path->cubicTo(c1, c2, e2);
        pt = e2;
    }
    Q_UNUSED(pt);
}

// Forward for the branch dispatch in bakeInto (defined below).
static bool bakeIntoPoints(QDomElement & element, const QTransform & transform, const QString & tag);
static bool bakeIntoPath(QDomElement & element, const QTransform & transform);
static bool bakeIntoText(QDomElement & element, const QTransform & transform);

// Parse an SVG 'transform' string ("translate(1,2) scale(0.5,0.5) matrix(...) ...") into a QTransform
// by applying each primitive left-to-right.
static bool parseTransformList(const QString & ts, QTransform & out) {
    if (ts.trimmed().isEmpty()) return false;

    static const QRegularExpression prim(QStringLiteral(R"((matrix|translate|scale|rotate|skewX|skewY)\s*\(\s*([^)]*)\s*\))"));
    static const QRegularExpression sep(QStringLiteral("[\\s,]+"));
    QTransform result;
    int pos = 0;
    bool any = false;
    while (true) {
        QRegularExpressionMatch match;
        const int found = ts.indexOf(prim, pos, &match);
        if (found < 0) break;
        const QString fn = match.captured(1);
        const QStringList nums = match.captured(2).split(sep, Qt::SkipEmptyParts);
        const auto numAt = [&](int i, double def) { return i < nums.size() ? nums.at(i).toDouble() : def; };
        if (fn == QLatin1String("matrix") && nums.size() >= 6) {
            result = result * QTransform(nums.at(0).toDouble(), nums.at(1).toDouble(),
                                         nums.at(2).toDouble(), nums.at(3).toDouble(),
                                         nums.at(4).toDouble(), nums.at(5).toDouble());
        } else if (fn == QLatin1String("translate")) {
            result = result.translate(numAt(0, 0), numAt(1, 0));
        } else if (fn == QLatin1String("scale")) {
            const double sx = numAt(0, 1);
            result = result.scale(sx, numAt(1, sx));
        } else if (fn == QLatin1String("rotate")) {
            if (nums.size() >= 3) result = result.translate(numAt(0, 0), numAt(1, 0))
                                          .rotate(nums.at(2).toDouble())
                                          .translate(-numAt(0, 0), -numAt(1, 0));
            else                   result = result.rotate(numAt(0, 0));
        } else if (fn == QLatin1String("skewX")) {
            QTransform s; s.shear(qTan(nums.isEmpty() ? 0.0 : nums.at(0).toDouble() * M_PI / 180.0), 0);
            result = result * s;
        } else if (fn == QLatin1String("skewY")) {
            QTransform s; s.shear(0, qTan(nums.isEmpty() ? 0.0 : nums.at(0).toDouble() * M_PI / 180.0));
            result = result * s;
        } else {
            return false;   // unrecognized primitive / wrong arity
        }
        any = true;
        pos = found + match.capturedLength(0);
    }
    if (!any) return false;
    out = result;
    return true;
}

namespace PETransform {

bool parseTransform(const QString & transformString, QTransform & out) {
    return parseTransformList(transformString, out);
}

QTransform inheritedTransform(const QDomElement & element) {
    // Fold the ancestor <g> transforms plus the element's own transform into one absolute mapping.
    //
    // SVG nesting semantics: a local point p is mapped by the element's own transform FIRST, then each
    // ancestor's, innermost to outermost -- abs = G_outer * ... * G_inner * own * p.
    //
    // The walk below goes child->root, so it encounters 'own', then the inner <g>, then the outer <g>.
    // To reach the product above with factors arriving in that order, each new transform must be
    // PRE-multiplied: result = t * result. (The previous code did result = result * t, which composes the
    // chain backwards -- it applied the outermost transform first. Verified against ground truth: for
    // translate(10,20) > scale(2) > rect rotate(90), point (1,1) must map to (-42,22); result=result*t
    // yielded (-22,12).)
    QTransform result;

    const QString own = element.attribute(QStringLiteral("transform"));
    if (!own.isEmpty()) {
        QTransform t;
        if (parseTransformList(own, t)) result = t;   // own transform applies first
    }

    QDomNode node = element.parentNode();
    while (node.isElement()) {
        QDomElement pe = node.toElement();
        const QString ts = pe.attribute(QStringLiteral("transform"));
        QTransform t;
        if (!ts.isEmpty() && parseTransformList(ts, t)) {
            result = t * result;                       // pre-multiply: outer wraps inner
        }
        node = node.parentNode();
    }
    return result;
}

bool bakeInto(QDomElement & element, const QTransform & transform) {
    if (transform.isIdentity()) return false;
    const QString tag = element.tagName();
    if (tag == QLatin1String("rect") || tag == QLatin1String("image")) return bakeIntoPoints(element, transform, tag);
    if (tag == QLatin1String("line")) return bakeIntoPoints(element, transform, tag);
    if (tag == QLatin1String("circle") || tag == QLatin1String("ellipse")) return bakeIntoPoints(element, transform, tag);
    if (tag == QLatin1String("polyline") || tag == QLatin1String("polygon")) return bakeIntoPoints(element, transform, tag);
    if (tag == QLatin1String("path")) return bakeIntoPath(element, transform);
    if (tag == QLatin1String("text")) return bakeIntoText(element, transform);
    return false;   // group / unknown / unmodelled
}

bool flatten(QDomElement & element) {
    const QTransform t = inheritedTransform(element);
    if (t.isIdentity()) return false;
    if (!bakeInto(element, t)) return false;
    element.removeAttribute(QStringLiteral("transform"));
    return true;
}

}   // namespace PETransform

// ---- per-kind geometry rewrite (fold a resolved transform into an element's own attrs) ----

static bool bakeIntoPoints(QDomElement & element, const QTransform & transform, const QString & tag) {
    if (tag == QLatin1String("polyline") || tag == QLatin1String("polygon")) {
        const QString points = element.attribute(QStringLiteral("points"));
        if (points.trimmed().isEmpty()) return false;
        static const QRegularExpression sep(QStringLiteral("[\\s,]+"));
        const QStringList nums = points.split(sep, Qt::SkipEmptyParts);
        if (nums.count() < 2 || nums.count() % 2 != 0) return false;
        QStringList out;
        for (int i = 0; i < nums.count(); i += 2) {
            bool ok = false;
            const double x = nums.at(i).toDouble(&ok);
            if (!ok) return false;
            const double y = nums.at(i + 1).toDouble(&ok);
            if (!ok) return false;
            const QPointF p = transform.map(QPointF(x, y));
            out << QStringLiteral("%1,%2").arg(fmtNum(p.x()), fmtNum(p.y()));
        }
        element.setAttribute(QStringLiteral("points"), out.join(QLatin1Char(' ')));
        return true;
    }

    if (tag == QLatin1String("line")) {
        bool ok = false;
        const double x1 = element.attribute(QStringLiteral("x1")).toDouble(&ok); if (!ok) return false;
        const double y1 = element.attribute(QStringLiteral("y1")).toDouble(&ok); if (!ok) return false;
        const double x2 = element.attribute(QStringLiteral("x2")).toDouble(&ok); if (!ok) return false;
        const double y2 = element.attribute(QStringLiteral("y2")).toDouble(&ok); if (!ok) return false;
        const QPointF a = transform.map(QPointF(x1, y1));
        const QPointF b = transform.map(QPointF(x2, y2));
        element.setAttribute(QStringLiteral("x1"), fmtNum(a.x()));
        element.setAttribute(QStringLiteral("y1"), fmtNum(a.y()));
        element.setAttribute(QStringLiteral("x2"), fmtNum(b.x()));
        element.setAttribute(QStringLiteral("y2"), fmtNum(b.y()));
        return true;
    }

    if (tag == QLatin1String("rect") || tag == QLatin1String("image")) {
        bool ok = false;
        const double x = element.attribute(QStringLiteral("x")).toDouble(&ok);
        if (!ok) return false;
        const double y = element.attribute(QStringLiteral("y")).toDouble(&ok);
        if (!ok) return false;
        const double w = element.attribute(QStringLiteral("width")).toDouble(&ok);
        if (!ok) return false;
        const double h = element.attribute(QStringLiteral("height")).toDouble(&ok);
        if (!ok) return false;
        const QRectF r = transform.mapRect(QRectF(x, y, w, h));
        element.setAttribute(QStringLiteral("x"), fmtNum(r.x()));
        element.setAttribute(QStringLiteral("y"), fmtNum(r.y()));
        element.setAttribute(QStringLiteral("width"), fmtNum(r.width()));
        element.setAttribute(QStringLiteral("height"), fmtNum(r.height()));
        return true;
    }

    if (tag == QLatin1String("circle")) {
        bool ok = false;
        const double cx = element.attribute(QStringLiteral("cx")).toDouble(&ok);
        if (!ok) return false;
        const double cy = element.attribute(QStringLiteral("cy")).toDouble(&ok);
        if (!ok) return false;
        const bool hasR = element.hasAttribute(QStringLiteral("r"));
        const double r = hasR ? element.attribute(QStringLiteral("r")).toDouble(&ok) : 0;
        if (hasR && !ok) return false;
        const QPointF c = transform.map(QPointF(cx, cy));
        element.setAttribute(QStringLiteral("cx"), fmtNum(c.x()));
        element.setAttribute(QStringLiteral("cy"), fmtNum(c.y()));
        // A circle stays a circle only under a pure translate; under scale/rotate/skew the ellipse
        // cannot be stored as an 'r', so the radius is dropped (documented non-lossless case).
        if (hasR && transform.type() <= QTransform::TxTranslate) element.setAttribute(QStringLiteral("r"), fmtNum(r));
        else if (hasR) element.removeAttribute(QStringLiteral("r"));
        return true;
    }

    if (tag == QLatin1String("ellipse")) {
        bool ok = false;
        const double cx = element.attribute(QStringLiteral("cx")).toDouble(&ok);
        if (!ok) return false;
        const double cy = element.attribute(QStringLiteral("cy")).toDouble(&ok);
        if (!ok) return false;
        const double rx = element.attribute(QStringLiteral("rx")).toDouble(&ok);
        if (!ok) return false;
        const double ry = element.attribute(QStringLiteral("ry")).toDouble(&ok);
        if (!ok) return false;
        const QPointF c = transform.map(QPointF(cx, cy));
        const QPointF xEdge = transform.map(QPointF(cx + rx, cy));
        const QPointF yEdge = transform.map(QPointF(cx, cy + ry));
        element.setAttribute(QStringLiteral("cx"), fmtNum(c.x()));
        element.setAttribute(QStringLiteral("cy"), fmtNum(c.y()));
        element.setAttribute(QStringLiteral("rx"), fmtNum(QLineF(c, xEdge).length()));
        element.setAttribute(QStringLiteral("ry"), fmtNum(QLineF(c, yEdge).length()));
        return true;
    }

    return false;
}

// Re-encode a decoded QPainterPath as absolute 'M'/'L'/'C' commands. This is the lossless bake target:
// the path is already in absolute scene geometry, and every genuine curve is a cubic (shapeFromElement's
// arcToCubics turns elliptical arcs into cubics via cubicTo, so no ArcTo/SweepTo elements reach here),
// so a re-decode of the emitted 'd' reproduces the same geometry exactly with no relative/implicit/arc
// folding left to skew. Qt6 QPainterPath::Element has no CloseSubpath, so a subpath 'Z' is not re-emitted
// here; closing is a fill-rule concern, not a geometry concern.
static QString encodePainterPathAbsolute(const QPainterPath & path) {
    QString out;
    const int n = path.elementCount();
    for (int i = 0; i < n; ) {
        const QPainterPath::Element e = path.elementAt(i);
        if (e.isMoveTo()) {
            out += QStringLiteral("M%1 %2 ").arg(e.x).arg(e.y);
            ++i;
        } else if (e.isLineTo()) {
            out += QStringLiteral("L%1 %2 ").arg(e.x).arg(e.y);
            ++i;
        } else if (e.isCurveTo()) {
            // A QPainterPath cubic is stored as three elements: [c1x c1y][c2x c2y][endx endy], with
            // isCurveTo() true on the FIRST element. Emit them once as an absolute 'C' and skip all three.
            const QPainterPath::Element c1 = e;
            const QPainterPath::Element c2 = path.elementAt(i + 1);
            const QPainterPath::Element en = path.elementAt(i + 2);
            out += QStringLiteral("C%1 %2 %3 %4 %5 %6 ").arg(c1.x).arg(c1.y).arg(c2.x).arg(c2.y).arg(en.x).arg(en.y);
            i += 3;
        } else {
            // Unknown / not produced by shapeFromElement: fall back to a line so geometry is never lost.
            // (Qt6 QPainterPath stores no close element, so subpath 'Z' is not re-emitted here; closing is
            // handled by the fill-rule when the shape is painted and is not needed to preserve geometry.)
            out += QStringLiteral("L%1 %2 ").arg(e.x).arg(e.y);
            ++i;
        }
    }
    return out.trimmed();
}

static bool bakeIntoPath(QDomElement & element, const QTransform & transform) {
    const QString d = element.attribute(QStringLiteral("d"));
    if (d.trimmed().isEmpty()) return false;
    // Decode to the SAME absolute QPainterPath the renderer paints -- shapeFromElement folds the element's
    // own 'transform', resolves implicit-lineto runs, and turns elliptical arcs ('A'/'a') into cubic
    // beziers. Then apply the requested bake transform on top and re-encode as absolute M/L/C/Z. This
    // replaces an earlier segment-by-segment rewrite that (a) mis-resolved folded relative lineto pairs
    // and (b) had no arc case at all -- so baking an <a>-bearing relative path (e.g. the RJ45 Jack
    // square-with-hole 'd') smearing. A QPainterPath has no arcs or implicit pairs, so the re-encode is
    // geometry-exact and safe to re-decode.
    QPainterPath decoded;
    if (!PETransform::shapeFromElement(element, decoded) || decoded.isEmpty()) return false;
    decoded = transform.map(decoded);
    const QString encoded = encodePainterPathAbsolute(decoded);
    if (encoded.isEmpty()) return false;
    element.setAttribute(QStringLiteral("d"), encoded);
    return true;
}

static bool bakeIntoText(QDomElement & element, const QTransform & transform) {
    bool ok = false;
    const double x = element.attribute(QStringLiteral("x")).toDouble(&ok);
    if (!ok) return false;
    const double y = element.attribute(QStringLiteral("y")).toDouble(&ok);
    if (!ok) return false;
    const QPointF p = transform.map(QPointF(x, y));
    element.setAttribute(QStringLiteral("x"), fmtNum(p.x()));
    element.setAttribute(QStringLiteral("y"), fmtNum(p.y()));
    return true;
}

// ---- P10: PEPathShapeAdapter (signal-driven path decode -> QPainterPath) + shapeFromElement ----

void PEPathShapeAdapter::onCommand(QChar command, bool relative, QList<double> & args, void * userData) {
    Q_UNUSED(userData);
    QPainterPath * p = m_out;
    QPointF c = m_cursor;   // mutable working cursor: advances across implicit repeated coords within one
                            // emitted command (M/L implicit-lineto chains advance it; the curve cases read
                            // it as the start and track their own base).
    const QChar up = command.toUpper();
    switch (up.toLatin1()) {
    case 'M':
    case 'L': {
        // SVG implicit-repeat rule: after a moveto (M/m), the FIRST coordinate pair is the start point and
        // EVERY subsequent pair is an implicit LINETO -- each relative to the running pen position, which
        // advances after each emitted point. (Fritzing's SVGPathRunner emits a moveto plus all its implicit
        // lineto pairs in ONE signal, e.g. `m x,y dx,dy dx,dy ...` arrives as command='m' with 10 args.)
        // Treating every pair after the first as another moveTo -- or resolving them all against the single
        // entry 'c' snapshot -- either drops the shape entirely or flings it around the origin: that is the
        // PCB "lightning bolt" (the RJ45 Jack's id-less copper pad-with-hole `m2.33,2.81 1.88,0 0,1.88 ...`).
        bool firstPair = true;
        for (int i = 0; i + 1 < args.count(); i += 2) {
            const QPointF q(relative ? QPointF(c.x() + args.at(i), c.y() + args.at(i + 1))
                                      : QPointF(args.at(i), args.at(i + 1)));
            const bool asMove = (up == QLatin1Char('M')) && firstPair;
            if (asMove) { p->moveTo(q); m_subpathStart = q; }
            else        { p->lineTo(q); }
            m_cursor = q;
            c = q;                       // running cursor advances for the next implicit pair
            firstPair = false;
        }
        m_lastCurve = QChar();
        break;
    }
    case 'H':
    case 'V': {
        // H/V take ONE coordinate each, but SVG lets a single command carry an implicit-repeat RUN of them
        // (e.g. "H4.581 12 20" is three horizontal line-tos, each advancing only x; y stays the running
        // cursor's). The old code read args.value(0) once and dropped every value after the first, so any part
        // whose art chains H/V runs (icon/breadboard shapes use absolute H/V heavily) rendered with half its
        // outline missing -- the "only half the SVG shows on the icon tab" artifact. Honour the full run.
        for (int i = 0; i < args.count(); ++i) {
            const QPointF q = (up == QLatin1Char('H'))
                                  ? QPointF(relative ? c.x() + args.at(i) : args.at(i), c.y())
                                  : QPointF(c.x(), relative ? c.y() + args.at(i) : args.at(i));
            p->lineTo(q);
            m_cursor = q;
            c = q;                       // running cursor advances for the next implicit value
        }
        m_lastCurve = QChar();
        break;
    }
    case 'C': {
        // Repeated/implicit cubic segments arrive in ONE signal (SVGPathRunner emits all coordinate
        // groups at once). Each relative group is relative to the CURRENT pen position, which advances
        // after every emitted cubic -- so 'base' must advance to the new anchor 'q' inside the loop.
        // The old code reused the single entry 'c' snapshot for every group, so point 2+ resolved against
        // the pre-segment cursor (effectively the origin), producing wild spikes (the PCB "lightning bolt").
        QPointF base = c;
        for (int i = 0; i + 5 < args.count(); i += 6) {
            const QPointF c1(relative ? base + QPointF(args.at(i), args.at(i + 1)) : QPointF(args.at(i), args.at(i + 1)));
            const QPointF c2(relative ? base + QPointF(args.at(i + 2), args.at(i + 3)) : QPointF(args.at(i + 2), args.at(i + 3)));
            const QPointF q(relative ? base + QPointF(args.at(i + 4), args.at(i + 5)) : QPointF(args.at(i + 4), args.at(i + 5)));
            p->cubicTo(c1, c2, q);
            m_lastControl = c2;
            m_cursor = q;
            base = q;
        }
        m_lastCurve = QLatin1Char('C');
        break;
    }
    case 'S': {
        QPointF base = c;
        for (int i = 0; i + 3 < args.count(); i += 4) {
            const QPointF c1 = (m_lastCurve == QLatin1Char('C') || m_lastCurve == QLatin1Char('S'))
                                   ? (2 * m_cursor - m_lastControl) : m_cursor;
            const QPointF c2(relative ? base + QPointF(args.at(i + 2), args.at(i + 3)) : QPointF(args.at(i + 2), args.at(i + 3)));
            const QPointF q(relative ? base + QPointF(args.at(i), args.at(i + 1)) : QPointF(args.at(i), args.at(i + 1)));
            p->cubicTo(c1, c2, q);
            m_lastControl = c2;
            m_cursor = q;
            base = q;
        }
        m_lastCurve = QLatin1Char('S');
        break;
    }
    case 'Q': {
        QPointF base = c;
        for (int i = 0; i + 3 < args.count(); i += 4) {
            const QPointF q(relative ? base + QPointF(args.at(i), args.at(i + 1)) : QPointF(args.at(i), args.at(i + 1)));
            const QPointF e(relative ? base + QPointF(args.at(i + 2), args.at(i + 3)) : QPointF(args.at(i + 2), args.at(i + 3)));
            p->quadTo(q, e);
            m_lastControl = q;
            m_cursor = e;
            base = e;
        }
        m_lastCurve = QLatin1Char('Q');
        break;
    }
    case 'T': {
        QPointF base = c;
        for (int i = 0; i + 1 < args.count(); i += 2) {
            const QPointF q = (m_lastCurve == QLatin1Char('Q') || m_lastCurve == QLatin1Char('T'))
                                  ? (2 * m_cursor - m_lastControl) : m_cursor;
            const QPointF e(relative ? base + QPointF(args.at(i), args.at(i + 1)) : QPointF(args.at(i), args.at(i + 1)));
            p->quadTo(q, e);
            m_lastControl = q;
            m_cursor = e;
            base = e;
        }
        m_lastCurve = QLatin1Char('T');
        break;
    }
    case 'A': {
        // SVG elliptical arc: rx ry x-axis-rotation large-arc sweep x y  (7 args per segment; the runner
        // folds repeated segments into one signal). Previously unhandled -> every arc silently dropped.
        QPointF base = c;
        for (int i = 0; i + 6 < args.count(); i += 7) {
            const double rx = args.at(i);
            const double ry = args.at(i + 1);
            const double xrot = args.at(i + 2);
            const bool largeArc = !qFuzzyIsNull(args.at(i + 3));
            const bool sweep = !qFuzzyIsNull(args.at(i + 4));
            const QPointF end(relative ? QPointF(base.x() + args.at(i + 5), base.y() + args.at(i + 6))
                                       : QPointF(args.at(i + 5), args.at(i + 6)));
            arcToCubics(p, base, end, rx, ry, xrot, largeArc, sweep);
            m_cursor = end;
            base = end;
        }
        m_lastCurve = QChar();
        break;
    }
    case 'Z':
        p->closeSubpath();
        m_cursor = m_subpathStart;
        m_lastCurve = QChar();
        break;
    default:
        break;   // 'x' (fake close) / unknown: no-op
    }
}

namespace PETransform {

bool shapeFromElement(const QDomElement & element, QPainterPath & out) {
    const QString tag = element.tagName();
    if (tag == QLatin1String("rect") || tag == QLatin1String("image")) {
        bool ok = false;
        const double x = element.attribute(QStringLiteral("x")).toDouble(&ok); if (!ok) return false;
        const double y = element.attribute(QStringLiteral("y")).toDouble(&ok); if (!ok) return false;
        const double w = element.attribute(QStringLiteral("width")).toDouble(&ok); if (!ok) return false;
        const double h = element.attribute(QStringLiteral("height")).toDouble(&ok); if (!ok) return false;
        // Honour rx/ry. A rounded rect authored with rx/ry must decode to a rounded path; ignoring them and
        // calling addRect() made every rounded copper pad (e.g. RJ45's id="square" footprint pad) render as a
        // hard-cornered FILLED blob -- the "lightning bolt" artifact -- because with the rounding gone the
        // stroke outline collapses and the fill reads as a solid quadrilateral. Mirrors the app's own
        // SvgFileSplitter (svgfilesplitter.cpp:282), which calls addRoundedRect when rx||ry is set.
        // rx/ry are optional and default to 0; per SVG, when one is given and the other is not, the missing
        // one takes the given value.
        double rx = element.attribute(QStringLiteral("rx")).toDouble();
        double ry = element.attribute(QStringLiteral("ry")).toDouble();
        if (element.hasAttribute(QStringLiteral("rx")) && !element.hasAttribute(QStringLiteral("ry")))
            ry = rx;
        else if (!element.hasAttribute(QStringLiteral("rx")) && element.hasAttribute(QStringLiteral("ry")))
            rx = ry;
        const QRectF box(x, y, w, h);
        if (rx > 0.0 || ry > 0.0) out.addRoundedRect(box, rx, ry);
        else                      out.addRect(box);
        return true;
    }
    if (tag == QLatin1String("line")) {
        bool ok = false;
        const double x1 = element.attribute(QStringLiteral("x1")).toDouble(&ok); if (!ok) return false;
        const double y1 = element.attribute(QStringLiteral("y1")).toDouble(&ok); if (!ok) return false;
        const double x2 = element.attribute(QStringLiteral("x2")).toDouble(&ok); if (!ok) return false;
        const double y2 = element.attribute(QStringLiteral("y2")).toDouble(&ok); if (!ok) return false;
        out.moveTo(x1, y1);
        out.lineTo(x2, y2);
        return true;
    }
    if (tag == QLatin1String("circle")) {
        bool ok = false;
        const double cx = element.attribute(QStringLiteral("cx")).toDouble(&ok); if (!ok) return false;
        const double cy = element.attribute(QStringLiteral("cy")).toDouble(&ok); if (!ok) return false;
        const double r = element.attribute(QStringLiteral("r")).toDouble(&ok); if (!ok) return false;
        out.addEllipse(QRectF(cx - r, cy - r, 2 * r, 2 * r));
        return true;
    }
    if (tag == QLatin1String("ellipse")) {
        bool ok = false;
        const double cx = element.attribute(QStringLiteral("cx")).toDouble(&ok); if (!ok) return false;
        const double cy = element.attribute(QStringLiteral("cy")).toDouble(&ok); if (!ok) return false;
        const double rx = element.attribute(QStringLiteral("rx")).toDouble(&ok); if (!ok) return false;
        const double ry = element.attribute(QStringLiteral("ry")).toDouble(&ok); if (!ok) return false;
        out.addEllipse(QRectF(cx - rx, cy - ry, 2 * rx, 2 * ry));
        return true;
    }
    if (tag == QLatin1String("polyline") || tag == QLatin1String("polygon")) {
        // Both decode their point-list to a move + line-tos over the vertices. A <polygon> is additionally
        // CLOSED: SVG renders an implicit final edge from the last vertex back to the first, and QPainterPath's
        // own closeSubpath() is the faithful representation. The old "not modeled as closed" limitation is what
        // made a created <polygon> draw as a square with one side missing (an open chain); closeSubpath() also
        // makes a filled polygon render as a filled region. A <polyline> stays open -- that is its definition.
        static const QRegularExpression sep(QStringLiteral("[\\s,]+"));
        const QStringList nums = element.attribute(QStringLiteral("points")).split(sep, Qt::SkipEmptyParts);
        if (nums.count() < 2 || nums.count() % 2 != 0) return false;
        double firstX = 0, firstY = 0;
        for (int i = 0; i < nums.count(); i += 2) {
            bool ok = false;
            const double x = nums.at(i).toDouble(&ok); if (!ok) return false;
            const double y = nums.at(i + 1).toDouble(&ok); if (!ok) return false;
            if (i == 0) { out.moveTo(x, y); firstX = x; firstY = y; }
            else        out.lineTo(x, y);
        }
        if (tag == QLatin1String("polygon") && !out.isEmpty()) {
            // Explicitly return to the first vertex then close, so the closing edge is present whether the path
            // is stroked or filled (matching SVG's implicit last-to-first segment).
            out.lineTo(firstX, firstY);
            out.closeSubpath();
        }
        return true;
    }
    if (tag == QLatin1String("path")) {
        const QString d = element.attribute(QStringLiteral("d"));
        if (d.trimmed().isEmpty()) return false;
        // Decode via the app's own lexer/parser/runner (byte-consistent geometry), then fill the path.
        // commandSignal is a SIGNAL, so it is wired with the SIGNAL/SLOT string form (as elsewhere in
        // the app); PEPathShapeAdapter is the QObject receiver that accumulates the decoded geometry.
        SVGPathLexer lexer(d);
        SVGPathParser parser;
        if (!parser.parse(lexer)) return false;
        QVector<QVariant> stack = parser.symStack();
        SVGPathRunner runner;
        PEPathShapeAdapter adapter(&out);
        QObject::connect(&runner, SIGNAL(commandSignal(QChar, bool, QList<double> &, void *)),
                         &adapter, SLOT(onCommand(QChar, bool, QList<double> &, void *)),
                         Qt::DirectConnection);
        return runner.runPath(stack, nullptr);
    }
    return false;   // unknown / unmodelled
}

}   // namespace PETransform

// moc for the file-local Q_OBJECT PEPathShapeAdapter (class defined above). qmake runs
// "moc -f petransform.cpp -o petransform.moc" for this source; included here so the meta-object lands in
// this TU only (no header-moc, so the aggregate build stays clean per AGENTS.md section 5).
#include "petransform.moc"

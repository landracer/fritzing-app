// S3 geometry decode -- see pgeom.h. Operates on the typed PEGeometryElement/
// PETextElement (NOT QDomElement); the element transform is NOT baked here.

#include "pegeom.h"

#include "../svg/svgpathlexer.h"
#include "../svg/svgpathparser.h"

#include <QLineF>
#include <QRectF>
#include <QRegularExpression>
#include <QFontMetricsF>
#include <QFont>
#include <QVariant>
#include <QMetaType>
#include <QChar>
#include <cmath>

namespace PEEngine {

// SVG elliptical arc (A/a) -> cubic Beziers appended to `path`. A self-closing arc
// (start==end) is a FULL ELLIPSE (4 quadrant cubics), not a zero-length no-op -- an
// early-return on start==end dropped a disc and read as "pac-man". A near-full arc whose
// chord ->0 makes raw F.6.5.3 ill-conditioned: when the resolved centre lands absurdly
// far (>1.5r) from the endpoint midpoint, that root is spurious and the midpoint is used.
void arcToCubics(QPainterPath * path, QPointF start, QPointF end,
                 double rx, double ry, double xAxisRotDeg, bool largeArc, bool sweepFlag)
{
    rx = std::fabs(rx); ry = std::fabs(ry);
    if (rx == 0.0 || ry == 0.0) { path->lineTo(end); return; }   // degenerate radii -> straight line

    if (QLineF(start, end).length() < 1e-6) {                     // full ellipse
        const double k = 0.5522847498307936;
        const QPointF C = start;
        const QPointF R(C.x() + rx, C.y());
        const QPointF B(C.x(), C.y() + ry);
        const QPointF L(C.x() - rx, C.y());
        const QPointF T(C.x(), C.y() - ry);
        const double kx = rx * k, ky = ry * k;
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
    const QPointF d((start.x() - end.x()) / 2.0, (start.y() - end.y()) / 2.0);
    const double x1 =  cosPhi * d.x() + sinPhi * d.y();
    const double y1 = -sinPhi * d.x() + cosPhi * d.y();
    double lambda = (x1 * x1) / (rx * rx) + (y1 * y1) / (ry * ry);
    if (lambda > 1.0) { const double s = std::sqrt(lambda); rx *= s; ry *= s; }   // F.6.5.2 scale radii

    double sign = (largeArc != sweepFlag) ? 1.0 : -1.0;
    double num = rx * rx * ry * ry - rx * rx * y1 * y1 - ry * ry * x1 * x1;
    if (num < 0.0) num = 0.0;
    const double co = sign * std::sqrt(num / (rx * rx * y1 * y1 + ry * ry * x1 * x1));
    const double cxp = co * ( rx * y1);
    const double cyp = co * (-ry * x1);
    QPointF C((cosPhi * cxp - sinPhi * cyp) + (start.x() + end.x()) / 2.0,
              (sinPhi * cxp + cosPhi * cyp) + (start.y() + end.y()) / 2.0);

    const double rmax = qMax(rx, ry);
    const QPointF mid((start.x() + end.x()) / 2.0, (start.y() + end.y()) / 2.0);
    if (std::hypot(start.x() - end.x(), start.y() - end.y()) < rmax &&
        QLineF(mid, C).length() > 1.5 * rmax) {
        C = mid;   // near-full arc: reject the spurious centre root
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

    const int segs = qMax(1, static_cast<int>(std::ceil(std::fabs(dTheta) / (M_PI / 2.0))));
    const double delta = dTheta / segs;
    const double alpha = std::sin(delta) * (std::sqrt(4.0 + 3.0 * std::tan(delta / 2.0) * std::tan(delta / 2.0)) - 1.0) / 3.0;
    for (int i = 0; i < segs; ++i) {
        const double t1 = theta1 + delta * i;
        const double t2 = theta1 + delta * (i + 1);
        const double cos1 = std::cos(t1), sin1 = std::sin(t1);
        const double cos2 = std::cos(t2), sin2 = std::sin(t2);
        auto toUser = [&](double rx_, double ry_, double ca, double sa) {
            return QPointF(C.x() + cosPhi * rx_ * ca - sinPhi * ry_ * sa,
                           C.y() + sinPhi * rx_ * ca + cosPhi * ry_ * sa);
        };
        const QPointF e2 = toUser(rx, ry, cos2, sin2);
        const QPointF d1(-rx * sin1, ry * cos1);
        const QPointF d2(-rx * sin2, ry * cos2);
        const QPointF c1 = toUser(rx, ry, cos1, sin1) + QPointF(cosPhi * d1.x() - sinPhi * d1.y(),
                                                               sinPhi * d1.x() + cosPhi * d1.y()) * alpha;
        const QPointF c2 = e2 - QPointF(cosPhi * d2.x() - sinPhi * d2.y(),
                                       sinPhi * d2.x() + cosPhi * d2.y()) * alpha;
        path->cubicTo(c1, c2, e2);
    }
}

void foldCommand(QPainterPath * p, QChar command, bool relative, const QList<double> & args,
                 QPointF & m_cursor, QPointF & m_subpathStart, QPointF & m_lastControl, QChar & m_lastCurve) {
    QPointF c = m_cursor;
    const QChar up = command.toUpper();
    switch (up.toLatin1()) {
    case 'M':
    case 'L': {
        bool firstPair = true;
        for (int i = 0; i + 1 < args.count(); i += 2) {
            const QPointF q(relative ? QPointF(c.x() + args.at(i), c.y() + args.at(i + 1))
                                      : QPointF(args.at(i), args.at(i + 1)));
            const bool asMove = (up == QLatin1Char('M')) && firstPair;
            if (asMove) { p->moveTo(q); m_subpathStart = q; }
            else        { p->lineTo(q); }
            m_cursor = q; c = q; firstPair = false;
        }
        m_lastCurve = QChar();
        break;
    }
    case 'H':
    case 'V': {
        for (int i = 0; i < args.count(); ++i) {
            const QPointF q = (up == QLatin1Char('H'))
                                  ? QPointF(relative ? c.x() + args.at(i) : args.at(i), c.y())
                                  : QPointF(c.x(), relative ? c.y() + args.at(i) : args.at(i));
            p->lineTo(q); m_cursor = q; c = q;
        }
        m_lastCurve = QChar();
        break;
    }
    case 'C': {
        QPointF base = c;
        for (int i = 0; i + 5 < args.count(); i += 6) {
            const QPointF c1(relative ? base + QPointF(args.at(i), args.at(i + 1)) : QPointF(args.at(i), args.at(i + 1)));
            const QPointF c2(relative ? base + QPointF(args.at(i + 2), args.at(i + 3)) : QPointF(args.at(i + 2), args.at(i + 3)));
            const QPointF q (relative ? base + QPointF(args.at(i + 4), args.at(i + 5)) : QPointF(args.at(i + 4), args.at(i + 5)));
            p->cubicTo(c1, c2, q);
            m_lastControl = c2; m_cursor = q; base = q;
        }
        m_lastCurve = QLatin1Char('C');
        break;
    }
    case 'S': {
        // SVG grammar is `S x2,y2 x,y`: the FIRST pair is the second control point and the SECOND
        // pair is the endpoint. It is the mirror of Q's `Q cx,cy x,y` shape, which is exactly why a
        // swapped reading of these two pairs hid in plain sight until a golden fed an S at all.
        // The FIRST control point is the previous curve's second control point reflected through
        // the current point; with no previous curve there is nothing to reflect, so it degenerates
        // onto the current point.
        QPointF base = c;
        for (int i = 0; i + 3 < args.count(); i += 4) {
            const QPointF c1 = (m_lastCurve == QLatin1Char('C') || m_lastCurve == QLatin1Char('S'))
                                   ? (2 * m_cursor - m_lastControl) : m_cursor;
            const QPointF c2(relative ? base + QPointF(args.at(i), args.at(i + 1)) : QPointF(args.at(i), args.at(i + 1)));
            const QPointF q (relative ? base + QPointF(args.at(i + 2), args.at(i + 3)) : QPointF(args.at(i + 2), args.at(i + 3)));
            p->cubicTo(c1, c2, q);
            m_lastControl = c2; m_cursor = q; base = q;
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
            m_lastControl = q; m_cursor = e; base = e;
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
            m_lastControl = q; m_cursor = e; base = e;
        }
        m_lastCurve = QLatin1Char('T');
        break;
    }
    case 'A': {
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
            m_cursor = end; base = end;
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
        break;
    }
}



// The number of coordinates each path command consumes (mirrors SVGPathRunner::initStates).
static int pathCommandArgCount(QChar c) {
    switch (c.toUpper().toLatin1()) {
    case 'M': case 'L': case 'T': return 2;
    case 'H': case 'V':            return 1;
    case 'S': case 'Q':            return 4;
    case 'C':                      return 6;
    case 'A':                      return 7;
    case 'Z':                      return 0;
    default:                       return -1;
    }
}

bool decodePathD(const QString & d, QPainterPath & out) {
    if (d.trimmed().isEmpty()) return false;
    SVGPathLexer lexer(d);
    SVGPathParser parser;
    if (!parser.parse(lexer)) return false;
    const QVector<QVariant> & stack = parser.symStack();

    // Mirror SVGPathRunner::runPath: accumulate the args of the current command; when the
    // next command char arrives (or at the end) validate the count and emit the fold. A
    // command with argCount==0 must carry no args; otherwise the count is a multiple of it.
    QPainterPath path;
    QPointF cursor(0, 0), subpathStart(0, 0), lastControl(0, 0);
    QChar lastCurve, currentCommand;
    bool haveCommand = false;
    QList<double> args;

    auto flush = [&](void) -> bool {
        const int ac = pathCommandArgCount(currentCommand);
        if (ac < 0) return false;
        if (ac == 0) { if (!args.isEmpty()) return false; }
        else if (args.count() % ac != 0) return false;
        foldCommand(&path, currentCommand, currentCommand.isLower(), args,
                    cursor, subpathStart, lastControl, lastCurve);
        return true;
    };

    for (const QVariant & v : stack) {
        if (v.typeId() == QMetaType::QChar) {
            if (haveCommand && !flush()) return false;
            currentCommand = v.toChar();
            haveCommand = true;
            args.clear();
        } else if (v.typeId() == QMetaType::Double) {
            if (!haveCommand) return false;
            args.append(v.toDouble());
        }
    }
    if (haveCommand && !flush()) return false;

    out = path;
    return true;
}

// ---- per-kind local decode ----


static bool decodeRect(const PEGeometryElement & el, QPainterPath & out) {
    bool ok = false;
    const double x = el.geom(QStringLiteral("x")).toDouble(&ok); if (!ok) return false;
    const double y = el.geom(QStringLiteral("y")).toDouble(&ok); if (!ok) return false;
    const double w = el.geom(QStringLiteral("width")).toDouble(&ok); if (!ok) return false;
    const double h = el.geom(QStringLiteral("height")).toDouble(&ok); if (!ok) return false;
    // rx/ry are geometry attributes (NOT CSS). If one is given and the other not, the missing
    // one takes the given value (SVG). A rounded pad must round or its outline collapses to a blob.
    double rx = el.geom(QStringLiteral("rx")).toDouble();
    double ry = el.geom(QStringLiteral("ry")).toDouble();
    const bool hrx = el.rawAttributes().contains(QStringLiteral("rx"));
    const bool hry = el.rawAttributes().contains(QStringLiteral("ry"));
    if (hrx && !hry) ry = rx;
    else if (!hrx && hry) rx = ry;
    const QRectF box(x, y, w, h);
    if (rx > 0.0 || ry > 0.0) out.addRoundedRect(box, rx, ry);
    else                      out.addRect(box);
    return true;
}

static bool decodeImage(const PEGeometryElement & el, QPainterPath & out) {
    bool ok = false;
    const double x = el.geom(QStringLiteral("x")).toDouble(&ok); if (!ok) return false;
    const double y = el.geom(QStringLiteral("y")).toDouble(&ok); if (!ok) return false;
    const double w = el.geom(QStringLiteral("width")).toDouble(&ok); if (!ok) return false;
    const double h = el.geom(QStringLiteral("height")).toDouble(&ok); if (!ok) return false;
    out.addRect(QRectF(x, y, w, h));
    return true;
}

static bool decodeLine(const PEGeometryElement & el, QPainterPath & out) {
    bool ok = false;
    const double x1 = el.geom(QStringLiteral("x1")).toDouble(&ok); if (!ok) return false;
    const double y1 = el.geom(QStringLiteral("y1")).toDouble(&ok); if (!ok) return false;
    const double x2 = el.geom(QStringLiteral("x2")).toDouble(&ok); if (!ok) return false;
    const double y2 = el.geom(QStringLiteral("y2")).toDouble(&ok); if (!ok) return false;
    out.moveTo(x1, y1);
    out.lineTo(x2, y2);
    return true;
}

static bool decodeCircle(const PEGeometryElement & el, QPainterPath & out) {
    bool ok = false;
    const double cx = el.geom(QStringLiteral("cx")).toDouble(&ok); if (!ok) return false;
    const double cy = el.geom(QStringLiteral("cy")).toDouble(&ok); if (!ok) return false;
    const double r  = el.geom(QStringLiteral("r")).toDouble(&ok); if (!ok) return false;
    out.addEllipse(QRectF(cx - r, cy - r, 2 * r, 2 * r));
    return true;
}

static bool decodeEllipse(const PEGeometryElement & el, QPainterPath & out) {
    bool ok = false;
    const double cx = el.geom(QStringLiteral("cx")).toDouble(&ok); if (!ok) return false;
    const double cy = el.geom(QStringLiteral("cy")).toDouble(&ok); if (!ok) return false;
    const double rx = el.geom(QStringLiteral("rx")).toDouble(&ok); if (!ok) return false;
    const double ry = el.geom(QStringLiteral("ry")).toDouble(&ok); if (!ok) return false;
    out.addEllipse(QRectF(cx - rx, cy - ry, 2 * rx, 2 * ry));
    return true;
}

static bool decodePoly(const PEGeometryElement & el, QPainterPath & out) {
    static const QRegularExpression sep(QStringLiteral("[\\s,]+"));
    const QStringList nums = el.geom(QStringLiteral("points")).split(sep, Qt::SkipEmptyParts);
    if (nums.count() < 2 || nums.count() % 2 != 0) return false;
    double firstX = 0, firstY = 0;
    for (int i = 0; i < nums.count(); i += 2) {
        bool ok = false;
        const double x = nums.at(i).toDouble(&ok); if (!ok) return false;
        const double y = nums.at(i + 1).toDouble(&ok); if (!ok) return false;
        if (i == 0) { out.moveTo(x, y); firstX = x; firstY = y; }
        else        { out.lineTo(x, y); }
    }
    if (el.tagName().compare(QLatin1String("polygon"), Qt::CaseInsensitive) == 0 && !out.isEmpty()) {
        out.lineTo(firstX, firstY);
        out.closeSubpath();   // polygon CLOSES (a created polygon was missing one side when open)
    }
    return true;
}

bool localPath(const PEGeometryElement & el, QPainterPath & out) {
    const QString tag = el.tagName();
    if (tag == QLatin1String("rect"))  return decodeRect(el, out);
    if (tag == QLatin1String("image")) return decodeImage(el, out);
    if (tag == QLatin1String("line"))  return decodeLine(el, out);
    if (tag == QLatin1String("circle"))  return decodeCircle(el, out);
    if (tag == QLatin1String("ellipse")) return decodeEllipse(el, out);
    if (tag == QLatin1String("polyline") || tag == QLatin1String("polygon")) return decodePoly(el, out);
    if (tag == QLatin1String("path"))    return decodePathD(el.geom(QStringLiteral("d")), out);
    return false;   // unknown / unmodelled
}

// SVG `font-size` is expressed in the element's own user units, and one user unit is one pixel in that
// local coordinate system. QFont only accepts an INTEGER pixel size, while Fritzing part svgs are authored
// per view in millimetres/inches (a schematic label is font-size='0.881944'), so handing that number to
// QFont::setPointSizeF() (or setPixelSize()) asks the font engine for a ~1 px face: the rasteriser then
// fails outright -- "render glyph failed err=62" -- and every part label silently disappears.
// Measure at a fixed overscale and divide back: exact, DPI-independent and fractional-safe. The paint
// (PELeafItem::paintText) resolves the same em against the view's level of detail, so the metrics box and
// the painted glyphs agree -- guardrails R5, docs/design/pe-performance-guardrails.md.
static const qreal kTextMetricOverscale = 128.0;

qreal textUserFontSize(const PETextElement & el) {
    bool ok = false;
    const qreal raw = el.rawAttribute(QStringLiteral("font-size")).toDouble(&ok);
    if (ok && raw > 0.0) return raw;                     // authored value, or a live edit in the editor
    const qreal casc = el.state().fontSize;              // inherited from an enclosing group
    return (casc > 0.0) ? casc : 12.0;
}

QString textFontFamily(const PETextElement & el) {
    QString fam = el.rawAttribute(QStringLiteral("font-family"));
    if (fam.trimmed().isEmpty()) fam = el.state().fontFamily;
    fam = fam.split(QLatin1Char(',')).value(0).trimmed();   // a CSS list: first entry wins
    fam.remove(QLatin1Char('\'')).remove(QLatin1Char('"'));
    return fam;
}

QRectF textBounds(const PETextElement & el) {
    const QString content = el.rawAttribute(QStringLiteral("#text#"));
    if (content.isEmpty()) return QRectF();
    bool ok = false;
    const double x = el.rawAttribute(QStringLiteral("x")).toDouble(&ok);
    if (!ok) return QRectF();
    const double y = el.rawAttribute(QStringLiteral("y")).toDouble();

    QFont f;
    const QString family = textFontFamily(el);
    if (!family.isEmpty()) f.setFamily(family);
    f.setPixelSize(qMax(1, qRound(textUserFontSize(el) * kTextMetricOverscale)));
    const QFontMetricsF fm(f);
    const double w = fm.horizontalAdvance(content) / kTextMetricOverscale;
    const double h = fm.height() / kTextMetricOverscale;
    const double ascent = fm.ascent() / kTextMetricOverscale;
    // Anchor: the live attribute wins, then the cascade-resolved text-anchor.
    PETextAnchor anchor = el.state().textAnchor;
    const QString rawAnchor = el.rawAttribute(QStringLiteral("text-anchor"));
    if (!rawAnchor.isEmpty()) anchor = parseTextAnchor(rawAnchor);
    double left = x;
    if (anchor == PETextAnchor::Middle)   left = x - w / 2.0;
    else if (anchor == PETextAnchor::End) left = x - w;
    return QRectF(left, y - ascent, w, h);   // y is the baseline; box spans [baseline-ascent, +height]
}

// Member wrappers so callers do geom.localPath() / text.localBounds().
QPainterPath PEGeometryElement::localPath() const { QPainterPath p; PEEngine::localPath(*this, p); return p; }
QRectF PETextElement::localBounds() const { return PEEngine::textBounds(*this); }

} // namespace PEEngine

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

#include "peedit.h"
#include "pegeom.h"

#include <QTransform>

namespace PEEngine {
namespace PEEdit {

Kind kindOf(const PENode * node) {
    if (node == nullptr || node->kind() != PENode::Kind::Element)
        return Kind::Unknown;
    const auto * e = static_cast<const PEElement *>(node);
    const QString t = e->tagName().toLower();
    if (t == QLatin1String("rect"))     return Kind::Rect;
    if (t == QLatin1String("circle"))   return Kind::Circle;
    if (t == QLatin1String("ellipse"))  return Kind::Ellipse;
    if (t == QLatin1String("line"))     return Kind::Line;
    if (t == QLatin1String("polyline")) return Kind::Polyline;
    if (t == QLatin1String("polygon"))  return Kind::Polygon;
    if (t == QLatin1String("path"))     return Kind::Path;
    if (t == QLatin1String("text"))     return Kind::Text;
    if (t == QLatin1String("g"))        return Kind::Group;
    return Kind::Unknown;
}

QString kindName(Kind k) {
    switch (k) {
        case Kind::Rect: return QStringLiteral("rect");
        case Kind::Circle: return QStringLiteral("circle");
        case Kind::Ellipse: return QStringLiteral("ellipse");
        case Kind::Line: return QStringLiteral("line");
        case Kind::Polyline: return QStringLiteral("polyline");
        case Kind::Polygon: return QStringLiteral("polygon");
        case Kind::Path: return QStringLiteral("path");
        case Kind::Text: return QStringLiteral("text");
        case Kind::Group: return QStringLiteral("g");
        case Kind::Unknown: break;
    }
    return QString();
}

// ---- number formatting shared by every attribute rewrite ----
static QString num(double v) { return QString::number(v); }

// A point-list attr is "x,y x,y ...". Split on whitespace+comma, paired in order.
static QVector<QPointF> parsePoints(const QString & pts) {
    static const QRegularExpression sep(QStringLiteral("[\\s,]+"));
    QVector<QPointF> out;
    const QStringList toks = pts.split(sep, Qt::SkipEmptyParts);
    for (int i = 0; i + 1 < toks.count(); i += 2) {
        bool ok1 = false, ok2 = false;
        const double x = toks.at(i).toDouble(&ok1);
        const double y = toks.at(i + 1).toDouble(&ok2);
        if (!ok1 || !ok2) return {};   // malformed -> no move
        out.push_back(QPointF(x, y));
    }
    return out;
}
static QString joinPoints(const QVector<QPointF> & pts) {
    QStringList out;
    out.reserve(pts.count());
    for (const QPointF & p : pts) out << QStringLiteral("%1,%2").arg(num(p.x()), num(p.y()));
    return out.join(QLatin1Char(' '));
}

bool moveBy(PEGraphicsElement * node, QPointF delta) {
    if (node == nullptr) return false;
    switch (kindOf(node)) {
        case Kind::Rect:
        case Kind::Text: {
            bool ok = false;
            const double x = node->rawAttribute(QStringLiteral("x")).toDouble(&ok); if (!ok) return false;
            const double y = node->rawAttribute(QStringLiteral("y")).toDouble(&ok); if (!ok) return false;
            node->setRawAttribute(QStringLiteral("x"), num(x + delta.x()));
            node->setRawAttribute(QStringLiteral("y"), num(y + delta.y()));
            return true;
        }
        case Kind::Circle: {
            bool ok = false;
            const double cx = node->rawAttribute(QStringLiteral("cx")).toDouble(&ok); if (!ok) return false;
            const double cy = node->rawAttribute(QStringLiteral("cy")).toDouble(&ok); if (!ok) return false;
            node->setRawAttribute(QStringLiteral("cx"), num(cx + delta.x()));
            node->setRawAttribute(QStringLiteral("cy"), num(cy + delta.y()));
            return true;
        }
        case Kind::Ellipse: {
            bool ok = false;
            const double cx = node->rawAttribute(QStringLiteral("cx")).toDouble(&ok); if (!ok) return false;
            const double cy = node->rawAttribute(QStringLiteral("cy")).toDouble(&ok); if (!ok) return false;
            node->setRawAttribute(QStringLiteral("cx"), num(cx + delta.x()));
            node->setRawAttribute(QStringLiteral("cy"), num(cy + delta.y()));
            return true;
        }
        case Kind::Line: {
            bool ok = false;
            const double x1 = node->rawAttribute(QStringLiteral("x1")).toDouble(&ok); if (!ok) return false;
            const double y1 = node->rawAttribute(QStringLiteral("y1")).toDouble(&ok); if (!ok) return false;
            const double x2 = node->rawAttribute(QStringLiteral("x2")).toDouble(&ok); if (!ok) return false;
            const double y2 = node->rawAttribute(QStringLiteral("y2")).toDouble(&ok); if (!ok) return false;
            node->setRawAttribute(QStringLiteral("x1"), num(x1 + delta.x()));
            node->setRawAttribute(QStringLiteral("y1"), num(y1 + delta.y()));
            node->setRawAttribute(QStringLiteral("x2"), num(x2 + delta.x()));
            node->setRawAttribute(QStringLiteral("y2"), num(y2 + delta.y()));
            return true;
        }
        case Kind::Polyline:
        case Kind::Polygon: {
            const QVector<QPointF> pts = parsePoints(node->rawAttribute(QStringLiteral("points")));
            if (pts.isEmpty()) return false;
            QVector<QPointF> moved;
            moved.reserve(pts.count());
            for (const QPointF & p : pts) moved.push_back(p + delta);
            node->setRawAttribute(QStringLiteral("points"), joinPoints(moved));
            return true;
        }
        case Kind::Path: {
            // The SVG-idiom, encoding-agnostic translation: compose translate onto the
            // node's OWN transform. NEVER touch `d` (rewriting a folded relative/arc path
            // desyncs the implicit-lineto/arc pairs -- the "path stays locked" bug).
            QTransform t = node->localTransform();
            t.translate(delta.x(), delta.y());
            node->setLocalTransform(t);
            return true;
        }
        case Kind::Group:
        case Kind::Unknown: break;
    }
    return false;
}

bool resizeTo(PEGeometryElement * node, const QRectF & from, const QRectF & to) {
    if (node == nullptr) return false;
    switch (kindOf(node)) {
        case Kind::Rect: {
            node->setRawAttribute(QStringLiteral("x"), num(to.x()));
            node->setRawAttribute(QStringLiteral("y"), num(to.y()));
            node->setRawAttribute(QStringLiteral("width"), num(to.width()));
            node->setRawAttribute(QStringLiteral("height"), num(to.height()));
            return true;
        }
        case Kind::Line: {
            node->setRawAttribute(QStringLiteral("x1"), num(to.left()));
            node->setRawAttribute(QStringLiteral("y1"), num(to.top()));
            node->setRawAttribute(QStringLiteral("x2"), num(to.right()));
            node->setRawAttribute(QStringLiteral("y2"), num(to.bottom()));
            return true;
        }
        case Kind::Circle: {
            // A circle is round (single r): it is NOT per-axis resizable, but a resize
            // gesture still sets r UNIFORMLY from the larger axis (it stays round), so the
            // handle that grabbed it sees a real change rather than a silent no-op.
            if (to.width() <= 0.0 || to.height() <= 0.0) return false;
            const double r = qMax(to.width(), to.height()) / 2.0;
            node->setRawAttribute(QStringLiteral("cx"), num(to.center().x()));
            node->setRawAttribute(QStringLiteral("cy"), num(to.center().y()));
            node->setRawAttribute(QStringLiteral("r"), num(r));
            return true;
        }
        case Kind::Ellipse: {
            if (to.width() <= 0.0 || to.height() <= 0.0) return false;
            node->setRawAttribute(QStringLiteral("cx"), num(to.center().x()));
            node->setRawAttribute(QStringLiteral("cy"), num(to.center().y()));
            node->setRawAttribute(QStringLiteral("rx"), num(to.width() / 2.0));
            node->setRawAttribute(QStringLiteral("ry"), num(to.height() / 2.0));
            return true;
        }
        case Kind::Polyline:
        case Kind::Polygon: {
            if (!from.isValid() || from.width() <= 0.0 || from.height() <= 0.0) return false;
            const QVector<QPointF> pts = parsePoints(node->rawAttribute(QStringLiteral("points")));
            if (pts.isEmpty()) return false;
            const double sx = to.width() / from.width();
            const double sy = to.height() / from.height();
            QVector<QPointF> scaled;
            scaled.reserve(pts.count());
            for (const QPointF & p : pts)
                scaled.push_back(QPointF(to.x() + (p.x() - from.x()) * sx,
                                        to.y() + (p.y() - from.y()) * sy));
            node->setRawAttribute(QStringLiteral("points"), joinPoints(scaled));
            return true;
        }
        case Kind::Path:
        case Kind::Text:
        case Kind::Group:
        case Kind::Unknown: break;
    }
    return false;   // path is node-edited; text/group are not box-resizable
}

bool isResizable(const PENode * node) {
    switch (kindOf(node)) {
        case Kind::Rect:
        case Kind::Line:
        case Kind::Polyline:
        case Kind::Polygon:
        case Kind::Circle:
        case Kind::Ellipse: return true;
        default: return false;
    }
}

// ---- path anchors + node edit -------------------------------------------------

// Flatten the decoded path into one polygon per subpath (Qt6 toSubpathPolygons turns
// every curve/arc into line segments, so a node-edit re-encodes what the user SEES).
// Returns empty for a non-path / undecodable 'd'. Each polygon's last point equals its
// first when the subpath was closed.
static QList<QPolygonF> pathSubpaths(const PEGeometryElement * el) {
    if (el == nullptr || kindOf(el) != Kind::Path) return {};
    QPainterPath p;
    if (!localPath(*el, p) || p.isEmpty()) return {};
    return p.toSubpathPolygons();
}

// The ordered on-curve vertices of a <path>, in the node's own local coords, across
// all subpaths in order. The flat index a node-edit grip addresses.
QVector<QPointF> pathAnchors(const PEGeometryElement * el) {
    QVector<QPointF> out;
    for (const QPolygonF & poly : pathSubpaths(el))
        for (const QPointF & pt : poly) out.push_back(pt);
    return out;
}

// Re-encode subpaths as absolute M/L...Z per subpath (no arcs, no relative, no
// implicit pairs -- the rewrite's normalized-intermediate rule).
static QString encodeSubpaths(const QList<QPolygonF> & subs) {
    QString d;
    for (const QPolygonF & poly : subs) {
        if (poly.isEmpty()) continue;
        const bool closed = poly.count() >= 3 && poly.first() == poly.last();
        const int n = closed ? poly.count() - 1 : poly.count();
        for (int i = 0; i < n; ++i)
            d += QStringLiteral("%1 %2 %3")
                     .arg(i == 0 ? QLatin1String("M") : QLatin1String("L"),
                          num(poly.at(i).x()), num(poly.at(i).y()));
        if (closed) d += QLatin1String(" Z");
        d += QLatin1Char(' ');
    }
    return d.trimmed();
}

bool editPathAnchor(PEGeometryElement * el, int index, QPointF anchor) {
    if (el == nullptr || kindOf(el) != Kind::Path) return false;
    QList<QPolygonF> subs = pathSubpaths(el);
    if (subs.isEmpty()) return false;
    // Map the flat anchor index to (subpath, point-within-subpath).
    int flat = 0;
    bool hit = false;
    for (QPolygonF & poly : subs) {
        for (int i = 0; i < poly.count(); ++i) {
            if (flat == index) { poly[i] = anchor; hit = true; break; }
            ++flat;
        }
        if (hit) break;
    }
    if (!hit) return false;
    const QString d = encodeSubpaths(subs);
    if (d.isEmpty()) return false;
    el->setRawAttribute(QStringLiteral("d"), d);
    return true;
}

// ---- style / text property edits ---------------------------------------------

bool setStrokeWidth(PEGraphicsElement * node, double width) {
    if (node == nullptr || !(width > 0.0)) return false;
    node->setRawAttribute(QStringLiteral("stroke-width"), num(width));
    return true;
}
double strokeWidth(const PEGraphicsElement * node) {
    if (node == nullptr) return 0.0;
    return node->rawAttribute(QStringLiteral("stroke-width")).toDouble();
}

bool setTextContent(PETextElement * node, const QString & text) {
    if (node == nullptr) return false;
    // Write through the DOM-mirroring path so the raw file's text node updates too.
    node->setTextContent(text);
    return true;
}
QString textContent(const PETextElement * node) {
    return node ? node->rawTextContent() : QString();
}
bool setFontSize(PETextElement * node, double size) {
    if (node == nullptr || !(size > 0.0)) return false;
    node->setRawAttribute(QStringLiteral("font-size"), num(size));
    return true;
}
bool setFontFamily(PETextElement * node, const QString & family) {
    if (node == nullptr || family.isEmpty()) return false;
    node->setRawAttribute(QStringLiteral("font-family"), family);
    return true;
}
bool setTextColor(PETextElement * node, const QColor & color) {
    if (node == nullptr || !color.isValid()) return false;
    node->setRawAttribute(QStringLiteral("fill"), color.name(QColor::HexArgb));
    return true;
}

// ---- layer move ---------------------------------------------------------------

static PEElement * findById(PEElement * e, const QString & id) {
    if (e->id() == id) return e;
    for (auto & c : e->children())
        if (auto * ce = dynamic_cast<PEElement *>(c.get()))
            if (PEElement * found = findById(ce, id)) return found;
    return nullptr;
}

// Walk to the topmost ancestor (the document root) of `e`.
static PEElement * rootOf(PEElement * e) {
    while (PEElement * p = e->parent()) e = p;
    return e;
}

bool moveToLayer(PEGraphicsElement * node, const QString & layerId) {
    if (node == nullptr || node->parent() == nullptr) return false;
    // Search the WHOLE tree from the root for the layer group (a layer group is usually
    // a SIBLING of the node's current parent, not its parent).
    PEElement * root = rootOf(node);
    PEElement * layer = root ? findById(root, layerId) : nullptr;
    if (layer == nullptr) return false;   // never mis-file on the root
    if (layer == node) return false;      // cannot move a node into itself
    PEElement * parent = node->parent();
    // Detach from the current parent and attach under the layer group. The unique_ptr
    // moves ownership of the live node handle; addChild re-parents it.
    std::unique_ptr<PENode> detached = parent->removeChild(node);
    if (!detached) return false;
    layer->addChild(std::move(detached));
    // Keep the raw DOM in lock-step: move the backing element into the layer group's
    // DOM element (appended last == the typed addChild order), so the saved file's layer
    // structure matches the tree. Only possible when both are DOM-backed. QDom copies
    // SHARE one node tree (value-ness is a handle, not a snapshot), so a mutable copy of
    // the group appends the node's live element.
    if (node->hasSource() && layer->hasSource()) {
        QDomElement toDom = layer->source();
        QDomElement nodeDom = node->source();
        toDom.appendChild(nodeDom);
    }
    return true;
}

} // namespace PEEdit
} // namespace PEEngine

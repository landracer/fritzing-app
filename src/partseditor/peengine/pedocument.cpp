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

#include "pedocument.h"

#include <QDomElement>
#include <QRegularExpression>

namespace PEEngine {

// A leaf that paints (geometry or text) -> gets a minted id if it has none. A
// container (g/svg/defs/switch/a/symbol/marker/clipPath/mask) is NOT leaf art.
static bool isPaintLeaf(const QString & tag) {
    return tag == QLatin1String("rect") || tag == QLatin1String("circle")
        || tag == QLatin1String("ellipse") || tag == QLatin1String("line")
        || tag == QLatin1String("polyline") || tag == QLatin1String("polygon")
        || tag == QLatin1String("path") || tag == QLatin1String("image")
        || tag == QLatin1String("text") || tag == QLatin1String("tspan");
}
static bool isPaintServer(const QString & tag) {
    return tag == QLatin1String("linearGradient") || tag == QLatin1String("radialGradient")
        || tag == QLatin1String("pattern") || tag == QLatin1String("stop");
}
static bool isTextLeaf(const QString & tag) {
    return tag == QLatin1String("text") || tag == QLatin1String("tspan");
}

// The presentation attributes that participate in the cascade (specificity 0 from
// the attribute; a style= declaration overrides them at higher specificity).
static const QStringList & presentationAttrs() {
    static const QStringList a = {
        "fill","stroke","color","stop-color","opacity","fill-opacity","stroke-opacity","stop-opacity",
        "stroke-width","stroke-miterlimit","stroke-dasharray","stroke-dashoffset","stroke-linecap","stroke-linejoin",
        "fill-rule","clip-rule","display","visibility","overflow","pointer-events",
        "font-family","font-size","font-weight","font-style","letter-spacing","word-spacing","text-anchor",
        "writing-mode","direction","mask","clip-path","marker-start","marker-mid","marker-end"
    };
    return a;
}

// Lift `prop: value` pairs out of a style= value into (name,value) pairs.
static void parseStyleDeclarations(const QString & style, QHash<QString, QString> & into) {
    static const QRegularExpression decl(QStringLiteral("([a-zA-Z-]+)\\s*:\\s*([^;]+)"));
    auto it = decl.globalMatch(style);
    while (it.hasNext()) {
        const auto m = it.next();
        into.insert(m.captured(1).trimmed(), m.captured(2).trimmed());
    }
}

QString PEDocument::IdNormalizer::mint(const QString & base) {
    const int n = ++m_used[base];
    return n == 1 ? base : QStringLiteral("%1-%2").arg(base).arg(n, 2, 10, QLatin1Char('0'));
}

// Forward decl.
static void walkElement(const QDomElement & el, PEElement * parentEl, const PELayoutState & parentState,
                        PEDocument::IdNormalizer & norm, PEDocument::IdNormalizer & leafCounter);

static std::unique_ptr<PEElement> makeTypedElement(const QDomElement & el, PEElement * parentEl) {
    const QString tag = el.tagName();
    if (isPaintServer(tag)) return std::make_unique<PEPaintElement>(parentEl, tag);
    if (isTextLeaf(tag))    return std::make_unique<PETextElement>(parentEl, tag);
    if (isPaintLeaf(tag))   return std::make_unique<PEGeometryElement>(parentEl, tag);
    return std::make_unique<PEContainerElement>(parentEl, tag);   // g/svg/switch/a/defs/...
}

static void walkElement(const QDomElement & el, PEElement * parentEl, const PELayoutState & parentState,
                        PEDocument::IdNormalizer & norm, PEDocument::IdNormalizer & leafCounter) {
    const QString tag = el.tagName();
    auto e = makeTypedElement(el, parentEl);

    // id: the raw id attribute, or a minted unique one for selectable leaf art.
    const QString rawId = el.attribute(QStringLiteral("id"));
    const bool leaf = isPaintLeaf(tag);
    e->setId(!rawId.isEmpty() ? rawId : (leaf ? leafCounter.mint() : QString()));
    Q_UNUSED(norm);

    // transform stays raw on the node (composed by the paint walk; never baked).
    const QString tAttr = el.attribute(QStringLiteral("transform"));
    if (!tAttr.isEmpty()) {
        QTransform t;
        if (parseTransform(tAttr, &t)) e->setLocalTransform(t);
    }

    // Merge raw presentation attrs (spec 0) with style= declarations (spec 1/2) so
    // a style= declaration wins over a presentation attribute (CSS cascade). The
    // resolved value is stored raw on the node; the cascade is computed once here.
    QHash<QString, QString> merged = e->rawAttributes();   // starts empty for a fresh node
    for (const QString & a : presentationAttrs())
        if (el.hasAttribute(a)) merged.insert(a, el.attribute(a));   // spec 0
    if (el.hasAttribute(QStringLiteral("style"))) {
        QHash<QString, QString> fromStyle;
        parseStyleDeclarations(el.attribute(QStringLiteral("style")), fromStyle);
        // style= overrides the presentation attribute: apply AFTER, overwriting.
        for (auto it = fromStyle.cbegin(); it != fromStyle.cend(); ++it) merged.insert(it.key(), it.value());
    }
    // Geometry attrs are stored as raw attrs too (read by S3 via geom()).
    static const QStringList geomAttrs = {"x","y","width","height","rx","ry","cx","cy","r",
                                          "x1","y1","x2","y2","points","d","href","xlink:href"};
    for (const QString & a : geomAttrs)
        if (el.hasAttribute(a)) e->setRawAttribute(a, el.attribute(a));
    for (auto it = merged.cbegin(); it != merged.cend(); ++it) e->setRawAttribute(it.key(), it.value());

    // Resolve THIS element's state from the parent's resolved state + merged attrs.
    if (auto * g = dynamic_cast<PEGraphicsElement *>(e.get()))
        g->setState(PELayoutState::resolveAttrs(parentState, merged));

    // Recurse: children inherit this element's resolved state and composed transform.
    for (QDomNode n = el.firstChild(); !n.isNull(); n = n.nextSibling()) {
        if (n.isElement()) {
            const QDomElement child = n.toElement();
            // child's parent resolved state: this node's (already set above).
            const PELayoutState childParent =
                dynamic_cast<PEGraphicsElement*>(e.get()) ? dynamic_cast<PEGraphicsElement*>(e.get())->state()
                                                          : PELayoutState{};   // containers carry no state; pass through?
            // For a container, inherit the parent state unchanged (containers don't paint,
            // but their presentation props still inherit down -- so resolve into a temp).
            PELayoutState inherit = childParent;
            if (!dynamic_cast<PEGraphicsElement*>(e.get())) {
                // a container's own presentation attrs still cascade to children
                inherit = PELayoutState::resolveAttrs(parentState, merged);
            }
            walkElement(child, e.get(), inherit, norm, leafCounter);
        } else if (n.isText() && isTextLeaf(tag)) {
            // text content stored as a raw attr for S3/S5 layout.
            static_cast<PETextElement*>(e.get())->setRawAttribute(QStringLiteral("#text#"), n.toText().data());
        }
    }

    if (parentEl) parentEl->addChild(std::move(e));
}

std::unique_ptr<PEElement> PEDocument::load(const QDomDocument & doc) {
    const QDomElement root = doc.documentElement();
    IdNormalizer idNorm;        // for minted ids on id-less leaves
    PEDocument::IdNormalizer leaf;
    // We keep two counters so a minted id and an authored id never collide by space;
    // a single counter over the tree order is stable across rebuild/undo (rewrite 5.6).
    auto tree = std::unique_ptr<PEElement>();
    // The root <svg> is a container; walk its children, threading the initial state.
    auto rootEl = std::make_unique<PEContainerElement>(nullptr, root.tagName());
    if (!root.attribute(QStringLiteral("id")).isEmpty()) rootEl->setId(root.attribute(QStringLiteral("id")));
    const QString tAttr = root.attribute(QStringLiteral("transform"));
    if (!tAttr.isEmpty()) { QTransform t; if (parseTransform(tAttr, &t)) rootEl->setLocalTransform(t); }
    for (QDomNode n = root.firstChild(); !n.isNull(); n = n.nextSibling())
        if (n.isElement())
            walkElement(n.toElement(), rootEl.get(), PELayoutState{}, idNorm, leaf);
    tree = std::move(rootEl);
    return tree;
}

} // namespace PEEngine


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
#include <functional>
#include <vector>
#include <utility>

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
                        PEDocument::IdNormalizer & norm, PEDocument::IdNormalizer & leafCounter,
                        QHash<QString, PEElement*> & byId);

static std::unique_ptr<PEElement> makeTypedElement(const QDomElement & el, PEElement * parentEl) {
    const QString tag = el.tagName();
    if (isPaintServer(tag)) return std::make_unique<PEPaintElement>(parentEl, tag);
    if (isTextLeaf(tag))    return std::make_unique<PETextElement>(parentEl, tag);
    if (isPaintLeaf(tag))   return std::make_unique<PEGeometryElement>(parentEl, tag);
    return std::make_unique<PEContainerElement>(parentEl, tag);   // g/svg/switch/a/defs/...
}


// Resolve `url(#id)` -> the id string (without '#'), or "" if not a url() form.
static QString refTarget(const QString & v) {
    if (v.compare(QLatin1String("none"), Qt::CaseInsensitive) == 0) return QString();
    const int lp = v.indexOf(QLatin1Char('('));
    const int hash = v.indexOf(QLatin1Char('#'));
    if (lp < 0 || hash < 0 || hash > v.indexOf(QLatin1Char(')'), lp)) return QString();
    return v.mid(hash + 1, v.indexOf(QLatin1Char(')'), lp) - hash - 1);
}

static void walkElement(const QDomElement & el, PEElement * parentEl, const PELayoutState & parentState,
                        PEDocument::IdNormalizer & norm, PEDocument::IdNormalizer & leafCounter,
                        QHash<QString, PEElement*> & byId) {
    const QString tag = el.tagName();
    auto e = makeTypedElement(el, parentEl);

    // id: the raw id attribute, or a minted unique one for selectable leaf art.
    const QString rawId = el.attribute(QStringLiteral("id"));
    const bool leaf = isPaintLeaf(tag);
    e->setId(!rawId.isEmpty() ? rawId : (leaf ? leafCounter.mint() : QString()));
    Q_UNUSED(norm);
    if (e->id().isEmpty()) e->setId(leafCounter.mint(QStringLiteral("pe")));  // guarantee a lookup key
    byId.insert(e->id(), e.get());

    // transform stays raw on the node (composed by the paint walk; never baked).
    const QString tAttr = el.attribute(QStringLiteral("transform"));
    if (!tAttr.isEmpty()) {
        QTransform t;
        if (parseTransform(tAttr, &t)) e->setLocalTransform(t);
    }

    // Merge raw presentation attrs (spec 0) with style= declarations (spec 1/2) so
    // a style= declaration wins over a presentation attribute (CSS cascade).
    QHash<QString, QString> merged = e->rawAttributes();
    for (const QString & a : presentationAttrs())
        if (el.hasAttribute(a)) merged.insert(a, el.attribute(a));   // spec 0
    if (el.hasAttribute(QStringLiteral("style"))) {
        QHash<QString, QString> fromStyle;
        parseStyleDeclarations(el.attribute(QStringLiteral("style")), fromStyle);
        for (auto it = fromStyle.cbegin(); it != fromStyle.cend(); ++it) merged.insert(it.key(), it.value());
    }
    static const QStringList geomAttrs = {"x","y","width","height","rx","ry","cx","cy","r",
                                          "x1","y1","x2","y2","points","d","href","xlink:href"};
    for (const QString & a : geomAttrs)
        if (el.hasAttribute(a)) e->setRawAttribute(a, el.attribute(a));
    for (auto it = merged.cbegin(); it != merged.cend(); ++it) e->setRawAttribute(it.key(), it.value());

    // Resolve THIS element's state from the parent's resolved state + merged attrs.
    PELayoutState inherit;
    if (auto * g = dynamic_cast<PEGraphicsElement *>(e.get())) {
        g->setState(PELayoutState::resolveAttrs(parentState, merged));
        inherit = g->state();
    } else {
        inherit = PELayoutState::resolveAttrs(parentState, merged);
    }

    // Recurse: children inherit `inherit`.
    for (QDomNode n = el.firstChild(); !n.isNull(); n = n.nextSibling()) {
        if (n.isElement())
            walkElement(n.toElement(), e.get(), inherit, norm, leafCounter, byId);
        else if (n.isText() && isTextLeaf(tag))
            static_cast<PETextElement*>(e.get())->setRawAttribute(QStringLiteral("#text#"), n.toText().data());
    }

    if (parentEl) parentEl->addChild(std::move(e));
}

// After the tree is built and every node registered by id, resolve every url(#id)
// reference to its node pointer, and expand every <use href="#id"> into a deep
// clone of its target (self-reference skipped -- rewrite 2.4).
static void resolveRefs(PEElement * e, const QHash<QString, PEElement*> & byId);

static void resolveRefs(PEElement * e, const QHash<QString, PEElement*> & byId) {
    if (auto * g = dynamic_cast<PEGraphicsElement*>(e)) {
        const PELayoutState & s = g->state();
        const auto fill = g->rawAttribute(QStringLiteral("fill"));
        if (!fill.isEmpty()) { const QString t = refTarget(fill); if (!t.isEmpty()) g->setResolvedFill(byId.value(t, nullptr)); }
        const QString stroke = g->rawAttribute(QStringLiteral("stroke"));
        if (!stroke.isEmpty()) { const QString t = refTarget(stroke); if (!t.isEmpty()) g->setResolvedStroke(byId.value(t, nullptr)); }
        if (!s.clipPathRef.isEmpty()) g->setResolvedClip(byId.value(s.clipPathRef, nullptr));
        if (!s.maskRef.isEmpty())     g->setResolvedMask(byId.value(s.maskRef, nullptr));
        if (!s.markerStartRef.isEmpty()) g->setResolvedMarkerStart(byId.value(s.markerStartRef, nullptr));
        if (!s.markerMidRef.isEmpty())   g->setResolvedMarkerMid(byId.value(s.markerMidRef, nullptr));
        if (!s.markerEndRef.isEmpty())   g->setResolvedMarkerEnd(byId.value(s.markerEndRef, nullptr));
    }
    for (auto & c : e->children())
        if (auto * ce = dynamic_cast<PEElement*>(c.get())) resolveRefs(ce, byId);
}

// Expand <use> by deep-cloning the target's subtree into the use node. A use whose
// target is itself is skipped (no infinite recursion); a missing target contributes
// nothing. Nested <use> inside a clone is NOT re-expanded (one-level clone).
static void expandUse(PEElement * root, const QHash<QString, PEElement*> & byId) {
    std::vector<PEElement*> useNodes;
    std::function<void(PEElement*)> collect = [&](PEElement * e) {
        if (e->tagName().compare(QLatin1String("use"), Qt::CaseInsensitive) == 0)
            useNodes.push_back(e);
        for (auto & c : e->children())
            if (auto * ce = dynamic_cast<PEElement*>(c.get())) collect(ce);
    };
    collect(root);
    for (PEElement * useEl : useNodes) {
        QString href = useEl->rawAttribute(QStringLiteral("href"));
        if (href.isEmpty()) href = useEl->rawAttribute(QStringLiteral("xlink:href"));
        const QString target = href.startsWith(QLatin1Char('#')) ? href.mid(1) : href;
        PEElement * targetEl = byId.value(target, nullptr);
        if (!targetEl || targetEl == useEl) continue;   // missing target or self -> skip
        targetEl->cloneChildrenInto(useEl);
        useEl->setLocalTransform(useEl->localTransform() * targetEl->localTransform());
    }
}

// Bind each typed node to the raw QDomElement it was loaded from, walking the DOM and
// the typed tree in the SAME document order so element k of one matches element k of the
// other. Runs AFTER the tree is built (so no load-time write mirrors onto the DOM). From
// here on, a PEEdit mutation calls setRawAttribute/setTextContent/setLocalTransform on a
// node whose source is live, so the edit lands on the raw file (the single source of
// truth) as well as the typed map. A typed node with no DOM counterpart (a <use> clone
// child) keeps a null source and edits only its typed map until it is authored in.
static void bindSources(PEElement * typed, const QDomElement & dom) {
    typed->setSource(dom);
    // Pair the typed element-children with the DOM element-children positionally. Both
    // were produced in document order, so the kth element child of each is the same node.
    std::vector<PEElement *> kids;
    for (auto & c : typed->children())
        if (auto * ce = dynamic_cast<PEElement *>(c.get())) kids.push_back(ce);
    int i = 0;
    for (QDomElement c = dom.firstChildElement(); !c.isNull(); c = c.nextSiblingElement(), ++i)
        if (i < static_cast<int>(kids.size())) bindSources(kids[i], c);
}

std::unique_ptr<PEElement> PEDocument::load(const QDomDocument & doc) {
    const QDomElement root = doc.documentElement();
    IdNormalizer idNorm;
    PEDocument::IdNormalizer leaf;
    QHash<QString, PEElement*> byId;
    auto rootEl = std::make_unique<PEContainerElement>(nullptr, root.tagName());
    if (!root.attribute(QStringLiteral("id")).isEmpty()) rootEl->setId(root.attribute(QStringLiteral("id")));
    // NOTE: source is bound AFTER the tree is built (see bindSources below), NOT passed
    // through the constructors, so every load-time setRawAttribute/setId/setLocalTransform
    // runs with a null source and fills ONLY the typed map. A source set during load would
    // make those calls mirror back onto the DOM (rewriting e.g. `rotate(30 5 5)` as a
    // canonical `matrix(...)`) -- exactly the lossy bake the rewrite forbids.
    byId.insert(rootEl->id(), rootEl.get());
    const QString tAttr = root.attribute(QStringLiteral("transform"));
    if (!tAttr.isEmpty()) { QTransform t; if (parseTransform(tAttr, &t)) rootEl->setLocalTransform(t); }
    for (QDomNode n = root.firstChild(); !n.isNull(); n = n.nextSibling())
        if (n.isElement())
            walkElement(n.toElement(), rootEl.get(), PELayoutState{}, idNorm, leaf, byId);
    // Bind sources BEFORE resolveRefs/expandUse so the DOM<->tree positional pairing is
    // still 1:1 (expandUse clones children into <use> nodes, which would break the count
    // pairing). resolveRefs/expandUse only read raw attrs + add source-less clones, so
    // they are unaffected by the (still-null) sources being bound in the other order.
    bindSources(rootEl.get(), root);
    // resolve all url(#id) refs + expand <use> once the id map is complete.
    resolveRefs(rootEl.get(), byId);
    expandUse(rootEl.get(), byId);
    return std::unique_ptr<PEElement>(std::move(rootEl));
}

} // namespace PEEngine


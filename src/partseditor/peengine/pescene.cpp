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

#include "pescene.h"
#include "pegeom.h"

namespace PEEngine {

// A container that groups/defines but never paints a selectable leaf of its own.
bool PEScene::isNonSelectableContainer(const QString & tag) {
    const QString t = tag.toLower();
    return t == QLatin1String("defs") || t == QLatin1String("symbol")
        || t == QLatin1String("marker") || t == QLatin1String("clippath")
        || t == QLatin1String("mask") || t == QLatin1String("lineargradient")
        || t == QLatin1String("radialgradient") || t == QLatin1String("pattern")
        || t == QLatin1String("stop") || t == QLatin1String("filter");
}
bool PEScene::isEditable(const PENode * node) {
    if (node == nullptr) return false;
    if (node->kind() != PENode::Kind::Element) return false;   // text runs are not units
    auto * e = const_cast<PEElement *>(static_cast<const PEElement *>(node));
    // A paint-server / defs / marker / clip / mask container is never itself selectable.
    if (isNonSelectableContainer(e->tagName())) return false;
    // A paint-server is a PEPaintElement (not a graphics leaf) -> not editable.
    auto * g = dynamic_cast<PEGraphicsElement *>(e);
    if (g == nullptr) return false;
    const PELayoutState & s = g->state();
    // pointer-events:none and display:none/visibility:hidden art is not selectable.
    if (s.pointerEventsNone) return false;
    if (s.display == PEDisplay::None) return false;
    if (s.visibility != PEVisibility::Visible) return false;
    return true;
}

QPainterPath PEScene::localHitPath(const PEGraphicsElement * g) {
    QPainterPath out;
    if (g == nullptr) return out;
    if (const auto * geo = dynamic_cast<const PEGeometryElement *>(g)) {
        QPainterPath p;
        if (localPath(*geo, p)) out = p;    // fill/outline geometry in local coords
    } else if (const auto * txt = dynamic_cast<const PETextElement *>(g)) {
        const QRectF b = txt->localBounds();
        if (!b.isEmpty()) out.addRect(b);
    }
    // Stroke the fill geometry at stroke-width so a hairline <line> (zero-area
    // geometry) is clickable along its length, mirroring the legacy hitShape(). The
    // SVG initial stroke-width is 1; an absent/zero/garbage value defaults to that.
    const PELayoutState & s = g->state();
    if (s.stroke.fallback.isVisible() || s.stroke.isReference()) {
        const double sw = (s.strokeWidth.value > 0.0) ? s.strokeWidth.value : 1.0;
        if (!out.isEmpty()) {
            QPainterPathStroker stroker;
            stroker.setWidth(sw);
            out = out.united(stroker.createStroke(out));
        }
    }
    return out;
}

QTransform PEScene::composedTransform(const PEElement * e) {
    QTransform chain;
    if (e == nullptr) return chain;
    // Gather the ancestor chain leaf..root in root..leaf order. Pre-multiply so the
    // outermost (root) transform is the leftmost factor, exactly as PERenderState
    // composes (parent.current() * local); a nested-transform rect then hit-tests
    // where it paints (rewrite 2.3/2.5).
    QVector<const PEElement *> chainElems;
    for (const PEElement * cur = e; cur != nullptr; cur = cur->parent())
        chainElems.push_front(cur);
    for (const PEElement * cur : chainElems)
        chain = chain * cur->localTransform();
    return chain;
}

QPainterPath PEScene::sceneHitPath(const PEGraphicsElement * g) {
    QPainterPath local = localHitPath(g);
    if (local.isEmpty()) return local;
    return composedTransform(g).map(local);
}

// Walk the tree in document order, recording each editable leaf. Document order is
// required so a later (painted-on-top) unit wins an area tie deterministically. We
// do NOT descend into a non-selectable container (defs/symbol/marker/clipPath/mask/
// gradient/pattern/stop/filter): its subtree is a paint server or a definition, never
// selectable scene art (a <rect> inside a <clipPath> must not be selectable). Only a
// real grouping container (g/svg/switch/a) is walked into.
static void collectEditable(PEElement * e, QVector<PEGraphicsElement *> & out) {
    for (auto & c : e->children()) {
        auto * ce = dynamic_cast<PEElement *>(c.get());
        if (ce == nullptr) continue;                 // a text run is not a unit
        if (PEScene::isNonSelectableContainer(ce->tagName())) continue;  // boundary: do not descend
        if (PEScene::isEditable(ce))
            out.push_back(static_cast<PEGraphicsElement *>(ce));
        else
            collectEditable(ce, out);                 // a grouping container: walk inside
    }
}

PEGraphicsElement * PEScene::hitTest(const QPointF & scenePt) {
    if (!m_root) return nullptr;
    QVector<PEGraphicsElement *> leaves;
    collectEditable(m_root.get(), leaves);
    PEGraphicsElement * best = nullptr;
    qreal bestArea = 1e30;
    for (PEGraphicsElement * g : leaves) {
        const QPainterPath sp = sceneHitPath(g);
        if (sp.isEmpty()) continue;
        if (!sp.contains(scenePt)) continue;
        const QRectF b = sp.boundingRect();
        const qreal area = b.width() * b.height();
        // <= so a later (on-top) unit at an equal area wins the tie.
        if (area <= bestArea) { bestArea = area; best = g; }
    }
    return best;
}

void PEScene::setRoot(std::unique_ptr<PEElement> root) {
    m_root = std::move(root);
    m_selected = nullptr;   // old handle is dangling once its tree is gone
}

bool PEScene::select(PEGraphicsElement * node) {
    PEGraphicsElement * next = (node && isEditable(node)) ? node : nullptr;
    if (next == m_selected) return false;
    m_selected = next;
    return true;
}

void PEScene::clearSelection() { m_selected = nullptr; }

} // namespace PEEngine

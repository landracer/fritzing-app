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

#include "perenderstate.h"

namespace PEEngine {

PERenderState::PERenderState(const PEElement * element)
    : m_element(element), m_parent(nullptr), m_current(element ? element->localTransform() : QTransform()),
      m_mode(PERenderMode::Painting) {}

PERenderState::PERenderState(const PEElement * element, const PERenderState & parent)
    : PERenderState(element, parent, element ? element->localTransform() : QTransform()) {}

PERenderState::PERenderState(const PEElement * element, const PERenderState & parent,
                             const QTransform & local)
    : m_element(element), m_parent(&parent), m_current(parent.current() * local), m_mode(parent.mode()) {}

bool PERenderState::hasCycleReference(const PEElement * e) const {
    if (!e) return false;
    for (const PERenderState * s = this; s != nullptr; s = s->parent())
        if (s->element() == e) return true;   // e already on the chain -> cycle
    return false;
}

// Resolve a node's already-parsed fill/stroke into a concrete server. The fill
// server node was attached by the loader; we fold in the resolved fill-opacity.
PEPaintServer PERenderState::resolveFill(const PEGraphicsElement * e) {
    if (!e) return {};
    const PELayoutState & s = e->state();
    if (s.fill.isReference()) {
        PEPaintServer out;
        out.isColor = false;
        out.server = e->fillServer();          // may be null if target missing
        out.color = s.fill.fallback;
        out.opacity = s.fillOpacity;
        return out;
    }
    PEPaintServer out;
    out.isColor = true;
    QColor c = s.fill.fallback.value;
    c.setAlphaF(float(s.fillOpacity));
    out.color = PEColor{c};
    return out;
}
PEPaintServer PERenderState::resolveStroke(const PEGraphicsElement * e) {
    if (!e) return {};
    const PELayoutState & s = e->state();
    if (s.stroke.isReference()) {
        PEPaintServer out;
        out.isColor = false;
        out.server = e->strokeServer();
        out.color = s.stroke.fallback;
        out.opacity = s.strokeOpacity;
        return out;
    }
    PEPaintServer out;
    out.isColor = true;
    QColor c = s.stroke.fallback.value;
    c.setAlphaF(float(s.strokeOpacity));
    out.color = PEColor{c};
    return out;
}

// markerUnits=strokeWidth scales by stroke-width; userSpaceOnUse does not. The
// marker is placed at `origin` and rotated by `angle` (the vertex tangent angle).
QTransform PERenderState::markerTransform(const PEElement * marker, QPointF origin, double angle, double strokeWidth) {
    QTransform t;
    t.translate(origin.x(), origin.y());
    t.rotate(angle);
    const QString mu = marker ? marker->rawAttribute(QStringLiteral("markerUnits")) : QString();
    if (mu.compare(QLatin1String("strokeWidth"), Qt::CaseInsensitive) != 0) {
        // userSpaceOnUse: ignore stroke-width scaling (scale 1)
    } else {
        t.scale(strokeWidth, strokeWidth);
    }
    return t;
}

} // namespace PEEngine


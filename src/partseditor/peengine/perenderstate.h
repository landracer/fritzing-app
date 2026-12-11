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

#ifndef PEENGINE_PERENDERSTATE_H
#define PEENGINE_PERENDERSTATE_H

#include "penode.h"

#include <QPointF>
#include <QRectF>
#include <QTransform>

// ============================================================================
// PERenderState -- the INHERITED transform chain (rewrite doc 2.3, 5.2). This is
// what replaces the old flatten-to-absolute (bake) machinery. It is built per-node
// during a single walk, and handed to children:
//
//     child.current() = parent.current() * child.localTransform     // pre-multiply
//
// We NEVER bake a transform into coordinates -- the node keeps its `transform`
// intact (rewrite 5.2), and both the paint pass and the hit-test pass compose the
// SAME chain, so "what you select is what you see" regardless of authoring (2.5).
//
// A node may also carry a paint-server (a referenced gradient/pattern resolved at
// load), a clip-path/mask reference resolved to a node, and markers. Those are the
// resolved references S2 attaches so S3/S4 never re-resolve by id.
// ============================================================================
namespace PEEngine {

// The mode of a render pass: normal painting, or filling a clip/mask channel.
enum class PERenderMode { Painting, Clipping };

// A resolved paint server: either a solid color (no ref) or a reference to a
// gradient/pattern node (resolved ref) with an opacity. Consumed by S3/S4.
struct PEPaintServer {
    bool     isColor = true;        // false when it is a gradient/pattern ref
    PEColor  color;                 // solid color (isColor), or the fallback
    PEElement * server = nullptr;   // resolved gradient/pattern/stop node (ref mode)
    float    opacity = 1.0f;
    bool isNone() const { return isColor && !color.isVisible(); }
};

class PERenderState {
public:
    // Root state: identity local transform, identity current, painting mode.
    explicit PERenderState(const PEElement * element);
    // Child state: current = parent.current() * element->localTransform().
    PERenderState(const PEElement * element, const PERenderState & parent);
    // Variant with an explicit local transform (use/marker re-derives one).
    PERenderState(const PEElement * element, const PERenderState & parent, const QTransform & local);

    const PEElement * element() const { return m_element; }
    const PERenderState * parent() const { return m_parent; }
    const QTransform & current() const { return m_current; }
    PERenderMode mode() const { return m_mode; }
    void setMode(PERenderMode m) { m_mode = m; }

    // Cycle guard for use/clip/marker references: is `e` already on our parent chain?
    bool hasCycleReference(const PEElement * e) const;

    // Apply a node's resolved (already-parsed) fill/stroke paint, resolving the
    // fill-rule/fill-opacity to a server. The server node must be set on the
    // element by the loader before this is called.
    static PEPaintServer resolveFill(const PEGraphicsElement * e);
    static PEPaintServer resolveStroke(const PEGraphicsElement * e);

    // Compose a marker at `origin` with `angle`/`strokeWidth` (markerUnits scaling).
    static QTransform markerTransform(const PEElement * marker, QPointF origin, double angle, double strokeWidth);

private:
    const PEElement * m_element;
    const PERenderState * m_parent;
    QTransform m_current;
    PERenderMode m_mode;
};

} // namespace PEEngine

#endif // PEENGINE_PERENDERSTATE_H


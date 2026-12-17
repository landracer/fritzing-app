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

#ifndef PEENGINE_PESCENE_H
#define PEENGINE_PESCENE_H

#include "penode.h"
#include "perenderstate.h"

#include <QPointF>
#include <QPainterPath>
#include <QRectF>
#include <QTransform>
#include <memory>

// ============================================================================
// S4: the SCENE (rewrite doc 2.5 / 3.2 / S4). The typed tree (S1) + resolved
// paint state (S2) + per-kind local geometry (S3) become *selectable units*:
// every editable leaf is a selectable unit whose geometry is its own localPath()
// mapped through the SAME composed transform chain the paint pass uses, so what
// you select is exactly what you see regardless of authoring (rewrite 2.5).
//
// This is NOT a QGraphicsScene. The engine is headless and golden-testable like
// S0-S3; a QGraphicsItem shell (S7) will *drive* this. The contract it nails:
//   - hitTest(scenePoint) -> the NODE HANDLE (live pointer) of the smallest-area
//     editable leaf whose transformed geometry contains the point. No id lookup,
//     no findById (rewrite 2.6/5.6): the handle IS the identity, so a run of
//     identical primitives stays N distinct units (the id-collision bug cannot
//     recur). Selection holds the handle; undo replays on the same handle.
//   - a hairline <line> is clickable along its length (the geometry is stroked by
//     stroke-width, exactly as the legacy hitShape() did), and <text> is clickable
//     over its font-metric box; display:none / visibility:hidden / pointer-events:
//     none art is NOT selectable.
//
// The composed transform is built by walking node->parent() to the root and
// pre-multiplying each local transform (`parent.current() * local`), identical to
// PERenderState -- so a nested-transform rect hit-tests where it paints.
// ============================================================================
namespace PEEngine {

class PEScene {
public:
    PEScene() = default;

    // Own the typed tree. Setting a new root clears any current selection (the old
    // handle is dangling once its tree is gone).
    void setRoot(std::unique_ptr<PEElement> root);
    const PEElement * root() const { return m_root.get(); }

    // Is this node a selectable leaf (geometry/text that paints, not a paint-server
    // / defs / marker / clip / mask container, and not hidden / pointer-events:none)?
    static bool isEditable(const PENode * node);
    // A container that groups/defines but never paints a selectable leaf (defs/symbol/
    // marker/clipPath/mask/gradient/pattern/stop/filter). Used by callers walking the
    // tree so the painted set and the selectable set stay identical.
    static bool isNonSelectableContainer(const QString & tag);


    // The node's own LOCAL hit geometry: localPath()/localBounds() unioned with the
    // fill path STROKED at stroke-width (so hairlines are clickable) and, for text,
    // its font-metric box. Returns an empty path for a non-leaf / undecodable node.
    static QPainterPath localHitPath(const PEGraphicsElement * g);

    // localHitPath mapped into scene coords through the node's composed transform
    // chain (walks node->parent() to the root, pre-multiplying local transforms).
    static QPainterPath sceneHitPath(const PEGraphicsElement * g);

    // The composed scene transform of a node (the chain it paints under).
    static QTransform composedTransform(const PEElement * e);

    // Smallest-area editable leaf whose sceneHitPath contains `scenePt`; returns the
    // live node handle, or nullptr when nothing editable is under the point. Ties on
    // area break in favour of the unit LATER in document order (painted on top).
    PEGraphicsElement * hitTest(const QPointF & scenePt);

    // ---- selection (holds the live handle; no id re-resolution) ----
    PEGraphicsElement * selected() const { return m_selected; }
    bool hasSelection() const { return m_selected != nullptr; }
    // Select a node (returns true if selection changed). Selecting the already-
    // selected handle, or a non-editable/null node, clears or is a no-op as noted.
    bool select(PEGraphicsElement * node);
    void clearSelection();

private:
    std::unique_ptr<PEElement> m_root;
    PEGraphicsElement * m_selected = nullptr;   // borrowed live handle (owned by tree)
};

} // namespace PEEngine

#endif // PEENGINE_PESCENE_H

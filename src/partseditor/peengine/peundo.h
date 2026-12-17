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

#ifndef PEENGINE_PEUNDO_H
#define PEENGINE_PEUNDO_H

#include "penode.h"

#include <QDomDocument>
#include <QDomElement>
#include <QPointF>
#include <QRectF>
#include <QString>
#include <QVector>

// ============================================================================
// The UNDO stack. Every entry stores the edited leaf's id plus enough state to
// replay the inverse. Replay resolves the CURRENT typed node by id in the live
// tree (findNodeById) and re-invokes the S5 PEEdit primitive -- so an entry stays
// valid across an authoring reload (create/delete re-mint/reshuffle typed handles,
// which is precisely why a raw typed-handle could NOT be stored). The legacy's
// replay-by-id idempotence is preserved: ids are unique by construction.
//
// Structural kinds (Create/Delete/MoveToLayer/Terminal) mutate the DOM tree; the
// caller (PEModel) re-loads the typed tree from the DOM after applying, so the
// typed side always mirrors the DOM the entry rewrote.
// ============================================================================
namespace PEEngine {

class PEUndo {
public:
    struct Entry {
        enum class Kind { Move, Resize, Anchor, Stroke, Property, TextContent, Create, Delete, MoveToLayer };
        Kind kind = Kind::Move;
        QString id;                   // the leaf id (structural kinds re-resolve / re-insert by id)
        // The live typed node handle for the typed kinds (Move/Resize/Anchor/Stroke/Property/TextContent).
        // A pure typed edit does NOT change the tree structure, so the handle stays valid across it.
        PEGraphicsElement * node = nullptr;
        QPointF delta;                // Move (local)
        QRectF  from, to;             // Resize (local boxes)
        int     segmentIndex = -1;    // Anchor
        QPointF anchorFrom, anchorTo; // Anchor (local)
        double  strokeFrom = 0.0, strokeTo = 0.0;
        QString attrName, attrFrom, attrTo;     // Property
        QString textFrom, textTo;               // TextContent
        // Terminal handled widget-side (pure DOM), not via PEUndo.
        QPointF termFrom, termTo;
        // Create/Delete/MoveToLayer: the recorded element (a clone for Create/Insert, the live one's slot).
        QDomElement element;          // the element cloned/removed
        QDomElement parent;           // the layer group (or any DOM parent) the element lived in
        int         parentIndex = -1; // slot among parent's element children
        QDomElement toGroup;          // MoveToLayer: the group moved INTO
        int         toIndex = -1;     // MoveToLayer: the slot there
    };

    PEUndo() = default;

    // Provide the live DOM document + the id->node resolver so apply() can (a) replay a typed edit on the
    // node found by id, and (b) re-insert/remove a recorded DOM element. PEModel wires these before pushing.
    void setContext(QDomDocument * doc, std::function<PEGraphicsElement *(const QString &)> resolver);

    void push(const Entry & e);
    // Apply the last entry in reverse / next in forward; return true when the entry was a STRUCTURAL
    // (DOM-tree) kind, so the caller (PEModel) reloads its typed tree to match the DOM. Typed kinds return
    // false (the live handle in the entry is still valid, so no reload is needed -- reloading would free it).
    bool undo(bool * structuralOut = nullptr);
    bool redo(bool * structuralOut = nullptr);
    bool canUndo() const { return m_pos > 0; }
    bool canRedo() const { return m_pos < m_stack.size(); }
    int  count()  const { return m_stack.size(); }
    int  pos()    const { return m_pos; }
    bool dirty()  const { return m_dirty; }
    void clear();   // clear the stack and the dirty flag (e.g. after a save or a document swap)
    void setDirty(bool d) { m_dirty = d; }

private:
    static void apply(const Entry & e, bool forward,
                      QDomDocument * doc,
                      const std::function<PEGraphicsElement *(const QString &)> & resolver);

    QVector<Entry> m_stack;
    int            m_pos   = 0;
    bool           m_dirty = false;
    QDomDocument * m_doc = nullptr;
    std::function<PEGraphicsElement *(const QString &)> m_resolver;
};

} // namespace PEEngine

#endif // PEENGINE_PEUNDO_H

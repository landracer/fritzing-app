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

#include <QPointF>
#include <QRectF>
#include <QString>
#include <QVector>

// ============================================================================
// S6: the UNDO stack (rewrite doc S6). The S5 edit primitives (PEEdit::moveBy /
// resizeTo / editPathAnchor / setTextContent / setFontSize / setFontFamily /
// setTextColor / setStrokeWidth / moveToLayer) are what the user actually mutates;
// S6 wraps each in a tagged ENTRY that stores the live node handle (the SAME live
// PEElement* handle PEScene returns for selection -- rewrite 2.6/5.6: the handle IS
// the identity, never an id) plus enough before/after state that undo() replays the
// inverse and redo() replays forward, and BOTH go through the SAME PEEdit primitive
// the forward edit uses. So every edit's undo/redo path is the S5 primitive, and the
// id-collision trap that plagued the legacy (findById(e.id) collapsing a run of
// identical primitives onto the first match) is STRUCTURALLY impossible here -- the
// entry stores the node pointer, not its id.
//
// Create/Delete are deliberately not part of S6. The legacy carried a QDomElement +
// parent + slot for the clone, and the whole reason it stored them was to re-insert
// a removed node by id (a subtle, fragile mechanism the whole rewrite exists to
// retire). Create/Delete are S8 authoring (rewrite doc S8), where the whole typed-
// node builder surface exists. S6 covers what an existing node can already be edited
// into (Move/Resize/Anchor/Stroke/Property/TextContent), each replayed by the same
// PEEdit primitive on the live handle.
//
// No-op guard (legacy lesson -- a seed must not look like an edit): the caller decides
// what to push; PEUndo::push only handles storage and dispatch, and it returns the
// index it pushed so the caller can inspect. A push with an unchanged value would push
// a step, so the CALLER is responsible for not calling push in that case (e.g. a
// setter that checks before/after equality first).
// ============================================================================
namespace PEEngine {

class PEUndo {
public:
    // One undoable edit on one node. The Kind tag picks which fields apply.
    struct Entry {
        enum class Kind { Move, Resize, Anchor, Stroke, Property, TextContent };
        Kind kind = Kind::Move;
        PEGraphicsElement * node = nullptr;   // the LIVE handle (rewrite 2.6/5.6)
        // Move: applied forward on redo, negated on undo (a path is via localTransform;
        // every other kind is a raw geometry-attr rewrite -- PEEdit::moveBy handles it).
        QPointF delta;
        // Resize: undo restores `from`, redo applies `to` (both via PEEdit::resizeTo).
        QRectF  from, to;
        // Anchor: PEEdit::editPathAnchor(node, segmentIndex, anchorFrom/To).
        int     segmentIndex = -1;
        QPointF anchorFrom, anchorTo;
        // Stroke: PEEdit::setStrokeWidth(node, strokeFrom/To).
        double  strokeFrom = 0.0, strokeTo = 0.0;
        // Property: raw-attribute write (font-size / font-family / fill / stroke /
        // any presentation attr the loader already lifted into m_raw).
        QString attrName, attrFrom, attrTo;
        // TextContent: writes #text# on a PETextElement via PEEdit::setTextContent.
        QString textFrom, textTo;
    };

    PEUndo() = default;

    // Push an edit onto the stack, dropping any redo tail (the caller has committed
    // a forward edit and the redo side is now invalid). Always dirty on a real push.
    void push(const Entry & e);

    // Undo the last committed edit (decrement pos) and replay the inverse on the
    // stored handle. No-op if nothing to undo.
    bool undo();
    // Redo the next edit (increment pos) and replay it forward on the stored handle.
    bool redo();

    bool canUndo() const { return m_pos > 0; }
    bool canRedo() const { return m_pos < m_stack.size(); }

    int  count()  const { return m_stack.size(); }
    int  pos()    const { return m_pos; }
    bool dirty()  const { return m_dirty; }
    void clear();   // clear the stack and the dirty flag (e.g. after a save)

private:
    // Apply `e` forward (redo) or reverse (undo). The two share the PEEdit primitive;
    // only the "target value" differs per Kind (from-field on undo, to-field on redo).
    static void apply(const Entry & e, bool forward);

    QVector<Entry> m_stack;
    int            m_pos   = 0;
    bool           m_dirty = false;
};

} // namespace PEEngine

#endif // PEENGINE_PEUNDO_H

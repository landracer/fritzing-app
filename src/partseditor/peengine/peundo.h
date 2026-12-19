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

// ----------------------------------------------------------------------------
// One graphic's raw-DOM state before and after an authoring write.
//
// This is the undo record for authoring that happens OUTSIDE PEEdit -- the connector link layer
// (PELink::ensurePin / ensureTerminal / clearTerminal) writes raw QDom, so there is no typed node and
// no per-kind primitive to replay, and the typed tree is re-loaded right afterwards anyway (which
// frees every handle a typed entry could have stored). So the record stores the DOM itself, keyed by
// the graphic's id: ids are unique by construction, so they are the ONLY identity that survives a
// reload plus an arbitrary number of undo/redo cycles (AGENTS 5: remove BY id, never by a captured
// handle -- a redo re-inserts a fresh clone carrying the same id).
//
// `before` is a snapshot of the element that carried this id BEFORE the write (null: it did not exist)
// and `after` the element as the write LEFT it (null: the write removed it). Restoring one side means:
// remove whatever carries the id now, then put the recorded element back in its recorded slot. That ONE
// rule covers create, reposition, re-parent, replace-a-stale-node and delete, so no caller has to
// branch on which shape it triggered -- and a repositioned pin comes BACK on undo instead of being
// deleted out from under the user.
// ----------------------------------------------------------------------------
struct PEDomChange {
    QString id;
    QDomElement before, beforeParent;   int beforeIndex = -1;   // before.isNull() == the graphic was created
    QDomElement after,  afterParent;    int afterIndex  = -1;   // after.isNull()  == the graphic was removed
    // The group each side lived in, by id, re-resolved on APPLY so a restore lands in the group the tree has
    // NOW rather than in a handle the tree no longer contains (art outside a layer group is invisible art).
    // TWO ids, not one: a re-parent has a different group on each side, and undo must go BACK to the old one.
    // A single id was overwritten by settle() with the AFTER group, which made undo of a re-parent a no-op.
    QString beforeParentId, afterParentId;
    // Set by settleDom() once the AFTER side has been read. Without it an unsettled record (before filled,
    // after still null) is indistinguishable from a DELETION, and applying it on redo would delete a graphic
    // that was never touched. Every writer settles what it records; this makes a record that forgot inert.
    bool settled = false;

    // True when the write actually changed something: a click that lands a pin exactly where its pad
    // already is must push NOTHING (a seed must not look like an edit). False until settled.
    bool changed() const;
};

// Snapshot the element carrying `id` BEFORE an out-of-band write to it. Call settle() with the same
// record AFTER the write to complete it. PEDomChange::changed() is false until settled.
PEDomChange snapshotDom(const QDomDocument & doc, const QString & id);
void settleDom(PEDomChange * change, const QDomDocument & doc);

// Apply one recorded side of a change directly: forward == true writes the AFTER side, false the BEFORE.
// PEUndo uses this for Authoring entries; a caller uses it to CANCEL a live gesture -- rolling a drag back
// to where it started must restore the pre-drag markup VERBATIM, which re-writing coordinates from a point
// does not (cosmetic markup drift, and for a locator rect a half-size offset).
void restoreDomChange(const QDomElement & root, const PEDomChange & change, bool forward);

class PEUndo {
public:
    struct Entry {
        enum class Kind { Move, Resize, Anchor, Stroke, Property, TextContent, Create, Delete, MoveToLayer,
                          Authoring };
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
        // Authoring: one user action performed on the raw DOM by a collaborator (the connector link
        // layer), as one or more before/after snapshots. ONE entry -- not one per element -- so a place
        // click that writes a pad AND its terminal locator rect comes back with a single Ctrl+Z, and a
        // whole "create every missing graphic" batch undoes as the batch it was. Always structural: the
        // writes happened behind the typed tree's back, so the caller reloads (which is also what makes
        // newly created art selectable and hit-testable in the first place).
        QVector<PEDomChange> changes;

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

    // Re-point every TYPED entry's live handle after the caller rebuilt the typed tree. A reload frees every
    // typed node, so an entry that holds one is left holding freed memory -- and the next Ctrl+Z replays on
    // it. Ids are unique by construction, so each entry is re-resolved through `resolver`; an entry the
    // resolver cannot resolve (its graphic is gone, or its id was minted per-load and no longer means the
    // same node) is made INERT rather than left dangling: a step that does nothing beats a step that edits
    // somebody else's shape, and beats a crash outright.
    void repointHandles(const std::function<PEGraphicsElement *(const QString &)> & resolver);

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

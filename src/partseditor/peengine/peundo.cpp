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

#include "peundo.h"
#include "peedit.h"
#include "pegeom.h"

#include <QDomNode>
#include <QTextStream>

namespace PEEngine {

// Resolve a DOM element by id anywhere under root (DFS, document order).
static QDomElement findElementById(const QDomElement & root, const QString & id) {
    if (root.isNull()) return QDomElement();
    if (root.attribute(QStringLiteral("id")) == id) return root;
    for (QDomElement c = root.firstChildElement(); !c.isNull(); c = c.nextSiblingElement()) {
        QDomElement f = findElementById(c, id);
        if (!f.isNull()) return f;
    }
    return QDomElement();
}
// Insert `el` at element-child index `index` of parent (append when index<0 or past the end).
static void insertElementAt(QDomElement parent, QDomElement el, int index) {
    if (index < 0) { parent.appendChild(el); return; }
    int i = 0;
    for (QDomElement c = parent.firstChildElement(); !c.isNull(); c = c.nextSiblingElement(), ++i) {
        if (i == index) { parent.insertBefore(el, c); return; }
    }
    parent.appendChild(el);
}
// The slot (element-child index) `child` occupies inside `parent`.
static int domChildIndex(const QDomElement & parent, const QDomElement & child) {
    int i = 0;
    for (QDomElement c = parent.firstChildElement(); !c.isNull(); c = c.nextSiblingElement(), ++i)
        if (c == child) return i;
    return -1;
}

// Are these the same group? Layer groups are addressed by id (that is how the link layer finds them to
// write into), so an id comparison is the honest identity test; QDom node comparison against a group read
// back out of the tree is not dependable for "is this the same parent" (AGENTS 5).
static bool sameDomParent(const QDomElement & a, const QDomElement & b) {
    if (a.isNull() && b.isNull()) return true;
    if (a.isNull() != b.isNull()) return false;
    const QString ai = a.attribute(QStringLiteral("id")), bi = b.attribute(QStringLiteral("id"));
    if (!ai.isEmpty() || !bi.isEmpty()) return ai == bi;
    return a.tagName() == b.tagName() && a.parentNode() == b.parentNode();
}

// ----------------------------------------------------------------------------
// PEDomChange -- the undo record for authoring done OUTSIDE PEEdit (see peundo.h).
// ----------------------------------------------------------------------------

// Serialize a subtree for the "did this write change anything" comparison. QDomElement has NO toString()
// in Qt6 (only QDomDocument does -- a compile error, not a silent miss), and QDomNode::save is the one that
// walks a subtree, so markup is compared through a QTextStream. Attribute order is fixed by QDom, so two
// identical graphics serialize byte-identically and a real change always shows up.
static QString domMarkup(const QDomElement & el) {
    if (el.isNull()) return QString();
    QString s;
    QTextStream ts(&s);
    el.save(ts, 0);
    return s;
}

bool PEDomChange::changed() const {
    if (!settled) return false;                               // never completed: inert, not a deletion
    if (before.isNull() && after.isNull()) return false;      // nothing here before, nothing written
    if (before.isNull() != after.isNull()) return true;       // created, or removed
    if (beforeIndex != afterIndex) return true;
    if (!sameDomParent(beforeParent, afterParent)) return true;
    return domMarkup(before) != domMarkup(after);
}

PEDomChange snapshotDom(const QDomDocument & doc, const QString & id) {
    PEDomChange c;
    c.id = id;
    if (id.isEmpty() || doc.isNull()) return c;
    const QDomElement live = findElementById(doc.documentElement(), id);
    if (live.isNull()) return c;                              // the write that follows will create it
    c.before = live.cloneNode().toElement();                  // detached copy: keeps the OLD attribute values
    c.beforeParent = live.parentNode().toElement();
    c.beforeParentId = c.beforeParent.isNull() ? QString()
                                               : c.beforeParent.attribute(QStringLiteral("id"));
    c.beforeIndex = domChildIndex(c.beforeParent, live);
    return c;
}

void settleDom(PEDomChange * change, const QDomDocument & doc) {
    if (change == nullptr || change->id.isEmpty() || doc.isNull()) return;
    // Set BEFORE the null-element early return: an id that is gone after the write is a REMOVAL, and a
    // removal is a perfectly valid settled record.
    change->settled = true;
    const QDomElement live = findElementById(doc.documentElement(), change->id);
    if (live.isNull()) return;                                // `after` stays null: the write removed it
    change->after = live.cloneNode().toElement();
    change->afterParent = live.parentNode().toElement();
    change->afterParentId = change->afterParent.isNull() ? QString()
                                                         : change->afterParent.attribute(QStringLiteral("id"));
    change->afterIndex = domChildIndex(change->afterParent, live);
}

// Put one recorded graphic back: whatever currently carries the id comes out of the tree, and the
// recorded side goes into its recorded slot. The `after` side == redo, the `before` side == undo.
// Removing BY ID (not by the stored handle) is deliberate: a previous redo re-inserted a fresh CLONE
// carrying the same id, so the handle in the record is not the node that is in the tree now (AGENTS 5).
//
// NOT static, and exported in peundo.h on purpose: a CANCELLED gesture (a terminal drag released back on its
// own start point) must roll back exactly what its own live writes did, and re-deriving that rollback by
// re-writing coordinates from a point produces cosmetically different markup -- and, for a locator rect, a
// half-size offset -- in a document the user never changed. Undo and cancel share one restore primitive so
// they cannot drift apart.
void restoreDomChange(const QDomElement & root, const PEDomChange & c, bool forward) {
    QDomElement live = findElementById(root, c.id);
    if (!live.isNull() && !live.parentNode().isNull()) live.parentNode().removeChild(live);

    const QDomElement keep = forward ? c.after : c.before;
    QDomElement parent = forward ? c.afterParent : c.beforeParent;
    const QString wantPid = forward ? c.afterParentId : c.beforeParentId;
    const int index = forward ? c.afterIndex : c.beforeIndex;
    if (keep.isNull()) return;                                // this side had no graphic: that IS the removal
    if (!wantPid.isEmpty()) {
        const QDomElement now = findElementById(root, wantPid);
        if (!now.isNull()) parent = now;                      // restore into the group the tree has NOW
    }
    if (parent.isNull()) return;
    insertElementAt(parent, keep.cloneNode().toElement(), index);
}

void PEUndo::setContext(QDomDocument * doc, std::function<PEGraphicsElement *(const QString &)> resolver) {
    m_doc = doc;
    m_resolver = std::move(resolver);
}

void PEUndo::apply(const Entry & e, bool forward,
                   QDomDocument * doc,
                   const std::function<PEGraphicsElement *(const QString &)> & resolver) {
    switch (e.kind) {
        // ---- authoring: raw-DOM writes recorded as before/after snapshots, replayed by id ----
        case Entry::Kind::Authoring: {
            if (doc == nullptr) break;
            const QDomElement root = doc->documentElement();
            if (root.isNull()) break;
            // A batch is one user action, so undo unwinds it in REVERSE (the anchor comes out before the
            // pad, the last thing drawn being the first thing taken back) while redo replays it forward.
            if (forward) {
                for (const PEDomChange & c : e.changes) restoreDomChange(root, c, /*forward=*/true);
            } else {
                for (int i = e.changes.size() - 1; i >= 0; --i) restoreDomChange(root, e.changes.at(i), /*forward=*/false);
            }
            break;
        }
        // ---- typed edits: replay on the stored live handle (the tree is unchanged, so it is valid) ----
        case Entry::Kind::Move:
            if (e.node) PEEdit::moveBy(e.node, forward ? e.delta : -e.delta);
            break;
        case Entry::Kind::Resize: {
            auto * g = dynamic_cast<PEGeometryElement *>(e.node);
            if (g) PEEdit::resizeTo(g, g->localPath().boundingRect(), forward ? e.to : e.from);
            break;
        }
        case Entry::Kind::Anchor: {
            auto * g = dynamic_cast<PEGeometryElement *>(e.node);
            if (g) PEEdit::editPathAnchor(g, e.segmentIndex, forward ? e.anchorTo : e.anchorFrom);
            break;
        }
        case Entry::Kind::Stroke:
            if (e.node) PEEdit::setStrokeWidth(e.node, forward ? e.strokeTo : e.strokeFrom);
            break;
        case Entry::Kind::Property:
            if (e.node) e.node->setRawAttribute(e.attrName, forward ? e.attrTo : e.attrFrom);
            break;
        case Entry::Kind::TextContent: {
            auto * t = dynamic_cast<PETextElement *>(e.node);
            if (t) PEEdit::setTextContent(t, forward ? e.textTo : e.textFrom);
            break;
        }
        // ---- structural edits: mutate the DOM by id + slot; the caller reloads the typed tree after ----
        case Entry::Kind::Create: {
            if (doc == nullptr) break;
            const QDomElement root = doc->documentElement();
            QDomElement live = findElementById(root, e.id);
            if (forward) {
                QDomElement parent = e.parent.isNull() ? live.parentNode().toElement() : e.parent;
                if (!parent.isNull()) insertElementAt(parent, e.element.cloneNode().toElement(), e.parentIndex);
            } else if (!live.isNull() && !live.parentNode().isNull()) {
                live.parentNode().removeChild(live);   // remove BY id (replay-safe, not by handle)
            }
            break;
        }
        case Entry::Kind::Delete: {
            if (doc == nullptr) break;
            const QDomElement root = doc->documentElement();
            if (forward) {
                QDomElement live = findElementById(root, e.id);
                if (!live.isNull() && !live.parentNode().isNull()) live.parentNode().removeChild(live);
            } else {
                QDomElement parent = e.parent.isNull() ? e.element.parentNode().toElement() : e.parent;
                if (!parent.isNull()) insertElementAt(parent, e.element.cloneNode().toElement(), e.parentIndex);
            }
            break;
        }
        case Entry::Kind::MoveToLayer: {
            if (doc == nullptr) break;
            const QDomElement root = doc->documentElement();
            QDomElement live = findElementById(root, e.id);
            if (live.isNull()) break;
            if (forward) {
                QDomElement to = e.toGroup;
                if (!to.isNull() && to != live) {
                    if (!live.parentNode().isNull()) live.parentNode().removeChild(live);
                    if (e.toIndex < 0) to.appendChild(live);
                    else insertElementAt(to, live, e.toIndex);
                }
            } else {
                QDomElement from = e.parent.isNull() ? live.parentNode().toElement() : e.parent;
                if (!from.isNull()) { if (!live.parentNode().isNull() && live.parentNode().toElement() != from) live.parentNode().removeChild(live); insertElementAt(from, live, e.parentIndex); }
            }
            break;
        }
    }
}

static bool isStructural(PEUndo::Entry::Kind k) {
    return k == PEUndo::Entry::Kind::Create || k == PEUndo::Entry::Kind::Delete || k == PEUndo::Entry::Kind::MoveToLayer
        || k == PEUndo::Entry::Kind::Authoring;
}

void PEUndo::push(const Entry & in) {
    // Stamp the edited leaf's id onto a typed entry so repointHandles() can find that leaf again after an
    // authoring reload rebuilds the typed tree. Derived HERE rather than trusted from the call sites: a
    // typed entry holding a handle with no id is a step that turns into a dangling pointer on the next
    // reload, and the crash surfaces far away from whoever pushed it.
    Entry e = in;
    if (e.node != nullptr && e.id.isEmpty()) e.id = e.node->id();
    m_stack.resize(m_pos);
    m_stack.push_back(e);
    m_pos = m_stack.size();
    m_dirty = true;
}

bool PEUndo::undo(bool * structuralOut) {
    if (!canUndo()) { if (structuralOut) *structuralOut = false; return false; }
    const Entry e = m_stack.at(m_pos - 1);
    --m_pos;
    apply(e, /*forward=*/false, m_doc, m_resolver);
    m_dirty = true;
    if (structuralOut) *structuralOut = isStructural(e.kind);
    return true;
}
bool PEUndo::redo(bool * structuralOut) {
    if (!canRedo()) { if (structuralOut) *structuralOut = false; return false; }
    const Entry e = m_stack.at(m_pos);
    ++m_pos;
    apply(e, /*forward=*/true, m_doc, m_resolver);
    m_dirty = true;
    if (structuralOut) *structuralOut = isStructural(e.kind);
    return true;
}

void PEUndo::clear() {
    m_stack.clear();
    m_pos = 0;
    m_dirty = false;
}

void PEUndo::repointHandles(const std::function<PEGraphicsElement *(const QString &)> & resolver) {
    if (!resolver) return;
    for (Entry & e : m_stack) {
        switch (e.kind) {
            // Structural kinds resolve their target by id AT APPLY time, so they hold no live handle to fix.
            case Entry::Kind::Create:
            case Entry::Kind::Delete:
            case Entry::Kind::MoveToLayer:
            case Entry::Kind::Authoring:
                continue;
            case Entry::Kind::Move:
            case Entry::Kind::Resize:
            case Entry::Kind::Anchor:
            case Entry::Kind::Stroke:
            case Entry::Kind::Property:
            case Entry::Kind::TextContent:
                break;
        }
        // Re-resolve EVERY typed entry, including one an earlier reload already made inert: if the graphic
        // comes back (undo of the delete that removed it), its own earlier edits must become live again.
        // Identity here is the id, which is what the whole engine uses; the alternative is a raw pointer into
        // a freed tree.
        e.node = resolver(e.id);                    // may be null: the entry stays inert, it must not dangle
    }
}

} // namespace PEEngine

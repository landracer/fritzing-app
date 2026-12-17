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

void PEUndo::setContext(QDomDocument * doc, std::function<PEGraphicsElement *(const QString &)> resolver) {
    m_doc = doc;
    m_resolver = std::move(resolver);
}

void PEUndo::apply(const Entry & e, bool forward,
                   QDomDocument * doc,
                   const std::function<PEGraphicsElement *(const QString &)> & resolver) {
    switch (e.kind) {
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
    return k == PEUndo::Entry::Kind::Create || k == PEUndo::Entry::Kind::Delete || k == PEUndo::Entry::Kind::MoveToLayer;
}

void PEUndo::push(const Entry & e) {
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

} // namespace PEEngine

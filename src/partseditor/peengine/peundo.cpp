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

namespace PEEngine {

// Re-derive the node's current local bounds for a resize replay. PEEdit::resizeTo needs
// a `from` box for the point-list kinds (polyline/polygon) to scale from; on replay we
// read the CURRENT decoded box, exactly like the forward commit did at grab time.
static QRectF currentBounds(PEGeometryElement * g) {
    return g->localPath().boundingRect();
}

void PEUndo::apply(const Entry & e, bool forward) {
    if (e.node == nullptr) return;   // a stale entry (e.g. its tree was replaced) no-ops
    switch (e.kind) {
        case Entry::Kind::Move:
            PEEdit::moveBy(e.node, forward ? e.delta : -e.delta);
            break;
        case Entry::Kind::Resize: {
            auto * g = dynamic_cast<PEGeometryElement *>(e.node);
            if (g == nullptr) break;
            // Forward applies the `to` box; reverse fits back to `from`. The `from`
            // arg to resizeTo is the node's CURRENT box (scale source for point lists).
            const QRectF target = forward ? e.to : e.from;
            PEEdit::resizeTo(g, currentBounds(g), target);
            break;
        }
        case Entry::Kind::Anchor: {
            auto * g = dynamic_cast<PEGeometryElement *>(e.node);
            if (g == nullptr) break;
            PEEdit::editPathAnchor(g, e.segmentIndex, forward ? e.anchorTo : e.anchorFrom);
            break;
        }
        case Entry::Kind::Stroke:
            PEEdit::setStrokeWidth(e.node, forward ? e.strokeTo : e.strokeFrom);
            break;
        case Entry::Kind::Property:
            e.node->setRawAttribute(e.attrName, forward ? e.attrTo : e.attrFrom);
            break;
        case Entry::Kind::TextContent: {
            auto * t = dynamic_cast<PETextElement *>(e.node);
            if (t == nullptr) break;
            PEEdit::setTextContent(t, forward ? e.textTo : e.textFrom);
            break;
        }
    }
}

void PEUndo::push(const Entry & e) {
    m_stack.resize(m_pos);     // drop the redo tail
    m_stack.push_back(e);
    m_pos = m_stack.size();
    m_dirty = true;
}

bool PEUndo::undo() {
    if (!canUndo()) return false;
    const Entry e = m_stack.at(m_pos - 1);
    --m_pos;
    apply(e, /*forward=*/false);
    m_dirty = true;
    return true;
}

bool PEUndo::redo() {
    if (!canRedo()) return false;
    const Entry e = m_stack.at(m_pos);
    ++m_pos;
    apply(e, /*forward=*/true);
    m_dirty = true;
    return true;
}

void PEUndo::clear() {
    m_stack.clear();
    m_pos = 0;
    m_dirty = false;
}

} // namespace PEEngine
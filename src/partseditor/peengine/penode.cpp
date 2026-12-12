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

#include "penode.h"

namespace PEEngine {

// setId records the id on the typed node and, when backed by a DOM element, on that
// element too (ids are the selection/undo identity and must survive a save round-trip).
void PEElement::setId(const QString & id) {
    m_id = id;
    if (!m_source.isNull()) m_source.setAttribute(QStringLiteral("id"), id);
}

PENode * PEElement::addChild(std::unique_ptr<PENode> child) {
    child->setParent(this);
    PENode * raw = child.get();
    m_children.push_back(std::move(child));
    return raw;
}

std::unique_ptr<PENode> PEElement::removeChild(PENode * child) {
    if (child == nullptr) return nullptr;
    for (auto it = m_children.begin(); it != m_children.end(); ++it) {
        if (it->get() == child) {
            std::unique_ptr<PENode> released = std::move(*it);
            m_children.erase(it);
            released->setParent(nullptr);   // now owned by the caller, parentless
            return released;
        }
    }
    return nullptr;
}

void PEElement::cloneChildrenInto(PEElement * dst) const {
    for (const auto & c : m_children)
        dst->addChild(c->clone());
}

// ---- raw attribute storage + concrete clones (deep: carry tag, id, attrs,
//      transform, resolved state, and children) ----

// A typed-attribute write mirrors onto the backing DOM element (the raw source of truth),
// so a geometry/presentation edit persists to the file and the tree stays in lock-step
// with the DOM it was loaded from. A node with no source (an authoring clone) only
// changes the typed map. `#text#` is not a real attribute, so it never hits the DOM path.
void PEElement::setRawAttribute(const QString & name, const QString & value, int specificity) {
    Q_UNUSED(specificity);
    m_raw.insert(name, value);
    if (!m_source.isNull() && !name.startsWith(QLatin1Char('#')))
        m_source.setAttribute(name, value);
}
QString PEElement::rawAttribute(const QString & name) const {
    return m_raw.value(name, QString());
}

// Explicit raw-attribute write that also mirrors to the DOM (same path as a loader
// write); named to read as the editing primitive it is.
void PEElement::setAttribute(const QString & name, const QString & value) {
    setRawAttribute(name, value, 0);
}

// A text node's content lives in a child text node; keep the raw DOM and the typed
// #text# raw attr in lock-step so both the render (localBounds) and the save agree.
void PEElement::setTextContent(const QString & text) {
    m_raw.insert(QStringLiteral("#text#"), text);
    if (!m_source.isNull()) {
        for (QDomNode n = m_source.firstChild(); !n.isNull(); n = m_source.firstChild())
            m_source.removeChild(n);
        if (!text.isEmpty())
            m_source.appendChild(m_source.ownerDocument().createTextNode(text));
    }
}
QString PEElement::rawTextContent() const {
    if (!m_source.isNull()) return m_source.text();
    return m_raw.value(QStringLiteral("#text#"), QString());
}

void PEElement::setLocalTransform(const QTransform & t) {
    m_transform = t;
    if (!m_source.isNull())
        m_source.setAttribute(QStringLiteral("transform"), transformToString(t));
}


std::unique_ptr<PENode> PEContainerElement::clone() const {
    auto e = std::make_unique<PEContainerElement>(nullptr, m_tagName);
    e->setId(m_id); for (auto it = m_raw.cbegin(); it != m_raw.cend(); ++it) e->setRawAttribute(it.key(), it.value());
    e->setLocalTransform(m_transform);
    cloneChildrenInto(e.get());
    return e;
}
std::unique_ptr<PENode> PEGeometryElement::clone() const {
    auto e = std::make_unique<PEGeometryElement>(nullptr, m_tagName);
    e->setId(m_id); for (auto it = m_raw.cbegin(); it != m_raw.cend(); ++it) e->setRawAttribute(it.key(), it.value());
    e->setLocalTransform(m_transform); e->setState(m_state);
    cloneChildrenInto(e.get());
    return e;
}
std::unique_ptr<PENode> PETextElement::clone() const {
    auto e = std::make_unique<PETextElement>(nullptr, m_tagName);
    e->setId(m_id); for (auto it = m_raw.cbegin(); it != m_raw.cend(); ++it) e->setRawAttribute(it.key(), it.value());
    e->setLocalTransform(m_transform); e->setState(m_state);
    cloneChildrenInto(e.get());
    return e;
}
std::unique_ptr<PENode> PEPaintElement::clone() const {
    auto e = std::make_unique<PEPaintElement>(nullptr, m_tagName);
    e->setId(m_id); for (auto it = m_raw.cbegin(); it != m_raw.cend(); ++it) e->setRawAttribute(it.key(), it.value());
    e->setLocalTransform(m_transform);
    cloneChildrenInto(e.get());
    return e;
}

} // namespace PEEngine

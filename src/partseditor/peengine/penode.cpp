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

PENode * PEElement::addChild(std::unique_ptr<PENode> child) {
    child->setParent(this);
    PENode * raw = child.get();
    m_children.push_back(std::move(child));
    return raw;
}

void PEElement::cloneChildrenInto(PEElement * dst) const {
    for (const auto & c : m_children)
        dst->addChild(c->clone());
}

// ---- raw attribute storage + concrete clones (deep: carry tag, id, attrs,
//      transform, resolved state, and children) ----

void PEElement::setRawAttribute(const QString & name, const QString & value, int specificity) {
    Q_UNUSED(specificity);
    m_raw.insert(name, value);
}
QString PEElement::rawAttribute(const QString & name) const {
    return m_raw.value(name, QString());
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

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

#ifndef PEENGINE_PENODE_H
#define PEENGINE_PENODE_H

#include "pelayoutstate.h"
#include "petransform2d.h"

#include <QDomElement>
#include <QHash>
#include <QString>
#include <QTransform>
#include <QPainterPath>
#include <QRectF>
#include <memory>
#include <vector>

// ============================================================================
// The typed DOM (rewrite doc 2.1). A real node hierarchy, NOT raw QDomElement.
// The cascade (PELayoutState) and the transform are resolved ONCE at load by a
// single walk (pedocument.cpp) and STORED on each node. Selection/undo later hold
// the node handle directly (rewrite 2.6, 5.6) -- no id re-resolution.
//
// A node keeps its RAW attributes (a name->value map, with specificity + `!important`
// folded in by the loader). The walk turns each raw attribute/style-declaration into
// a PEProp and folds it into the node's resolved PELayoutState. Geometry attrs (d/x/
// y/r/points) stay as raw attributes read by S3's localPath(). A transform is NEVER
// baked into coordinates -- it stays a QTransform on the node (rewrite 5.2).
// ============================================================================
namespace PEEngine {

class PEElement;

class PENode {
public:
    enum class Kind { Element, Text };
    explicit PENode(PEElement * parent = nullptr) : m_parent(parent) {}
    virtual ~PENode() = default;
    virtual Kind kind() const = 0;
    virtual std::unique_ptr<PENode> clone() const = 0;

    PEElement * parent() const { return m_parent; }
    void setParent(PEElement * p) { m_parent = p; }
    bool isElement() const { return kind() == Kind::Element; }

protected:
    PEElement * m_parent;
};

// A text leaf (the run of characters between tags).
class PETextNode final : public PENode {
public:
    PETextNode(PEElement * parent, QString data) : PENode(parent), m_data(std::move(data)) {}
    Kind kind() const final { return Kind::Text; }
    std::unique_ptr<PENode> clone() const final { return std::make_unique<PETextNode>(nullptr, m_data); }
    const QString & data() const { return m_data; }
private:
    QString m_data;
};

// An element node: raw attributes (name -> value, specificity folded in by the
// loader), its id, its local transform, its children, and its resolved state.
class PEElement : public PENode {
public:
    PEElement(PEElement * parent, QString tagName)
        : PENode(parent), m_tagName(std::move(tagName)) {}
    PEElement(PEElement * parent, QString tagName, QDomElement source)
        : PENode(parent), m_tagName(std::move(tagName)), m_source(std::move(source)) {}
    Kind kind() const override { return Kind::Element; }
    std::unique_ptr<PENode> clone() const override = 0;

    const QString & tagName() const { return m_tagName; }
    const QString & id() const { return m_id; }
    void setId(const QString & id);

    // The raw DOM element this typed node was loaded from. The DOM is the part's
    // single source of truth and stays RAW (rewrite 5.2 / non-negotiable #2): every
    // edit the engine applies must land on it, not just on the typed `m_raw` map. The
    // loader set is the live node; a clone made for authoring carries a null source
    // (it is not yet in a document). setRawAttribute / setAttribute mirror here.
    const QDomElement & source() const { return m_source; }
    void setSource(const QDomElement & el) { m_source = el; }
    bool hasSource() const { return !m_source.isNull(); }

    void setRawAttribute(const QString & name, const QString & value, int specificity = 0);
    QString rawAttribute(const QString & name) const;   // "" if absent
    const QHash<QString, QString> & rawAttributes() const { return m_raw; }
    // Write a raw attribute on BOTH the typed map and the backing DOM element (so the
    // raw file round-trips). When there is no backing element (an authoring clone),
    // only the typed map changes.
    void setAttribute(const QString & name, const QString & value);
    // Replace the backing DOM element's text content AND the #text# raw attr together.
    void setTextContent(const QString & text);
    // The raw text content of a text node (its DOM child text, or the #text# raw attr).
    QString rawTextContent() const;

    void setLocalTransform(const QTransform & t);
    QTransform localTransform() const { return m_transform; }
    const std::vector<std::unique_ptr<PENode>> & children() const { return m_children; }
    PENode * addChild(std::unique_ptr<PENode> child);
    // Detach and return the child (by live handle), re-parenting it to null. Returns the
    // released node (now owned by the caller) or nullptr if `child` is not a child of this
    // element. Used by layer-move: find the layer group, removeChild(node), group.addChild.
    std::unique_ptr<PENode> removeChild(PENode * child);
    void cloneChildrenInto(PEElement * dst) const;

protected:
    QString m_tagName;
    QString m_id;
    QHash<QString, QString> m_raw;     // raw attribute -> value (style= already expanded by loader)
    QDomElement m_source;             // the live QDomElement this node is backed by (may be null)
    QTransform m_transform;
    std::vector<std::unique_ptr<PENode>> m_children;
};

// <g>, <svg>, <switch>, <a>, <defs> -- a container that only groups children.
class PEContainerElement : public PEElement {
public:
    using PEElement::PEElement;
    Kind kind() const override { return Kind::Element; }
    std::unique_ptr<PENode> clone() const override;
};

// A node that paints something (has geometry or text). Carries the resolved state.
class PEGraphicsElement : public PEElement {
public:
    using PEElement::PEElement;
    Kind kind() const override { return Kind::Element; }
    const PELayoutState & state() const { return m_state; }
    void setState(const PELayoutState & s) { m_state = s; }
    // Resolved references (the loader fills these at load so S3/S4 never re-resolve
    // by id -- rewrite 5.6). A ref that pointed at a real node has the pointer set.
    void setResolvedFill(PEElement * s) { m_fillServer = s; }
    void setResolvedStroke(PEElement * s) { m_strokeServer = s; }
    void setResolvedClip(PEElement * c) { m_clipNode = c; }
    void setResolvedMask(PEElement * m) { m_maskNode = m; }
    void setResolvedMarkerStart(PEElement * m) { m_markerStart = m; }
    void setResolvedMarkerMid(PEElement * m) { m_markerMid = m; }
    void setResolvedMarkerEnd(PEElement * m) { m_markerEnd = m; }
    PEElement * fillServer() const { return m_fillServer; }
    PEElement * strokeServer() const { return m_strokeServer; }
    PEElement * clipNode() const { return m_clipNode; }
    PEElement * maskNode() const { return m_maskNode; }
    PEElement * markerStart() const { return m_markerStart; }
    PEElement * markerMid() const { return m_markerMid; }
    PEElement * markerEnd() const { return m_markerEnd; }
protected:
    PELayoutState m_state;   // resolved once at load; read at paint/hit-test
    // Resolved node handles (null = no ref / unresolved). These are the structural
    // result of S2: every url(#id) is resolved ONCE into a pointer, never re-looked-up.
    PEElement * m_fillServer = nullptr;
    PEElement * m_strokeServer = nullptr;
    PEElement * m_clipNode = nullptr;
    PEElement * m_maskNode = nullptr;
    PEElement * m_markerStart = nullptr;
    PEElement * m_markerMid = nullptr;
    PEElement * m_markerEnd = nullptr;
};

// rect/circle/ellipse/line/polyline/polygon/path. localPath() decoded in S3 from
// rect/circle/ellipse/line/polyline/polygon/path. localPath() decoded in S3 from
// the raw geometry attrs (see pgeom.h); returns local-coords geometry, transform NOT baked.
class PEGeometryElement : public PEGraphicsElement {
public:
    using PEGraphicsElement::PEGraphicsElement;
    std::unique_ptr<PENode> clone() const override;
    QString geom(const QString & name) const { return rawAttribute(name); }
    QPainterPath localPath() const;   // defined in pgeom.cpp (decode lives there)
};

// <text>: glyphs resolved from child text runs + font metrics (S3/S5).
class PETextElement : public PEGraphicsElement {
public:
    using PEGraphicsElement::PEGraphicsElement;
    std::unique_ptr<PENode> clone() const override;
    QRectF localBounds() const;        // defined in pgeom.cpp (font-metric box)
};



// <linearGradient>/<radialGradient>/<pattern>/<stop> (S2 paint servers).
class PEPaintElement : public PEElement {
public:
    using PEElement::PEElement;
    std::unique_ptr<PENode> clone() const override;
};

} // namespace PEEngine

#endif // PEENGINE_PENODE_H


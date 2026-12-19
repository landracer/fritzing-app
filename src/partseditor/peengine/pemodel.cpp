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

#include "pemodel.h"
#include "pedocument.h"
#include "peedit.h"
#include "pegeom.h"

namespace PEEngine {

// Build the typed tree from m_doc and bind every node to its DOM source, so a PEEdit
// write on a node also writes the raw element (the source of truth). Walk DOM+tree in
// lock-step document order; bind BEFORE <use> expansion so the pairing is 1:1.
namespace {
QDomElement findElementByIdDom(const QDomElement & root, const QString & id) {
	if (root.isNull()) return QDomElement();
	if (root.attribute(QStringLiteral("id")) == id) return root;
	for (QDomElement c = root.firstChildElement(); !c.isNull(); c = c.nextSiblingElement()) {
		QDomElement f = findElementByIdDom(c, id);
		if (!f.isNull()) return f;
	}
	return QDomElement();
}
int domChildIndex(QDomElement parent, const QDomElement & child) {
	int i = 0;
	for (QDomElement c = parent.firstChildElement(); !c.isNull(); c = c.nextSiblingElement(), ++i)
		if (c == child) return i;
	return -1;
}
} // namespace

static void nudgeClone(QDomElement & el, const QPointF & off) {
	const QString tag = el.tagName().toLower();
	auto addAttr = [&](const char * a){ bool ok=false; double v = el.attribute(QString::fromLatin1(a)).toDouble(&ok); if (ok) el.setAttribute(QString::fromLatin1(a), QString::number(v + (QString::fromLatin1(a).endsWith('1')||QString::fromLatin1(a)=="x"||QString::fromLatin1(a)=="x1"||QString::fromLatin1(a)=="x2" ? off.x() : off.y()))); };
	if (tag=="rect"||tag=="text"){ addAttr("x"); addAttr("y"); }
	else if (tag=="circle"||tag=="ellipse"){ addAttr("cx"); addAttr("cy"); }
	else if (tag=="line"){ addAttr("x1"); addAttr("y1"); addAttr("x2"); addAttr("y2"); }
	else if (tag=="polyline"||tag=="polygon"){
		const QString pts = el.attribute(QStringLiteral("points"));
		QStringList toks = pts.split(QLatin1Char(' '), Qt::SkipEmptyParts);
		QStringList out; for (const QString & t : toks){ const QStringList xy=t.split(QLatin1Char(',')); if (xy.size()==2){ bool ox=false,oy=false; double x=xy[0].toDouble(&ox), y=xy[1].toDouble(&oy); out << QStringLiteral("%1,%2").arg(ox?x+off.x():x).arg(oy?y+off.y():y);} }
		el.setAttribute(QStringLiteral("points"), out.join(QStringLiteral(" ")));
	}
	else if (tag=="path"){ const QString tr=el.attribute(QStringLiteral("transform")); el.setAttribute(QStringLiteral("transform"), tr + QStringLiteral(" translate(%1,%2)").arg(off.x()).arg(off.y())); }
}

static void decollideIds(QDomElement & el, QDomElement root, const QString & prefix) {
	const QString id = el.attribute(QStringLiteral("id"));
	if (!id.isEmpty() && !findElementByIdDom(root, id).isNull()) el.setAttribute(QStringLiteral("id"), prefix + id);
	for (QDomElement c = el.firstChildElement(); !c.isNull(); c = c.nextSiblingElement())
		decollideIds(c, root, prefix);
}

void PEModel::load(const QDomDocument & doc) {
	m_doc = doc;
	m_undo.clear();
	m_scene.clearSelection();
	m_scene.setRoot(PEDocument::load(m_doc));   // setRoot clears the scene's selection
	// The undo stack resolves the edited leaf by id against the CURRENT tree (which a reload rebuilds), so
	// an entry is replay-safe across an authoring reload. The doc pointer it mutates is m_doc (stable).
	m_undo.setContext(&m_doc, [this](const QString & id) -> PEGraphicsElement * { return findByRawId(id); });
}

PEGraphicsElement * PEModel::findByRawId(const QString & id) const {
	if (id.isEmpty() || m_scene.root() == nullptr) return nullptr;
	std::function<PEGraphicsElement*(PEElement*)> f = [&](PEElement * e) -> PEGraphicsElement* {
		if (e->id() == id) { if (auto * g = dynamic_cast<PEGraphicsElement*>(e)) return g; return nullptr; }
		for (const auto & c : e->children()) if (auto * ce = dynamic_cast<PEElement*>(c.get())) if (auto * g = f(ce)) return g;
		return nullptr;
	};
	return f(const_cast<PEElement*>(m_scene.root()));
}

QString PEModel::hitSelect(const QPointF & pt) {
	if (PEGraphicsElement * g = m_scene.hitTest(pt)) { m_scene.select(g); return g->id(); }
	m_scene.clearSelection();
	return QString();
}

bool PEModel::moveSelectedBy(QPointF d) {
	PEGraphicsElement * n = m_scene.selected(); if (n == nullptr) return false;
	if (!PEEdit::moveBy(n, d)) return false;
	PEUndo::Entry e; e.kind = PEUndo::Entry::Kind::Move; e.node = n; e.delta = d; m_undo.push(e); return true;
}
QTransform PEModel::selectedComposed() const {
	return m_scene.selected() ? PEScene::composedTransform(m_scene.selected()) : QTransform();
}
bool PEModel::resizeSelectedTo(const QRectF & box) {
	PEGraphicsElement * n = m_scene.selected();
	auto * g = dynamic_cast<PEGeometryElement*>(n); if (g == nullptr) return false;
	if (!PEEdit::isResizable(g)) return false;
	const QRectF from = g->localPath().boundingRect();
	if (!PEEdit::resizeTo(g, from, box)) return false;
	PEUndo::Entry e; e.kind = PEUndo::Entry::Kind::Resize; e.node = n; e.from = from; e.to = box; m_undo.push(e); return true;
}
bool PEModel::moveSelectedTo(const QRectF & box) {
	if (!m_scene.hasSelection()) return false;
	const QRectF cur = selectedLocalBounds(); if (cur.isNull()) return false;
	const QPointF delta = box.topLeft() - cur.topLeft();
	bool changed = false;
	if (qAbs(delta.x()) > 1e-9 || qAbs(delta.y()) > 1e-9) if (moveSelectedBy(delta)) changed = true;
	if (PEEdit::isResizable(m_scene.selected())) {
		const QRectF after = selectedLocalBounds();
		if (!qFuzzyCompare(after.width(), box.width()) || !qFuzzyCompare(after.height(), box.height()))
			if (resizeSelectedTo(box)) changed = true;
	}
	return changed;
}
bool PEModel::editSelectedAnchor(int index, QPointF anchor) {
	auto * g = dynamic_cast<PEGeometryElement*>(m_scene.selected()); if (g == nullptr) return false;
	const QVector<QPointF> a = PEEdit::pathAnchors(g);
	const QPointF from = (index >= 0 && index < a.size()) ? a.at(index) : QPointF();
	if (!PEEdit::editPathAnchor(g, index, anchor)) return false;
	PEUndo::Entry e; e.kind = PEUndo::Entry::Kind::Anchor; e.node = m_scene.selected(); e.segmentIndex = index; e.anchorFrom = from; e.anchorTo = anchor; m_undo.push(e); return true;
}
bool PEModel::setSelectedStrokeWidth(double w) {
	PEGraphicsElement * n = m_scene.selected(); if (n == nullptr) return false;
	if (w < 0.0) w = 0.0;
	const double from = PEEdit::strokeWidth(n); if (qFuzzyCompare(from, w)) return true;
	if (!PEEdit::setStrokeWidth(n, w)) return false;
	PEUndo::Entry e; e.kind = PEUndo::Entry::Kind::Stroke; e.node = n; e.strokeFrom = from; e.strokeTo = w; m_undo.push(e); return true;
}
bool PEModel::setSelectedText(const QString & text) {
	auto * t = dynamic_cast<PETextElement*>(m_scene.selected()); if (t == nullptr) return false;
	const QString from = PEEdit::textContent(t); if (from == text) return true;
	if (!PEEdit::setTextContent(t, text)) return false;
	PEUndo::Entry e; e.kind = PEUndo::Entry::Kind::TextContent; e.node = m_scene.selected(); e.textFrom = from; e.textTo = text; m_undo.push(e); return true;
}
bool PEModel::setSelectedFontSize(double pt) {
	auto * t = dynamic_cast<PETextElement*>(m_scene.selected()); if (t == nullptr || !(pt > 0.0)) return false;
	const QString from = t->rawAttribute(QStringLiteral("font-size")); const QString to = QString::number(pt); if (from == to) return true;
	t->setAttribute(QStringLiteral("font-size"), to);
	PEUndo::Entry e; e.kind = PEUndo::Entry::Kind::Property; e.node = m_scene.selected(); e.attrName = QStringLiteral("font-size"); e.attrFrom = from; e.attrTo = to; m_undo.push(e); return true;
}
bool PEModel::setSelectedFontFamily(const QString & fam) {
	auto * t = dynamic_cast<PETextElement*>(m_scene.selected()); if (t == nullptr || fam.isEmpty()) return false;
	const QString from = t->rawAttribute(QStringLiteral("font-family")); if (from == fam) return true; t->setAttribute(QStringLiteral("font-family"), fam);
	PEUndo::Entry e; e.kind = PEUndo::Entry::Kind::Property; e.node = m_scene.selected(); e.attrName = QStringLiteral("font-family"); e.attrFrom = from; e.attrTo = fam; m_undo.push(e); return true;
}
bool PEModel::setSelectedFillColor(const QColor & c) {
	PEGraphicsElement * n = m_scene.selected(); if (n == nullptr || !c.isValid()) return false;
	const QString to = c.name(QColor::HexArgb); const QString from = n->rawAttribute(QStringLiteral("fill")); if (from == to) return true;
	n->setAttribute(QStringLiteral("fill"), to);
	PEUndo::Entry e; e.kind = PEUndo::Entry::Kind::Property; e.node = n; e.attrName = QStringLiteral("fill"); e.attrFrom = from; e.attrTo = to; m_undo.push(e); return true;
}

QString PEModel::domAppendChild(QDomElement parent, const QDomElement & el) {
	if (parent.isNull() || el.isNull()) return QString();
	// Deep-clone with de-collided ids so an inserted/duplicated subtree never shadows an existing id (the
	// non-colliding ids keep their own id; only a real clash gets the "ins_" prefix -- de-collision is not a
	// blanket rename).
	QDomElement clone = el.cloneNode().toElement();
	decollideIds(clone, m_doc.documentElement(), QStringLiteral("ins_"));
	const QDomElement inserted = parent.appendChild(clone).toElement();
	const int idx = domChildIndex(parent, inserted.isNull() ? clone : inserted);
	const QString id = (inserted.isNull() ? clone : inserted).attribute(QStringLiteral("id"));
	PEUndo::Entry e; e.kind = PEUndo::Entry::Kind::Create; e.id = id; e.element = inserted.isNull() ? clone : inserted;
	e.parent = parent; e.parentIndex = idx;
	m_undo.push(e);
	reload();
	return id;
}
bool PEModel::domRemoveById(const QString & id) {
	if (id.isEmpty()) return false;
	const QDomElement root = m_doc.documentElement();
	QDomElement el = findElementByIdDom(root, id);
	if (el.isNull()) return false;
	// Refuse to delete a top-level layer group (a direct child of <svg> -- that removes a whole layer).
	for (QDomElement c = root.firstChildElement(); !c.isNull(); c = c.nextSiblingElement())
		if (c == el) return false;
	QDomElement parent = el.parentNode().toElement();
	const int idx = domChildIndex(parent, el);
	PEUndo::Entry e; e.kind = PEUndo::Entry::Kind::Delete; e.id = id; e.element = el.cloneNode().toElement();
	e.parent = parent; e.parentIndex = idx;
	if (!parent.isNull()) parent.removeChild(el);
	if (selectedId() == id) m_scene.clearSelection();
	m_undo.push(e);
	reload();
	return true;
}
QString PEModel::domCloneAppend(const QString & id, const QString & idPrefix, const QPointF & offset) {
	if (id.isEmpty()) return QString();
	const QDomElement root = m_doc.documentElement();
	QDomElement el = findElementByIdDom(root, id);
	if (el.isNull()) return QString();
	QDomElement parent = el.parentNode().toElement();
	// Deep clone with de-collided ids so the copy never shadows the original; nudge the clone's geometry by
	// `offset` (so the copy is distinct). The nudge writes the clone's OWN raw attrs (never a separate undo
	// step -- duplicate is ONE undoable Create, not Create+Move).
	QDomElement clone = el.cloneNode().toElement();
	decollideIds(clone, root, idPrefix);
	if (!offset.isNull()) nudgeClone(clone, offset);
	const QString newId = clone.attribute(QStringLiteral("id"));
	const QDomElement inserted = parent.appendChild(clone).toElement();
	PEUndo::Entry e; e.kind = PEUndo::Entry::Kind::Create; e.id = newId; e.element = inserted.isNull() ? clone : inserted;
	e.parent = parent; e.parentIndex = domChildIndex(parent, inserted.isNull() ? clone : inserted);
	m_undo.push(e);
	reload();
	return newId;
}

// Record authoring a collaborator already applied to the DOM (see the header). The DOM was written by the
// caller, so nothing here applies anything -- it only records HOW to put each graphic back, then re-reads
// the typed tree so the new art becomes a real, selectable, hittable unit. reload() and not load(): load()
// clears the undo stack, which is exactly what made link authoring irreversible.
bool PEModel::recordAuthoring(const QVector<PEDomChange> & changes) {
	QVector<PEDomChange> kept;
	for (const PEDomChange & c : changes) {
		if (c.changed()) kept.append(c);
	}
	if (kept.isEmpty()) return false;
	PEUndo::Entry e;
	e.kind = PEUndo::Entry::Kind::Authoring;
	e.changes = kept;
	e.id = kept.constFirst().id;      // the batch's identity for logs/labels: the first graphic it wrote
	m_undo.push(e);
	reload();
	return true;
}

bool PEModel::setSelectedFillColorString(const QString & raw) {
	PEGraphicsElement * n = m_scene.selected(); if (n == nullptr || raw.isEmpty()) return false;
	const QString from = n->rawAttribute(QStringLiteral("fill")); if (from == raw) return true;
	n->setAttribute(QStringLiteral("fill"), raw);
	PEUndo::Entry e; e.kind = PEUndo::Entry::Kind::Property; e.node = n; e.attrName = QStringLiteral("fill"); e.attrFrom = from; e.attrTo = raw; m_undo.push(e); return true;
}
QString PEModel::selectedFillRaw() const { return m_scene.selected() ? m_scene.selected()->rawAttribute(QStringLiteral("fill")) : QString(); }
bool PEModel::moveSelectedToLayer(const QString & layerId) {
	// Structural (DOM tree) change: relocate the live DOM element into the layer group whose id == layerId,
	// record the from/to groups + slots, reload the typed tree, and push a replay-safe MoveToLayer entry.
	if (layerId.isEmpty() || m_scene.selected() == nullptr) return false;
	const QString id = selectedId();
	const QDomElement root = m_doc.documentElement();
	QDomElement el = findElementByIdDom(root, id);
	if (el.isNull()) return false;
	// Refuse to move a direct child of <svg> (a layer group) -- moving one nests layers.
	for (QDomElement c = root.firstChildElement(); !c.isNull(); c = c.nextSiblingElement())
		if (c == el) return false;
	// The target layer group must exist in this doc.
	QDomElement toGroup = findElementByIdDom(root, layerId);
	if (toGroup.isNull() || toGroup == el) return false;
	const QDomElement fromGroup = el.parentNode().toElement();
	// Already a direct child of the target group -> no-op (refuse; no empty undo step).
	if (fromGroup == toGroup) return false;
	const int fromIndex = domChildIndex(fromGroup, el);

	PEUndo::Entry e; e.kind = PEUndo::Entry::Kind::MoveToLayer; e.id = id;
	e.parent = fromGroup; e.parentIndex = fromIndex; e.toGroup = toGroup; e.toIndex = -1;
	// Reparent the live DOM element into the target group (append at end mirrors create's default slot).
	toGroup.appendChild(el);
	m_undo.push(e);
	reload();
	return true;
}

QRectF PEModel::selectedLocalBounds() const {
	if (const auto * g = dynamic_cast<const PEGeometryElement*>(m_scene.selected())) { QPainterPath p; if (localPath(*g, p)) return p.boundingRect(); return QRectF(); }
	if (const auto * t = dynamic_cast<const PETextElement*>(m_scene.selected())) return t->localBounds();
	return QRectF();
}
QRectF PEModel::selectedSceneBounds() const {
	if (m_scene.selected() == nullptr) return QRectF();
	return PEScene::sceneHitPath(m_scene.selected()).boundingRect();
}
QRectF PEModel::selectedGeomBox() const {
	PEGraphicsElement * n = m_scene.selected(); if (!n) return QRectF();
	if (auto * g = dynamic_cast<PEGeometryElement*>(n)) { QPainterPath p; if (localPath(*g, p)) return PEScene::composedTransform(n).map(p).boundingRect(); return QRectF(); }
	if (auto * t = dynamic_cast<const PETextElement*>(n)) return PEScene::composedTransform(n).map(t->localBounds()).boundingRect();
	return QRectF();
}
QVector<QPointF> PEModel::selectedAnchors() const { if (const auto * g = dynamic_cast<const PEGeometryElement*>(m_scene.selected())) return PEEdit::pathAnchors(g); return {}; }
QVector<QPointF> PEModel::selectedSceneAnchors() const {
	QVector<QPointF> out;
	const auto * g = dynamic_cast<const PEGeometryElement*>(m_scene.selected());
	if (g == nullptr) return out;
	const QTransform t = PEScene::composedTransform(g);
	for (const QPointF & local : PEEdit::pathAnchors(g)) out.push_back(t.map(local));
	return out;
}
bool PEModel::selectedResizable() const { return m_scene.selected() ? PEEdit::isResizable(m_scene.selected()) : false; }
QString PEModel::selectedKind() const { return m_scene.selected() ? PEEdit::kindName(PEEdit::kindOf(m_scene.selected())) : QString(); }
QString PEModel::selectedText() const { const auto * t = dynamic_cast<const PETextElement*>(m_scene.selected()); return t ? PEEdit::textContent(t) : QString(); }
double PEModel::selectedFontSize() const { const auto * t = dynamic_cast<const PETextElement*>(m_scene.selected()); return t ? t->rawAttribute(QStringLiteral("font-size")).toDouble() : 0.0; }
QString PEModel::selectedFontFamily() const { const auto * t = dynamic_cast<const PETextElement*>(m_scene.selected()); return t ? t->rawAttribute(QStringLiteral("font-family")) : QString(); }
// Read the raw fill (NOT the resolved-at-load state): an editor fill edit writes the raw
// attr, and the resolved PELayoutState is frozen from load -- so the live raw value is the
// honest readout. QColor::setNamedColor tolerates #rrggbb and #aarrggbb.
QColor PEModel::selectedFillColor() const {
	if (!m_scene.hasSelection()) return QColor();
	const QString f = m_scene.selected()->rawAttribute(QStringLiteral("fill"));
	QColor c; c.setNamedColor(f); return c;
}
double PEModel::selectedStrokeWidth() const { return m_scene.selected() ? PEEdit::strokeWidth(m_scene.selected()) : 0.0; }

bool PEModel::undo() {
	bool structural = false;
	if (!m_undo.undo(&structural)) return false;
	if (structural) reload();   // only a structural (DOM-tree) edit invalidates the typed handles
	return true;
}
bool PEModel::redo() {
	bool structural = false;
	if (!m_undo.redo(&structural)) return false;
	if (structural) reload();
	return true;
}

// After an authoring DOM edit (create/delete/insert/moveToLayer on m_doc), rebuild the typed tree from the
// edited DOM and re-bind sources. Existing-node edits already mirror to m_doc, so the new tree faithfully
// reflects them. Re-resolve the selection by id so the user keeps editing the same graphic across the reload.
void PEModel::selectById(const QString & id) { if (PEGraphicsElement * g = findByRawId(id)) m_scene.select(g); else m_scene.clearSelection(); }

void PEModel::reload()
{
	const QString sel = selectedId();
	m_scene.setRoot(PEDocument::load(m_doc));
	if (!sel.isEmpty()) { if (PEGraphicsElement * g = findByRawId(sel)) m_scene.select(g); }
	// The rebuild just freed EVERY typed node, so any undo entry holding one is now holding freed memory --
	// and the next Ctrl+Z would replay on it. Re-point the typed entries by id. Only an id that exists in the
	// DOM is trustworthy: the loader also MINTS ids (a per-load counter, never written back), and inserting or
	// removing a leaf shifts those, so re-pointing by a minted id could silently aim an old edit at a
	// different graphic. Unresolvable entries go inert instead -- no crash, no edit of the wrong shape.
	m_undo.repointHandles([this](const QString & id) -> PEGraphicsElement * {
		if (id.isEmpty()) return nullptr;
		if (findElementByIdDom(m_doc.documentElement(), id).isNull()) return nullptr;
		return findByRawId(id);
	});
}

} // namespace PEEngine

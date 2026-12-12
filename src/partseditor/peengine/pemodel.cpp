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
void PEModel::load(const QDomDocument & doc) {
	m_doc = doc;
	m_undo.clear();
	m_scene.clearSelection();
	m_scene.setRoot(PEDocument::load(m_doc));   // setRoot clears the scene's selection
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
bool PEModel::moveSelectedToLayer(const QString & layerId) {
	PEGraphicsElement * n = m_scene.selected(); if (n == nullptr || layerId.isEmpty()) return false;
	// Refuse to move a direct child of <svg> (a layer group) -- moving one nests layers.
	if (!n->source().isNull()) { QDomElement p = n->source().parentNode().toElement(); if (!p.isNull() && p == m_doc.documentElement()) return false; }
	if (!PEEdit::moveToLayer(n, layerId)) return false;
	return true;
}

QRectF PEModel::selectedLocalBounds() const {
	if (const auto * g = dynamic_cast<const PEGeometryElement*>(m_scene.selected())) { QPainterPath p; if (localPath(*g, p)) return p.boundingRect(); return QRectF(); }
	if (const auto * t = dynamic_cast<const PETextElement*>(m_scene.selected())) return t->localBounds();
	return QRectF();
}
QVector<QPointF> PEModel::selectedAnchors() const { if (const auto * g = dynamic_cast<const PEGeometryElement*>(m_scene.selected())) return PEEdit::pathAnchors(g); return {}; }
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

bool PEModel::undo() { return m_undo.undo(); }
bool PEModel::redo() { return m_undo.redo(); }

} // namespace PEEngine

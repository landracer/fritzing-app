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

#ifndef PEENGINE_PEMODEL_H
#define PEENGINE_PEMODEL_H

#include "pescene.h"
#include "peundo.h"

#include <QDomDocument>
#include <QColor>
#include <QPointF>
#include <QRectF>
#include <QString>
#include <QVector>

// ============================================================================
// S7: the headless EDITOR MODEL -- a thin composition of the engine spine.
//   PEScene (S4) owns the typed tree (built from the part's raw QDomDocument by
//   PEDocument::load: cascade + transform resolved once, per-leaf ids minted) and
//   turns it into selectable units; hitTest(point) returns a live node HANDLE.
//   PEEdit (S5) is the per-kind edit primitive applied to that handle. Because every
//   typed node is bound to its backing QDomElement (penode.cpp setRawAttribute mirrors
//   to m_source), a PEEdit write lands on the raw file too -- the DOM stays the raw
//   source of truth and a save round-trips losslessly. PEUndo (S6) is handle-keyed.
// Selection identity is the handle; selectedId() mirrors it (== selected()->id()).
// Create/delete/duplicate authoring is S8 (needs typed-node builders + Create/Delete
// undo kinds S6 left out); this is the EDIT-EXISTING surface.
// ============================================================================
namespace PEEngine {

class PEModel {
public:
	PEModel() = default;

	void load(const QDomDocument & doc);   // raw DOM -> typed tree (sources bound)

	// ---- selection (handle is the identity; id mirrors it) ------------------------
	QString hitSelect(const QPointF & scenePt);   // hit-test + select; returns id or ""
	QString selectedId() const { return m_scene.hasSelection() ? m_scene.selected()->id() : QString(); }
	bool hasSelection() const { return m_scene.hasSelection(); }
	void clearSelection() { m_scene.clearSelection(); }

	// ---- edit commits (each no-op-safe: an unchanged value pushes nothing) --------
	bool moveSelectedBy(QPointF delta);
	bool resizeSelectedTo(const QRectF & box);
	bool moveSelectedTo(const QRectF & box);            // position (+size if resizable)
	bool editSelectedAnchor(int index, QPointF anchor);
	bool setSelectedStrokeWidth(double width);
	bool setSelectedText(const QString & text);
	bool setSelectedFontSize(double pt);
	bool setSelectedFontFamily(const QString & family);
	bool setSelectedFillColor(const QColor & color);
	bool moveSelectedToLayer(const QString & layerId);

	// ---- selection readout --------------------------------------------------------
	QRectF selectedLocalBounds() const;
	QVector<QPointF> selectedAnchors() const;
	bool selectedResizable() const;
	QString selectedKind() const;
	QString selectedText() const;
	double  selectedFontSize() const;
	QString selectedFontFamily() const;
	QColor  selectedFillColor() const;
	double  selectedStrokeWidth() const;

	// ---- undo -------------------------------------------------------------------
	bool undo();
	bool redo();
	bool canUndo() const { return m_undo.canUndo(); }
	bool canRedo() const { return m_undo.canRedo(); }
	bool dirty() const { return m_undo.dirty(); }

	const QDomDocument & document() const { return m_doc; }
	const PEElement * root() const { return m_scene.root(); }

private:
	PEGraphicsElement * findByRawId(const QString & id) const;

	QDomDocument m_doc;
	PEScene m_scene;
	PEUndo m_undo;
};

} // namespace PEEngine

#endif // PEENGINE_PEMODEL_H

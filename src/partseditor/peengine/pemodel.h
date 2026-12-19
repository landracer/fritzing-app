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
	// The live selected leaf handle (null when nothing selected). Used by the editor to read/convert geometry.
	PEGraphicsElement * selected() const { return m_scene.selected(); }
	bool hasSelection() const { return m_scene.hasSelection(); }
	void clearSelection() { m_scene.clearSelection(); }

	// ---- edit commits (each no-op-safe: an unchanged value pushes nothing) --------
	bool moveSelectedBy(QPointF localDelta);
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
	// The selected leaf's LOCAL box (in its own user units) -- for the numeric X/Y/W/H fields and grips.
	// (Named "local" but maps the local geometry into the scene via composedTransform, matching how the
	// legacy PEPrimGeom::localBounds returned the flattened/absolute box. Scene coordinates.)
	QRectF selectedSceneBounds() const;
	// The selected leaf's GEOMETRY box (localPath mapped by composedTransform) -- matches the legacy raw-attr box.
	QRectF selectedGeomBox() const;
	// The selected <path>'s decoded anchors in SCENE coords (each local anchor mapped by composedTransform).
	QVector<QPointF> selectedSceneAnchors() const;
	// The composed (local->scene) transform of the currently selected leaf. The widget uses this to convert a
	// scene-space drag delta / resize box into the node's LOCAL space before calling the local edit commits.
	QTransform selectedComposed() const;
	QVector<QPointF> selectedAnchors() const;
	bool selectedResizable() const;
	QString selectedKind() const;
	QString selectedText() const;
	double  selectedFontSize() const;
	QString selectedFontFamily() const;
	bool setSelectedFillColorString(const QString & raw);   // write the raw fill string verbatim
	QString selectedFillRaw() const;                     // the raw fill attribute (not a QColor round-trip)
	QColor  selectedFillColor() const;
	double  selectedStrokeWidth() const;

	// ---- undo -------------------------------------------------------------------
	bool undo();
	bool redo();
	bool canUndo() const { return m_undo.canUndo(); }
	bool canRedo() const { return m_undo.canRedo(); }
	// How many entries the history holds, and where the cursor sits in it. A "this action changed nothing, so
	// it must not have cost a step" contract cannot be pinned with canUndo(): once anything at all has been
	// committed, that stays true regardless of what just happened. The COUNT is what must not grow.
	int undoCount() const { return m_undo.count(); }
	int undoPosition() const { return m_undo.pos(); }
	bool dirty() const { return m_undo.dirty(); }

	const QDomDocument & document() const { return m_doc; }
	// Authoring (create/delete/insert/terminal) mutates the DOM tree structure. The typed tree is reloaded
	// from the edited DOM afterwards, so a structural change must NOT try to keep typed handles valid. The
	// mutable DOM is the single source of truth the editor writes into before re-load().
	QDomDocument & documentMut() { return m_doc; }
	const PEElement * root() const { return m_scene.root(); }
	// ---- authoring (DOM structural; the widget builds the element and calls these) ----
	// Append `el` (already fully authored) to `parent` (the layer group); record the slot; reload; return id.
	QString domAppendChild(QDomElement parent, const QDomElement & el);
	// Remove the element whose id == `id` by id; record its old slot + parent; reload; clear/keep selection.
	bool domRemoveById(const QString & id);
	// Duplicate: deep-clone the element id == `id` (de-collided), append to its parent at slot+0; reload; new id.
	QString domCloneAppend(const QString & id, const QString & idPrefix, const QPointF & offset = QPointF());

	// Record authoring a COLLABORATOR has ALREADY applied to m_doc, as ONE undoable step, then reload the
	// typed tree. This is the seam for the connector link layer (PELink), which writes raw QDom -- a pad
	// graphic plus the terminal locator rect -- so there is no PEEdit primitive to replay and no typed handle
	// that would survive the reload. One entry per USER ACTION, not one per element: a place click that draws
	// a pin and its anchor must come back with a single Ctrl+Z. Changes that report themselves unchanged are
	// dropped, so a click that landed a pin exactly where it already was pushes nothing (a seed must not look
	// like an edit). False when nothing was recorded. Reload, NEVER load: load() clears the undo stack, and
	// clearing it is precisely why a batch of placed pins used to be irreversible.
	bool recordAuthoring(const QVector<PEDomChange> & changes);

	// Re-load the typed tree from the current m_doc (after an authoring DOM edit) and re-bind sources, so
	// the tree reflects the new structure. The selection is re-resolved by id; existing-node edits before
	// this reload are already on the DOM, so re-loading preserves them (the typed tree mirrors the DOM).
	void reload();
	void setDirty(bool d) { m_undo.setDirty(d); }
	// Select the typed leaf whose id == id (so authoring can re-target the selection after a reload).
	void selectById(const QString & id);
	// Find the typed leaf in the current tree whose id == id (null if none). Public so the editor
	// can seed a terminal handle from a pad it references by id.
	PEGraphicsElement * findByRawId(const QString & id) const;

private:
	QDomDocument m_doc;
	PEScene m_scene;
	PEUndo m_undo;
};

} // namespace PEEngine

#endif // PEENGINE_PEMODEL_H

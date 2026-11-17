// PESvgEditor -- sole-renderer parts editing surface (docs/design/pe-sole-renderer.md).
// SPDX-License-Identifier: GPL-3.0-or-later   Copyright (c) 2026 Fritzing

#include "pesvgeditor.h"
#include "peprimitivegeom.h"
#include "peitemplan.h"
#include "petransform.h"
#include "peselfpaintitem.h"
#include "peunits.h"
#include "pealign.h"
#include "../utils/textutils.h"

#include <QGraphicsScene>
#include <QGraphicsView>
#include <QPainter>
#include <cmath>
#include <QGraphicsRectItem>
#include <QGraphicsLineItem>
#include <QLabel>
#include <QVBoxLayout>
#include <QResizeEvent>
#include <QDomElement>
#include <QPen>
#include <QLineF>
#include <QtDebug>
#include <functional>

// On-screen size (pixels) of a selection grip / node mark square. Zoom-independent: divided by the view
// scale when placed in scene coords, so it stays this many device px regardless of zoom and is always grabbable.
static constexpr qreal kGripPx = 7.0;

// R3: how close (in SCREEN pixels, not scene units) a drag has to come to a neighbour's edge/center before
// it snaps. Expressed on screen and divided by the view scale, so the grab zone feels the same size at every
// zoom -- a fixed scene-unit tolerance would become unreachable when zoomed out and sloppy when zoomed in.
static constexpr qreal kSnapPx = 4.0;

// One PESelfPaintItem per planned unit (a leaf with an id, or an opaque art group), each self-painting its
// own decoded QPainterPath. Per-leaf items -- rather than one item per layer group -- are what let the
// editor hit-test, select and move an INDIVIDUAL graphic (a pad) instead of its whole layer. Because each
// item paints ONLY the primitive(s) PEItemPlan assigned to it (no QtSvg whole-doc-clip repaint), the nested
// copper0>copper1 case is handled without ever painting the same pixels twice -- the double-draw that QtSvg
// isolation caused is structurally impossible here.

// The view forwards mouse events to the editor in scene coordinates. It does NOT use Qt's built-in
// item drag; the editor translates the element in the DOM itself so the document stays the source of
// truth and the render is always what the file says.
class PESvgEditorView : public QGraphicsView
{
public:
	explicit PESvgEditorView(QGraphicsScene * scene, PESvgEditor * editor)
		: QGraphicsView(scene), m_editor(editor) {}

protected:
	void mousePressEvent(QMouseEvent * ev) override {
		if (ev->button() == Qt::LeftButton) {
			m_editor->handlePress(mapToScene(ev->pos()));
			ev->accept();
			return;
		}
		QGraphicsView::mousePressEvent(ev);
	}
	void mouseMoveEvent(QMouseEvent * ev) override {
		// R2: the cursor readout follows the pointer whether or not a drag is in progress, so the
		// position is always live. Only the drag itself is consumed; plain hover falls through.
		if (ev->buttons() & Qt::LeftButton) {
			m_editor->handleMove(mapToScene(ev->pos()));
			m_editor->handleHover(mapToScene(ev->pos()));
			ev->accept();
			return;
		}
		m_editor->handleHover(mapToScene(ev->pos()));
		QGraphicsView::mouseMoveEvent(ev);
	}
	void mouseReleaseEvent(QMouseEvent * ev) override {
		if (ev->button() == Qt::LeftButton) {
			m_editor->handleRelease(mapToScene(ev->pos()));
			ev->accept();
			return;
		}
		QGraphicsView::mouseReleaseEvent(ev);
	}

	// R3: paint the grid the engine snaps to. Without this the grid is a pure snap target -- the user
	// picks "10 mil" and sees absolutely nothing change, which is indistinguishable from the feature
	// being broken (and is exactly what it was reported as). Drawn in the BACKGROUND, so it sits under the
	// art and never intercepts a hit test.
	//
	// Lines are emitted in SCENE coordinates on the grid's own lattice (multiples of the pitch from the
	// origin, which is where PEAlign measures: snapMove rounds grabPoint to a multiple of gridPx), so the
	// rendered lines and the snapped coordinates agree by construction.
	//
	// The pitch is deliberately NOT scaled up to a "comfortable" on-screen spacing: a grid that snaps to
	// 10 mil but draws at 100 mil would lie about where parts will land. Instead the grid goes quiet when
	// its real spacing is too fine to resolve, so an unreadable lattice never masquerades as a working one.
	void drawBackground(QPainter * painter, const QRectF & rect) override
	{
		QGraphicsView::drawBackground(painter, rect);

		const qreal step = m_editor->gridPx();
		if (!(step > 0.0) || !std::isfinite(step)) return;

		const qreal scale = this->transform().m11();
		if (!(scale > 0.0)) return;
		// Below ~4 device px of real spacing the lines merge into a smear; say nothing rather than mislead.
		if (step * scale < 4.0) return;

		QPen pen(QColor(0x88, 0x88, 0x88, 0x66));
		pen.setCosmetic(true);            // one device px wide at any zoom, like the snap guide
		painter->setPen(pen);
		painter->setBrush(Qt::NoBrush);

		const qreal x0 = std::floor(rect.left() / step) * step;
		const qreal x1 = std::ceil(rect.right() / step) * step;
		const qreal y0 = std::floor(rect.top() / step) * step;
		const qreal y1 = std::ceil(rect.bottom() / step) * step;

		// Guard against a pathological pitch producing millions of lines and freezing the paint.
		const qint64 vlines = qint64((x1 - x0) / step);
		const qint64 hlines = qint64((y1 - y0) / step);
		if (vlines > 4000 || hlines > 4000) return;

		for (qreal x = x0; x <= x1; x += step) painter->drawLine(QLineF(x, rect.top(), x, rect.bottom()));
		for (qreal y = y0; y <= y1; y += step) painter->drawLine(QLineF(rect.left(), y, rect.right(), y));
	}

private:
	PESvgEditor * m_editor;
};

PESvgEditor::PESvgEditor(QWidget * parent)
	: QWidget(parent)
{
	m_scene = new QGraphicsScene(this);

	m_view = new PESvgEditorView(m_scene, this);
	m_view->setRenderHint(QPainter::Antialiasing, true);
	m_view->setRenderHint(QPainter::SmoothPixmapTransform, true);
	m_view->setTransformationAnchor(QGraphicsView::AnchorUnderMouse);
	m_view->setBackgroundBrush(QColor(0x40, 0x40, 0x40));
	// R2: hover (no button held) must reach mouseMoveEvent so the cursor readout stays live.
	m_view->setMouseTracking(true);

	m_svgLabel = new QLabel(this);
	m_svgLabel->setTextFormat(Qt::PlainText);

	m_layout = new QVBoxLayout(this);
	m_layout->setContentsMargins(0, 0, 0, 0);
	m_layout->addWidget(m_view, 1);
	m_layout->addWidget(m_svgLabel);
}

PESvgEditor::~PESvgEditor()
{
	// No renderer member any more (self-paint items own their decoded geometry).
}

void PESvgEditor::setDocument(const QDomDocument & doc, const QString & svgLabel)
{
	m_doc = doc;
	m_label = svgLabel;
	m_svgLabel->setText(svgLabel);
	m_selectedId.clear();
	clearSnapState();          // R3: a new document invalidates the cached snap targets + any live guides
	m_undo.clear();
	m_undoPos = 0;
	m_dirty = false;
	emit dirtyChanged(false);
	emit undoRedoChanged();
	rebuildScene();
}

void PESvgEditor::setVisibleLayers(const QStringList & layerGroupIds)
{
	m_visibleLayers = layerGroupIds;
	rebuildScene();
}

bool PESvgEditor::canUndo() const { return m_undoPos > 0; }
bool PESvgEditor::canRedo() const { return m_undoPos < m_undo.size(); }

// R2: the unit a fresh editor starts in is the stored preference (or its mm default). Read once per
// construction; PEUnits::readPreference already maps an unknown/corrupt stored value back to the default.
QString PESvgEditor::defaultUnits()
{
	return PEUnits::readPreference();
}

// R2: switch the readout unit. Persist it so every editor (and the next launch) agrees, re-format the
// CURRENT selection so the marquee's readout updates without a re-select, and announce the change.
// Display-only: no geometry attribute is touched, so this never dirties the document.
void PESvgEditor::setUnits(const QString & unit)
{
	if (!PEUnits::isKnownUnit(unit)) return;   // honest no-op, never a silent wrong scale
	if (unit == m_units) return;
	m_units = unit;
	PEUnits::writePreference(unit);
	if (!m_selectedId.isEmpty() && !selectedElement().isNull()) {
		const QDomElement el = selectedElement();
		emit selectionInfo(QStringLiteral("%1 · %2 · %3")
			.arg(m_selectedId, PEPrimGeom::kindName(PEPrimGeom::kindFor(el)),
			     PEUnits::formatBox(PEPrimGeom::localBounds(el), m_units)));
	}
	emit unitsChanged(m_units);
}

// R2: hover is read-only -- it feeds the cursor coordinate readout and nothing else. Explicitly NOT
// a DOM edit: it never touches m_dragging/m_selectedId, so hovering can neither select nor dirty.
void PESvgEditor::handleHover(const QPointF & scenePos)
{
	emit cursorMoved(scenePos, PEUnits::formatPoint(scenePos, m_units));
}

// ---- R3: drag-in alignment guides / snapping ---------------------------------------------------------

// The boxes a drag may snap to. Derived from PEItemPlan -- the SAME decision that produced the visible
// items -- so the candidate set is exactly the graphics the user can see and select in this view:
//   - only `editable` planned units: an opaque art group paints whole and has no honest per-element box
//     to align against (its bounds are the whole artwork, and snapping every pad to a breadbody's outer
//     box would be noise, not help);
//   - the selected element itself is excluded -- an element must never snap to its own edges;
//   - bounds come from PEPrimGeom::localBounds of the FLATTENED element, which is absolute scene space
//     (rebuildScene bakes ancestor transforms at load), so no extra transform math is needed here.
QVector<PEAlign::SnapTarget> PESvgEditor::snapTargets() const
{
	QVector<PEAlign::SnapTarget> out;
	if (m_doc.isNull()) return out;
	const QDomElement root = m_doc.documentElement();
	const QVector<PEItemPlan::Planned> planned = PEItemPlan::plan(root, m_visibleLayers);
	for (const PEItemPlan::Planned & p : planned) {
		if (!p.editable) continue;
		if (p.id == m_selectedId) continue;
		const QDomElement el = PEPrimGeom::findById(root, p.id);
		if (el.isNull()) continue;
		const QRectF b = PEPrimGeom::localBounds(el);
		if (!b.isValid()) continue;
		PEAlign::SnapTarget t;
		t.box = b;
		t.id = p.id;
		out.append(t);
	}
	return out;
}

// R3: switch snapping app-wide and immediately honour it: an off editor must not keep showing the guides
// of the drag that just finished, and its next drag must not be corrected at all.
void PESvgEditor::setSnapEnabled(bool enabled)
{
	if (m_snapEnabled == enabled) return;
	m_snapEnabled = enabled;
	PEAlign::writeSnapPreference(enabled);
	// Honour the change immediately, mid-drag included: an editor switched OFF must not keep showing the
	// guide of the drag that is still in progress (see setGridPx for the same asymmetry). Switching ON also
	// clears, so a drag never carries a guide computed under the opposite setting.
	clearSnapState();
}

// R3: the grid pitch (px). Clearing it (0) also drops any grid guide currently on screen.
void PESvgEditor::setGridPx(qreal px)
{
	const qreal g = (px > 0.0) ? px : 0.0;
	if (g == m_gridPx) return;
	m_gridPx = g;
	// Always drop the live snap state -- INCLUDING mid-drag. The old guard skipped it while a drag was in
	// progress, so changing the grid pitch (or switching it off) with the button still held left the PREVIOUS
	// grid's guide line on screen: a line at a coordinate that is no longer a grid line, which is the one
	// thing a guide is never allowed to be. A mid-drag rebuild of the targets is unnecessary (the graphic
	// candidates do not depend on the pitch), so only the guides are dropped; the next mouse-move re-derives
	// them against the new pitch.
	m_snapGuides.clear();
	clearSnapState();
}

// Draw (or clear) the guide lines for the current drag's snap. Cosmetic pen -> one device pixel wide at
// any zoom, which is what keeps a guide legible when zoomed far in. The lines are stored as m_guideItems
// and RE-PARENTED to the selected element's scene item by movePreviewTo() after every rebuild: the move
// preview is a position OFFSET on that item, so an unparented guide would sit at the un-snapped position
// while the art is offset to the snapped one -- the guide would visibly lie by exactly the snap delta.
void PESvgEditor::updateSnapGuides()
{
	auto removeItem = [this](QGraphicsItem * it) {
		if (!it) return;
		if (it->scene()) it->scene()->removeItem(it);
		delete it;
	};
	for (QGraphicsLineItem * g : m_guideItems) removeItem(g);
	m_guideItems.clear();

	if (m_snapGuides.isEmpty()) return;

	QPen pen(QColor(0xff, 0x40, 0x40));
	pen.setWidth(0);
	pen.setCosmetic(true);

	for (const PEAlign::Guide & g : m_snapGuides) {
		// Fall back to a short tick when the extent is degenerate (a resize guide, whose perpendicular
		// span PEAlign cannot know) so the guide is always visible rather than invisible-but-claimed.
		qreal lo = g.extent.x(), hi = g.extent.y();
		if (!(hi > lo)) { lo = g.position - kGripPx; hi = g.position + kGripPx; }
		const QLineF line = (g.orientation == PEAlign::Guide::Orientation::Vertical)
		                        ? QLineF(g.position, lo, g.position, hi)
		                        : QLineF(lo, g.position, hi, g.position);
		QGraphicsLineItem * item = new QGraphicsLineItem(line);
		item->setPen(pen);
		item->setZValue(1002);            // above the art (0), the marquee (1000) and the grips (1001)
		m_scene->addItem(item);
		m_guideItems.append(item);
	}
}

// Move the selected element's scene item to the drag's current (possibly snapped) offset, and keep the
// guide lines glued to it by giving them the same offset -- they were drawn in absolute scene space, and
// parenting them to the offset item translates them along with the art.
void PESvgEditor::movePreviewTo(const QPointF & offset)
{
	for (QGraphicsItem * it : m_scene->items()) {
		if (it->data(0).toString() == m_selectedId) {
			it->setPos(offset);
			for (QGraphicsLineItem * g : m_guideItems) {
				if (g->parentItem() != it) g->setParentItem(it);
			}
			return;
		}
	}
	// The item can legitimately be gone mid-drag (a rebuild that dropped it after an edit was refused).
	// Leave the guides unparented: they still show where the snap WOULD put the element, which is honest.
	for (QGraphicsLineItem * g : m_guideItems) g->setPos(offset);
}

// Drop the snap state and its chrome. Called when a drag ends, when a new document is loaded, and when
// snapping is switched off -- the three moments at which a guide must not remain on screen.
void PESvgEditor::clearSnapState()
{
	// Only announce a change that actually happened. This runs on setDocument() and on every drag end, so
	// emitting unconditionally meant a shell connected to snapGuidesChanged() -- e.g. one that clears a
	// "aligned to <id>" status label, or toggles guide visibility -- got a spurious callback for a drag that
	// never snapped: loading a document, or simply clicking an element and releasing it, visibly flickered
	// the chrome. Quiet when already quiet; a real clear still notifies exactly once.
	const bool hadState = !m_snapGuides.isEmpty() || !m_guideItems.isEmpty() || !m_snapTargets.isEmpty();
	m_snapGuides.clear();
	m_snapTargets.clear();
	m_resizeOriginL = m_resizeOriginT = m_resizeOriginR = m_resizeOriginB = 0;
	if (!hadState) return;
	updateSnapGuides();
	emit snapGuidesChanged(m_snapGuides);
}


QDomElement PESvgEditor::selectedElement() const
{
	if (m_selectedId.isEmpty()) return QDomElement();
	return PEPrimGeom::findById(m_doc.documentElement(), m_selectedId);
}

// Sole-renderer (self-paint) itemization -- the one render, no duplication. PEItemPlan::plan() decides the
// disjoint set of elements to draw (pure DOM, golden-tested); here each becomes exactly ONE PESelfPaintItem.
// Before binding, each planned element is flattened (PETransform::flatten, idempotent) so its inherited
// transform is baked into absolute geometry attrs and no 'transform' remains -- PESelfPaintItem then paints
// its primitive(s) at the identity transform, so the decoded path IS the scene geometry. Editable leaves
// carry their id under data(0) (hit-test/move resolve it) and are selectable; opaque group items carry no
// data(0) -> they render faithfully but are not selectable (editing deferred). `visibleLayers` filters
// top-level layer groups.
void PESvgEditor::rebuildScene()
{
	m_scene->clear();                 // deletes items AND the chrome (marquee + handles + snap guides) -- they are scene items
	m_selection = nullptr;            // clear() deleted them; drop the dangling pointers so updateSelectionVisual
	m_handles.clear();                // (called at the end here) never iterates freed items.
	m_guideItems.clear();             // R3: same reason for the guide lines.

	if (m_doc.isNull()) {
		return;
	}

	const QDomElement root = m_doc.documentElement();
	const QVector<PEItemPlan::Planned> planned = PEItemPlan::plan(root, m_visibleLayers);
	for (const PEItemPlan::Planned & p : planned) {
		QDomElement el = PEPrimGeom::findById(root, p.id);
		if (el.isNull()) continue;
		// Make geometry absolute + transform-free so the self-paint item renders at identity. Non-destructive
		// to the *logical* geometry: this is the established load-time bake (idempotent across re-renders).
		PETransform::flatten(el);
		auto * item = new PESelfPaintItem();
		item->setElement(el);
		if (p.editable) {
			item->setData(0, p.id);   // id carried on the item for hit-testing/move
			item->setEditable(true);
		}
		m_scene->addItem(item);
	}

	m_scene->setSceneRect(m_scene->itemsBoundingRect().adjusted(-8, -8, 8, 8));
	m_needInitialFit = true;
	if (m_view->viewport()->width() > 1 && m_view->viewport()->height() > 1) {
		fitToWindow();
	}
	// Re-assert selection outline if the selected id still resolves (survives a redo-driven reload).
	updateSelectionVisual();
}

QRectF PESvgEditor::selectionRect() const
{
	if (m_selectedId.isEmpty()) return QRectF();
	return PEPrimGeom::localBounds(selectedElement());
}

// The 8 resize handles over the selection's absolute bounds, each a small square centred on a corner or
// edge midpoint. Size is zoom-independent (a constant on-screen pixel size divided by the view scale), so a
// grip is as grabbable zoomed out as zoomed in. Corner masks combine two edges (e.g. GripTop|GripLeft).
QVector<PESvgEditor::GripHandle> PESvgEditor::resizeGrips() const
{
	QVector<GripHandle> out;
	const QRectF b = selectionRect();
	if (!b.isValid()) return out;
	const qreal s = (m_view && m_view->transform().m11() != 0.0) ? m_view->transform().m11() : 1.0;
	const qreal half = (kGripPx / s) / 2.0;
	const qreal cx = b.center().x(), cy = b.center().y();
	auto mk = [&](int mask, QPointF c) { return GripHandle{ mask, QRectF(c.x() - half, c.y() - half, half * 2, half * 2) }; };
	out << mk(GripTop    | GripLeft,  b.topLeft())
	    << mk(GripTop    | GripRight, b.topRight())
	    << mk(GripBottom | GripLeft,  b.bottomLeft())
	    << mk(GripBottom | GripRight, b.bottomRight())
	    << mk(GripTop,    QPointF(cx, b.top()))
	    << mk(GripBottom, QPointF(cx, b.bottom()))
	    << mk(GripLeft,   QPointF(b.left(),  cy))
	    << mk(GripRight,  QPointF(b.right(), cy));
	return out;
}

// The decoded path anchors of the selection, in absolute scene coords (empty if not a path).
QVector<QPointF> PESvgEditor::anchorGrips() const
{
	if (m_selectedId.isEmpty()) return QVector<QPointF>();
	return PEPrimGeom::pathAnchors(selectedElement());
}

// Which resize-grip square the scene point is on. Nearest-center within half a grip wins.
int PESvgEditor::hitResizeGrip(const QPointF & scenePoint) const
{
	const qreal s = (m_view && m_view->transform().m11() != 0.0) ? m_view->transform().m11() : 1.0;
	const qreal tol = (kGripPx / s);
	int best = GripNone;
	qreal bestDist = 1e30;
	for (const GripHandle & g : resizeGrips()) {
		const QPointF c = g.rect.center();
		const qreal d = QLineF(c, scenePoint).length();
		if (d <= tol / 2.0 && d < bestDist) { bestDist = d; best = g.mask; }
	}
	return best;
}

// Which path-anchor node (segment index) is within `tolerance` (user units) of the scene point; -1 if none.
int PESvgEditor::hitAnchorGrip(const QPointF & scenePoint, qreal tolerance) const
{
	const QVector<QPointF> pts = anchorGrips();
	int best = -1;
	qreal bestDist = 1e30;
	for (int i = 0; i < pts.count(); ++i) {
		const qreal d = QLineF(pts.at(i), scenePoint).length();
		if (d <= tolerance && d < bestDist) { bestDist = d; best = i; }
	}
	return best;
}

void PESvgEditor::updateSelectionVisual()
{
	// Tear down the previous chrome (marquee + all grip/node squares).
	auto removeItem = [this](QGraphicsItem * it) {
		if (!it) return;
		if (it->scene()) it->scene()->removeItem(it);
		delete it;
	};
	removeItem(m_selection);
	m_selection = nullptr;
	for (QGraphicsRectItem * h : m_handles) removeItem(h);
	m_handles.clear();

	if (m_selectedId.isEmpty()) return;
	const QDomElement el = selectedElement();
	if (el.isNull()) return;

	// Marquee: a dashed, cosmetic (zoom-independent) outline of the element's absolute bounds. It lives at
	// the scene (not parented) so it never inherits a transform -- geometry is already absolute.
	const QRectF b = PEPrimGeom::localBounds(el);
	if (!b.isValid()) return;
	QPen pen(QColor(0x2a, 0xa0, 0xff));
	pen.setWidth(0);
	pen.setStyle(Qt::DashLine);
	pen.setCosmetic(true);
	m_selection = new QGraphicsRectItem(b);
	m_selection->setPen(pen);
	m_selection->setBrush(Qt::NoBrush);
	m_selection->setZValue(1000);
	m_scene->addItem(m_selection);

	const QColor fill = (PEPrimGeom::kindFor(el) == PEPrimGeom::Kind::Path) ? Qt::white
	                                                                       : QColor(0x2a, 0xa0, 0xff);

	// Resize grips: drawn for every kind PEPrimGeom::isResizable accepts (rect/ellipse/line/polyline/polygon; a
	// circle is round so it is not resizable and gets none), not just rect -- a grip-drag resizes any of them (R1).
	// A <path> is not box-resizable; it is edited node by node below.
	if (PEPrimGeom::isResizable(el)) {
		for (const GripHandle & g : resizeGrips()) {
			auto * gi = new QGraphicsRectItem(g.rect);
			gi->setPen(pen);
			gi->setBrush(fill);
			gi->setZValue(1001);
			m_scene->addItem(gi);
			m_handles.append(gi);
		}
	}

	// Node grips: for a <path>, a small cosmetic square at each decoded segment anchor (draggable node).
	if (PEPrimGeom::kindFor(el) == PEPrimGeom::Kind::Path) {
		const qreal s = (m_view && m_view->transform().m11() != 0.0) ? m_view->transform().m11() : 1.0;
		const qreal half = (kGripPx / s) / 2.0;
		for (const QPointF & a : anchorGrips()) {
			auto * ai = new QGraphicsRectItem(QRectF(a.x() - half, a.y() - half, half * 2, half * 2));
			ai->setPen(pen);
			ai->setBrush(fill);
			ai->setZValue(1001);
			m_scene->addItem(ai);
			m_handles.append(ai);
		}
	}

	// R3: a mid-drag rebuild (or a live resize write) deletes the scene's items, including the guide lines.
	// Re-assert them so a guide survives the DOM write it belongs to, and re-glue them to the item that
	// carries the move preview. No-op (it clears) when there is no snap to show.
	updateSnapGuides();
	if (m_dragging && !m_draggingResize && m_dragAnchor < 0) movePreviewTo(m_dragDeltaScene);
}

void PESvgEditor::fitToWindow()
{
	if (m_scene->sceneRect().isEmpty()) return;
	m_view->fitInView(m_scene->sceneRect(), Qt::KeepAspectRatio);
	m_needInitialFit = false;
}

void PESvgEditor::resizeEvent(QResizeEvent * event)
{
	QWidget::resizeEvent(event);
	if (m_needInitialFit && m_view->viewport()->width() > 1 && m_view->viewport()->height() > 1) {
		fitToWindow();
	}
}

// ---- interaction ---------------------------------------------------------------

void PESvgEditor::pushUndo(const UndoEntry & e)
{
	m_undo.resize(m_undoPos);     // drop any redo tail
	m_undo.append(e);
	m_undoPos = m_undo.size();
	m_dirty = true;
	emit dirtyChanged(true);
	emit undoRedoChanged();
}

void PESvgEditor::handlePress(const QPointF & scenePos)
{
	// If a grip/node of the CURRENT selection is grabbed, that takes priority over re-hitting the body.
	if (!m_selectedId.isEmpty()) {
		const QDomElement sel = selectedElement();
		const PEPrimGeom::Kind k = PEPrimGeom::kindFor(sel);
		// A <path> is node-edited, never box-resized; every other resizable kind gets the 8 grips.
		if (k == PEPrimGeom::Kind::Path) {
			const qreal s = (m_view && m_view->transform().m11() != 0.0) ? m_view->transform().m11() : 1.0;
			const int a = hitAnchorGrip(scenePos, kGripPx / s);
			if (a >= 0) {
				m_dragging = true; m_dragAnchor = a;
				m_dragMoved = false;
				m_dragSceneStart = scenePos; m_dragDeltaScene = QPointF(0, 0);
				return;
			}
		} else if (PEPrimGeom::isResizable(sel)) {
			const int grip = hitResizeGrip(scenePos);
			if (grip != GripNone) {
				m_dragging = true; m_draggingResize = true; m_dragGrip = grip;
				m_dragMoved = false;
				m_dragSceneStart = scenePos; m_dragDeltaScene = QPointF(0, 0);
				m_resizeOrigin = PEPrimGeom::localBounds(sel);
				// R3: track the grabbed box unsnapped through the drag (L/T/R/B, in the drag's own space) and
				// freeze the neighbours; only the final box is snapped, so a snap can never feed back into
				// the geometry mid-drag (which is what makes a snapped resize feel sticky or jittery).
				m_resizeOriginL = m_resizeOrigin.left();
				m_resizeOriginT = m_resizeOrigin.top();
				m_resizeOriginR = m_resizeOrigin.right();
				m_resizeOriginB = m_resizeOrigin.bottom();
				m_snapGuides.clear();
				m_snapTargets = m_snapEnabled ? snapTargets() : QVector<PEAlign::SnapTarget>();
				updateSnapGuides();
				return;
			}
		}
	}

	const QString id = PESelfPaintItem::hitTestId(m_scene, scenePos);
	if (id.isEmpty()) {
		m_selectedId.clear();
		updateSelectionVisual();
		emit elementSelected(QString());
		emit selectionInfo(QString());
		return;
	}

	m_selectedId = id;
	m_dragging = true;
	m_dragMoved = false;         // R3: until a move arrives, the release point is the authority
	m_dragSceneStart = scenePos;
	m_dragDeltaScene = QPointF(0, 0);

	// R3: freeze the snap candidates for the duration of this drag. Every neighbour is measured as it was
	// when the grab started, so a drag is deterministic and the DOM walk happens once, not per mouse-move.
	m_snapGuides.clear();
	m_snapTargets = m_snapEnabled ? snapTargets() : QVector<PEAlign::SnapTarget>();
	updateSnapGuides();

	const QDomElement el = selectedElement();
	// R2: the bounds are converted+formatted by the pure, golden-tested PEUnits, in the editor's
	// current unit -- the readout is a projection of the stored px geometry, never a re-scaled model.
	const QRectF b = PEPrimGeom::localBounds(el);
	emit elementSelected(id);
	emit selectionInfo(QStringLiteral("%1 · %2 · %3")
		.arg(id, PEPrimGeom::kindName(PEPrimGeom::kindFor(el)),
		     PEUnits::formatBox(b, m_units)));
	updateSelectionVisual();
}

// The snap tolerance for this drag, in scene (svg user) units: a constant number of SCREEN pixels divided
// by the view scale, so the grab zone is the same physical size whether zoomed in or out -- exactly the
// same trick the grips use (kGripPx / scale), which is why a snap and a grip stay consistent with each other.
qreal PESvgEditor::snapTolerance() const
{
	const qreal s = (m_view && m_view->transform().m11() != 0.0) ? m_view->transform().m11() : 1.0;
	return kSnapPx / s;
}

void PESvgEditor::handleMove(const QPointF & scenePos)
{
	if (!m_dragging || m_selectedId.isEmpty()) return;
	m_dragMoved = true;        // R3: a move happened, so the (possibly snapped) preview delta is authoritative

	// A resize-drag RESIZES live: write the new box into the DOM (not a translate) and re-bind, so the shape
	// grows from the grabbed edge while dragging. m_resizeOrigin is the pre-drag box the point-list kinds scale
	// from, so a mid-drag recompute against the current (already-resized) geometry stays stable.
	if (m_draggingResize) {
		const QPointF delta = scenePos - m_dragSceneStart;
		qreal L = m_resizeOriginL, R = m_resizeOriginR;
		qreal T = m_resizeOriginT, B = m_resizeOriginB;
		if (m_dragGrip & GripLeft)   L += delta.x();
		if (m_dragGrip & GripRight)  R += delta.x();
		if (m_dragGrip & GripTop)    T += delta.y();
		if (m_dragGrip & GripBottom) B += delta.y();

		// R3: snap ONLY the coordinate this grip owns. The un-snapped L/T/R/B above is what the next mouse
		// move is measured against, so a snap corrects what is shown/written without ever dragging the
		// drag's own reference frame around (self-feeding snaps are the classic sticky-resize bug).
		const qreal tol = m_snapEnabled ? snapTolerance() : 0.0;
		qreal fixedDelta = 0.0;
		PEAlign::Guide gMoved, gFixed;
		if (m_dragGrip & (GripLeft | GripRight)) {
			const bool grabbedLeft = (m_dragGrip & GripLeft) != 0;
			const qreal grabbedEdge = grabbedLeft ? L : R;
			const qreal pinnedEdge  = grabbedLeft ? R : L;
			const qreal snapped = PEAlign::snapResizeEdge(true, grabbedEdge, pinnedEdge,
			                                              m_snapEnabled ? m_snapTargets : QVector<PEAlign::SnapTarget>(),
			                                              tol, m_snapEnabled ? m_gridPx : 0.0,
			                                              &fixedDelta, &gMoved, &gFixed);
			if (grabbedLeft) L = snapped; else R = snapped;
			if (grabbedLeft) R += fixedDelta; else L += fixedDelta;
		}
		else {
			const bool grabbedTop = (m_dragGrip & GripTop) != 0;
			const qreal grabbedEdge = grabbedTop ? T : B;
			const qreal pinnedEdge  = grabbedTop ? B : T;
			const qreal snapped = PEAlign::snapResizeEdge(false, grabbedEdge, pinnedEdge,
			                                              m_snapEnabled ? m_snapTargets : QVector<PEAlign::SnapTarget>(),
			                                              tol, m_snapEnabled ? m_gridPx : 0.0,
			                                              &fixedDelta, &gMoved, &gFixed);
			if (grabbedTop) T = snapped; else B = snapped;
			if (grabbedTop) B += fixedDelta; else T += fixedDelta;
		}

		// Publish the guides for this frame. PEAlign returns a guide only for a snap that happened; a guide
		// with no target and a zero position is the cleared/empty default, not a snap, so it is skipped (a
		// grid snap has an empty targetId but a real non-zero position, and IS shown). The perpendicular
		// extent is the caller's business: PEAlign cannot know the box's span on the axis it is not snapping.
		const bool verticalGrip = (m_dragGrip & (GripLeft | GripRight)) != 0;
		const QRectF nb = QRectF(QPointF(L, T), QPointF(R, B)).normalized();
		const QPointF extent = verticalGrip ? QPointF(nb.top(), nb.bottom()) : QPointF(nb.left(), nb.right());
		m_snapGuides.clear();
		const bool movedSnapped = !gMoved.targetId.isEmpty() || gMoved.position != 0.0;
		if (movedSnapped) {
			PEAlign::Guide g = gMoved; g.extent = extent;
			m_snapGuides.append(g);
		}
		if (!gFixed.targetId.isEmpty()) {
			PEAlign::Guide g = gFixed; g.extent = extent;
			m_snapGuides.append(g);
		}

		const QRectF live = QRectF(QPointF(L, T), QPointF(R, B)).normalized();
		QDomElement el = selectedElement();
		if (el.isNull()) { updateSnapGuides(); return; }
		// Live DOM write: refresh the item's geometry, then refresh the chrome so the marquee + grips track.
		if (PEPrimGeom::resizeTo(el, m_resizeOrigin, live)) {
			for (QGraphicsItem * it : m_scene->items()) {
				if (it->data(0).toString() == m_selectedId) {
					if (auto * spi = static_cast<PESelfPaintItem *>(it)) spi->setElement(el);
					break;
				}
			}
			updateSelectionVisual();
		}
		else {
			updateSnapGuides();
		}
		emit snapGuidesChanged(m_snapGuides);
		return;
	}

	// Body/move preview is a position offset on the item (absolute==scene); the DOM commit happens on release.
	// R3: ask PEAlign where the neighbours would pull this box, preview THAT, and remember the snapped delta
	// -- not the raw pointer delta -- as the drag's outcome, so what is drawn mid-drag is exactly what gets
	// written on release (no "it snapped on the screen then landed somewhere else").
	m_dragDeltaScene = scenePos - m_dragSceneStart;
	if (m_snapEnabled && !m_snapTargets.isEmpty()) {
		const QDomElement el = selectedElement();
		const QRectF cur = PEPrimGeom::localBounds(el);
		if (cur.isValid()) {
			// The grid is measured against the GRAB POINT, and for a whole-element drag there is no single
			// meaningful coordinate on the element, so the honest grab point is the pointer itself: the
			// element's leading corner tracks the cursor exactly (proposedTopLeft == grab), which is also
			// the only choice that cannot re-introduce the origin artifact a defaulted (0,0) would give.
			const QRectF proposed = PEAlign::applyDelta(cur, m_dragDeltaScene);
			const PEAlign::AlignResult r = PEAlign::snapMove(cur, proposed,
			                                                 m_snapTargets, snapTolerance(), m_gridPx,
			                                                 proposed.topLeft());
			m_dragDeltaScene = m_dragDeltaScene + QPointF(r.xDelta, r.yDelta);
			m_snapGuides = r.guides;
		}
		else {
			m_snapGuides.clear();
		}
	}
	else {
		m_snapGuides.clear();
	}
	// Draw the chrome BEFORE the preview offset is applied: movePreviewTo() re-parents the guide items onto
	// the dragged element's scene item so they travel with it, and re-parenting only works on items that
	// already exist. Calling updateSnapGuides() after movePreviewTo() -- which is what this used to do --
	// means the body-drag path set m_snapGuides, emitted the signal, and drew NOTHING AT ALL: the element
	// visibly jumped to the snapped position with no line explaining why, which reads to the user as a
	// broken/sticky drag rather than an alignment assist. The resize path already got this right.
	updateSnapGuides();
	movePreviewTo(m_dragDeltaScene);
	emit snapGuidesChanged(m_snapGuides);
}

void PESvgEditor::handleRelease(const QPointF & scenePos)
{
	if (!m_dragging) return;
	m_dragging = false;

	const QString id = m_selectedId;
	if (id.isEmpty()) return;
	QDomElement el = selectedElement();
	if (el.isNull()) return;

	// The release point finalises a drag ONLY when no move event ever arrived. Once handleMove() has run,
	// m_dragDeltaScene is the drag's ANSWER -- the pointer delta plus whatever snap correction was previewed
	// -- and re-deriving it from `scenePos` here would discard that correction and write the raw pointer
	// position instead. That is the whole "it snapped on screen and then landed somewhere else" bug, and it
	// is invisible on screen: the user watches the element sit on the guide line, releases, and the DOM
	// records a coordinate a few tenths off. A resize/anchor drag is different -- its geometry is written
	// live from the pointer below -- so those paths still take the release point as authoritative.
	if (!m_dragMoved) m_dragDeltaScene = scenePos - m_dragSceneStart;

	// Anchor node edit: commit the dragged anchor to the segment's new absolute point.
	if (m_dragAnchor >= 0) {
		const int seg = m_dragAnchor; m_dragAnchor = -1;
		const QVector<QPointF> before = PEPrimGeom::pathAnchors(el);
		const QPointF from = (seg < before.count()) ? before.at(seg) : QPointF();
		const QPointF to = scenePos;
		if (to != from && PEPrimGeom::editPathAnchor(el, seg, to)) {
			UndoEntry e; e.kind = UndoEntry::Kind::Anchor; e.id = id;
			e.segmentIndex = seg; e.anchorFrom = from; e.anchorTo = to;
			pushUndo(e);
			rebuildScene();
		}
		return;
	}

	// Resize commit. handleMove already wrote the live box into the DOM during the drag; re-apply the fit to
	// the FINAL release point so a press-release with no intervening move (or a move to an earlier point) still
	// commits up to the real release position. The element's current box == the live box, so this is idempotent.
	if (m_draggingResize) {
		m_draggingResize = false;
		const int grip = m_dragGrip; m_dragGrip = GripNone;
		// A resize drag IS pointer-authoritative: its geometry is a live function of where the grabbed grip
		// went, so the release point finalises it (a press-release with no intervening move still commits to
		// the release position). That is why this path derives the delta here instead of trusting the shared
		// m_dragDeltaScene -- the move path must keep its SNAPPED delta (see above), and conflating the two
		// is what previously made a body-drag snap evaporate on release.
		const QPointF delta = scenePos - m_dragSceneStart;
		const QRectF cur = PEPrimGeom::localBounds(el);
		qreal L = m_resizeOriginL, R = m_resizeOriginR;
		qreal T = m_resizeOriginT, B = m_resizeOriginB;
		if (grip & GripLeft)   L += delta.x();
		if (grip & GripRight)  R += delta.x();
		if (grip & GripTop)    T += delta.y();
		if (grip & GripBottom) B += delta.y();

		// R3: apply the SAME snap handleMove applied to the live preview, against the same frozen
		// neighbours, so the committed box is exactly what was on screen. Recomputing here (rather than
		// trusting the last preview frame) keeps release authoritative when no move event ever arrived.
		if (m_snapEnabled) {
			const qreal tol = snapTolerance();
			qreal fixedDelta = 0.0;
			if (grip & (GripLeft | GripRight)) {
				const bool grabbedLeft = (grip & GripLeft) != 0;
				const qreal snapped = PEAlign::snapResizeEdge(true, grabbedLeft ? L : R, grabbedLeft ? R : L,
				                                              m_snapTargets, tol, m_gridPx, &fixedDelta);
				if (grabbedLeft) { L = snapped; R += fixedDelta; }
				else             { R = snapped; L += fixedDelta; }
			}
			else {
				const bool grabbedTop = (grip & GripTop) != 0;
				const qreal snapped = PEAlign::snapResizeEdge(false, grabbedTop ? T : B, grabbedTop ? B : T,
				                                              m_snapTargets, tol, m_gridPx, &fixedDelta);
				if (grabbedTop) { T = snapped; B += fixedDelta; }
				else            { B = snapped; T += fixedDelta; }
			}
		}

		const QRectF to = QRectF(QPointF(L, T), QPointF(R, B)).normalized();
		if (to != cur && PEPrimGeom::resizeTo(el, cur, to)) {
			UndoEntry e; e.kind = UndoEntry::Kind::Resize; e.id = id; e.from = m_resizeOrigin; e.to = to;
			pushUndo(e);
			rebuildScene();
		}
		clearSnapState();
		return;
	}

	// Body move commit. m_dragDeltaScene is already the previewed (snapped) delta -- see above -- so the
	// element lands exactly where it was drawn.
	const QPointF userDelta = m_dragDeltaScene;
	if (qAbs(userDelta.x()) < 1e-6 && qAbs(userDelta.y()) < 1e-6) { clearSnapState(); return; }
	if (!PEPrimGeom::moveBy(el, userDelta)) {
		for (QGraphicsItem * it : m_scene->items())
			if (it->data(0).toString() == id) { it->setPos(QPointF(0, 0)); break; }
		updateSelectionVisual();
		clearSnapState();
		return;
	}
	UndoEntry e; e.kind = UndoEntry::Kind::Move; e.id = id; e.delta = userDelta;
	pushUndo(e);
	rebuildScene();
	clearSnapState();          // R3: the drag is over -- a guide line must never outlive it
}


void PESvgEditor::undo()
{
	if (!canUndo()) return;
	const UndoEntry e = m_undo.at(m_undoPos - 1);
	m_undoPos--;
	QDomElement el = PEPrimGeom::findById(m_doc.documentElement(), e.id);
	if (!el.isNull()) {
		switch (e.kind) {
			case UndoEntry::Kind::Move:   PEPrimGeom::moveBy(el, -e.delta); break;
			// Restore the pre-resize box: fit the current (after) geometry back to e.from.
			case UndoEntry::Kind::Resize: PEPrimGeom::resizeTo(el, PEPrimGeom::localBounds(el), e.from); break;
			case UndoEntry::Kind::Anchor: PEPrimGeom::editPathAnchor(el, e.segmentIndex, e.anchorFrom); break;
		}
	}
	m_selectedId = e.id;
	m_dirty = true;
	emit undoRedoChanged();
	rebuildScene();
}

void PESvgEditor::redo()
{
	if (!canRedo()) return;
	const UndoEntry e = m_undo.at(m_undoPos);
	m_undoPos++;
	QDomElement el = PEPrimGeom::findById(m_doc.documentElement(), e.id);
	if (!el.isNull()) {
		switch (e.kind) {
			case UndoEntry::Kind::Move:   PEPrimGeom::moveBy(el, e.delta); break;
			// Re-apply the resize box: fit the current (restored) geometry to e.to.
			case UndoEntry::Kind::Resize: PEPrimGeom::resizeTo(el, PEPrimGeom::localBounds(el), e.to); break;
			case UndoEntry::Kind::Anchor: PEPrimGeom::editPathAnchor(el, e.segmentIndex, e.anchorTo); break;
		}
	}
	m_selectedId = e.id;
	m_dirty = true;
	emit undoRedoChanged();
	rebuildScene();
}

// Serialise the current DOM to disk. `path` empty -> write back to the file the part/svg was opened from.
// The DOM is serialised whole (toString(0), byte-faithful, no re-indent) and written UTF-8 via the app's
// TextUtils::writeUtf8 (same helper the app's own model/save path uses). Because the editor always holds the
// svg's RAW on-disk bytes -- colourisation is applied at render time (PEItemPlan/PETransform), never baked
// into m_doc -- this round-trips the file faithfully: geometry edits persist, view colours never leak in.
bool PESvgEditor::saveToPath(const QString & path)
{
	const QString target = path.isEmpty() ? m_filepath : path;
	if (target.isEmpty()) return false;          // nothing to save to (no current filepath) and none given
	if (m_doc.isNull()) return false;            // nothing loaded

	if (!TextUtils::writeUtf8(target, m_doc.toString(0))) return false;

	m_filepath = target;
	m_dirty = false;
	emit dirtyChanged(false);
	emit undoRedoChanged();
	emit saved(target);
	return true;
}



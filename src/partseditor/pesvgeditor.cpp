// PESvgEditor -- sole-renderer parts editing surface (docs/design/pe-sole-renderer.md).
// SPDX-License-Identifier: GPL-3.0-or-later   Copyright (c) 2026 Fritzing

#include "pesvgeditor.h"
#include "peprimitivegeom.h"
#include "peitemplan.h"
#include "petransform.h"
#include "peselfpaintitem.h"
#include <QHash>
#include "peunits.h"
#include "pealign.h"
#include "peviewlayermap.h"
#include "peterminal.h"
#include "../viewlayer.h"
#include "../utils/textutils.h"
// The editor is embedded in two shells: the full app (PEMainWindow, links DebugDialog) and the standalone
// tools/peditor (Qt-only, does NOT link DebugDialog). The load diagnostics below are only meaningful in the
// app, and are compiled out entirely when the shell defines PE_NO_DEBUGDIALOG so the tool keeps linking.
#ifndef PE_NO_DEBUGDIALOG
#include "../debugdialog.h"
#endif
#include <QSet>
#include <QRegularExpression>

#include <QGraphicsScene>
#include <QGraphicsView>
#include <QPainter>
#include <QWheelEvent>
#include <cmath>
#include <QGraphicsRectItem>
#include <QGraphicsLineItem>
#include <QGraphicsEllipseItem>
#include <QLabel>
#include <QVBoxLayout>
#include <QResizeEvent>
#include <QDomElement>
#include <QPen>
#include <QLineF>
#include <QPainterPath>
#include <QFontMetricsF>
#include <QFont>
#include <QSettings>
#include <QPalette>
#include <QMessageBox>
#include <QFileDialog>
#include <QDir>
#include <QFileInfo>
#include <QtDebug>
#include <functional>

// On-screen size (pixels) of a selection grip / node mark square. Zoom-independent: divided by the view
// scale when placed in scene coords, so it stays this many device px regardless of zoom and is always grabbable.
static constexpr qreal kGripPx = 7.0;

// The sentinel UndoEntry::attrName that means "this Property edit changed the element's text CONTENT (its
// child text node), not a named attribute." Defined here (file scope) so both undo() and redo() can replay
// a Property entry with one shared helper. Kept byte-identical to kTextContentProp in the setter below.
static const QString kUndoTextContent = QStringLiteral("#text#");
static void applyPropertyUndo(QDomElement & el, const QString & name, const QString & value)
{
	if (name == kUndoTextContent) {
		for (QDomNode n = el.firstChild(); !n.isNull(); n = el.firstChild()) el.removeChild(n);
		if (!value.isEmpty()) el.appendChild(el.ownerDocument().createTextNode(value));
	} else {
		el.setAttribute(name, value);
	}
}

// R4: zoom limits and the per-notch multiplier. The floor keeps a huge pcb view from zooming to
// sub-pixel mush; the ceiling (400x) is far past any real editing need while still bounding the scene
// coordinates the grid painter has to iterate, so a zoom cannot be used to wedge the UI.
static constexpr qreal kZoomMin = 0.02;
static constexpr qreal kZoomMax = 400.0;
static constexpr double kZoomStep = 1.25;

// R3: how close (in SCREEN pixels, not scene units) a drag has to come to a neighbour's edge/center before
// it snaps. Expressed on screen and divided by the view scale, so the grab zone feels the same size at every
// zoom -- a fixed scene-unit tolerance would become unreachable when zoomed out and sloppy when zoomed in.
static constexpr qreal kSnapPx = 4.0;

// M3: the ruler chrome. The strip is 20 device px wide; a labelled tick must sit at least kTickMinPx apart
// or the numbers overlap into mush. kRulerNice are the "human" step sizes in display units (mm/in/mil/px);
// the ruler picks the smallest whose on-screen spacing clears kTickMinPx, so it always reads at any zoom.
static constexpr qreal kRulerPx = 20.0;
static constexpr qreal kTickMinPx = 40.0;
// The selection marquee's stroke weight in device px (cosmetic), per the "thick black line" request.
static constexpr qreal kSelectionPenPx = 2.0;
static const qreal kRulerNice[] = { 0.1, 0.2, 0.5, 1, 2, 5, 10, 20, 50, 100, 200, 500, 1000, 2000, 5000 };

// One PESelfPaintItem per planned unit (a leaf with an id, or an opaque art group), each self-painting its
// own decoded QPainterPath. Per-leaf items -- rather than one item per layer group -- are what let the
// editor hit-test, select and move an INDIVIDUAL graphic (a pad) instead of its whole layer. Because each
// item paints ONLY the primitive(s) PEItemPlan assigned to it (no QtSvg whole-doc-clip repaint), the nested
// copper0>copper1 case is handled without ever painting the same pixels twice -- the double-draw that QtSvg
// isolation caused is structurally impossible here.

// The view forwards mouse events to the editor in scene coordinates. It does NOT use Qt's built-in
// item drag; the editor translates the element in the DOM itself so the document stays the source of
// truth and the render is always what the file says.
// M2: a transparent overlay child of the view that paints the SELECTION's on-canvas measurement chrome --
// a W label under the bottom edge, an H label beside the right edge, and a small origin crosshair at the
// selection's (x, y). It reads the view transform each paint, so text stays a fixed size at any zoom
// (pixel-crisp, unlike scaling scene text). It holds only the selection box + strings and never touches the
// DOM, so it is lossless chrome. Owned by the editor (a sibling child of the viewport), NOT added to the
// scene, so rebuildScene()'s m_scene->clear() can never free it mid-edit.
class PEDimOverlay : public QWidget
{
public:
	explicit PEDimOverlay(QGraphicsView * view)
		: QWidget(view), m_view(view)
	{
		setAttribute(Qt::WA_TransparentForMouseEvents, true);   // clicks fall through to the canvas
		setAttribute(Qt::WA_TranslucentBackground, true);
		m_topBand  = new QWidget(this); m_topBand->setAutoFillBackground(true);
		m_leftBand = new QWidget(this); m_leftBand->setAutoFillBackground(true);
		m_badge    = new QLabel(this);  m_badge->setAlignment(Qt::AlignCenter);
		// User request: the ruler "band" strip must not be an opaque solid that hides the ruler tick
		// marks and the artwork underneath. The opaque fill was the whole complaint -- so the bands are
		// now fully TRANSPARENT containers: the ruler ticks are painted directly in drawBackground below
		// the overlay and are no longer occluded by the band. The band widget is still there so resize /
		// geometry bookkeeping stays intact and the badge (which reads "in"/"mm"/...) can still show the
		// unit at a fixed corner position.
		QPalette bandPal = m_topBand->palette();
		bandPal.setColor(QPalette::Window, Qt::transparent);
		m_topBand->setPalette(bandPal); m_leftBand->setPalette(bandPal);
		m_topBand->setAttribute(Qt::WA_NoSystemBackground, true);
		m_leftBand->setAttribute(Qt::WA_NoSystemBackground, true);
		// The unit badge keeps a subtle dark backdrop (so "in"/"mm" is legible) but is now translucent
		// so a portion of the ruler corner underneath still shows through -- the request was to stop
		// the badge from blocking the measurement marks. Alpha 0xa0 gives readable text without a solid box.
		QPalette badgePal = m_badge->palette();
		badgePal.setColor(QPalette::Window, QColor(0x2b, 0x2b, 0x2b, 0xa0));
		badgePal.setColor(QPalette::WindowText, QColor(0xd0, 0xd0, 0xd0));
		m_badge->setAutoFillBackground(true); m_badge->setPalette(badgePal);
		m_badge->setFont(QFont(m_badge->font().family(), 7));
		m_topBand->hide(); m_leftBand->hide(); m_badge->hide();
	}

public:
	void setBands(int bandPx, const QString & unit)
	{
		m_bandPx = bandPx;
		m_unit = unit;
		relayoutBands();
		update();
	}

	void setSelection(const QRectF & sceneBox, const QString & wLabel, const QString & hLabel, bool showOrigin)
	{
		m_box = sceneBox;
		m_w = wLabel;
		m_h = hLabel;
		m_showOrigin = showOrigin;
		m_active = !sceneBox.isNull();
		update();
	}
	// The view pushes its frame-margin offset so the overlay's scene->view mapping lands on the viewport.
	void setViewOffset(int dx, int dy) { if (m_dx == dx && m_dy == dy) return; m_dx = dx; m_dy = dy; update(); }

protected:
	// Re-pin the opaque ruler bands to the current overlay size whenever it resizes with the view.
	void resizeEvent(QResizeEvent *) override { relayoutBands(); }

private:
	void relayoutBands()
	{
		if (m_bandPx <= 0) { m_topBand->hide(); m_leftBand->hide(); m_badge->hide(); return; }
		const QRect r = rect();
		m_topBand->setGeometry(0, 0, r.width(), m_bandPx);
		m_leftBand->setGeometry(0, 0, m_bandPx, r.height());
		m_badge->setGeometry(0, 0, m_bandPx, m_bandPx);
		m_badge->setText(m_unit);
		m_topBand->setVisible(true); m_leftBand->setVisible(true); m_badge->setVisible(true);
		m_topBand->raise(); m_leftBand->raise(); m_badge->raise();
	}

	void paintEvent(QPaintEvent *) override
	{
		if (!m_active || !m_view) return;
		QPainter p(this);
		p.setRenderHint(QPainter::Antialiasing, true);
		// The view pushes (m_dx, m_dy) = its frame margins; shift the scene->view mapping onto the viewport.
		if (m_dx || m_dy) p.translate(-m_dx, -m_dy);
		const QTransform t = m_view->transform();
		const qreal scale = t.m11();
		if (!(scale > 0.0)) return;
		const QPointF tl = t.map(m_box.topLeft());
		const qreal w = m_box.width() * scale, h = m_box.height() * scale;

		auto chip = [&](const QPointF & centerDev, const QString & text, const QColor & fg) {
			if (text.isEmpty()) return;
			const QFontMetricsF fm(p.font());
			const QRectF r(centerDev.x() - fm.horizontalAdvance(text) / 2.0 - 3,
			               centerDev.y() - fm.height() / 2.0,
			               fm.horizontalAdvance(text) + 6, fm.height());
			p.setPen(Qt::NoPen);
			p.setBrush(QColor(0x18, 0x18, 0x18, 0xd0));
			p.drawRoundedRect(r, 2, 2);
			p.setPen(fg);
			p.drawText(r, Qt::AlignCenter, text);
		};

		// W label centred under the bottom edge; H label centred beside the right edge.
		chip(QPointF(tl.x() + w / 2.0, tl.y() + h + 11), m_w, QColor(0x9a, 0xd6, 0xff));
		chip(QPointF(tl.x() + w + 16, tl.y() + h / 2.0), m_h, QColor(0x9a, 0xd6, 0xff));

		// Origin crosshair at the selection's (x, y) -- visual anchor for the X/Y the fields report.
		if (m_showOrigin) {
			p.setPen(QPen(QColor(0x2a, 0xa0, 0xff), 1));
			p.drawLine(QPointF(tl.x() - 4, tl.y()), QPointF(tl.x() + 4, tl.y()));
			p.drawLine(QPointF(tl.x(), tl.y() - 4), QPointF(tl.x(), tl.y() + 4));
		}
	}

private:
	QGraphicsView * m_view;
	QRectF m_box;
	QString m_w, m_h;
	bool m_active = false;
	bool m_showOrigin = true;
	int m_dx = 0, m_dy = 0;
	// M3: the opaque ruler bands + unit badge (children, device-pinned to the viewport top/left edges).
	QWidget * m_topBand = nullptr;
	QWidget * m_leftBand = nullptr;
	QLabel * m_badge = nullptr;
	int m_bandPx = 0;
	QString m_unit;
};

class PESvgEditorView : public QGraphicsView
{
public:
	explicit PESvgEditorView(QGraphicsScene * scene, PESvgEditor * editor)
		: QGraphicsView(scene), m_editor(editor) {}

	// M2: the M2 dimension overlay is a child of the view; its paint maps scene->view coords, so it needs
	// the frame/margin offset to align with the viewport it visually sits over. viewportMargins() is
	// protected, so expose it here (the view is the only place allowed to read it).
	QMargins viewFrameMargins() const { return viewportMargins(); }

	// R4: wheel zoom, anchored at the cursor. Qt's default wheel behaviour is to scroll, which is what
	// the view used to do because there was no zoom at all; with a real zoom the pointer is the only
	// sensible anchor, since zooming to the viewport centre throws away wherever you were working.
	// Ctrl+wheel is the accelerator users already have in their hands from every other canvas.
	void wheelEvent(QWheelEvent * ev) override
	{
		// One step == one notch of the wheel, in either direction, so trackpads that report smaller
		// deltas get a proportionally smaller step instead of a jarring full jump.
		const double steps = double(ev->angleDelta().y()) / 120.0;
		if (qFuzzyIsNull(steps)) { QGraphicsView::wheelEvent(ev); return; }
		const double factor = std::pow(kZoomStep, steps);
		m_editor->zoomBy(factor, mapToScene(ev->position().toPoint()));
		ev->accept();
	}

	// THE OTHER HALF OF THE BLANK/zoom:0% FIX. setDocument() runs before this widget has a real size, so
	// fitInView is a no-op at load time; the fit only actually lands when the window is mapped / laid out.
	// The editor gates on m_needInitialFit, so this fires exactly once and never overrides a manual zoom.
	// Without these the view keeps its default scale (~1e-5 => the titlebar read "zoom: 0%") and every part
	// rendered a hair tall and shoved off-screen to the right -- "half the SVG", "some parts don't show".
	// These run before the protected mouse handlers below, so they live in the public section.
	void showEvent(QShowEvent * ev) override { QGraphicsView::showEvent(ev); m_editor->fitToWindowIfPending(); }
	void resizeEvent(QResizeEvent * ev) override { QGraphicsView::resizeEvent(ev); m_editor->fitToWindowIfPending(); }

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
		if ((step > 0.0) && std::isfinite(step)) {
			const qreal scale = this->transform().m11();
			// Below ~4 device px of real spacing the lines merge into a smear; say nothing rather than mislead.
			if (scale > 0.0 && step * scale >= 4.0) {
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
				if (vlines <= 4000 && hlines <= 4000) {
					for (qreal x = x0; x <= x1; x += step) painter->drawLine(QLineF(x, rect.top(), x, rect.bottom()));
					for (qreal y = y0; y <= y1; y += step) painter->drawLine(QLineF(rect.left(), y, rect.right(), y));
				}
			}
		}

		drawRulers(painter, rect);   // M2/M3: rulers + origin + cursor, painted with the grid (under the art)
	}

	// M2: the live cursor tick rides the top/left ruler edges. It used to be painted in SCENE coords with a
	// non-cosmetic pen inside drawRulers, so at fit-zoom on a part svg (scale ~ 3-6 px/scene-unit) the short
	// marker was ~10-20 SCENE units long and the default 1-scene-unit pen ~10-20 device px WIDE -- the
	// "blocky blue boxes half an inch thick" the user reported. Painted in DEVICE space via drawForeground
	// instead: a thin (kCursorTickPenPx px) cosmetic BLACK line of fixed pixel length, so it stays a hairline
	// at any zoom and is short enough not to read as a block. Black to match the ruler marks (not blue).
	void drawForeground(QPainter * painter, const QRectF & rect) override
	{
		QGraphicsView::drawForeground(painter, rect);
		if (!m_editor || !m_editor->rulersVisible()) return;
		if (!m_editor->hasHover()) return;
		const QPointF h = mapFromScene(m_editor->hoverPoint());        // hover point in VIEWPORT device px
		const QMargins fm = viewportMargins();
		const qreal band = kRulerPx;                                    // device px strip thickness
		QPen cp(QColor(0x00, 0x00, 0x00)); cp.setWidthF(PESvgEditor::kCursorTickPenPx); cp.setCosmetic(true);
		painter->setPen(cp);
		// Top ruler: a vertical tick at the cursor's x, descending band*0.5 from the top margin.
		painter->drawLine(QPointF(h.x(), fm.top()), QPointF(h.x(), fm.top() + band * 0.5));
		// Left ruler: a horizontal tick at the cursor's y, extending band*0.5 from the left margin.
		painter->drawLine(QPointF(fm.left(), h.y()), QPointF(fm.left() + band * 0.5, h.y()));
	}

	// M3: on-canvas rulers (top = X, left = Y) + origin marker, drawn in SCENE coordinates (like the grid's
	// drawBackground) so the chrome is captured by a scene/grab render AND tracks the view transform for
	// free. Tick spacing is computed in the current display unit via PEUnits so the numbers match the
	// numeric-entry fields exactly; lines are cosmetic (fixed device px) and fonts are zoom-inverted so
	// labels stay legible. Called from drawBackground (under the art) so it is non-modal and never intercepts
	// a hit test. Nothing is written to the DOM -- pure chrome (raw SVG stays the source of truth).
	void drawRulers(QPainter * painter, const QRectF & rect)
	{
		if (!m_editor || !m_editor->rulersVisible()) {           // M2/M3: chrome is a real, persisted toggle
			if (m_editor && m_editor->m_dimOverlay) m_editor->m_dimOverlay->setBands(0, QString());
			return;
		}

		// Keep the M2 dimension overlay aligned with this viewport's frame margin each paint.
		if (m_editor->m_dimOverlay) {
			const QMargins fm = viewportMargins();
			m_editor->m_dimOverlay->setViewOffset(fm.left(), fm.top());
		}

		const qreal scale = this->transform().m11();
		if (!(scale > 0.0)) return;

		const QRectF sr = mapToScene(viewport()->rect()).boundingRect();   // visible scene window
		const qreal band = kRulerPx / scale;                            // ~20 device px in scene units
		const QPointF o = mapFromScene(QPointF(0, 0));                  // scene (0,0) in device px

		QFont f = painter->font();
		f.setPointSizeF(7.5 / scale);                                   // undo the zoom -> fixed label size

		// Bands + unit badge are drawn by the overlay's child widgets (pinned to the viewport edge). Here we
		// paint only the tick MARKS + labels, anchored to the viewport's screen edge (device 0 => scene
		// sr.top()/sr.left()), so the ruler hugs the edge even when fit has letterboxed the art.
		m_editor->m_dimOverlay->setBands(int(kRulerPx), m_editor->units());
		rulerStrip(painter, sr, true,  band, scale, f);
		rulerStrip(painter, sr, false, band, scale, f);

		// Origin marker: a small cross at scene (0,0) while on-screen -- the datum the numbers run from.
		if (sr.left() < 0 && 0 < sr.right() && sr.top() < 0 && 0 < sr.bottom()) {
			QPen op(QColor(0x2a, 0xa0, 0xff));
			op.setCosmetic(true); op.setWidth(1);
			painter->setPen(op);
			const qreal c = 5.0 / scale;
			painter->drawLine(QLineF(-c, 0, c, 0));
			painter->drawLine(QLineF(0, -c, 0, c));
		}
		// M2: the live cursor tick is NOT painted here -- it is drawn in device space by drawForeground so it
		// stays a thin fixed-pixel line. (Painting it here in scene coords made it zoom-scaled and fat.)
	}

private:
	// Paint one ruler strip's tick MARKS + labels in SCENE coords. `sr` = visible scene window; its
	// top()/left() is the viewport edge (device 0), so the band hugs the edge even with letterboxing.
	// `horizontal` = the top (X) ruler; else the left (Y). `band` = strip thickness (scene units). Ticks sit
	// on multiples of a nice display-unit step so the numbers match the numeric-entry fields.
	void rulerStrip(QPainter * painter, const QRectF & sr, bool horizontal,
	                qreal band, qreal scale, const QFont & f)
	{
		const qreal a0 = horizontal ? sr.left() : sr.top();
		const qreal a1 = horizontal ? sr.right() : sr.bottom();
		const qreal stripA = horizontal ? sr.top() : sr.left();     // the viewport edge, in scene units

		const qreal pxPerUnit = PEUnits::unitsToPx(1.0, m_editor->units()) * scale;   // device px per unit
		if (!(pxPerUnit > 0.0)) return;
		qreal tick = kRulerNice[sizeof(kRulerNice) / sizeof(kRulerNice[0]) - 1];
		for (qreal n : kRulerNice) { if (n * pxPerUnit >= kTickMinPx) { tick = n; break; } }
		const qreal tickScene = PEUnits::unitsToPx(tick, m_editor->units());          // scene units per tick
		if (!(tickScene > 0.0)) return;

		const double iStart = std::floor(a0 / tickScene);
		const double iEnd   = std::ceil(a1 / tickScene);
		if (iEnd - iStart > 20000) return;                            // pathological scale guard

		QPen minor(QColor(0x9a, 0x9a, 0x9a)); minor.setCosmetic(true); minor.setWidth(1);
		QPen major(QColor(0xe0, 0xe0, 0xe0)); major.setCosmetic(true); major.setWidth(1);
		painter->setFont(f);

		for (double i = iStart; i <= iEnd; ++i) {
			const qreal s = i * tickScene;                            // scene coord along the measured axis
			const bool majorT = (std::llround(i) % 5) == 0;
			const qreal len = band * (majorT ? 1.0 : 0.5);
			painter->setPen(majorT ? major : minor);
			if (horizontal) painter->drawLine(QLineF(s, stripA, s, stripA + len));
			else            painter->drawLine(QLineF(stripA, s, stripA + len, s));
			if (majorT) {
				const QString label = QString::number(i * tick, 'g', 6);
				painter->setPen(QColor(0xc8, 0xc8, 0xc8));
				if (horizontal) {
					painter->save();
					painter->translate(s + 2.0 / scale, stripA + 1.0 / scale);
					painter->rotate(90);
					painter->drawText(QRectF(0, -band, band, band), Qt::AlignLeft | Qt::AlignVCenter, label);
					painter->restore();
				}
				else {
					painter->drawText(QRectF(stripA + 2.0 / scale, s + 1.0 / scale, band, band),
					                  Qt::AlignLeft | Qt::AlignTop, label);
				}
			}
		}
	}

	PESvgEditor * m_editor;
};

PESvgEditor::PESvgEditor(QWidget * parent)
	: QWidget(parent)
{
	m_scene = new QGraphicsScene(this);
	// THE FREEZE FIX (root cause, not a symptom patch). The default index is a BSP tree, which re-sorts
	// on every item add/remove AND -- critically -- re-queries boundingRect()/shape() (which re-run
	// QPainterPathStroker::createStroke) over every broadened dirty rect on every repaint. On a dense part
	// (the icon/pcb svgs carry dozens of primitives) that is an O(N^2)-ish synchronous storm on the GUI
	// thread: it locks the whole app for seconds on select/zoom/edit. The index is useless here anyway --
	// a part svg is ~tens of items, all at the origin, and rebuildScene() always does m_scene->clear() +
	// full re-add, so an incremental tree buys nothing. NoIndex = O(1) add/remove + linear paint/hit only
	// over the (small) item list. This is the actual fix for the tab freeze.
	m_scene->setItemIndexMethod(QGraphicsScene::NoIndex);

	m_view = new PESvgEditorView(m_scene, this);
	m_view->setRenderHint(QPainter::Antialiasing, true);
	m_view->setRenderHint(QPainter::SmoothPixmapTransform, true);
	m_view->setTransformationAnchor(QGraphicsView::AnchorUnderMouse);
	m_view->setBackgroundBrush(QColor(0x40, 0x40, 0x40));
	// R2: hover (no button held) must reach mouseMoveEvent so the cursor readout stays live.
	m_view->setMouseTracking(true);

	// M2: the on-canvas dimension overlay is a transparent child of the VIEWPORT (so it is sized exactly to
	// the scrollable canvas, never covering the frame/scrollbars), raised above the art and mouse-transparent.
	// Visible only while the measurement chrome is on.
	m_dimOverlay = new PEDimOverlay(m_view);
	m_dimOverlay->setGeometry(m_view->rect());
	m_dimOverlay->raise();
	m_dimOverlay->setVisible(m_showRulers);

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
	// Mint a stable id onto every editable id-less leaf primitive BEFORE the first plan/rebuild, so legacy
	// art (a square-with-hole <path>, silkscreen <line> outlines, a breadboard outline -- all shipped with no
	// id) becomes individually selectable, movable and resizeable. Must run after m_doc is assigned and
	// before rebuildScene so the ids it writes are the ones the planner reports and findById resolves. See
	// normalizeIds() for the full rationale + the additive-persistence decision.
	normalizeIds();
	m_undo.clear();
	m_undoPos = 0;
	m_dirty = false;
	emit dirtyChanged(false);
	emit undoRedoChanged();
	// A brand-new document is the one time a rebuild must fit: nothing has been shown yet, so there is no
	// user zoom to preserve. rebuildScene() deliberately does not fit on its own any more (see there), so
	// this is the only path that arms it, and an ordinary edit can never reset the zoom.
	m_needInitialFit = true;
	rebuildScene();
}

// Mint a unique, stable id onto every editable leaf primitive that has none, so legacy library art becomes
// individually selectable/movable/resizeable. The renderer's selection identity is `data(0) == element id`
// resolved back through PEPrimGeom::findById, so a shape with no id cannot be selected -- which is exactly
// why the RJ45 Jack's square-with-hole <path> and its four silkscreen <line> outline edges (both shipped
// id-less, and a large share of legacy SparkFun art is the same) painted but refused every click.
//
// Why write the id instead of synthesizing one: the four outline <line>s are IDENTICAL (same coords, same
// style), so any content-derived synthetic id collides -- selecting one would select/move all four. Only a
// per-element id, unique by construction, keeps "click THIS edge" resolving to exactly this edge across a
// select -> move -> rebuild -> re-select -> undo cycle. That is the same mechanism createGraphic() already
// relies on, so it reuses the editor's proven unique-id finder.
//
// Why additive persistence is safe: this is a one-time normalization at load; the ids ride the raw svg on
// Save (the file is the source of truth and this editor is authored to own it). Extra <id>s on a path/outline
// do not collide with the connector svgIds the app reads -- the app's loader keys off the ids IT knows and
// mints its own when it flattens a transform (SvgFileSplitter drops an id under a superTransform), so an
// added id on a non-transformed decorative shape is inert to the main-app render path.
void PESvgEditor::normalizeIds()
{
	if (m_doc.isNull()) return;
	const QDomElement root = m_doc.documentElement();
	if (root.isNull()) return;

	// Single pre-pass collects every id already in the doc (connectorNpin/terminalId/layer ids the app
	// relies on), so uniqueness is an O(1) set-membership below rather than a per-leaf findById tree-walk --
	// the old code did findById(root, pe_N) for EVERY editable id-less leaf, i.e. O(N^2) DOM walks at load.
	QSet<QString> taken;
	{
		std::function<void(const QDomElement &)> collect = [&](const QDomElement & e) {
			for (QDomElement c = e.firstChildElement(); !c.isNull(); c = c.nextSiblingElement()) {
				const QString id = c.attribute(QStringLiteral("id"));
				if (!id.isEmpty()) taken.insert(id);
				collect(c);
			}
		};
		collect(root);
	}

	int seq = 0;
	std::function<void(const QDomElement &)> walk = [&](const QDomElement & parent) {
		for (QDomElement c = parent.firstChildElement(); !c.isNull(); c = c.nextSiblingElement()) {
			if (c.attribute(QStringLiteral("id")).isEmpty() && PEItemPlan::isEditableLeaf(c)) {
				QString id;
				do { id = QStringLiteral("pe_%1").arg(++seq); } while (taken.contains(id));
				c.setAttribute(QStringLiteral("id"), id);
				taken.insert(id);
			}
			walk(c);   // recurse: leaves sit inside layer groups, and nested groups too
		}
	};
	walk(root);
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
	updateDimOverlay();     // M2: the W/H labels carry the unit, so a switch must re-format them
	emit unitsChanged(m_units);
}

// R2: hover is read-only -- it feeds the cursor coordinate readout and nothing else. Explicitly NOT
// a DOM edit: it never touches m_dragging/m_selectedId, so hovering can neither select nor dirty.
void PESvgEditor::handleHover(const QPointF & scenePos)
{
	// M2/M3: cache the hover point (in svg user units) so the ruler's cursor marker can paint it, then
	// repaint the overlay. Read-only: it never touches the DOM or the selection.
	m_hoverPx = scenePos;
	m_hasHover = true;
	if (m_view) m_view->viewport()->update();
	emit cursorMoved(scenePos, PEUnits::formatPoint(scenePos, m_units));
}

// M2/M3: toggle the editor-level rulers + on-canvas measurement chrome, persisted so both shells (and a
// headless capture) agree. Turning it off repaints the overlay empty.
void PESvgEditor::setRulersVisible(bool on)
{
	if (m_showRulers == on) return;
	m_showRulers = on;
	QSettings s;
	s.setValue(QLatin1String(kRulersPreferenceKey), on);
	if (m_view) m_view->viewport()->update();
	if (m_dimOverlay) m_dimOverlay->setVisible(on);
	emit rulersChanged(on);
}

// M2: push the current selection's box + W/H (in the readout unit) to the on-canvas overlay. No-op when the
// chrome is off or nothing is selected (the overlay hides). Called after any selection/commit change and on
// a unit change so the labels always match the numeric fields.
void PESvgEditor::updateDimOverlay()
{
	if (!m_dimOverlay) return;
	if (!m_showRulers) { m_dimOverlay->setSelection(QRectF(), QString(), QString(), false); return; }
	if (m_selectedId.isEmpty() || selectedElement().isNull()) {
		m_dimOverlay->setSelection(QRectF(), QString(), QString(), false);
		return;
	}
	const QRectF b = PEPrimGeom::localBounds(selectedElement());
	m_dimOverlay->setSelection(b, PEUnits::pxToUnitsStr(b.width(), m_units),
	                           PEUnits::pxToUnitsStr(b.height(), m_units), true);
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
		// Use the planned element handle directly (same reason as rebuildScene): findById re-walked the whole
		// tree for EVERY target, and would also collapse a synthetic id onto its first match. p.el is the
		// authoritative live handle, so no re-resolution and no O(N^2) walk.
		const QDomElement el = p.el;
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
	// Repaint now. The view caches its background, so without this a change to the pitch is not visible
	// until something else forces the background to be redrawn -- which in practice meant the grid only
	// updated when you switched tab and came back. That was reported as "changing the grid size after
	// already changing it doesn't refresh", and it is exactly what this line fixes.
	// viewport()->update() is the whole job: drawBackground() is re-invoked over the exposed region, and
	// it re-reads gridPx() itself, so no scene graph cache has to be torn down.
	if (m_view != nullptr) m_view->viewport()->update();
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
	m_dragTerminalId.clear();   // terminal drag (C): no in-flight re-anchor survives a doc swap / drag end
	m_pendingTerminal = UndoEntry();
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
	// A planned unit that has no id of its own is addressed by a synthetic marker (see
	// PEItemPlan::syntheticPrefix). Such art is rendered but deliberately not addressable: findById would
	// miss anyway, so refuse it here rather than let a marker id travel any further into the edit path.
	if (PEItemPlan::isSyntheticId(m_selectedId)) return QDomElement();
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
// The id of the nearest ancestor (or self) that is one of the canonical PCB layer groups; empty if the
// element is not inside a recognised copper/silkscreen layer. Used to apply the per-layer display colour.
static QString enclosingLayerId(const QDomElement & el, const QStringList & declaredLayers)
{
	// Nearest ancestor (or self) whose id is one of the layers THIS view actually declares. We deliberately
	// key off the view's declared set rather than a fixed list of every possible layer: that is exactly how
	// the app recolours (ItemBase::setUpImage colors by layerAttributes.viewLayerID -- the layer being drawn),
	// and it is what keeps a copper pad copper-coloured. Walking a fixed canonical list instead mis-resolved
	// copper1 pads nested under a silkscreen sibling to "silkscreen" -> painted them silkscreen-black (the
	// "holes/pads show the wrong layer colour" report) -- and, with the dark-ink metric, literally dark=0.
	for (QDomElement e = el; !e.isNull(); e = e.parentNode().toElement()) {
		const QString id = e.attribute(QStringLiteral("id"));
		if (!id.isEmpty() && declaredLayers.contains(id)) return id;
	}
	return QString();
}

void PESvgEditor::rebuildScene()
{
	m_scene->clear();                 // deletes items AND the chrome (marquee + handles + snap guides) -- they are scene items
	m_selection = nullptr;            // clear() deleted them; drop the dangling pointers so updateSelectionVisual
	m_handles.clear();                // (called at the end here) never iterates freed items.
	m_guideItems.clear();             // R3: same reason for the guide lines.
	m_terminalItems.clear();          // C: terminal-handle dots were scene items too -- drop the freed pointers.

	// The M2/M3 measurement overlay is NOT a scene item (it survives clear()); make sure it reflects the
	// chrome toggle. Bands (rulers + badge) paint whether or not anything is selected; dimension chips show
	// only with a selection (updateDimOverlay handles that half).
	if (m_dimOverlay) m_dimOverlay->setVisible(m_showRulers);

	if (m_doc.isNull()) {
		m_needInitialFit = true;   // nothing fitted yet; the first real document must fit
		return;
	}

	// Fritzing's PCB view recolours each layer on display (top copper #fdde68, bottom #f9a435, silkscreen
	// black/grey) -- this is ItemBase::setUpImage's per-layer setColor, reproduced here as a pure PAINT
	// transform. It must NOT be written into the saved svg (the raw file stays the source of truth and a
	// lossless round-trip), so the resolved colour is handed to each self-paint item as a display override,
	// keyed off the layer group the element actually lives in -- not the view, because copper0 and copper1
	// share one document but must render in different colours. Breadboard/schematic/icon are left
	// un-recoloured (empty), exactly as the app leaves them with their authored colours.
	const bool recolorPcb = (viewID() == int(ViewLayer::PCBView));

	const QDomElement root = m_doc.documentElement();
	const QVector<PEItemPlan::Planned> planned = PEItemPlan::plan(root, m_visibleLayers);
	int added = 0;                          // counted for the diagnostic below; only read under the log guard
	Q_UNUSED(added);                        // the standalone tool compiles the guard out -> silence -Wunused
	for (const PEItemPlan::Planned & p : planned) {
		// Use the planned element HANDLE directly -- do NOT re-resolve by id. Synthetic (id-less) units all
		// share one synthetic id per tag, so findById would collapse a run of id-less siblings (e.g. the
		// schematic resistor's 9 id-less body <line>s) onto the first one and render all but one blank.
		QDomElement el = p.el;
		if (el.isNull()) continue;
		// Make geometry absolute + transform-free so the self-paint item renders at identity. Non-destructive
		// to the *logical* geometry: this is the established load-time bake (idempotent across re-renders).
		PETransform::flatten(el);
		auto * item = new PESelfPaintItem();
		item->setElement(el);
		++added;
		if (recolorPcb) {
			const QString layer = enclosingLayerId(el, m_visibleLayers);
			if (layer == QLatin1String("copper1"))       item->setDisplayColor(QStringLiteral("#fdde68"));
			else if (layer == QLatin1String("copper0"))  item->setDisplayColor(QStringLiteral("#f9a435"));
			else if (layer == QLatin1String("silkscreen")) item->setDisplayColor(QStringLiteral("#000000"));
			else if (layer == QLatin1String("silkscreen0")) item->setDisplayColor(QStringLiteral("#444444"));
		}
		if (p.editable) {
			item->setData(0, p.id);   // id carried on the item for hit-testing/move
			item->setEditable(true);
		}
		m_scene->addItem(item);
	}
#ifndef PE_NO_DEBUGDIALOG
	// Answer "view X is blank" from the log alone: the label this editor was given, the view id it resolved,
	// the layer set it filtered by, and how many units actually landed. Empty visibleLayers + viewID=-1 is a
	// view-name mapping failure; planned>0 but added==0 is a findById-resolve failure. Both were silent
	// blank-view causes. The standalone tool defines PE_NO_DEBUGDIALOG and stays silent.
	DebugDialog::debug(QString("PE rebuildScene: label=%1 viewID=%2 visibleLayers=[%3] planned=%4 added=%5")
	                   .arg(m_label).arg(viewID()).arg(m_visibleLayers.join(","))
	                   .arg(planned.size()).arg(added));
#endif

	m_scene->setSceneRect(m_scene->itemsBoundingRect().adjusted(-8, -8, 8, 8));
	// Re-fit ONLY when we have never fitted. Refitting on every rebuild was a real bug in two ways: it
	// reset the zoom to fit on every single edit (so creating a shape, or moving one, threw the view back
	// to fit -- and undo of a create, which rebuilds, un-did the user's zoom too), and it made the editor
	// unusable at any zoom other than fit, which is the whole point of R4.
	//
	// An explicit fitToWindow() (tab switch, View menu, Ctrl+0) still refits; a mere edit never does.
	if (m_needInitialFit && m_view->viewport()->width() > 1 && m_view->viewport()->height() > 1) {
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

// M1: the kind gate for the numeric W/H fields. Mirrors the resize-grip rule exactly -- the shell must not
// offer a box width the canvas cannot resize, so a circle/text/path report "not resizable" and their W/H
// fields grey out (they still move via X/Y).
bool PESvgEditor::selectionResizable() const
{
	if (m_selectedId.isEmpty()) return false;
	const QDomElement el = selectedElement();
	return !el.isNull() && PEPrimGeom::isResizable(el);
}

// M1: position (and optionally size) the selected element to an exact box. Composed entirely from the two
// proven primitives the drag paths already use -- moveBy for the translate, resizeTo for the size -- so a
// typed value goes through the SAME code a grip drag does, and a Move/Resize UndoEntry replays it identically
// on undo. It is deliberately NOT a raw attribute write: the whole point of the raw-source-of-truth editor is
// that the DOM stays the single model, and routing through moveBy/resizeTo keeps every kind's coordinate
// convention correct (line endpoints, circle cx/cy, polygon point list, path d, text x/y) for free.
bool PESvgEditor::setSelectedBox(const QRectF & box, bool resize)
{
	if (m_selectedId.isEmpty()) return false;
	const QDomElement live = selectedElement();
	if (live.isNull()) return false;
	if (!box.isValid()) return false;              // a negative/NaN size is never an honest edit

	QDomElement writable = PEPrimGeom::findById(m_doc.documentElement(), m_selectedId);
	if (writable.isNull()) return false;

	const QRectF cur = PEPrimGeom::localBounds(writable);
	if (cur.isNull()) return false;

	bool changed = false;

	// 1) Position. Move by the difference of the desired and current top-left. A zero delta is not an edit,
	//    so a size-only change (or a no-op retype) pushes no Move entry.
	const QPointF delta = box.topLeft() - cur.topLeft();
	if (qAbs(delta.x()) > 1e-9 || qAbs(delta.y()) > 1e-9) {
		if (PEPrimGeom::moveBy(writable, delta)) {
			UndoEntry e; e.kind = UndoEntry::Kind::Move; e.id = m_selectedId; e.delta = delta;
			pushUndo(e);
			changed = true;
		}
	}

	// 2) Size. Only for a box-resizable kind, and only when the requested size actually differs. A move-only
	//    kind (circle/text/path) is intentionally NOT distorted -- it just keeps its authored size at the new
	//    position, which is why the shell greys W/H for those. Re-read the box after the move so resizeTo's
	//    `from` is the moved geometry.
	if (resize) {
		const QRectF after = PEPrimGeom::localBounds(writable);
		const bool sizeDiffers = !qFuzzyCompare(after.width(), box.width())
		                      || !qFuzzyCompare(after.height(), box.height());
		if (sizeDiffers && PEPrimGeom::isResizable(writable)) {
			if (PEPrimGeom::resizeTo(writable, after, box)) {
				UndoEntry e; e.kind = UndoEntry::Kind::Resize; e.id = m_selectedId; e.from = after; e.to = box;
				pushUndo(e);
				changed = true;
			}
		}
	}

	if (!changed) return false;                    // no-op: nothing written, no rebuild, no dirty
	rebuildScene();
	emit selectionResized();
	return true;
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
	// User-requested: the selection marquee is a THICK SOLID BLACK outline (was a thin dashed cyan line,
	// which read as a faint "blue tracking box"). Cosmetic so its weight stays constant at any zoom.
	QPen pen(QColor(0x00, 0x00, 0x00));
	pen.setWidthF(kSelectionPenPx);
	pen.setStyle(Qt::SolidLine);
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

	// Terminal handles are scene chrome like the grips, and rebuildScene()/a zoom delete the scene's items,
	// so re-assert them whenever the chrome is refreshed (no-op unless terminal editing is on).
	drawTerminalHandles();

	// M2: keep the on-canvas W/H + origin overlay glued to the current selection (this runs on every
	// select/move/resize commit and on a rebuild, so the labels track the selection through editing).
	updateDimOverlay();
}

void PESvgEditor::setConnectors(const QStringList & connectorIds)
{
	m_connectorIds = connectorIds;
	drawTerminalHandles();   // reflect the new connector set immediately if editing is already on
}

void PESvgEditor::setTerminalEditing(bool on)
{
	if (m_terminalEditing == on) return;
	m_terminalEditing = on;
	if (!on) {
		for (QGraphicsEllipseItem * it : m_terminalItems) {
			if (it->scene()) it->scene()->removeItem(it);
			delete it;
		}
		m_terminalItems.clear();
		return;
	}
	drawTerminalHandles();
}

bool PESvgEditor::terminalHandlePos(const QString & cid, QPointF * pos) const
{
	const QString termId = PETerminal::terminalIdForConnector(cid);
	QPointF p;
	if (PETerminal::terminalCenter(m_doc, termId, &p)) {   // explicit terminal already placed
		if (pos) *pos = p;
		return true;
	}
	// No terminal yet: seed the handle at the connector's svg pad centre (the id the FZP references as
	// svgId="connectorNpin"), so dragging starts from where the connector visually is rather than (0,0).
	const QDomElement pin = PEPrimGeom::findById(m_doc.documentElement(), cid + QStringLiteral("pin"));
	if (!pin.isNull()) {
		const QRectF b = PEPrimGeom::localBounds(pin);
		if (!b.isNull() && (b.width() > 0 || b.height() > 0)) {
			if (pos) *pos = QPointF(b.x() + b.width() / 2.0, b.y() + b.height() / 2.0);
			return true;
		}
	}
	return false;
}

QString PESvgEditor::hitTerminalHandle(const QPointF & scenePoint) const
{
	if (!m_terminalEditing) return QString();
	const qreal s = (m_view && m_view->transform().m11() != 0.0) ? m_view->transform().m11() : 1.0;
	const qreal tol = kGripPx / s;
	for (const QString & cid : m_connectorIds) {
		QPointF p;
		if (!terminalHandlePos(cid, &p)) continue;
		if (QLineF(p, scenePoint).length() <= tol) return cid;
	}
	return QString();
}

void PESvgEditor::drawTerminalHandles()
{
	for (QGraphicsEllipseItem * it : m_terminalItems) {
		if (it->scene()) it->scene()->removeItem(it);
		delete it;
	}
	m_terminalItems.clear();
	if (!m_terminalEditing || !m_scene) return;

	const qreal s = (m_view && m_view->transform().m11() != 0.0) ? m_view->transform().m11() : 1.0;
	const qreal half = (kGripPx / s);
	QPen pen(QColor(0xd0, 0x30, 0x30));
	pen.setWidth(0);
	pen.setCosmetic(true);
	for (const QString & cid : m_connectorIds) {
		QPointF p;
		if (!terminalHandlePos(cid, &p)) continue;
		auto * dot = new QGraphicsEllipseItem(QRectF(p.x() - half, p.y() - half, half * 2, half * 2));
		dot->setPen(pen);
		dot->setBrush(QColor(0xd0, 0x30, 0x30));
		dot->setZValue(1002);   // above the marquee/grips so a handle is always grabbable
		m_scene->addItem(dot);
		m_terminalItems.append(dot);
	}
}

void PESvgEditor::fitToWindow()
{
	if (m_scene->sceneRect().isEmpty()) return;
	m_view->fitInView(m_scene->sceneRect(), Qt::KeepAspectRatio);
	m_needInitialFit = false;
	// Record the scale fitInView just chose so zoom() reports the truth and so "back to fit" can be
	// offered again after the user zooms away. fitInView picks the scale itself, so it has to be read
	// back rather than assumed -- and a viewport that has not been laid out yet reports an identity
	// transform, which must not be stored as though it were a real fit.
	const qreal fitted = m_view->transform().m11();
	if (fitted > 0.0 && std::isfinite(fitted)) m_zoom = fitted;
	// The one place the "still at fit" fact is established, so the flag is a recorded fact rather than a
	// guess: setZoom() is the only thing that changes the scale otherwise, and it clears the flag.
	// Re-fitting after the user has zoomed away therefore re-enters the fitted state correctly, which is
	// what makes "Fit to Window" a meaningful menu item rather than a toggle of an unknown.
	m_fitState = 1;
	// A fit consumes the deferred first-fit intent: without this, a later show or resize of an already
	// fitted editor would fit again and silently throw the user's zoom away.
	m_needInitialFit = false;
}

// The deferred-fit entry the view's showEvent/resizeEvent call. fitInView is a no-op while the viewport
// is 0x0 (which is the case at setDocument time -- the window is built, then shown). This runs once the
// view is actually mapped/sized so the first real fit finally lands and zoom() shows a sane scale, not the
// 1e-5 default that made the titlebar read "zoom: 0%" and the art sit off-screen ("half the SVG").
void PESvgEditor::fitToWindowIfPending()
{
	if (m_needInitialFit) fitToWindow();
}


// ---- R5: create / delete tools ----------------------------------------------------

QStringList PESvgEditor::creatableKinds()
{
	// The kinds the self-paint renderer can actually draw AND that PEPrimGeom can measure, so a created
	// shape is immediately selectable, movable and resizable. <path> and <text> are deliberately left out
	// for now: a path's anchors only decode once it has real segment data (creating an empty one gives an
	// element that is planned as non-editable and shows a blank), and <text> has no localBounds at all, so
	// it could not be moved or resized. Offering tools that create uneditable art would be worse than not
	// offering them, so the list is exactly what works.
	// The kinds the self-paint renderer can draw AND that PEPrimGeom can now measure, move, and (for a
	// path) node-edit, so a created shape is immediately selectable, movable and undoable. <path> is now
	// first-class: a created rectangle-outline has decodable anchors, so it is selectable, movable
	// (moveBy), node-editable (editPathAnchor) and its bounds decode. <text> is movable (its x/y),
	// selectable (its font-metric box) and renders (paintText); it is intentionally NOT box-resizable (a
	// label is re-typed, not stretched), so it shows no resize grips -- see PEPrimGeom::isResizable.
	return { QStringLiteral("rect"), QStringLiteral("circle"), QStringLiteral("ellipse"),
	         QStringLiteral("line"), QStringLiteral("polyline"), QStringLiteral("polygon"),
	         QStringLiteral("path"), QStringLiteral("text") };
}

// The layer group ids a new graphic can be routed to in THIS view, in tree order, for the create menu.
// Empty when the structure is unrecognised (the shell then just offers the default). Copper layers are
// what make "make this a via/hole" possible: a via is a copper pad, so exposing the copper groups here is
// the difference between a shape that always lands on silkscreen and one that can be placed on a named
// copper layer.
QStringList PESvgEditor::availableLayers() const
{
	if (m_doc.isNull()) return {};
	PEViewLayerMap map;
	map.inspect(m_doc.documentElement());
	const QList<QString> ids = map.layerIdsFor(ViewLayer::ViewID(viewID()));
	return QStringList(ids.begin(), ids.end());
}

// Read a presentation property for an element the way the renderer does: real attribute, else lifted from
// the CSS style= attribute, walking ancestors. Mirrors PESelfPaintItem's styleOf so the thickness spinbox
// shows the same value that is actually painted.
static QString styleAttrOrInherited(const QDomElement & el, const QString & prop)
{
	for (QDomElement e = el; !e.isNull(); e = e.parentNode().toElement()) {
		const QString v = e.attribute(prop);
		if (!v.isEmpty()) return v;
		const QString style = e.attribute(QStringLiteral("style"));
		if (style.isEmpty()) continue;
		const QRegularExpression re(QStringLiteral("(^|[;\\s])%1\\s*:\\s*([^;]*)").arg(QRegularExpression::escape(prop)));
		const QRegularExpressionMatch m = re.match(style);
		if (m.hasMatch() && !m.captured(2).trimmed().isEmpty()) return m.captured(2).trimmed();
	}
	return QString();
}

// Stroke width is an independent presentation attribute, so reading and writing it does not need the
// geometry layer -- set it directly and record an undo entry that stores the from/to numbers (no replay
// through PEPrimGeom). The element keeps its authored fill/stroke colour; only the thickness changes.
double PESvgEditor::selectedStrokeWidth() const
{
	const QDomElement el = selectedElement();
	if (el.isNull()) return 0.0;
	return styleAttrOrInherited(el, QStringLiteral("stroke-width")).toDouble();
}

bool PESvgEditor::setSelectedStrokeWidth(double width)
{
	const QDomElement live = selectedElement();
	if (live.isNull()) return false;
	if (width < 0.0) width = 0.0;

	QDomElement writable = PEPrimGeom::findById(m_doc.documentElement(), m_selectedId);
	if (writable.isNull()) return false;

	const double from = styleAttrOrInherited(writable, QStringLiteral("stroke-width")).toDouble();
	if (qFuzzyCompare(from, width)) return true;   // no-op: don't push an empty undo step

	writable.setAttribute(QStringLiteral("stroke-width"), QString::number(width));

	UndoEntry e; e.kind = UndoEntry::Kind::Stroke; e.id = m_selectedId;
	e.strokeFrom = from; e.strokeTo = width;
	pushUndo(e);
	rebuildScene();
	return true;
}

// Text/label editing. A <text>'s content lives in its child text node; font-size / font-family are
// presentation attributes the renderer (paintText) and the geometry (localBounds) both read. All three go
// through the ONE generic "Property" undo entry: it stores the raw before/after strings, so undo/redo set
// the text node (content) or the attribute (font) back exactly, with no type-specific replay -- the same
// discipline that made the Stroke entry robust. Writes go to the writable findById handle, not the preview
// copy, so the DOM stays the single source of truth.
static const QString kTextContentProp = kUndoTextContent;   // same sentinel the undo/redo replay matches on

QString PESvgEditor::selectedKind() const
{
	const QDomElement el = selectedElement();
	return el.isNull() ? QString() : el.tagName().toLower();
}

QString PESvgEditor::selectedText() const
{
	const QDomElement el = selectedElement();
	if (el.isNull()) return QString();
	return el.text();
}

double PESvgEditor::selectedFontSize() const
{
	const QDomElement el = selectedElement();
	if (el.isNull()) return 0.0;
	return styleAttrOrInherited(el, QStringLiteral("font-size")).toDouble();
}

QString PESvgEditor::selectedFontFamily() const
{
	const QDomElement el = selectedElement();
	if (el.isNull()) return QString();
	return styleAttrOrInherited(el, QStringLiteral("font-family"));
}

QString PESvgEditor::selectedTextColor() const
{
	const QDomElement el = selectedElement();
	if (el.isNull()) return QString();
	return styleAttrOrInherited(el, QStringLiteral("fill"));
}

bool PESvgEditor::setTextColor(const QString & color)
{
	QDomElement writable = PEPrimGeom::findById(m_doc.documentElement(), m_selectedId);
	if (writable.isNull()) return false;
	if (color.isEmpty()) return false;
	const QString from = writable.attribute(QStringLiteral("fill"));
	if (from == color) return true;                        // no-op
	UndoEntry e; e.kind = UndoEntry::Kind::Property; e.id = m_selectedId;
	e.attrName = QStringLiteral("fill"); e.attrFrom = from; e.attrTo = color;
	writable.setAttribute(QStringLiteral("fill"), color);
	pushUndo(e);
	rebuildScene();
	return true;
}

bool PESvgEditor::setSelectedText(const QString & text)
{
	QDomElement writable = PEPrimGeom::findById(m_doc.documentElement(), m_selectedId);
	if (writable.isNull()) return false;
	const QString from = writable.text();
	if (from == text) return true;                       // no-op: don't push an empty undo step
	UndoEntry e; e.kind = UndoEntry::Kind::Property; e.id = m_selectedId;
	e.attrName = kTextContentProp; e.attrFrom = from; e.attrTo = text;
	for (QDomNode n = writable.firstChild(); !n.isNull(); n = writable.firstChild()) writable.removeChild(n);
	if (!text.isEmpty()) writable.appendChild(m_doc.createTextNode(text));
	pushUndo(e);
	rebuildScene();
	return true;
}

bool PESvgEditor::setSelectedFontSize(double pt)
{
	QDomElement writable = PEPrimGeom::findById(m_doc.documentElement(), m_selectedId);
	if (writable.isNull()) return false;
	if (pt <= 0.0) return false;
	const QString from = writable.attribute(QStringLiteral("font-size"));
	const QString to = QString::number(pt);
	if (from == to) return true;                         // no-op
	UndoEntry e; e.kind = UndoEntry::Kind::Property; e.id = m_selectedId;
	e.attrName = QStringLiteral("font-size"); e.attrFrom = from; e.attrTo = to;
	writable.setAttribute(QStringLiteral("font-size"), to);
	pushUndo(e);
	rebuildScene();
	return true;
}

bool PESvgEditor::setSelectedFontFamily(const QString & family)
{
	QDomElement writable = PEPrimGeom::findById(m_doc.documentElement(), m_selectedId);
	if (writable.isNull()) return false;
	const QString from = writable.attribute(QStringLiteral("font-family"));
	if (from == family) return true;                     // no-op
	UndoEntry e; e.kind = UndoEntry::Kind::Property; e.id = m_selectedId;
	e.attrName = QStringLiteral("font-family"); e.attrFrom = from; e.attrTo = family;
	writable.setAttribute(QStringLiteral("font-family"), family);
	pushUndo(e);
	rebuildScene();
	return true;
}

// A free sibling name for currentPath, used as the Save-As / Save-as-new default. Strips any trailing
// "-NN" run already on the base (so re-saving an existing variant advances it rather than stacking
// "-01-01"), then appends the smallest -NN whose file does not exist. Pure and static: the whole point is
// that de-collision is unit-testable without spawning a file dialog.
QString PESvgEditor::uniquePartFile(const QString & currentPath)
{
	QFileInfo fi(currentPath);
	const QString dir    = fi.absolutePath();
	const QString suffix = fi.suffix();
	QString base = fi.completeBaseName();
	if (base.isEmpty()) base = QStringLiteral("part");
	// Strip one trailing "-NN" run (repeatedly, so a deeply-stacked name collapses to its stem).
	static const QRegularExpression trailingRun(QStringLiteral("-\\d+$"));
	QRegularExpressionMatch m;
	while ((m = trailingRun.match(base)).hasMatch()) base.chop(m.captured(0).size());

	const QString dot = suffix.isEmpty() ? QString() : QLatin1Char('.') + suffix;
	for (int n = 1; n < 100000; ++n) {
		const QString cand = QStringLiteral("%1-%2%3").arg(base).arg(n, 2, 10, QLatin1Char('0')).arg(dot);
		const QString full = dir.isEmpty() ? cand : dir + QLatin1Char('/') + cand;
		if (!QFileInfo::exists(full)) return full;
	}
	return currentPath;
}

bool PESvgEditor::confirmClose(QWidget * parent)
{
	if (!m_dirty) return true;
	auto ret = QMessageBox::question(parent, QObject::tr("Unsaved changes"),
	                                 QObject::tr("You have unsaved changes. Save before closing?"),
	                                 QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel,
	                                 QMessageBox::Save);
	if (ret == QMessageBox::Cancel) return false;
	if (ret == QMessageBox::Save) {
		if (!saveToPath()) {                             // no current path -> offer Save As
			const QString start = m_filepath.isEmpty() ? QDir::homePath() : QFileInfo(m_filepath).absolutePath();
			const QString path = QFileDialog::getSaveFileName(parent, QObject::tr("Save As"), start,
			                                                  QObject::tr("SVG images (*.svg);;All files (*)"));
			if (path.isEmpty() || !saveToPath(path)) return false;   // cancelled/failed -> stay open
		}
	}
	return true;
}

int PESvgEditor::viewID() const
{
	// Resolve the editor's own view from the svg label the shell passed to setDocument(). The shell hands
	// us ViewLayer::viewIDXmlName(id) ("pcbView"/"breadboardView"/...), so reverse exactly that here rather
	// than calling ViewLayer::idFromXmlName(): that walks a static table that ViewLayer populates lazily
	// via its init routines, so in a parts-editor launch path that has not run that init it returns
	// UnknownView even for a real "pcbView" label -- which silently disables the PCB layer routing (the
	// create-parent map comes up empty and every explicit copper target is refused). The PE must not
	// depend on the main window's initialization order, so the four view names are mapped locally; they are
	// stable fzp tags, and this mirrors ViewLayer's own table rather than reaching into its state.
	static const QHash<QString, ViewLayer::ViewID> kViewByXmlName = {
		{ QStringLiteral("pcbView"),         ViewLayer::PCBView },
		{ QStringLiteral("breadboardView"),  ViewLayer::BreadboardView },
		{ QStringLiteral("schematicView"),   ViewLayer::SchematicView },
		{ QStringLiteral("iconView"),        ViewLayer::IconView },
	};
	return int(kViewByXmlName.value(m_label, ViewLayer::UnknownView));
}

// The group a new graphic belongs in. Routed through PEViewLayerMap so the shape lands inside the part's
// layer group: PEItemPlan filters top-level groups by the view's declared layers, so art appended at the
// <svg> root is invisible in the editor AND lands outside the layer structure in the saved file. The
// pre-existing comment on the old addPrimitive() recorded exactly that corruption.
static QDomElement createParentFor(PESvgEditor * editor, const QDomElement & root,
                                   const QString & targetLayer)
{
	PEViewLayerMap map;
	map.inspect(root);
	const ViewLayer::ViewID viewID = ViewLayer::ViewID(editor->viewID());

	// An explicit layer target wins, but only if a group with that id actually exists in this view.
	// Resolving an unknown name to *something* would silently misplace the shape (e.g. a via landing on
	// silkscreen), so return null and let createGraphic refuse. layerIdsFor already lists the copper groups
	// for a PCB view, so a copper target needs no special case beyond matching its id.
	if (!targetLayer.isEmpty()) {
		if (!map.layerIdsFor(viewID).contains(targetLayer)) return QDomElement();
		QDomElement exact;
		std::function<void(const QDomElement &)> find = [&](const QDomElement & e) {
			for (QDomElement g = e.firstChildElement(QStringLiteral("g")); !g.isNull();
			     g = g.nextSiblingElement(QStringLiteral("g"))) {
				if (g.attribute(QStringLiteral("id")) == targetLayer) { exact = g; return; }
				find(g);
				if (!exact.isNull()) return;
			}
		};
		find(root);
		return exact;   // null (=> refused) if the named group vanished
	}

	QDomElement parent = map.resolveParent(root, viewID);
	if (parent.isNull() && map.resolveParent(root, ViewLayer::UnknownView).isNull()) {
		// Unknown layer structure and no copper pair: fall back to the single top-level group the vast
		// majority of view svgs have (e.g. <g id="schematic">), which is still inside the part rather
		// than beside it.
		for (QDomElement c = root.firstChildElement(); !c.isNull(); c = c.nextSiblingElement()) {
			if (PEPrimGeom::kindFor(c) == PEPrimGeom::Kind::Group) return c;
		}
	}
	return parent;
}

QDomElement PESvgEditor::terminalLayerGroup() const
{
	// A terminal rect must live in the view's own layer group so the self-paint planner plans it and the
	// main app resolves terminalId within the right <g>. Reuse createGraphic's router with no explicit
	// target so the terminal lands exactly where a new graphic for this view lands.
	QDomElement root = m_doc.documentElement();
	if (root.isNull()) return QDomElement();
	return createParentFor(const_cast<PESvgEditor *>(this), root, QString());
}

// Position `i` among the element children of `parent` (insertBefore semantics take an element anchor).
static int elementChildIndex(const QDomElement & parent, const QDomElement & child)
{
	int i = 0;
	for (QDomElement c = parent.firstChildElement(); !c.isNull(); c = c.nextSiblingElement()) {
		if (c == child) return i;
		++i;
	}
	return -1;
}

static void insertElementAt(QDomElement parent, QDomElement el, int index)
{
	if (index < 0) { parent.appendChild(el); return; }
	int i = 0;
	for (QDomElement c = parent.firstChildElement(); !c.isNull(); c = c.nextSiblingElement(), ++i) {
		if (i == index) { parent.insertBefore(el, c); return; }
	}
	parent.appendChild(el);
}

QRectF PESvgEditor::defaultCreateBox() const
{
	QRectF base = m_scene->sceneRect();
	if (base.isEmpty()) base = QRectF(0, 0, 100, 100);

	// A tenth of the part's shorter side, so a new shape is visible on a 10-unit schematic and a
	// 475-unit pcb alike instead of being invisible on one or filling the other.
	const qreal side = qMax(1.0, qMin(base.width(), base.height()) / 10.0);
	QRectF box(base.center().x() - side / 2.0, base.center().y() - side / 2.0, side, side);

	// Land it on the grid when one is on, so a created shape aligns with the lattice like a moved one.
	if (m_gridPx > 0.0 && std::isfinite(m_gridPx)) {
		const qreal nx = std::round(box.left() / m_gridPx) * m_gridPx;
		const qreal ny = std::round(box.top() / m_gridPx) * m_gridPx;
		box.moveTo(nx, ny);
	}
	return box;
}

QString PESvgEditor::createGraphic(const QString & kind, const QRectF & boxPx, const QString & targetLayer)
{
	if (m_doc.isNull()) return QString();
	const QDomElement root = m_doc.documentElement();
	if (root.isNull()) return QString();
	if (!creatableKinds().contains(kind)) return QString();

	// Deliberately NOT const: QDomNode::appendChild is a non-const member, and this is the node we
	// mutate. QDomElement's const-ness is a value-type convenience, not a promise about the document.
	QDomElement parent = createParentFor(this, root, targetLayer);
	if (parent.isNull()) return QString();   // nowhere sane to put it; refuse rather than corrupt

	QRectF b = boxPx;
	if (b.isEmpty()) b = defaultCreateBox();

	QDomElement el = m_doc.createElement(kind);

	// Author it in the part's own units and give it a visible stroke: a shape with no paint would be
	// created invisibly, and "I pressed Rectangle and nothing happened" is the exact complaint this
	// slice exists to close. Colour is intentionally a plain default, not a per-layer recolour -- the
	// raw file is the source of truth and the library already authors layer colours.
	const qreal w = b.width(), h = b.height();
	if (kind == QLatin1String("rect")) {
		el.setAttribute(QStringLiteral("x"), b.left());
		el.setAttribute(QStringLiteral("y"), b.top());
		el.setAttribute(QStringLiteral("width"), w);
		el.setAttribute(QStringLiteral("height"), h);
		el.setAttribute(QStringLiteral("fill"), QStringLiteral("none"));
		el.setAttribute(QStringLiteral("stroke"), QStringLiteral("#000000"));
		el.setAttribute(QStringLiteral("stroke-width"), QStringLiteral("0.1"));
	}
	else if (kind == QLatin1String("circle")) {
		el.setAttribute(QStringLiteral("cx"), b.center().x());
		el.setAttribute(QStringLiteral("cy"), b.center().y());
		el.setAttribute(QStringLiteral("r"), qMax(w, h) / 2.0);
		el.setAttribute(QStringLiteral("fill"), QStringLiteral("none"));
		el.setAttribute(QStringLiteral("stroke"), QStringLiteral("#000000"));
		el.setAttribute(QStringLiteral("stroke-width"), QStringLiteral("0.1"));
	}
	else if (kind == QLatin1String("ellipse")) {
		el.setAttribute(QStringLiteral("cx"), b.center().x());
		el.setAttribute(QStringLiteral("cy"), b.center().y());
		el.setAttribute(QStringLiteral("rx"), w / 2.0);
		el.setAttribute(QStringLiteral("ry"), h / 2.0);
		el.setAttribute(QStringLiteral("fill"), QStringLiteral("none"));
		el.setAttribute(QStringLiteral("stroke"), QStringLiteral("#000000"));
		el.setAttribute(QStringLiteral("stroke-width"), QStringLiteral("0.1"));
	}
	else if (kind == QLatin1String("line")) {
		el.setAttribute(QStringLiteral("x1"), b.left());
		el.setAttribute(QStringLiteral("y1"), b.top());
		el.setAttribute(QStringLiteral("x2"), b.right());
		el.setAttribute(QStringLiteral("y2"), b.bottom());
		el.setAttribute(QStringLiteral("stroke"), QStringLiteral("#000000"));
		el.setAttribute(QStringLiteral("stroke-width"), QStringLiteral("0.1"));
	}
	else if (kind == QLatin1String("polyline") || kind == QLatin1String("polygon")) {
		// A box-shaped point list, so the created element has real, resizable geometry rather than the
		// single degenerate point an empty points="" would give (which renders as nothing).
		const QString pts = QStringLiteral("%1,%2 %3,%4 %5,%6 %7,%8")
		                        .arg(b.left()).arg(b.top())
		                        .arg(b.right()).arg(b.top())
		                        .arg(b.right()).arg(b.bottom())
		                        .arg(b.left()).arg(b.bottom());
		el.setAttribute(QStringLiteral("points"), pts);
		el.setAttribute(QStringLiteral("fill"), QStringLiteral("none"));
		el.setAttribute(QStringLiteral("stroke"), QStringLiteral("#000000"));
		el.setAttribute(QStringLiteral("stroke-width"), QStringLiteral("0.1"));
	}
	else if (kind == QLatin1String("path")) {
		// A closed rectangle outline as absolute coords, in the library's canonical no-space form
		// ("M x,yL x,yL x,yL x,yZ") -- the same tokenization the shipped PCB svgs and the RJ45 golden use.
		// Absolute so moveBy (which shifts only absolute pairs) translates it cleanly, and every anchor
		// decodes, so the created path is immediately selectable, movable and node-editable -- the whole
		// point of making <path> first-class rather than leaving it create blank uneditable art.
		const QString d = QStringLiteral("M%1,%2L%3,%2L%3,%4L%1,%4Z")
		                      .arg(b.left()).arg(b.top()).arg(b.right()).arg(b.bottom());
		el.setAttribute(QStringLiteral("d"), d);
		el.setAttribute(QStringLiteral("fill"), QStringLiteral("none"));
		el.setAttribute(QStringLiteral("stroke"), QStringLiteral("#000000"));
		// A stroke that is clearly visible at part-view scale (a path is a thin authorable feature, so it
		// gets a hairier width than the 0.1 a rect gets): 2% of the box's shorter side, floored so a tiny
		// created path still shows. Sub-pixel is what made a correct path read as "renders blank" in tests.
		el.setAttribute(QStringLiteral("stroke-width"),
		                QString::number(qMax(0.25, qMin(b.width(), b.height()) * 0.02)));
	}
	else if (kind == QLatin1String("text")) {
		// x/y is the baseline. Author a visible default size and a placeholder so the created label is
		// immediately visible, selectable (its font-metric box) and movable; the content lives in a child
		// text node (el.text() reads it back), not an attribute.
		el.setAttribute(QStringLiteral("x"), b.left());
		el.setAttribute(QStringLiteral("y"), b.bottom());
		el.setAttribute(QStringLiteral("font-size"), QStringLiteral("0.8"));
		el.setAttribute(QStringLiteral("fill"), QStringLiteral("#000000"));
		el.appendChild(m_doc.createTextNode(QStringLiteral("text")));
	}
	else {
		return QString();
	}

	// A unique id, because PEItemPlan only emits an element as an editable item when it has one: an
	// id-less shape would be painted but unselectable, i.e. unmovable and undeletable through the UI.
	int n = 1;
	QString id;
	do {
		id = QStringLiteral("graphic_%1_%2").arg(kind).arg(n++);
	} while (!PEPrimGeom::findById(root, id).isNull());
	el.setAttribute(QStringLiteral("id"), id);

	parent.appendChild(el);
	const QDomElement inserted = el;   // appendChild reparents in place; `el` IS the live node

	UndoEntry e;
	e.kind = UndoEntry::Kind::Create;
	e.id = id;
	e.element = inserted;
	e.parent = parent;
	e.parentIndex = elementChildIndex(parent, inserted);
	pushUndo(e);

	m_selectedId = id;
	rebuildScene();
	updateSelectionVisual();
	return id;
}

bool PESvgEditor::deleteGraphic(const QString & id)
{
	if (id.isEmpty() || m_doc.isNull()) return false;
	const QDomElement root = m_doc.documentElement();
	QDomElement el = PEPrimGeom::findById(root, id);
	if (el.isNull()) return false;

	// Refuse to delete a top-level layer group: that would silently remove every graphic on the layer,
	// which is not what "delete the selected shape" means and is not recoverable by save.
	//
	// Tested by identity of the node inside the document, not by comparing a QDomNode wrapper with a
	// QDomElement one: QDomElement inherits QDomNode's operator==, and comparing across the two types
	// does not express "this element is a direct child of <svg>", so a comparison like that reads false
	// for every element and the guard silently never fires. Walking the root's own children is exact.
	if (el.hasAttribute(QStringLiteral("id"))) {
		for (QDomElement c = root.firstChildElement(); !c.isNull(); c = c.nextSiblingElement()) {
			if (c == el) return false;      // a direct child of <svg> == a layer group
		}
	} else {
		return false;                        // an id-less group is not a selectable shape either
	}

	// Record the clone and its slot BEFORE removing, so undo can put it back exactly where it was --
	// layer order is significant in these files (copper before silkscreen), so "append at the end" would
	// not be a faithful undo.
	UndoEntry e;
	e.kind = UndoEntry::Kind::Delete;
	e.id = id;
	e.element = el.cloneNode().toElement();
	e.parent = el.parentNode().toElement();
	e.parentIndex = elementChildIndex(el.parentNode().toElement(), el);

	QDomNode parent = el.parentNode();
	parent.removeChild(el);

	pushUndo(e);
	if (m_selectedId == id) m_selectedId.clear();
	rebuildScene();
	return true;
}

QString PESvgEditor::moveSelectedToLayer(const QString & targetLayer)
{
	if (m_doc.isNull() || targetLayer.isEmpty() || m_selectedId.isEmpty()) return QString();
	const QDomElement root = m_doc.documentElement();
	if (root.isNull()) return QString();
	QDomElement el = PEPrimGeom::findById(root, m_selectedId);
	if (el.isNull()) return QString();

	// Refuse, exactly as deleteGraphic does, to relocate anything that is not an editable graphic: an
	// id-less element is unselectable art, and a direct child of <svg> IS a layer group -- moving a layer
	// group into another layer would nest layers and reorder the part.
	if (!el.hasAttribute(QStringLiteral("id"))) return QString();
	for (QDomElement c = root.firstChildElement(); !c.isNull(); c = c.nextSiblingElement())
		if (c == el) return QString();

	// Resolve the target exactly as creation does: it must be a layer group that genuinely exists in THIS
	// view. Silently relocating to a mis-resolved group is the "a via landed on silkscreen" bug createGraphic
	// already refuses, so reuse createParentFor (which returns null for an unknown name in this view).
	const QDomElement toGroup = createParentFor(this, root, targetLayer);
	if (toGroup.isNull()) return QString();
	const QString toGroupId = toGroup.attribute(QStringLiteral("id"));

	QDomElement fromGroup = el.parentNode().toElement();
	// appendChild is a non-const QDomNode member, so operate on a freshly resolved (mutable) handle to the
	// target group rather than the const one createParentFor returns. Ids are unique by construction, so
	// findById(toGroupId) is the same live group.
	QDomElement mutableTo = PEPrimGeom::findById(root, toGroupId);
	if (mutableTo.isNull() || fromGroup == mutableTo) return QString();   // already there, or the group vanished

	// Record the exact FROM group + slot and TO group + slot BEFORE reparenting, so undo restores the
	// original position (layer order is significant: copper before silkscreen) and redo restores the move.
	UndoEntry e;
	e.kind = UndoEntry::Kind::MoveToLayer;
	e.id = m_selectedId;
	e.parent = fromGroup;
	e.parentIndex = elementChildIndex(fromGroup, el);
	e.toGroup = mutableTo;
	e.toIndex = -1;   // append at the end of the target layer (mirrors createGraphic's default slot)

	mutableTo.appendChild(el);   // reparent in place; the node keeps its identity + flattened geometry

	pushUndo(e);
	rebuildScene();
	updateSelectionVisual();
	return e.id;
}

// Recursively de-collide ids in a freshly-cloned subtree (owned by `doc`) against `root`: any id that
// already resolves in `root` gets `prefix` prepended. Ids are the selection key and the undo identity, so
// an inserted part MUST NOT reuse an existing id -- findById would resolve to the wrong node and selection
// / undo would corrupt the original. Non-id'd art is left verbatim (there is nothing to collide on).
static void decollideIds(QDomElement & el, const QDomElement & root, const QString & prefix)
{
	const QString id = el.attribute(QStringLiteral("id"));
	if (!id.isEmpty() && !PEPrimGeom::findById(root, id).isNull())
		el.setAttribute(QStringLiteral("id"), prefix + id);
	for (QDomElement c = el.firstChildElement(); !c.isNull(); c = c.nextSiblingElement())
		decollideIds(c, root, prefix);
}

QString PESvgEditor::insertGraphic(const QDomElement & source, const QString & targetLayer,
                                   const QString & idPrefix)
{
	if (m_doc.isNull() || source.isNull()) return QString();
	const QDomElement root = m_doc.documentElement();
	if (root.isNull()) return QString();
	const QString srcId = source.attribute(QStringLiteral("id"));

	// Refuse to insert a WHOLE LAYER GROUP: a source that is itself a top-level layer group of the host
	// (id-bearing <g> == a direct child of <svg>) must not be embedded -- nesting one layer group inside
	// another corrupts the layer structure the planner filters on (same spirit as the move/delete guards).
	// Note the id compared is the SOURCE's own id, not whatever the caller selected: duplicating a leaf
	// passes a leaf, whose id can never equal a layer id, so a duplicate is never wrongly refused here.
	if (PEPrimGeom::kindFor(source) == PEPrimGeom::Kind::Group && !srcId.isEmpty()) {
		for (QDomElement c = root.firstChildElement(); !c.isNull(); c = c.nextSiblingElement())
			if (c == source) return QString();          // the source IS a top-level layer group
	}

	// Route into the layer group exactly like a create: an unknown target is refused, never appended at
	// the <svg> root (which would sit outside the layer structure and be filtered out of the view).
	QDomElement parent = createParentFor(this, root, targetLayer);
	if (parent.isNull()) return QString();

	QDomElement clone = source.cloneNode().toElement();     // deep copy into this document's node model
	if (clone.isNull()) return QString();
	decollideIds(clone, root, idPrefix);

	const QString insertId = clone.attribute(QStringLiteral("id"));
	const QString selectId = !insertId.isEmpty() ? insertId : idPrefix + srcId;

	parent.appendChild(clone);                               // clone IS the live node once appended
	const QDomElement inserted = clone;

	UndoEntry e;
	e.kind = UndoEntry::Kind::Create;                        // undo removes by id; redo re-inserts the clone
	e.id = selectId;
	e.element = inserted;
	e.parent = parent;
	e.parentIndex = elementChildIndex(parent, inserted);
	pushUndo(e);

	m_selectedId = insertId;                                 // select it only when the root is id-bearing
	rebuildScene();
	updateSelectionVisual();
	return insertId;
}

QString PESvgEditor::duplicateSelected(const QPointF & offset)
{
	if (m_selectedId.isEmpty()) return QString();
	const QDomElement root = m_doc.documentElement();
	const QDomElement sel = PEPrimGeom::findById(root, m_selectedId);
	if (sel.isNull()) return QString();

	// Reuse insertGraphic so the copy gets the same guarantees as any insert: de-collided ids (so the copy
	// never shadows the original -- ids are the selection/undo identity), routed into the original's own
	// layer group (never the <svg> root), and one undoable Create. Passing the original's current parent id
	// keeps the duplicate on the same layer.
	const QString parentId = sel.parentNode().toElement().attribute(QStringLiteral("id"));
	const QString newId = insertGraphic(sel, parentId);
	if (newId.isEmpty()) return QString();

	// Nudge the copy so it isn't drawn exactly under the original (two identical shapes read as one).
	QDomElement copy = PEPrimGeom::findById(m_doc.documentElement(), newId);
	if (!copy.isNull()) PEPrimGeom::moveBy(copy, offset);
	m_selectedId = newId;                                  // select the copy so it can be tweaked immediately
	rebuildScene();
	updateSelectionVisual();
	return newId;
}

// ---- R4: zoom -------------------------------------------------------------------

// Apply `scale` keeping the scene point `pivot` pinned to the same viewport pixel.
//
// The pin has to be expressed in viewport coordinates before and after the transform change, because
// scale() multiplies the existing matrix about the origin and would otherwise slide the pivot away.
// Re-deriving the pivot from the *current* transform each time (rather than composing increments) also
// means the accumulated scale cannot drift from the matrix it is supposed to describe.
qreal PESvgEditor::setZoom(qreal scale, const QPointF & pivotScenePt)
{
	if (!std::isfinite(scale)) return m_zoom;
	const qreal want = qBound(kZoomMin, scale, kZoomMax);

	// A view with no layout yet has no meaningful viewport to pin against; remember the intent and let
	// the first resize apply it, rather than computing a transform about a 0x0 viewport.
	if (m_view == nullptr || m_view->viewport()->width() <= 1 || m_view->viewport()->height() <= 1) {
		m_zoom = want;
		return m_zoom;
	}

	const QPointF vp = m_view->mapFromScene(pivotScenePt);
	m_view->setTransform(QTransform().scale(want, want));
	m_view->centerOn(pivotScenePt);
	// centerOn put the pivot at the viewport centre; shift so it lands back where it was.
	m_view->translate(m_view->viewport()->width() / 2.0 - vp.x(),
	                  m_view->viewport()->height() / 2.0 - vp.y());

	m_zoom = want;
	m_fitState = -1;
	// The grid's on-screen density depends on the scale, so a zoom must repaint the background too.
	if (m_view != nullptr) m_view->viewport()->update();
	return m_zoom;
}

qreal PESvgEditor::zoomBy(qreal factor, const QPointF & pivotScenePt)
{
	if (!std::isfinite(factor) || factor <= 0.0) return m_zoom;
	return setZoom(m_zoom * factor, pivotScenePt);
}

qreal PESvgEditor::minZoom() { return kZoomMin; }
qreal PESvgEditor::maxZoom() { return kZoomMax; }

qreal PESvgEditor::viewTransformScale() const
{
	return m_view ? m_view->transform().m11() : 1.0;
}

QPointF PESvgEditor::viewMapFromScene(const QPointF & scenePt) const
{
	return m_view ? m_view->mapFromScene(scenePt) : QPointF(0, 0);
}

int PESvgEditor::viewportW() const { return m_view ? m_view->viewport()->width() : 0; }
int PESvgEditor::viewportH() const { return m_view ? m_view->viewport()->height() : 0; }
qreal PESvgEditor::sceneW() const { return m_scene ? m_scene->sceneRect().width() : 0.0; }
qreal PESvgEditor::sceneH() const { return m_scene ? m_scene->sceneRect().height() : 0.0; }

QPointF PESvgEditor::sceneCentreForZoom() const
{
	return m_scene ? m_scene->sceneRect().center() : QPointF(0, 0);
}

void PESvgEditor::zoomActualSize()
{
	// "Actual size" means real-world physical size, NOT scale 1.0. A part-svg user unit is 1/90 inch
	// (Fritzing's SVGDPI convention, and the basis PEUnits already uses for the R2 readout), so a scale of
	// 1.0 draws one user unit per device pixel -- on a ~90+ dpi monitor that is roughly 90x too small, so
	// an RJ45 that should fill the view came out a fraction of its real footprint. This is the bug reported
	// as "Actual Size drops to at least 4-6x smaller than it should be".
	//
	// Match the app's own View: MainWindow::actualSize() -> absoluteZoom(dpi*100.0/SVGDPI), where the
	// zoomable view treats scale 1.0 as 100%. The real-world scale is therefore physicalDpiX()/SVGDPI.
	// The svg's own width attribute is ignored on purpose -- the app is honest that it cannot measure the
	// monitor and calls this "only a guess"; inheriting the app's guess keeps the two views consistent.
	int dpi = physicalDpiX();
	if (dpi <= 0) dpi = 96;   // some platforms report 0 before the window is mapped
	const qreal want = static_cast<qreal>(dpi) / PEUnits::SvgDpi;
	setZoom(want, m_scene ? m_scene->sceneRect().center() : QPointF(0, 0));
}

void PESvgEditor::resizeEvent(QResizeEvent * event)
{
	QWidget::resizeEvent(event);
	// The deferred first fit. setDocument() routinely runs before the widget is shown (both shells load
	// the document, then show the window), and at that point the viewport is 0x0 so fitInView cannot
	// compute anything. This is where that intent finally gets honoured, so resizeEvent is load-bearing
	// for "a freshly opened part is framed", not just for window drags.
	if (m_needInitialFit && m_view->viewport()->width() > 1 && m_view->viewport()->height() > 1) {
		fitToWindow();
	}
}

// showEvent is needed alongside resizeEvent because a widget that is constructed, resized and shown
// (which is exactly how both shells do it, and exactly how every test does it) receives the show before
// any resize it can observe, so a fit armed at load time would otherwise never run and the part would
// appear at whatever scale the identity transform implies -- i.e. tiny art at 1:1, top-left corner.
void PESvgEditor::showEvent(QShowEvent * event)
{
	QWidget::showEvent(event);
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
	// Terminal authoring (C): a grabbed terminal handle takes top priority -- it re-anchors a connector, an
	// operation independent of (and more urgent than) selecting/resizing the graphic under it.
	if (m_terminalEditing) {
		const QString cid = hitTerminalHandle(scenePos);
		if (!cid.isEmpty()) {
			m_dragging = true;
			m_dragMoved = false;
			m_dragTerminalId = cid;
			m_dragSceneStart = scenePos;
			QPointF cur;
			terminalHandlePos(cid, &cur);
			UndoEntry e;
			e.kind = UndoEntry::Kind::Terminal;
			e.id = cid;
			e.termFrom = cur;
			e.termTo = cur;
			m_pendingTerminal = e;
			return;
		}
	}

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
	// Terminal authoring (C): a terminal drag does not need a graphic selected -- it re-anchors a connector.
	// Live-preview by writing the in-progress rect into the DOM (PETerminal repositions in place, so no
	// duplicate) then redrawing the chrome via updateSelectionVisual -- the same path the body/resize drags
	// use. That keeps the visible handle in sync with the pointer at any zoom (drawTerminalHandles derives the
	// size from the current view scale) and commits nothing until handleRelease decides whether to keep the edit.
	if (!m_dragTerminalId.isEmpty()) {
		if (!m_dragging) return;
		m_dragMoved = true;
		QPointF p = scenePos;
		if (m_snapEnabled && m_gridPx > 0.0) {
			p = QPointF(qRound(p.x() / m_gridPx) * m_gridPx, qRound(p.y() / m_gridPx) * m_gridPx);
		}
		m_pendingTerminal.termTo = p;
		const QDomElement group = terminalLayerGroup();
		if (!group.isNull()) {
			PETerminal::setTerminalRect(m_doc, group.attribute("id"),
			                            PETerminal::terminalIdForConnector(m_dragTerminalId), p);
		}
		updateSelectionVisual();   // redrawTerminalHandles() shows the handle at the live position
		return;
	}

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

	// Terminal authoring (C): finish a re-anchor. handleMove already live-wrote the terminal rect into the
	// DOM, so the geometry is already at the release point -- this only decides whether to KEEP it. A real
	// move pushes an undoable Terminal entry; a no-move click or a view with no valid layer group reverts the
	// preview by rewriting the original centre. Either way no geometry is lost either way.
	if (!m_dragTerminalId.isEmpty()) {
		const QString cid = m_dragTerminalId;
		m_dragTerminalId.clear();
		const QPointF to = m_pendingTerminal.termTo;
		const QPointF from = m_pendingTerminal.termFrom;
		m_pendingTerminal = UndoEntry();
		const QDomElement group = terminalLayerGroup();
		if (to == from || group.isNull()) {
			// Nothing moved (or nowhere valid to put it): drop the preview by restoring the original point.
			if (!group.isNull()) {
				PETerminal::setTerminalRect(m_doc, group.attribute("id"),
				                            PETerminal::terminalIdForConnector(cid), from);
			}
			updateSelectionVisual();
			return;
		}
		UndoEntry e;
		e.kind = UndoEntry::Kind::Terminal;
		e.id = cid;
		e.termFrom = from;
		e.termTo = to;
		pushUndo(e);
		rebuildScene();
		updateSelectionVisual();   // redraw the handle at the committed position
		return;
	}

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
			emit selectionResized();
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
	emit selectionResized();
	clearSnapState();          // R3: the drag is over -- a guide line must never outlive it
}


void PESvgEditor::undo()
{
	if (!canUndo()) return;
	const UndoEntry e = m_undo.at(m_undoPos - 1);
	m_undoPos--;
	// Undoing a Create removes the element BY ID. Removing the stored node handle looks equivalent and is
	// not: this entry is replayed on every undo/redo step the user takes, and the clone inserted by an
	// earlier redo is a different node that carries the same unique id. Removing the handle then leaves
	// that clone in the document, so stepping back and forth duplicates the graphic into the saved file.
	// Ids are unique by construction (createGraphic probes for a free one), so the id is the one identity
	// that survives the whole cycle.
	if (e.kind == UndoEntry::Kind::Create) {
		QDomElement live = PEPrimGeom::findById(m_doc.documentElement(), e.id);
		if (!live.isNull() && !live.parentNode().isNull()) live.parentNode().removeChild(live);
		m_selectedId.clear();
		m_dirty = true;
		emit undoRedoChanged();
		rebuildScene();
		return;
	}
	// Undoing a Delete re-inserts the recorded clone at its original slot (see deleteGraphic).
	if (e.kind == UndoEntry::Kind::Delete) {
		// Defence in depth: the by-id removal above is what actually keeps a cycle clean, but restoring
		// only when genuinely absent also makes the entry safe if a future change weakens that removal.
		if (!e.element.isNull()) {
			// Prefer the live tracked parent; fall back to the clone's own recorded parent only if the
			// tracked one was lost (a rebuild that dropped the group, e.g. a document swap).
			QDomElement parent = e.parent;
			if (parent.isNull()) parent = e.element.parentNode().toElement();
			if (!parent.isNull()) {
				// Insert the recorded clone. Cloning on every replay rather than re-inserting the stored
				// node is deliberate: it keeps this entry idempotent across an arbitrary number of
				// undo/redo cycles, so a node is never inserted twice or removed from a stale parent.
				QDomElement back = e.element.cloneNode().toElement();
				insertElementAt(parent, back, e.parentIndex);
			}
		}
		m_selectedId = e.id;
		m_dirty = true;
		emit undoRedoChanged();
		rebuildScene();
		return;
	}
	// Undoing a MoveToLayer reparents the graphic back into its recorded FROM group at its recorded slot.
	// Reversed BEFORE the id lookup below so the subsequent findById still resolves it in its restored home.
	if (e.kind == UndoEntry::Kind::MoveToLayer) {
		QDomElement live = PEPrimGeom::findById(m_doc.documentElement(), e.id);
		QDomElement from = e.parent;
		if (from.isNull()) from = e.toGroup;      // defensive: prefer the live FROM group
		if (!live.isNull() && !from.isNull()) insertElementAt(from, live, e.parentIndex);
		m_selectedId = e.id;
		m_dirty = true;
		emit undoRedoChanged();
		rebuildScene();
		return;
	}
	// Terminal (C): replay by rewriting the tiny locator rect -- the terminal lives at connectorNterminal,
	// NOT connectorN, so the shared id lookup below (which uses e.id = connectorN) would miss it. Rewrite
	// the whole rect via PETerminal so the geometry (x/y/w/h) stays coherent with the stored centre.
	if (e.kind == UndoEntry::Kind::Terminal) {
		const QDomElement group = terminalLayerGroup();
		if (!group.isNull()) {
			PETerminal::setTerminalRect(m_doc, group.attribute("id"),
			                             PETerminal::terminalIdForConnector(e.id), e.termFrom);
		}
		m_selectedId = e.id;
		m_dirty = true;
		emit undoRedoChanged();
		rebuildScene();
		return;
	}
	QDomElement el = PEPrimGeom::findById(m_doc.documentElement(), e.id);
	if (!el.isNull()) {
		switch (e.kind) {
			case UndoEntry::Kind::Move:   PEPrimGeom::moveBy(el, -e.delta); break;
			// Restore the pre-resize box: fit the current (after) geometry back to e.from.
			case UndoEntry::Kind::Resize: PEPrimGeom::resizeTo(el, PEPrimGeom::localBounds(el), e.from); break;
			case UndoEntry::Kind::Anchor: PEPrimGeom::editPathAnchor(el, e.segmentIndex, e.anchorFrom); break;
			case UndoEntry::Kind::Stroke: el.setAttribute(QStringLiteral("stroke-width"), QString::number(e.strokeFrom)); break;
			case UndoEntry::Kind::Property: applyPropertyUndo(el, e.attrName, e.attrFrom); break;
			case UndoEntry::Kind::Create:
			case UndoEntry::Kind::Delete:
			case UndoEntry::Kind::MoveToLayer:
			case UndoEntry::Kind::Terminal: break;   // handled above, before any id lookup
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
	// Redoing a Create re-inserts the element undo just took away, at its original slot.
	if (e.kind == UndoEntry::Kind::Create) {
		if (!e.element.isNull()) {
			QDomElement parent = e.parent;
			if (parent.isNull()) parent = e.element.parentNode().toElement();
			if (!parent.isNull()) insertElementAt(parent, e.element.cloneNode().toElement(), e.parentIndex);
		}
		m_selectedId = e.id;
		m_dirty = true;
		emit undoRedoChanged();
		rebuildScene();
		return;
	}
	// Redoing a Delete removes it again, by id for the same replay-safety reason as undo-of-create.
	if (e.kind == UndoEntry::Kind::Delete) {
		QDomElement live = PEPrimGeom::findById(m_doc.documentElement(), e.id);
		if (!live.isNull() && !live.parentNode().isNull()) live.parentNode().removeChild(live);
		m_selectedId.clear();
		m_dirty = true;
		emit undoRedoChanged();
		rebuildScene();
		return;
	}
	// Redoing a MoveToLayer re-applies the move: reparent into the recorded TO group at its recorded slot.
	if (e.kind == UndoEntry::Kind::MoveToLayer) {
		QDomElement live = PEPrimGeom::findById(m_doc.documentElement(), e.id);
		if (!live.isNull() && !e.toGroup.isNull()) insertElementAt(e.toGroup, live, e.toIndex);
		m_selectedId = e.id;
		m_dirty = true;
		emit undoRedoChanged();
		rebuildScene();
		return;
	}
	// Terminal (C): redo re-applies the re-anchored centre to the connectorNterminal rect (see undo path).
	if (e.kind == UndoEntry::Kind::Terminal) {
		const QDomElement group = terminalLayerGroup();
		if (!group.isNull()) {
			PETerminal::setTerminalRect(m_doc, group.attribute("id"),
			                             PETerminal::terminalIdForConnector(e.id), e.termTo);
		}
		m_selectedId = e.id;
		m_dirty = true;
		emit undoRedoChanged();
		rebuildScene();
		return;
	}
	QDomElement el = PEPrimGeom::findById(m_doc.documentElement(), e.id);
	if (!el.isNull()) {
		switch (e.kind) {
			case UndoEntry::Kind::Move:   PEPrimGeom::moveBy(el, e.delta); break;
			// Re-apply the resize box: fit the current (restored) geometry to e.to.
			case UndoEntry::Kind::Resize: PEPrimGeom::resizeTo(el, PEPrimGeom::localBounds(el), e.to); break;
			case UndoEntry::Kind::Anchor: PEPrimGeom::editPathAnchor(el, e.segmentIndex, e.anchorTo); break;
			case UndoEntry::Kind::Stroke: el.setAttribute(QStringLiteral("stroke-width"), QString::number(e.strokeTo)); break;
			case UndoEntry::Kind::Property: applyPropertyUndo(el, e.attrName, e.attrTo); break;
			case UndoEntry::Kind::Create:
			case UndoEntry::Kind::Delete:
			case UndoEntry::Kind::MoveToLayer:
			case UndoEntry::Kind::Terminal: break;   // handled above, before any id lookup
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



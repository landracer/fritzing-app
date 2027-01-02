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

#include "pesvgeditor.h"
#include "peengine/pescene.h"
#include "peengine/pegeom.h"
#include "peengine/peedit.h"
#include "peengine/penode.h"
#include "peunits.h"
#include "pealign.h"
#include "peviewlayermap.h"
#include "peterminal.h"
#include "pelinkstatus.h"
#include "pelinkchip.h"
#include "../viewlayer.h"
#include "../utils/textutils.h"

#include <QHash>
#include <QSet>
#include <QRegularExpression>
#include <QGraphicsScene>
#include <QGraphicsView>
#include <QGraphicsObject>
#include <QPainter>
#include <QStyleOptionGraphicsItem>
#include <QWheelEvent>
#include <QKeyEvent>
#include <QMouseEvent>
#include <cmath>
#include <QGraphicsRectItem>
#include <QGraphicsLineItem>
#include <QGraphicsEllipseItem>
#include <QLabel>
#include <QVBoxLayout>
#include <QResizeEvent>
#include <QTimer>
#include <QElapsedTimer>
#include <QDomElement>
#include <QPen>
#include <QBrush>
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

using namespace PEEngine;

// ---- constants ---------------------------------------------------------------
static constexpr qreal kGripPx = 7.0;
// Gap between a connector's linked graphic and the amber highlight ring, in DEVICE px (converted to scene
// units at draw time, so the ring hugs a small pad at fit-zoom instead of swallowing the whole part).
static constexpr qreal kHighlightPadPx = 4.0;
static constexpr qreal kZoomMin = 0.02;
static constexpr qreal kZoomMax = 400.0;
static constexpr double kZoomStep = 1.25;
static constexpr qreal kSnapPx = 4.0;
static constexpr qreal kRulerPx = 20.0;

// See PESvgEditor::rulerLabelPointSize -- the single place the ruler label size is decided.
qreal PESvgEditor::rulerLabelPointSize(qreal zoomScale)
{
	Q_UNUSED(zoomScale);
	return 7.5;
}
static constexpr qreal kTickMinPx = 40.0;
static constexpr qreal kSelectionPenPx = 2.0;
static const qreal kRulerNice[] = { 0.1, 0.2, 0.5, 1, 2, 5, 10, 20, 50, 100, 200, 500, 1000, 2000, 5000 };

// The canonical PCB layer display colours (ItemBase::setUpImage's per-layer setColor), applied at PAINT time
// only (never written into the raw svg). Keyed off the layer group the element actually lives in.
static QString enclosingLayerId(const PEGraphicsElement * g, const QStringList & declaredLayers)
{
	// Nearest ancestor (or self) whose id is one of the layers THIS view declares -- exactly how the app
	// recolours (by the layer being drawn), which is what keeps a copper pad copper-coloured.
	for (const PEElement * e = g; e != nullptr; e = e->parent()) {
		const QString id = e->id();
		if (!id.isEmpty() && declaredLayers.contains(id)) return id;
	}
	return QString();
}

// =============================================================================
// PELeafItem -- one editable leaf's self-paint (the engine's typed node -> scene pixels).
//
// It holds the live typed node HANDLE (no id lookup) and paints its local geometry (localPath) or text box
// (localBounds/font) mapped through the node's composedTransform (the SAME chain PEScene::sceneHitPath uses,
// so what you select is exactly what you see). It is NOT selectable by itself; PESvgEditor owns hit-testing
// via PEModel::hitSelect. The id it carries is just for the drag/undo chrome to find it.
// =============================================================================
class PELeafItem : public QGraphicsObject
{
public:
	explicit PELeafItem(PEGraphicsElement * node, const QColor & overrideColor)
		: m_node(node), m_override(overrideColor) {}

	QRectF boundingRect() const override { return localGeometry().boundingRect().normalized().adjusted(-1, -1, 1, 1); }
	QPainterPath shape() const override { return localGeometry(); }
	void paint(QPainter * p, const QStyleOptionGraphicsItem * option, QWidget *) override { paintLeaf(p, option); }

	void setOverrideColor(const QColor & c) { m_override = c; }
	PEGraphicsElement * node() const { return m_node; }

private:
	// The leaf's local geometry (path or text box) mapped through composedTransform, so this item sits at the
	// scene coordinates (a group with no local transform => identity; a transformed leaf maps its local shape).
	QPainterPath localGeometry() const
	{
		QPainterPath local = localHitGeometry();
		if (local.isEmpty()) return local;
		return PEScene::composedTransform(m_node).map(local);
	}
	// The leaf's local (untransformed) hit/paint geometry: geometry path, or text font-metric box.
	QPainterPath localHitGeometry() const
	{
		QPainterPath out;
		if (const auto * geo = dynamic_cast<const PEGeometryElement *>(m_node)) {
			QPainterPath p;
			if (localPath(*geo, p)) out = p;
		} else if (const auto * txt = dynamic_cast<const PETextElement *>(m_node)) {
			const QRectF b = txt->localBounds();
			if (!b.isEmpty()) out.addRect(b);
		}
		return out;
	}
	void paintLeaf(QPainter * p, const QStyleOptionGraphicsItem * option)
	{
		p->setRenderHint(QPainter::Antialiasing, true);
		// Resolve paint style from the resolved PELayoutState (cascade already folded at load). If the layer
		// override colour is set (PCB view), it wins over the authored fill+stroke so the copper reads copper.
		const PELayoutState & s = m_node->state();
		const bool haveOverride = m_override.isValid();
		// The override recolours the ink that is there; it must never decide WHICH ink is there. A standard
		// Fritzing through-hole pad is `fill="none"` plus a thick stroke -- an annulus whose empty middle IS
		// the drill hole -- so forcing the fill visible whenever an override exists paints every pad as a
		// solid disc and the hole disappears (694 of the 1455 shipped pcb svgs author fill:none, and every
		// plated through-hole in the library is drawn that way). Authored visibility always wins; the
		// override only supplies the colour. A paint-server reference counts as visible even when its
		// fallback is transparent.
		const QColor fill = haveOverride ? m_override : s.fill.fallback.value;
		const QColor stroke = haveOverride ? m_override : s.stroke.fallback.value;
		const bool fillVis   = s.fill.isReference()   || s.fill.fallback.isVisible();
		const bool strokeVis = s.stroke.isReference() || s.stroke.fallback.isVisible();
		const double sw = (s.strokeWidth.value > 0.0) ? s.strokeWidth.value : 1.0;

		if (const auto * txt = dynamic_cast<const PETextElement *>(m_node)) {
			// SVG: text with neither fill nor stroke paints nothing. (The initial fill is black, so this only
			// happens when an author explicitly set fill:none -- inventing black there hid their intent.)
			if (fillVis || strokeVis) paintText(p, option, txt, fillVis ? fill : stroke);
			return;
		}
		QPen pen;
		if (strokeVis) { pen.setColor(stroke); pen.setWidthF(sw); pen.setCosmetic(false); }
		p->setPen(strokeVis ? pen : QPen(Qt::NoPen));
		// Honour fill-rule: a self-intersecting pin-disc / pad-with-hole path (DB25M icon authors 7 of them
		// fill-rule:evenodd) MUST use Qt::OddEvenFill or the inner sub-path fills solid (the "hole not
		// punched" symptom). The rule lives on the BRUSH (QPainter has no setFillRule); Qt's brush default is
		// WindingFill, so this must be set explicitly from the resolved state.
		QBrush brush = QBrush(Qt::NoBrush);
		if (fillVis) {
			brush.setColor(fill);
			// Qt encodes the two fill rules AS Qt::BrushStyle values (WindingFill==LinearGradientPattern,
			// OddEvenFill==RadialGradientPattern), so the cast is exact -- this is how a brush carries fill-rule.
			const Qt::FillRule fr = (m_node->state().fillRule == PEFillRule::EvenOdd) ? Qt::OddEvenFill : Qt::WindingFill;
			brush.setStyle(static_cast<Qt::BrushStyle>(fr));
		}
		p->setBrush(brush);
		QPainterPath geoLocal;
		if (const auto * g = dynamic_cast<const PEGeometryElement *>(m_node)) {
			if (localPath(*g, geoLocal)) p->drawPath(PEScene::composedTransform(m_node).map(geoLocal));
		}
	}
	void paintText(QPainter * p, const QStyleOptionGraphicsItem * option, const PETextElement * txt, const QColor & color)
	{
		const QString content = txt->rawAttribute(QStringLiteral("#text#"));
		if (content.isEmpty()) return;
		const QRectF b = txt->localBounds();
		if (b.isEmpty()) return;

		// Paint the glyph run in DEVICE space at the em it actually occupies. The authored size is in the
		// view's own user units (schematics are authored in millimetres -- 0.881944), and QFont takes an
		// INTEGER size, so requesting the raw number asks for a ~1 px face: the rasteriser fails outright
		// ("render glyph failed err=62") and every part label vanishes. This item has an identity transform
		// (its geometry is pre-mapped), so the painter's world transform IS the view transform and
		// em-in-device-px = userSize * levelOfDetail. See docs/design/pe-performance-guardrails.md R1.
		const qreal lod = option ? option->levelOfDetailFromTransform(p->worldTransform()) : 1.0;
		const qreal emDevicePx = textUserFontSize(*txt) * lod;
		if (emDevicePx < 2.0) return;    // genuinely sub-pixel art: nothing to rasterise, and keep FreeType
		                                 // off the degenerate-size path that the ruler labels froze on.
		QFont f;
		const QString family = textFontFamily(*txt);
		if (!family.isEmpty()) f.setFamily(family);
		f.setPixelSize(qMax(2, qRound(emDevicePx)));

		// SVG places text by its BASELINE, and localBounds() already folded text-anchor into the box's left
		// edge. Drawing at a mapped point is also never clipped, unlike drawText(rect, flags, text).
		const QPointF baseline(b.left(), txt->rawAttribute(QStringLiteral("y")).toDouble());
		const QPointF device = p->worldTransform().map(baseline);
		p->save();
		p->resetTransform();
		p->setRenderHint(QPainter::Antialiasing, true);
		p->setFont(f);
		p->setPen(color);
		p->drawText(device, content);
		p->restore();
	}
	PEGraphicsElement * m_node;
	QColor m_override;
};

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
	// Record the ruler band thickness + unit badge text. MUST stay cheap and side-effect-free during a paint:
	// this is called from PESvgEditorView::drawBackground (via drawRulers), and the band widgets are CHILDREN
	// of the view, so touching their geometry/stack -- or calling update() here -- repaints the parent, which
	// repaints the background, which calls this again: an endless paint storm. Measured on the real GUI with
	// the RJ45 Jack: with rulers on the event queue never drained at all (the tab-switch pump hit its 120 s
	// cap without ever going idle, which is the "clicking another tab hangs for ages" report), with rulers off
	// every tab switch cost 0-139 ms. So a change is only applied when it actually changed, and the widget
	// mutation itself is deferred out of the paint via a 0 ms timer.
	void setBands(int bandPx, const QString & unit)
	{
		if (bandPx == m_bandPx && unit == m_unit) return;   // same values: nothing to do, post nothing
		m_bandPx = bandPx;
		m_unit = unit;
		if (m_bandsPending) return;                          // an apply is already queued
		m_bandsPending = true;
		QTimer::singleShot(0, this, [this]() { m_bandsPending = false; relayoutBands(); update(); });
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

	// PE-11a: re-pin the bands and repaint NOW, not on the next resize. The bands are children and are
	// only re-laid-out from setBands' deferred timer and resizeEvent; a show/switch fires neither.
	void forceRelayout() { relayoutBands(); update(); }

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

	public:
	// Terminal Mode handle labels, in scene coordinates. They are CHROME, so they paint in device
	// space at a FIXED point size, never a zoom-derived one: a sub-pixel glyph run costs seconds to
	// rasterise, which is exactly what froze tab switching
	// (docs/design/pe-performance-guardrails.md R1).
	void setTerminalLabels(const QVector<QPair<QString, QPointF> > & labels)
	{
		if (labels == m_termLabels) return;
		m_termLabels = labels;
		update();
	}

	void paintEvent(QPaintEvent *) override
	{
		if (!m_view) return;
		QPainter p(this);
		p.setRenderHint(QPainter::Antialiasing, true);
		// The view pushes (m_dx, m_dy) = its frame margins; shift the scene->view mapping onto the viewport.
		if (m_dx || m_dy) p.translate(-m_dx, -m_dy);
		const QTransform t = m_view->transform();
		const qreal scale = t.m11();
		if (!(scale > 0.0)) return;

		if (!m_termLabels.isEmpty()) {
			QFont f = p.font();
			f.setPointSize(9);                     // constant, deliberately independent of the zoom
			p.setFont(f);
			for (const QPair<QString, QPointF> & l : m_termLabels) {
				const QPointF d = t.map(l.second);
				p.setPen(QColor(0x10, 0x10, 0x10, 0xd0));   // dark backing a px off: legible on any art
				p.drawText(d + QPointF(9, -7), l.first);
				p.setPen(QColor(0xff, 0xe6, 0xe6));
				p.drawText(d + QPointF(8, -8), l.first);
			}
		}
		if (!m_active) return;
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
	// True while a deferred band apply is queued (see setBands): coalesces the many per-paint calls into one.
	bool m_bandsPending = false;
	// Terminal Mode: (handle label, scene position) pairs painted by setTerminalLabels above.
	QVector<QPair<QString, QPointF> > m_termLabels;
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

	// Escape abandons an armed placement. A mode that can only be finished, never escaped, traps the
	// user: they change their mind about where pin 4 goes and are stuck with a crosshair.
	void keyPressEvent(QKeyEvent * ev) override {
		if (ev->key() == Qt::Key_Escape && !m_editor->placingConnector().isEmpty()) {
			m_editor->cancelPlaceConnector();
			ev->accept();
			return;
		}
		QGraphicsView::keyPressEvent(ev);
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

		// The labels are painted in DEVICE space (see rulerStrip), so this is simply the size the user reads;
		// it must NOT be divided by the zoom any more. That division is what froze the GUI: at PCB zoom
		// 7.5/21 = 0.36 pt, which rounds to a ZERO-pixel font, and Qt rasterises that catastrophically slowly
		// -- measured 47 s for the 15 labels of a single ruler strip with the GUI thread frozen solid
		// ("clicking another view tab hangs for ages"). A device-space font size cannot degenerate at any zoom.
		QFont f = painter->font();
		f.setPointSizeF(PESvgEditor::rulerLabelPointSize(scale));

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
				// The LABELS are painted in device space (transform reset), the tick marks above stay in scene
				// space. Scene-space text would need its point size divided by the zoom to stay a fixed height,
				// and that quotient degenerates to a zero-pixel font at PCB zoom -- 47 s of frozen GUI thread
				// for one strip. In device space the font is always a real size, so cost and legibility are
				// both independent of zoom. mapFromScene puts the label exactly where it sat before.
				painter->save();
				painter->resetTransform();
				painter->setFont(f);
				painter->setPen(QColor(0xc8, 0xc8, 0xc8));
				const QPointF d = mapFromScene(horizontal ? QPointF(s, stripA) : QPointF(stripA, s));
				const qreal bandDev = kRulerPx;                       // strip thickness in device px
				if (horizontal) {
					painter->translate(d.x() + 2.0, d.y() + 1.0);
					painter->rotate(90);
					painter->drawText(QRectF(0, -bandDev, bandDev, bandDev), Qt::AlignLeft | Qt::AlignVCenter, label);
				}
				else {
					painter->drawText(QRectF(d.x() + 2.0, d.y() + 1.0, bandDev, bandDev),
					                  Qt::AlignLeft | Qt::AlignTop, label);
				}
				painter->restore();
			}
		}
	}

	PESvgEditor * m_editor;
};

// =============================================================================
// PESvgEditor -- engine-driven surface.
// =============================================================================

PESvgEditor::PESvgEditor(QWidget * parent)
	: QWidget(parent)
{
	m_scene = new QGraphicsScene(this);
	// A part svg is ~tens of items, all rebuilt whole on every edit, so an incremental index buys nothing
	// and re-querying shape() per dirty rect was a real O(N^2) GUI-thread freeze. NoIndex = linear + O(1) add.
	m_scene->setItemIndexMethod(QGraphicsScene::NoIndex);

	m_view = new PESvgEditorView(m_scene, this);
	m_view->setRenderHint(QPainter::Antialiasing, true);
	m_view->setRenderHint(QPainter::SmoothPixmapTransform, true);
	m_view->setTransformationAnchor(QGraphicsView::AnchorUnderMouse);
	m_view->setBackgroundBrush(QColor(0x40, 0x40, 0x40));
	m_view->setMouseTracking(true);

	m_dimOverlay = new PEDimOverlay(m_view);
	m_dimOverlay->setGeometry(m_view->rect());
	m_dimOverlay->raise();
	m_dimOverlay->setVisible(m_showRulers);

	m_linkChip = new PELinkChip(m_view);
	connect(m_linkChip, SIGNAL(clicked()), this, SIGNAL(linkChipClicked()));
	relayoutLinkChip();

	m_svgLabel = new QLabel(this);
	m_svgLabel->setTextFormat(Qt::PlainText);

	m_layout = new QVBoxLayout(this);
	m_layout->setContentsMargins(0, 0, 0, 0);
	m_layout->addWidget(m_view, 1);
	m_layout->addWidget(m_svgLabel);
}

PESvgEditor::~PESvgEditor()
{
	// m_scene's items (PELeafItem + chrome) are owned by the QGraphicsScene; no renderer member to free.
}

void PESvgEditor::setDocument(const QDomDocument & doc, const QString & svgLabel)
{
	m_label = svgLabel;
	m_svgLabel->setText(svgLabel);
	// Cache the view id (the four fzp xml names -> ViewID) so the layer-colour + create-target routing in
	// the .cpp does not depend on ViewLayer's lazy static init. Mirrors ViewLayer's own table.
	static const QHash<QString, ViewLayer::ViewID> kViewByXmlName = {
		{ QStringLiteral("pcbView"),         ViewLayer::PCBView },
		{ QStringLiteral("breadboardView"),  ViewLayer::BreadboardView },
		{ QStringLiteral("schematicView"),   ViewLayer::SchematicView },
		{ QStringLiteral("iconView"),        ViewLayer::IconView },
	};
	m_viewId = int(kViewByXmlName.value(svgLabel, ViewLayer::UnknownView));
	clearSnapState();
	// An armed placement belongs to the document it was armed on. Loading another view (or a different
	// part) must disarm it, or a pending "place connector3" click lands a pin in the wrong svg -- and the
	// crosscursor would survive the switch looking like an app glitch.
	cancelPlaceConnector();
	// The loader (PEDocument::load) mints a stable per-leaf id onto every paint-leaf that lacks one (pe_N),
	// so no separate normalizeIds pass is needed -- that is exactly what made legacy id-less art selectable.
	m_model.load(doc);
	m_selectedId.clear();
	m_dirty = false;
	emit dirtyChanged(false);
	emit undoRedoChanged();
	m_needInitialFit = true;
	rebuildScene();
}

void PESvgEditor::reloadFromDocument(bool markDirty)
{
	// A raw-DOM write from outside the editor never touched m_model's dirty flag, so the flag must be
	// SET here rather than merely carried across -- otherwise the newly authored art is unprotected by
	// the Save/Discard prompt the moment this returns.
	const bool dirty = markDirty || m_dirty || m_model.dirty();
	clearSnapState();
	// reload(), NOT load(). load() clears the undo stack, and this was the only path back into the model
	// after bulk link authoring -- so "create every missing graphic" silently discarded the user's whole
	// edit history along with any chance of taking the batch back. The out-of-band writes were made through
	// m_model.documentMut(), so the model's own document is already current; only the typed tree is stale.
	m_model.reload();
	m_dirty = dirty;
	m_needInitialFit = true;
	rebuildScene();
	syncSelection();          // mirror the tree's selection (reload re-resolves it by id) rather than drop it
	emit dirtyChanged(dirty);
	emit undoRedoChanged();
}

bool PESvgEditor::recordLinkAuthoring(const QVector<PEEngine::PEDomChange> & changes)
{
	// The batch is already in the DOM (PELink wrote it); all that is left is to make it ONE undo step and
	// re-read the canvas. recordAuthoring does the reload and drops records that changed nothing, so a
	// batch that turned out to be a no-op neither dirties the document nor pushes history.
	if (!m_model.recordAuthoring(changes)) return false;
	m_dirty = true;
	rebuildScene();
	drawTerminalHandles();
	syncSelection();
	emit dirtyChanged(true);
	emit undoRedoChanged();
	emit linkStateChanged();
	return true;
}

void PESvgEditor::setVisibleLayers(const QStringList & layerGroupIds)
{
	m_visibleLayers = layerGroupIds;
	rebuildScene();
}

bool PESvgEditor::canUndo() const { return m_model.canUndo(); }
bool PESvgEditor::canRedo() const { return m_model.canRedo(); }
int PESvgEditor::undoCount() const { return m_model.undoCount(); }

QString PESvgEditor::defaultUnits()
{
	return PEUnits::readPreference();
}

void PESvgEditor::setUnits(const QString & unit)
{
	if (!PEUnits::isKnownUnit(unit)) return;
	if (unit == m_units) return;
	m_units = unit;
	PEUnits::writePreference(unit);
	if (!m_selectedId.isEmpty() && selectedNode()) {
		emit selectionInfo(QStringLiteral("%1 · %2 · %3")
			.arg(m_selectedId, PEEdit::kindName(PEEdit::kindOf(m_model.selected())),
			     PEUnits::formatBox(m_model.selectedSceneBounds(), m_units)));
	}
	updateDimOverlay();
	emit unitsChanged(m_units);
}

void PESvgEditor::handleHover(const QPointF & scenePos)
{
	m_hoverPx = scenePos;
	m_hasHover = true;
	if (m_view) m_view->viewport()->update();
	emit cursorMoved(scenePos, PEUnits::formatPoint(scenePos, m_units));
}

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

void PESvgEditor::updateDimOverlay()
{
	if (!m_dimOverlay) return;
	if (!m_showRulers) { m_dimOverlay->setSelection(QRectF(), QString(), QString(), false); return; }
	if (m_selectedId.isEmpty() || !selectedNode()) {
		m_dimOverlay->setSelection(QRectF(), QString(), QString(), false);
		return;
	}
	const QRectF b = m_model.selectedSceneBounds();
	m_dimOverlay->setSelection(b, PEUnits::pxToUnitsStr(b.width(), m_units),
	                           PEUnits::pxToUnitsStr(b.height(), m_units), true);
}

QVector<PEAlign::SnapTarget> PESvgEditor::snapTargets() const
{
	QVector<PEAlign::SnapTarget> out;
	if (!m_model.root()) return out;
	// Walk the typed tree; each editable leaf (except the selected one) contributes its scene bounds.
	std::function<void(PEElement *)> collect = [&](PEElement * e) {
		for (auto & c : e->children()) {
			auto * ce = dynamic_cast<PEElement *>(c.get());
			if (ce == nullptr) continue;
			if (PEScene::isEditable(ce)) {
				auto * g = static_cast<PEGraphicsElement *>(ce);
				if (g->id() == m_selectedId) continue;
				QPainterPath p;
				const QRectF b = PEScene::sceneHitPath(g).boundingRect();
				if (b.isValid()) { PEAlign::SnapTarget t; t.box = b; t.id = g->id(); out.append(t); }
			} else {
				collect(ce);
			}
		}
	};
	collect(const_cast<PEElement *>(m_model.root()));
	return out;
}

void PESvgEditor::setSnapEnabled(bool enabled)
{
	if (m_snapEnabled == enabled) return;
	m_snapEnabled = enabled;
	PEAlign::writeSnapPreference(enabled);
	clearSnapState();
}

void PESvgEditor::setGridPx(qreal px)
{
	const qreal g = (px > 0.0) ? px : 0.0;
	if (g == m_gridPx) return;
	m_gridPx = g;
	m_snapGuides.clear();
	clearSnapState();
	if (m_view != nullptr) m_view->viewport()->update();
}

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
		qreal lo = g.extent.x(), hi = g.extent.y();
		if (!(hi > lo)) { lo = g.position - kGripPx; hi = g.position + kGripPx; }
		const QLineF line = (g.orientation == PEAlign::Guide::Orientation::Vertical)
		                        ? QLineF(g.position, lo, g.position, hi)
		                        : QLineF(lo, g.position, hi, g.position);
		QGraphicsLineItem * item = new QGraphicsLineItem(line);
		item->setPen(pen);
		item->setZValue(1002);
		m_scene->addItem(item);
		m_guideItems.append(item);
	}
}

void PESvgEditor::movePreviewTo(const QPointF & offset)
{
	for (QGraphicsItem * it : m_scene->items()) {
		if (auto * leaf = dynamic_cast<PELeafItem *>(it)) {
			if (leaf->node()->id() == m_selectedId) {
				it->setPos(offset);
				for (QGraphicsLineItem * g : m_guideItems) if (g->parentItem() != it) g->setParentItem(it);
				return;
			}
		}
	}
	for (QGraphicsLineItem * g : m_guideItems) g->setPos(offset);
}

void PESvgEditor::clearSnapState()
{
	m_dragTerminalId.clear();
	m_termFrom = m_termTo = QPointF();
	const bool hadState = !m_snapGuides.isEmpty() || !m_guideItems.isEmpty() || !m_snapTargets.isEmpty();
	m_snapGuides.clear();
	m_snapTargets.clear();
	m_resizeOriginL = m_resizeOriginT = m_resizeOriginR = m_resizeOriginB = 0;
	if (!hadState) return;
	updateSnapGuides();
	emit snapGuidesChanged(m_snapGuides);
}

// Walk the typed tree and create one PELeafItem per editable leaf. The PCB view recolours each layer on
// display (top copper #fdde68, bottom #f9a435, silkscreen black/grey) -- a pure PAINT transform; the raw
// DOM is never mutated. Breadboard/schematic/icon are left un-recoloured (authored colours).
void PESvgEditor::rebuildScene()
{
	m_scene->clear();
	m_selection = nullptr;
	m_handles.clear();
	m_guideItems.clear();
	m_terminalItems.clear();
	m_highlightItems.clear();   // scene->clear() above deleted them; this only drops the dead pointers
	if (m_dimOverlay) m_dimOverlay->setVisible(m_showRulers);

	if (m_model.root() == nullptr) { m_needInitialFit = true; return; }

	const bool recolorPcb = (m_viewId == int(ViewLayer::PCBView));
	// The tree is walked in full: every editable leaf (geometry or text) becomes ONE unit keyed by its id. A
	// leaf that shipped without an id got a UNIQUE minted id at load (PEDocument), so several identical id-less
	// leaves -- e.g. the DB25M icon's repeated pin-cluster paths -- stay DISTINCT and individually selectable
	// instead of collapsing onto one shared synthetic id (which is what made the old renderer fill a pad-with-
	// a-hole solid and pin only one pin). Paint-server/defs subtrees are skipped (isNonSelectableContainer).
	std::function<void(PEElement *)> walk = [&](PEElement * e) {
		for (auto & c : e->children()) {
			auto * ce = dynamic_cast<PEElement *>(c.get());
			if (ce == nullptr) continue;
			if (PEScene::isNonSelectableContainer(ce->tagName())) continue;   // paint-server/defs boundary
			if (PEScene::isEditable(ce)) {
				auto * g = static_cast<PEGraphicsElement *>(ce);
				QColor layerColor;
				if (recolorPcb) {
					const QString layer = enclosingLayerId(g, m_visibleLayers);
					if (layer == QLatin1String("copper1"))        layerColor = QColor("#fdde68");
					else if (layer == QLatin1String("copper0"))   layerColor = QColor("#f9a435");
					else if (layer == QLatin1String("silkscreen")) layerColor = QColor("#000000");
					else if (layer == QLatin1String("silkscreen0"))layerColor = QColor("#444444");
				}
				auto * item = new PELeafItem(g, layerColor);
				item->setData(0, g->id());
				m_scene->addItem(item);
			} else {
				walk(ce);   // container (layer group OR an id-less/Inkscape group): descend to its leaves
			}
		}
	};
	walk(const_cast<PEElement *>(m_model.root()));

	m_scene->setSceneRect(m_scene->itemsBoundingRect().adjusted(-8, -8, 8, 8));
	if (m_needInitialFit && m_view->viewport()->width() > 1 && m_view->viewport()->height() > 1)
		fitToWindow();   // default framing = whole part letterboxed in view (robust at any dpi); Actual Size is a manual action
	updateSelectionVisual();
}

// PE-11c: the one place a typed-tree re-read and its scene rebuild happen together. reload() frees the old
// nodes; an authoring path that reloads without rebuilding leaves every PELeafItem pointing at freed
// memory, and the next paint's dynamic_cast in localHitGeometry() segfaults -- the crash hit while
// dragging a terminal anchor with Terminal Mode on.
void PESvgEditor::reloadTree()
{
	m_model.reload();
	rebuildScene();
}

int PESvgEditor::sceneStaleNodeCount() const
{
	// Guard seam: every PELeafItem in the scene must point at a node the model STILL owns.
	QSet<const PEGraphicsElement *> live;
	std::function<void(const PEElement *)> walk = [&](const PEElement * e) {
		for (auto & c : e->children()) {
			const auto * ce = dynamic_cast<const PEElement *>(c.get());
			if (ce == nullptr) continue;
			if (const auto * g = dynamic_cast<const PEGraphicsElement *>(ce)) live.insert(g);
			walk(ce);
		}
	};
	if (m_model.root() != nullptr) walk(m_model.root());

	int stale = 0;
	const QList<QGraphicsItem *> items = m_scene->items();
	for (QGraphicsItem * it : items) {
		const auto * leaf = dynamic_cast<const PELeafItem *>(it);
		if (leaf != nullptr && !live.contains(leaf->node())) ++stale;
	}
	return stale;
}


// ---- selection readout -------------------------------------------------------
// The selected leaf's scene bounds / kind / text / font / fill / stroke read through PEModel (typed tree).
PEEngine::PEGraphicsElement * PESvgEditor::selectedNode() const { return m_model.selected(); }
QRectF PESvgEditor::selectionRect() const { return m_model.selectedGeomBox(); }
bool PESvgEditor::selectionResizable() const { return m_model.selected() && m_model.selectedResizable(); }


QString PESvgEditor::selectedKind() const { return m_model.selectedKind(); }
QString PESvgEditor::selectedText() const { return m_model.selectedText(); }
double PESvgEditor::selectedFontSize() const { return m_model.selectedFontSize(); }
QString PESvgEditor::selectedFontFamily() const { return m_model.selectedFontFamily(); }
QString PESvgEditor::selectedTextColor() const { return m_model.selectedFillRaw(); }
double PESvgEditor::selectedStrokeWidth() const { return m_model.selectedStrokeWidth(); }

bool PESvgEditor::setTextColor(const QString & color) {
	if (color.isEmpty()) return false;
	QColor probe; probe.setNamedColor(color);
	if (!probe.isValid()) return false;
	if (!m_model.setSelectedFillColorString(color)) return false;
	syncSelection();
	rebuildScene();
	return true;
}
bool PESvgEditor::setSelectedText(const QString & text) {
	if (!m_model.setSelectedText(text)) return false;
	syncSelection(); rebuildScene(); return true;
}
bool PESvgEditor::setSelectedFontSize(double pt) {
	if (!m_model.setSelectedFontSize(pt)) return false;
	syncSelection(); rebuildScene(); return true;
}
bool PESvgEditor::setSelectedFontFamily(const QString & family) {
	if (!m_model.setSelectedFontFamily(family)) return false;
	syncSelection(); rebuildScene(); return true;
}
bool PESvgEditor::setSelectedStrokeWidth(double width) {
	if (!m_model.setSelectedStrokeWidth(width)) return false;
	syncSelection(); rebuildScene(); return true;
}

// The numeric X/Y/W/H entry path: convert the scene box into the leaf's LOCAL space and route through the
// same local move/resize primitives a grip-drag uses, so a typed value behaves identically and replays on undo.
bool PESvgEditor::setSelectedBox(const QRectF & box, bool resize) {
	PEGraphicsElement * n = m_model.selected();
	if (n == nullptr || !box.isValid()) return false;
	const QTransform inv = m_model.selectedComposed().inverted();
	const QRectF local = inv.map(box).boundingRect();
	const QRectF cur = m_model.selectedLocalBounds();
	if (cur.isNull()) return false;
	bool changed = false;
	const QPointF localDelta = inv.map(box.topLeft()) - inv.map(cur.topLeft());
	if (qAbs(localDelta.x()) > 1e-9 || qAbs(localDelta.y()) > 1e-9) {
		if (m_model.moveSelectedBy(localDelta)) changed = true;
	}
	if (resize && m_model.selectedResizable()) {
		const QRectF after = m_model.selectedLocalBounds();
		const QRectF localBox = inv.map(box).boundingRect();
		if (!qFuzzyCompare(after.width(), localBox.width()) || !qFuzzyCompare(after.height(), localBox.height()))
			if (m_model.resizeSelectedTo(localBox)) changed = true;
	}
	if (!changed) return false;
	syncSelection();
	rebuildScene();
	emit selectionResized();
	return true;
}

// Keep m_selectedId in step with the model's selection (so signals/readouts read it).
void PESvgEditor::syncSelection() {
	const QString id = m_model.selectedId();
	if (id != m_selectedId) m_selectedId = id;
	emit undoRedoChanged();
}


// ---- selection chrome (marquee + grips + node handles) -----------------------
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
QVector<QPointF> PESvgEditor::anchorGrips() const { return m_model.selectedSceneAnchors(); }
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
	auto removeItem = [this](QGraphicsItem * it) {
		if (!it) return;
		if (it->scene()) it->scene()->removeItem(it);
		delete it;
	};
	removeItem(m_selection);
	m_selection = nullptr;
	for (QGraphicsRectItem * h : m_handles) removeItem(h);
	m_handles.clear();

	if (m_selectedId.isEmpty() || !m_model.selected()) {
		// Still refresh the connector chrome. Terminal handles and the highlight ring are NOT selection
		// chrome, and this early return is the path a rebuild takes whenever nothing is selected -- so
		// skipping them here made both disappear from the canvas after a tab load or any rebuild, which is
		// half of why "highlight on canvas" looked dead.
		drawTerminalHandles();
		updateDimOverlay();
		return;
	}

	const QRectF b = selectionRect();
	if (!b.isValid()) { updateSnapGuides(); drawTerminalHandles(); updateDimOverlay(); return; }
	QPen pen(QColor(0x00, 0x00, 0x00));
	pen.setWidthF(kSelectionPenPx);
	pen.setStyle(Qt::SolidLine);
	pen.setCosmetic(true);
	m_selection = new QGraphicsRectItem(b);
	m_selection->setPen(pen);
	m_selection->setBrush(Qt::NoBrush);
	m_selection->setZValue(1000);
	m_scene->addItem(m_selection);

	const bool isPath = (m_model.selectedKind() == QLatin1String("path"));
	const QColor fill = isPath ? Qt::white : QColor(0x2a, 0xa0, 0xff);
	if (m_model.selectedResizable()) {
		for (const GripHandle & g : resizeGrips()) {
			auto * gi = new QGraphicsRectItem(g.rect);
			gi->setPen(pen); gi->setBrush(fill); gi->setZValue(1001);
			m_scene->addItem(gi); m_handles.append(gi);
		}
	}
	if (isPath) {
		const qreal s = (m_view && m_view->transform().m11() != 0.0) ? m_view->transform().m11() : 1.0;
		const qreal half = (kGripPx / s) / 2.0;
		for (const QPointF & a : anchorGrips()) {
			auto * ai = new QGraphicsRectItem(QRectF(a.x() - half, a.y() - half, half * 2, half * 2));
			ai->setPen(pen); ai->setBrush(fill); ai->setZValue(1001);
			m_scene->addItem(ai); m_handles.append(ai);
		}
	}
	updateSnapGuides();
	if (m_dragging && !m_draggingResize && m_dragAnchor < 0) movePreviewTo(m_dragDeltaScene);
	drawTerminalHandles();
	updateDimOverlay();
}


// ---- terminal authoring (C) --------------------------------------------------
void PESvgEditor::setConnectors(const QStringList & connectorIds)
{
	m_connectorIds = connectorIds;
	drawTerminalHandles();
}
void PESvgEditor::setTerminalEditing(bool on)
{
	if (m_terminalEditing == on) return;
	m_terminalEditing = on;
	if (!on) {
		for (QGraphicsEllipseItem * it : m_terminalItems) { if (it->scene()) it->scene()->removeItem(it); delete it; }
		m_terminalItems.clear();
		return;
	}
	drawTerminalHandles();
}
void PESvgEditor::setConnectorLabels(const QMap<QString, QString> & labels)
{
	m_connectorLabels = labels;
	drawTerminalHandles();
}

// The label shown beside a handle: the shell-supplied name when there is one (the fzp <name>), else the
// connector's numeric suffix, so a 16-pin part stays navigable even with no labels supplied.
QString PESvgEditor::handleLabelFor(const QString & cid) const
{
	const QString label = m_connectorLabels.value(cid);
	if (!label.isEmpty()) return label;
	int start = cid.size();
	while (start > 0 && cid.at(start - 1).isDigit()) --start;
	return (start < cid.size()) ? cid.mid(start) : cid;
}

bool PESvgEditor::isTerminalAnchored(const QString & cid) const
{
	QPointF p;
	return PETerminal::terminalCenter(m_model.document(), PETerminal::terminalIdForConnector(cid), &p);
}

void PESvgEditor::setHighlightedConnector(const QString & cid)
{
	if (m_highlightedConnector == cid) return;
	m_highlightedConnector = cid;
	drawTerminalHandles();
}

bool PESvgEditor::createPinFor(const QString & cid, QPointF scenePoint, qreal radius)
{
	// Realize a link the fzp declares but this view has not drawn -- the from-scratch case, where bumping
	// the connector count cloned <p svgId="connectorNpin"/> and wrote no graphic. PELink refuses an unknown
	// layer group, so a pin can never be misfiled onto the svg root where the layer filter would hide it.
	const QDomElement group = terminalLayerGroup();
	if (group.isNull() || cid.isEmpty()) return false;
	PEDomChange change;
	if (!PELink::ensurePin(m_model.documentMut(), group.attribute(QStringLiteral("id")),
								authoredGraphicIdFor(cid), scenePoint, radius, &change))
		return false;
	const bool recorded = m_model.recordAuthoring({ change });
	// Dirty only when something actually moved: a click that landed the pad on its own existing spot must
	// not make the tab look unsaved (AGENTS: a seed must not look like an edit). When recorded, the model
	// has already re-read the typed tree; when not, the DOM is unchanged and the tree is still current.
	if (recorded) { m_dirty = true; emit dirtyChanged(true); }
	rebuildScene();                      // the new graphic becomes a selectable unit immediately
	drawTerminalHandles();
	if (recorded) emit undoRedoChanged();
	emit linkStateChanged();
	return true;
}

bool PESvgEditor::clearTerminalFor(const QString & cid)
{
	if (cid.isEmpty()) return false;
	PEDomChange change;
	if (!PELink::clearTerminal(m_model.documentMut(), PETerminal::terminalIdForConnector(cid), &change)) return false;
	// Undoable: deleting the anchor a routing depends on is exactly what a user reaches Ctrl+Z for. The
	// record reads "this graphic was here, now it is gone", so undo puts the rect back in its own slot.
	// The reload fallback covers the case the record refused (nothing genuinely changed) so the tree can
	// never be left pointing at a DOM that no longer has the rect.
	if (!m_model.recordAuthoring({ change })) m_model.reload();
	else { m_dirty = true; emit dirtyChanged(true); }
	// PE-11c: recordAuthoring reloads the typed tree internally and the fallback reloads too, so either
	// way the old nodes are gone -- rebuild the scene over the new tree before anything paints them.
	rebuildScene();
	drawTerminalHandles();
	emit linkStateChanged();
	emit undoRedoChanged();
	return true;
}

bool PESvgEditor::placeConnectorAt(const QString & cid, const QString & terminalId, QPointF scenePoint)
{
    // One click, both halves of the link. The pin first (an anchor with no pin under it would be an
    // AnchorMissing that just moved), then the anchor -- but ONLY where the fzp declares one for this
    // view, because terminals are a schematic-view concept: 1004 of 1283 core schematic svgs carry
    // connectorNterminal and only 3 of 1455 pcb svgs do, so stamping one everywhere would call half the
    // library broken (pe-engine-rewrite.md 6c).
    if (cid.isEmpty()) return false;
    const QDomElement group = terminalLayerGroup();
    if (group.isNull()) return false;          // never author outside a layer group
    QDomDocument & doc = m_model.documentMut();
    const QString layerId = group.attribute(QStringLiteral("id"));
    // Both writers are UPSERTS and the records come out of them: the same click can create a pad or move
    // one that already exists, and undo has to know which. Restoring the pre-click box for a move versus
    // deleting the graphic for a create is the difference between "undo the placement" and "delete the
    // user's pad" -- which is exactly what a created-or-not bool could never have got right.
    QVector<PEDomChange> written;
    PEDomChange pinChange;
    // Named for what the fzp declares for THIS view, not for the "pin" convention: on a part whose copper
    // graphic is connector0pad, creating connector0pin would leave the declared link just as unrealized
    // as before the click.
    if (!PELink::ensurePin(doc, layerId, authoredGraphicIdFor(cid), scenePoint, PELink::pinRadius(doc), &pinChange))
        return false;
    if (pinChange.changed()) written.append(pinChange);

    bool anchored = false;
    if (!terminalId.isEmpty()) {
        PEDomChange anchorChange;
        anchored = PELink::ensureTerminal(doc, layerId, terminalId, scenePoint, &anchorChange);
        if (anchorChange.changed()) written.append(anchorChange);
    }

    // ONE Ctrl+Z takes the whole click back -- pad and anchor together, because one click is one action.
    // recordAuthoring also reloads the typed tree, which is what turns the new pad into a selectable,
    // hit-testable unit instead of DOM the engine cannot see. Dirty is set ONLY when the batch recorded:
    // a click that landed the pad exactly where it already was must not make the tab look unsaved.
    const bool recorded = m_model.recordAuthoring(written);
    if (recorded) { m_dirty = true; emit dirtyChanged(true); }
    rebuildScene();                            // the new graphic becomes a selectable unit immediately
    drawTerminalHandles();
    if (recorded) emit undoRedoChanged();
    emit linkStateChanged();
    emit connectorPlaced(cid, anchored ? terminalId : QString());
    return true;
}

void PESvgEditor::beginPlaceConnector(const QString & cid, const QString & terminalId)
{
    if (cid.isEmpty()) return;
    // Re-arming from the panel replaces the previous arm; the cursor and the panel row both follow, so a
    // stale "still placing connector3" state is impossible.
    if (!m_placeCid.isEmpty() && m_placeCid != cid) emit placeModeCancelled();
    m_placeCid = cid;
    m_placeTerminalId = terminalId;
    // The cursor IS the affordance: a crosshair says "click to put it here" before the user reads a word
    // of panel text. It also makes an armed editor recognisable from across the window.
    if (m_view) m_view->viewport()->setCursor(Qt::CrossCursor);
}

void PESvgEditor::cancelPlaceConnector()
{
    if (m_placeCid.isEmpty() && m_placeTerminalId.isEmpty()) return;
    m_placeCid.clear();
    m_placeTerminalId.clear();
    if (m_view) m_view->viewport()->unsetCursor();
    emit placeModeCancelled();
}

void PESvgEditor::setLinkProblemCount(int n)
{
    m_linkProblems = qMax(0, n);
    if (m_linkChip) m_linkChip->setProblemCount(m_linkProblems);
    relayoutLinkChip();
}

void PESvgEditor::relayoutLinkChip()
{
    if (m_linkChip == nullptr || m_view == nullptr) return;
    m_linkChip->adjustSize();
    const int margin = 6;
    // Sit under the top ruler strip when the rulers are on, so the chip never covers the measurement
    // ticks it would otherwise land on, and hug the right edge so it reads as status, not artwork.
    const int top = margin + (m_showRulers ? int(kRulerPx) : 0);
    const QSize want = m_linkChip->sizeHint();
    const int x = qMax(margin, m_view->width() - want.width() - margin);
    m_linkChip->setGeometry(x, top, want.width(), want.height());
    m_linkChip->raise();
}

bool PESvgEditor::terminalHandlePos(const QString & cid, QPointF * pos) const
{
	const QString termId = PETerminal::terminalIdForConnector(cid);
	QPointF p;
	if (PETerminal::terminalCenter(m_model.document(), termId, &p)) { if (pos) *pos = p; return true; }
	// No terminal yet: seed at the centre of the graphic this connector is linked to in this view, using
	// the SAME resolution the highlight ring uses -- so the handle and the ring can never disagree about
	// which graphic represents the connector, and both follow the fzp's declared name (on copper that is
	// usually connectorNpad, not connectorNpin, which is why the handles used to land nowhere on PCB).
	QRectF box;
	if (!connectorGraphicBox(cid, &box)) return false;
	if (pos) *pos = box.center();
	return true;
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
QDomElement PESvgEditor::terminalLayerGroup() const
{
	if (m_model.document().isNull()) return QDomElement();
	PEViewLayerMap map; map.inspect(m_model.document().documentElement());
	return map.resolveParent(m_model.document().documentElement(), ViewLayer::ViewID(m_viewId));
}
void PESvgEditor::drawTerminalHandles()
{
	for (QGraphicsEllipseItem * it : m_terminalItems) { if (it->scene()) it->scene()->removeItem(it); delete it; }
	m_terminalItems.clear();
	// First, and unconditionally: the highlight ring is not terminal-mode chrome. See its definition.
	drawConnectorHighlight();
	if (m_dimOverlay) m_dimOverlay->setTerminalLabels(QVector<QPair<QString, QPointF> >());
	if (!m_terminalEditing || !m_scene) return;
	const qreal s = (m_view && m_view->transform().m11() != 0.0) ? m_view->transform().m11() : 1.0;
	const qreal half = (kGripPx / s);
	// The state is readable at a glance, which is the whole point of the mode: a FILLED green dot is
	// a link anchored in this view, a HOLLOW red ring is a connector only seeded on its pad (still to
	// be placed), and an amber ring is the connector the Connectors dashboard just asked to show.
	const QColor anchoredCol(0x18, 0xa0, 0x4a), freeCol(0xd0, 0x30, 0x30), hiCol(0xff, 0xc4, 0x00);
	QVector<QPair<QString, QPointF> > labels;
	for (const QString & cid : m_connectorIds) {
		QPointF p;
		// No terminal AND no pad graphic means there is nothing to grab here: that is the from-scratch
		// case the dashboard reports (PELink::PinMissing) and offers to create, not something to guess
		// a position for.
		if (!terminalHandlePos(cid, &p)) continue;
		const bool anchored = isTerminalAnchored(cid);
		const bool hi = (m_highlightedConnector == cid);
		QPen pen(hi ? hiCol : (anchored ? anchoredCol : freeCol));
		pen.setCosmetic(true);
		pen.setWidthF(hi ? 2.5 : 1.2);
		auto * dot = new QGraphicsEllipseItem(QRectF(p.x() - half, p.y() - half, half * 2, half * 2));
		dot->setPen(pen);
		dot->setBrush(anchored ? QBrush(hi ? hiCol : anchoredCol) : QBrush(Qt::NoBrush));
		dot->setZValue(1002);
		m_scene->addItem(dot); m_terminalItems.append(dot);
		labels.append(qMakePair(handleLabelFor(cid), p));
	}
	if (m_dimOverlay) m_dimOverlay->setTerminalLabels(labels);
}


void PESvgEditor::setConnectorGraphicIds(const QMap<QString, QStringList> & idsByConnector)
{
	m_connectorGraphicIds = idsByConnector;
	// The ring may be up already (the shell feeds these on load, after authoring, and on every dashboard
	// refresh), so re-draw it now: feeding the ids is exactly what can make a previously unresolvable
	// connector resolvable, and the user must not have to click the row twice to see it.
	drawConnectorHighlight();
}

QStringList PESvgEditor::connectorGraphicCandidates(const QString & cid) const
{
	// Declared first: the fzp is the source of truth for which graphic carries this connector in this
	// view, and the name varies (connectorNpad on most shipped copper, connectorNpin elsewhere). The
	// conventions are only fallbacks for a part that declares nothing -- a from-scratch connector whose
	// <p> the shell has stamped but whose svg art has never been drawn.
	QStringList candidates = m_connectorGraphicIds.value(cid);
	candidates << cid + QStringLiteral("pin");
	const QString term = PETerminal::terminalIdForConnector(cid);
	if (!term.isEmpty()) candidates << term;
	candidates.removeDuplicates();
	return candidates;
}

QString PESvgEditor::authoredGraphicIdFor(const QString & cid) const
{
	const QString declared = m_connectorGraphicIds.value(cid).value(0);
	// Author under the name the fzp already declares, or realizing the link would create a graphic the
	// declaration does not point at: the cell would still read PinMissing after the user's click.
	return declared.isEmpty() ? cid + QStringLiteral("pin") : declared;
}

// The scene box of the graphic a connector is actually LINKED to in this view. This is what the highlight
// ring wraps: the user asked to see "the shape it's linked to", so the ring must land on the art the fzp
// names (<p svgId="connectorNpin"/>), not on a marker the editor invented.
bool PESvgEditor::connectorGraphicBox(const QString & cid, QRectF * box) const
{
	if (cid.isEmpty() || box == nullptr) return false;
	const QStringList candidates = connectorGraphicCandidates(cid);
	for (const QString & id : candidates) {
		const auto * node = m_model.findByRawId(id);
		if (node == nullptr) continue;
		const QRectF b = PEScene::sceneHitPath(node).boundingRect();
		// NOT QRectF::isValid(): that is false whenever width OR height is 0, which is exactly a vertical or
		// horizontal connector line -- gating on it silently drops axis-aligned art from the ring (AGENTS §1b).
		if (b.width() > 0 || b.height() > 0) { *box = b; return true; }
	}
	return false;
}

void PESvgEditor::drawConnectorHighlight()
{
	for (QGraphicsRectItem * it : m_highlightItems) { if (it->scene()) it->scene()->removeItem(it); delete it; }
	m_highlightItems.clear();
	if (m_highlightedConnector.isEmpty() || m_scene == nullptr) return;

	QRectF box;
	// Nothing to ring when this view has no graphic for the connector at all: that is PELink::PinMissing, and
	// the honest answer to it is the linker's "Place pin here" button, not a ring at a guessed position.
	if (!connectorGraphicBox(m_highlightedConnector, &box)) return;

	const qreal s = (m_view && m_view->transform().m11() != 0.0) ? m_view->transform().m11() : 1.0;
	QRectF ring = box.adjusted(-kHighlightPadPx / s, -kHighlightPadPx / s, kHighlightPadPx / s, kHighlightPadPx / s);
	// A ring needs a non-degenerate box: a connector drawn as a single hairline would otherwise produce a
	// zero-area item that Qt may not stroke at all, i.e. a highlight that highlights nothing.
	if (ring.width() < 1.0 / s) {
		const qreal cx = ring.center().x();
		ring.setCoords(cx - 0.5 / s, ring.top(), cx + 0.5 / s, ring.bottom());
	}
	if (ring.height() < 1.0 / s) {
		const qreal cy = ring.center().y();
		ring.setCoords(ring.left(), cy - 0.5 / s, ring.right(), cy + 0.5 / s);
	}

	// Cosmetic pen => one device px wide at any zoom, like every other piece of canvas chrome. No font size
	// is derived from the scale anywhere in here (docs/design/pe-performance-guardrails.md R1).
	QPen pen(QColor(0xff, 0xc4, 0x00));
	pen.setCosmetic(true);
	pen.setWidthF(2.5);
	auto * ringItem = new QGraphicsRectItem(ring);
	ringItem->setPen(pen);
	// A faint wash under the ring: a plated through-hole is authored fill:none + thick stroke (an annulus),
	// so at fit-zoom the ring alone is a couple of amber pixels and easy to miss against copper.
	ringItem->setBrush(QColor(0xff, 0xc4, 0x00, 0x30));
	ringItem->setZValue(1001);
	m_scene->addItem(ringItem);
	m_highlightItems.append(ringItem);
}


// ---- interaction -------------------------------------------------------------
void PESvgEditor::handlePress(const QPointF & scenePos)
{
	// Place mode claims the click BEFORE any hit test: the user said "put this connector here", and a
	// shape that happens to be under the cursor must not steal that click. Disarmed first, so a failed
	// place (no layer group) does not leave the editor armed with a crosshair and no explanation.
	if (!m_placeCid.isEmpty()) {
		const QString cid = m_placeCid, terminalId = m_placeTerminalId;
		cancelPlaceConnector();
		placeConnectorAt(cid, terminalId, scenePos);
		return;
	}
	// Terminal authoring: a grabbed terminal handle re-anchors a connector (independent of body select).
	if (m_terminalEditing) {
		const QString cid = hitTerminalHandle(scenePos);
		if (!cid.isEmpty()) {
			m_dragging = true; m_dragMoved = false; m_dragTerminalId = cid; m_dragSceneStart = scenePos;
			QPointF cur; terminalHandlePos(cid, &cur); m_termFrom = m_termTo = cur;
			// Grab the pre-drag DOM NOW. The drag writes the anchor rect on every mouse move, so by release
			// the values an undo needs are gone -- this snapshot is the only record of where it started.
			m_termChange = snapshotDom(m_model.document(), PETerminal::terminalIdForConnector(cid));
			// Two-way sync, as the old PE had it: grabbing a handle tells the shell WHICH connector, so the
			// Connectors dashboard selects that row instead of leaving the user to match them up by eye.
			emit connectorActivated(cid);
			return;
		}
	}
	if (!m_selectedId.isEmpty() && m_model.selected()) {
		const bool isPath = (m_model.selectedKind() == QLatin1String("path"));
		if (isPath) {
			const qreal s = (m_view && m_view->transform().m11() != 0.0) ? m_view->transform().m11() : 1.0;
			const int a = hitAnchorGrip(scenePos, kGripPx / s);
			if (a >= 0) {
				m_dragging = true; m_dragAnchor = a; m_dragMoved = false;
				m_dragSceneStart = scenePos; m_dragDeltaScene = QPointF(0, 0);
				return;
			}
		} else if (m_model.selectedResizable()) {
			const int grip = hitResizeGrip(scenePos);
			if (grip != GripNone) {
				m_dragging = true; m_draggingResize = true; m_dragGrip = grip; m_dragMoved = false;
				m_dragSceneStart = scenePos; m_dragDeltaScene = QPointF(0, 0);
				m_resizeOrigin = selectionRect();
				m_resizeOriginL = m_resizeOrigin.left(); m_resizeOriginT = m_resizeOrigin.top();
				m_resizeOriginR = m_resizeOrigin.right(); m_resizeOriginB = m_resizeOrigin.bottom();
				m_snapGuides.clear();
				m_snapTargets = m_snapEnabled ? snapTargets() : QVector<PEAlign::SnapTarget>();
				updateSnapGuides();
				return;
			}
		}
	}
	const QString id = m_model.hitSelect(scenePos);
	m_selectedId = id;
	m_dragging = !id.isEmpty();
	m_dragMoved = false;
	m_dragSceneStart = scenePos;
	m_dragDeltaScene = QPointF(0, 0);
	m_snapGuides.clear();
	m_snapTargets = (m_dragging && m_snapEnabled) ? snapTargets() : QVector<PEAlign::SnapTarget>();
	updateSnapGuides();
	if (!id.isEmpty()) {
		emit elementSelected(id);
		emit selectionInfo(QStringLiteral("%1 · %2 · %3")
			.arg(id, m_model.selectedKind(), PEUnits::formatBox(selectionRect(), m_units)));
	} else {
		emit elementSelected(QString());
		emit selectionInfo(QString());
	}
	updateSelectionVisual();
}

void PESvgEditor::handleMove(const QPointF & scenePos)
{
	if (!m_dragTerminalId.isEmpty()) {
		if (!m_dragging) return;
		m_dragMoved = true;
		QPointF p = scenePos;
		if (m_snapEnabled && m_gridPx > 0.0)
			p = QPointF(qRound(p.x() / m_gridPx) * m_gridPx, qRound(p.y() / m_gridPx) * m_gridPx);
		m_termTo = p;
		const QDomElement group = terminalLayerGroup();
		if (!group.isNull())
			PETerminal::setTerminalRect(m_model.documentMut(), group.attribute("id"),
			                            PETerminal::terminalIdForConnector(m_dragTerminalId), p);
		updateSelectionVisual();
		return;
	}
	if (!m_dragging || m_selectedId.isEmpty()) return;
	m_dragMoved = true;
	if (m_draggingResize) {
		const QPointF delta = scenePos - m_dragSceneStart;
		qreal L = m_resizeOriginL, R = m_resizeOriginR, T = m_resizeOriginT, B = m_resizeOriginB;
		if (m_dragGrip & GripLeft)   L += delta.x();
		if (m_dragGrip & GripRight)  R += delta.x();
		if (m_dragGrip & GripTop)    T += delta.y();
		if (m_dragGrip & GripBottom) B += delta.y();
		const qreal tol = m_snapEnabled ? snapTolerance() : 0.0;
		qreal fixedDelta = 0.0; PEAlign::Guide gMoved, gFixed;
		if (m_dragGrip & (GripLeft | GripRight)) {
			const bool gl = (m_dragGrip & GripLeft) != 0;
			const qreal snapped = PEAlign::snapResizeEdge(true, gl ? L : R, gl ? R : L,
				m_snapEnabled ? m_snapTargets : QVector<PEAlign::SnapTarget>(),
				tol, m_snapEnabled ? m_gridPx : 0.0, &fixedDelta, &gMoved, &gFixed);
			if (gl) { L = snapped; R += fixedDelta; } else { R = snapped; L += fixedDelta; }
		} else {
			const bool gt = (m_dragGrip & GripTop) != 0;
			const qreal snapped = PEAlign::snapResizeEdge(false, gt ? T : B, gt ? B : T,
				m_snapEnabled ? m_snapTargets : QVector<PEAlign::SnapTarget>(),
				tol, m_snapEnabled ? m_gridPx : 0.0, &fixedDelta, &gMoved, &gFixed);
			if (gt) { T = snapped; B += fixedDelta; } else { B = snapped; T += fixedDelta; }
		}
		const bool verticalGrip = (m_dragGrip & (GripLeft | GripRight)) != 0;
		const QRectF nb = QRectF(QPointF(L, T), QPointF(R, B)).normalized();
		const QPointF extent = verticalGrip ? QPointF(nb.top(), nb.bottom()) : QPointF(nb.left(), nb.right());
		m_snapGuides.clear();
		const bool movedSnapped = !gMoved.targetId.isEmpty() || gMoved.position != 0.0;
		if (movedSnapped) { PEAlign::Guide g = gMoved; g.extent = extent; m_snapGuides.append(g); }
		if (!gFixed.targetId.isEmpty()) { PEAlign::Guide g = gFixed; g.extent = extent; m_snapGuides.append(g); }
		// Preview only: stash the live (snapped) scene box and offset the selection chrome; the actual DOM
		// resize is committed exactly once on release (so undo reverts the whole resize as ONE step).
		m_dragResizeLive = QRectF(QPointF(L, T), QPointF(R, B)).normalized();
		updateSnapGuides();
		updateSelectionVisual();
		emit snapGuidesChanged(m_snapGuides);
		return;
	}
	// Body/move preview: offset the item by the (snapped) scene delta; commit converts to local on release.
	m_dragDeltaScene = scenePos - m_dragSceneStart;
	if (m_snapEnabled && !m_snapTargets.isEmpty()) {
		const QRectF cur = selectionRect();
		if (cur.isValid()) {
			const QRectF proposed = PEAlign::applyDelta(cur, m_dragDeltaScene);
			const PEAlign::AlignResult r = PEAlign::snapMove(cur, proposed, m_snapTargets, snapTolerance(), m_gridPx, proposed.topLeft());
			m_dragDeltaScene = m_dragDeltaScene + QPointF(r.xDelta, r.yDelta);
			m_snapGuides = r.guides;
		} else m_snapGuides.clear();
	} else m_snapGuides.clear();
	updateSnapGuides();
	movePreviewTo(m_dragDeltaScene);
	emit snapGuidesChanged(m_snapGuides);
}


void PESvgEditor::handleRelease(const QPointF & scenePos)
{
	if (!m_dragging) return;
	m_dragging = false;

	if (!m_dragTerminalId.isEmpty()) {
		const QString cid = m_dragTerminalId; m_dragTerminalId.clear();
		const QPointF to = m_termTo, from = m_termFrom;
		const QDomElement group = terminalLayerGroup();
		// The record taken at press is consumed here either way: a drag that ends where it began wrote
		// nothing, and a stale record must never be settled by the NEXT gesture.
		PEDomChange dragChange = m_termChange;
		m_termChange = PEDomChange();
		if (to == from || group.isNull()) {
			// Nothing to record -- but the LIVE drag rewrote the rect on every mouse-move event, so a no-op
			// has to be ROLLED BACK, not merely left unrecorded: releasing where you pressed would otherwise
			// leave the anchor sitting at the furthest point the pointer wandered to. Restore the pre-drag
			// markup verbatim with the same primitive undo uses; re-deriving it by writing `from` back would
			// leave cosmetically different numbers (and, for a locator rect, a half-size offset) in a file the
			// user never changed. A handle with no rect at press snapshotted before == null, so a rect the tap
			// created comes back out too -- a tap must not author art.
			if (!dragChange.id.isEmpty()) {
				restoreDomChange(m_model.documentMut().documentElement(), dragChange, /*forward=*/false);
			} else if (!group.isNull()) {
				PETerminal::setTerminalRect(m_model.documentMut(), group.attribute("id"),
				                            PETerminal::terminalIdForConnector(cid), from);
			}
			reloadTree(); syncSelection();
			emit linkStateChanged();   // the dashboard re-reads PELink::build off this
			return;
		}
		PETerminal::setTerminalRect(m_model.documentMut(), group.attribute("id"),
		                            PETerminal::terminalIdForConnector(cid), to);
		// Settle the press snapshot against where the drag ended: THAT is the record of the whole drag, and
		// it goes on the stack as one step (not one per mouse-move event). A drag that lands back on its own
		// start point settles to no change and pushes nothing -- a seed must not look like an edit.
		settleDom(&dragChange, m_model.document());
		const bool recorded = m_model.recordAuthoring({ dragChange });
		// PE-11c: recorded OR not, the typed tree was re-read (recordAuthoring reloads internally), so the
		// scene must be rebuilt over it before a paint touches the old items' freed nodes.
		if (!recorded) reloadTree();
		else { m_dirty = true; rebuildScene(); }   // the anchor moved in the raw svg; the close prompt must fire
		syncSelection(); updateSelectionVisual();
		if (recorded) emit dirtyChanged(true);
		emit undoRedoChanged();
		emit linkStateChanged();   // the dashboard re-reads PELink::build off this
		return;
	}

	const QString id = m_selectedId;
	if (id.isEmpty() || !m_model.selected()) return;
	if (!m_dragMoved) m_dragDeltaScene = scenePos - m_dragSceneStart;

	// Anchor node edit.
	if (m_dragAnchor >= 0) {
		const int seg = m_dragAnchor; m_dragAnchor = -1;
		const QVector<QPointF> before = m_model.selectedAnchors();   // local
		const QTransform inv = m_model.selectedComposed().inverted();
		const QPointF fromLocal = (seg < before.count()) ? before.at(seg) : QPointF();
		const QPointF toLocal = inv.map(scenePos);
		if (m_model.editSelectedAnchor(seg, toLocal)) { syncSelection(); rebuildScene(); }
		clearSnapState();
		return;
	}
	// Resize commit.
	if (m_draggingResize) {
		m_draggingResize = false;
		const int grip = m_dragGrip; m_dragGrip = GripNone;
		const QPointF delta = scenePos - m_dragSceneStart;
		qreal L = m_resizeOriginL, R = m_resizeOriginR, T = m_resizeOriginT, B = m_resizeOriginB;
		if (grip & GripLeft)   L += delta.x();
		if (grip & GripRight)  R += delta.x();
		if (grip & GripTop)    T += delta.y();
		if (grip & GripBottom) B += delta.y();
		if (m_snapEnabled) {
			const qreal tol = snapTolerance(); qreal fixedDelta = 0.0;
			if (grip & (GripLeft | GripRight)) {
				const bool gl = (grip & GripLeft) != 0;
				const qreal snapped = PEAlign::snapResizeEdge(true, gl ? L : R, gl ? R : L, m_snapTargets, tol, m_gridPx, &fixedDelta);
				if (gl) { L = snapped; R += fixedDelta; } else { R = snapped; L += fixedDelta; }
			} else {
				const bool gt = (grip & GripTop) != 0;
				const qreal snapped = PEAlign::snapResizeEdge(false, gt ? T : B, gt ? B : T, m_snapTargets, tol, m_gridPx, &fixedDelta);
				if (gt) { T = snapped; B += fixedDelta; } else { B = snapped; T += fixedDelta; }
			}
		}
		const QRectF toScene = QRectF(QPointF(L, T), QPointF(R, B)).normalized();
		const QTransform inv = m_model.selectedComposed().inverted();
		if (m_model.resizeSelectedTo(inv.map(toScene).boundingRect())) { syncSelection(); rebuildScene(); emit selectionResized(); }
		clearSnapState();
		return;
	}
	// Body move commit: convert the (snapped) scene delta into local and commit through the typed primitive.
	const QPointF sceneDelta = m_dragDeltaScene;
	if (qAbs(sceneDelta.x()) < 1e-6 && qAbs(sceneDelta.y()) < 1e-6) { clearSnapState(); return; }
	const QTransform inv = m_model.selectedComposed().inverted();
	const QPointF localDelta = inv.map(QPointF(sceneDelta.x(), sceneDelta.y())) - inv.map(QPointF(0, 0));
	if (m_model.moveSelectedBy(localDelta)) { syncSelection(); rebuildScene(); emit selectionResized(); }
	clearSnapState();
}


// ---- authoring ---------------------------------------------------------------
QStringList PESvgEditor::creatableKinds()
{
	return { QStringLiteral("rect"), QStringLiteral("circle"), QStringLiteral("ellipse"),
	         QStringLiteral("line"), QStringLiteral("polyline"), QStringLiteral("polygon"),
	         QStringLiteral("path"), QStringLiteral("text") };
}
QStringList PESvgEditor::availableLayers() const
{
	if (m_model.document().isNull()) return {};
	PEViewLayerMap map; map.inspect(m_model.document().documentElement());
	const QList<QString> ids = map.layerIdsFor(ViewLayer::ViewID(m_viewId));
	return QStringList(ids.begin(), ids.end());
}
// The group a new graphic belongs in: the view's layer group, routed via PEViewLayerMap so art lands inside
// the part's layer structure (a graphic at the <svg> root would be filtered out of the view). An explicit
// target layer wins, but only if a group with that id exists (unknown -> refuse, never mis-file at the root).
static QDomElement createParentFor(PESvgEditor * editor, const QDomElement & root, const QString & targetLayer)
{
	PEViewLayerMap map; map.inspect(root);
	const ViewLayer::ViewID viewID = ViewLayer::ViewID(editor->viewID());
	if (!targetLayer.isEmpty()) {
		if (!map.layerIdsFor(viewID).contains(targetLayer)) return QDomElement();
		QDomElement exact;
		std::function<void(const QDomElement &)> find = [&](const QDomElement & e) {
			for (QDomElement g = e.firstChildElement(QStringLiteral("g")); !g.isNull(); g = g.nextSiblingElement(QStringLiteral("g"))) {
				if (g.attribute(QStringLiteral("id")) == targetLayer) { exact = g; return; }
				find(g); if (!exact.isNull()) return;
			}
		};
		find(root);
		return exact;
	}
	QDomElement parent = map.resolveParent(root, viewID);
	if (parent.isNull() && map.resolveParent(root, ViewLayer::UnknownView).isNull()) {
		for (QDomElement c = root.firstChildElement(); !c.isNull(); c = c.nextSiblingElement())
			if (c.tagName().compare(QLatin1String("g"), Qt::CaseInsensitive) == 0) return c;
	}
	return parent;
}
QRectF PESvgEditor::defaultCreateBox() const
{
	QRectF base = m_scene->sceneRect();
	if (base.isEmpty()) base = QRectF(0, 0, 100, 100);
	const qreal side = qMax(1.0, qMin(base.width(), base.height()) / 10.0);
	QRectF box(base.center().x() - side / 2.0, base.center().y() - side / 2.0, side, side);
	if (m_gridPx > 0.0 && std::isfinite(m_gridPx)) {
		box.moveTo(std::round(box.left() / m_gridPx) * m_gridPx, std::round(box.top() / m_gridPx) * m_gridPx);
	}
	return box;
}
QString PESvgEditor::createGraphic(const QString & kind, const QRectF & boxPx, const QString & targetLayer)
{
	if (m_model.document().isNull()) return QString();
	const QDomElement root = m_model.document().documentElement();
	if (root.isNull() || !creatableKinds().contains(kind)) return QString();
	QDomElement parent = createParentFor(this, root, targetLayer);
	if (parent.isNull()) return QString();
	QRectF b = boxPx; if (b.isEmpty()) b = defaultCreateBox();
	const qreal w = b.width(), h = b.height();
	QDomDocument & doc = m_model.documentMut();
	QDomElement el = doc.createElement(kind);
	const QString defStroke = QStringLiteral("#000000");
	if (kind == QLatin1String("rect")) {
		el.setAttribute(QStringLiteral("x"), b.left()); el.setAttribute(QStringLiteral("y"), b.top());
		el.setAttribute(QStringLiteral("width"), w); el.setAttribute(QStringLiteral("height"), h);
		el.setAttribute(QStringLiteral("fill"), QStringLiteral("none"));
		el.setAttribute(QStringLiteral("stroke"), defStroke); el.setAttribute(QStringLiteral("stroke-width"), QStringLiteral("0.1"));
	} else if (kind == QLatin1String("circle")) {
		el.setAttribute(QStringLiteral("cx"), b.center().x()); el.setAttribute(QStringLiteral("cy"), b.center().y());
		el.setAttribute(QStringLiteral("r"), qMax(w, h) / 2.0);
		el.setAttribute(QStringLiteral("fill"), QStringLiteral("none"));
		el.setAttribute(QStringLiteral("stroke"), defStroke); el.setAttribute(QStringLiteral("stroke-width"), QStringLiteral("0.1"));
	} else if (kind == QLatin1String("ellipse")) {
		el.setAttribute(QStringLiteral("cx"), b.center().x()); el.setAttribute(QStringLiteral("cy"), b.center().y());
		el.setAttribute(QStringLiteral("rx"), w / 2.0); el.setAttribute(QStringLiteral("ry"), h / 2.0);
		el.setAttribute(QStringLiteral("fill"), QStringLiteral("none"));
		el.setAttribute(QStringLiteral("stroke"), defStroke); el.setAttribute(QStringLiteral("stroke-width"), QStringLiteral("0.1"));
	} else if (kind == QLatin1String("line")) {
		el.setAttribute(QStringLiteral("x1"), b.left()); el.setAttribute(QStringLiteral("y1"), b.top());
		el.setAttribute(QStringLiteral("x2"), b.right()); el.setAttribute(QStringLiteral("y2"), b.bottom());
		el.setAttribute(QStringLiteral("stroke"), defStroke); el.setAttribute(QStringLiteral("stroke-width"), QStringLiteral("0.1"));
	} else if (kind == QLatin1String("polyline") || kind == QLatin1String("polygon")) {
		const QString pts = QStringLiteral("%1,%2 %3,%4 %5,%6 %7,%8")
			.arg(b.left()).arg(b.top()).arg(b.right()).arg(b.top()).arg(b.right()).arg(b.bottom()).arg(b.left()).arg(b.bottom());
		el.setAttribute(QStringLiteral("points"), pts);
		el.setAttribute(QStringLiteral("fill"), QStringLiteral("none"));
		el.setAttribute(QStringLiteral("stroke"), defStroke); el.setAttribute(QStringLiteral("stroke-width"), QStringLiteral("0.1"));
	} else if (kind == QLatin1String("path")) {
		const QString d = QStringLiteral("M%1,%2L%3,%2L%3,%4L%1,%4Z").arg(b.left()).arg(b.top()).arg(b.right()).arg(b.bottom());
		el.setAttribute(QStringLiteral("d"), d);
		el.setAttribute(QStringLiteral("fill"), QStringLiteral("none"));
		el.setAttribute(QStringLiteral("stroke"), defStroke);
		el.setAttribute(QStringLiteral("stroke-width"), QString::number(qMax(0.25, qMin(b.width(), b.height()) * 0.02)));
	} else if (kind == QLatin1String("text")) {
		el.setAttribute(QStringLiteral("x"), b.left()); el.setAttribute(QStringLiteral("y"), b.bottom());
		el.setAttribute(QStringLiteral("font-size"), QStringLiteral("0.8"));
		el.setAttribute(QStringLiteral("fill"), QStringLiteral("#000000"));
		el.appendChild(doc.createTextNode(QStringLiteral("text")));
	} else return QString();
	int n = 1; QString id;
	std::function<const QDomElement(const QDomElement&, const QString&)> exists = [&](const QDomElement & e, const QString & q)->QDomElement{
		if (e.attribute(QStringLiteral("id")) == q) return e;
		for (QDomElement c = e.firstChildElement(); !c.isNull(); c = c.nextSiblingElement()) { QDomElement f = exists(c, q); if(!f.isNull()) return f; }
		return QDomElement();
	};
	do { id = QStringLiteral("graphic_%1_%2").arg(kind).arg(n++); } while (!exists(root, id).isNull());
	el.setAttribute(QStringLiteral("id"), id);
	const QString newId = m_model.domAppendChild(parent, el);
	m_selectedId = newId; syncSelection(); rebuildScene(); updateSelectionVisual();
	return newId;
}
bool PESvgEditor::deleteGraphic(const QString & id)
{
	if (id.isEmpty() || m_model.document().isNull()) return false;
	if (!m_model.domRemoveById(id)) return false;
	syncSelection(); rebuildScene(); return true;
}
QString PESvgEditor::moveSelectedToLayer(const QString & targetLayer)
{
	if (m_model.document().isNull() || targetLayer.isEmpty() || m_selectedId.isEmpty()) return QString();
	if (!m_model.moveSelectedToLayer(targetLayer)) return QString();
	syncSelection(); rebuildScene(); updateSelectionVisual();
	return m_selectedId;
}
QString PESvgEditor::insertGraphic(const QDomElement & source, const QString & targetLayer, const QString & idPrefix)
{
	if (m_model.document().isNull() || source.isNull()) return QString();
	const QDomElement root = m_model.document().documentElement();
	if (root.isNull()) return QString();
	const QString srcId = source.attribute(QStringLiteral("id"));
	if (source.tagName().compare(QLatin1String("g"), Qt::CaseInsensitive) == 0 && !srcId.isEmpty()) {
		for (QDomElement c = root.firstChildElement(); !c.isNull(); c = c.nextSiblingElement())
			if (c == source) return QString();   // source IS a top-level layer group
	}
	QDomElement parent = createParentFor(this, root, targetLayer);
	if (parent.isNull()) return QString();
	const QString newId = m_model.domAppendChild(parent, source.cloneNode().toElement());
	m_selectedId = newId; syncSelection(); rebuildScene(); updateSelectionVisual();
	(void)idPrefix;
	return newId;
}
QString PESvgEditor::duplicateSelected(const QPointF & offset)
{
	if (m_selectedId.isEmpty()) return QString();
	const QDomElement root = m_model.document().documentElement();
	QDomElement sel; std::function<const QDomElement(const QDomElement&, const QString&)> f=[&](const QDomElement&e,const QString&q)->QDomElement{
		if(e.attribute(QStringLiteral("id"))==q)return e; for(QDomElement c=e.firstChildElement();!c.isNull();c=c.nextSiblingElement()){QDomElement g=f(c,q);if(!g.isNull())return g;} return QDomElement();};
	sel = f(root, m_selectedId);
	if (sel.isNull()) return QString();
	const QString parentId = sel.parentNode().toElement().attribute(QStringLiteral("id"));
	// Clone + nudge + append as ONE undoable Create (the nudge writes the clone's own attrs, not a second step).
	const QString newId = m_model.domCloneAppend(m_selectedId, QStringLiteral("ins_"), offset);
	if (newId.isEmpty()) return QString();
	m_model.selectById(newId); m_selectedId = newId; syncSelection();
	rebuildScene(); updateSelectionVisual();
	return newId;
}


// ---- R4 zoom -----------------------------------------------------------------
qreal PESvgEditor::setZoom(qreal scale, const QPointF & pivotScenePt)
{
	if (!std::isfinite(scale)) return m_zoom;
	const qreal want = qBound(kZoomMin, scale, kZoomMax);
	if (m_view == nullptr || m_view->viewport()->width() <= 1 || m_view->viewport()->height() <= 1) { m_zoom = want; return m_zoom; }
	const QPointF vp = m_view->mapFromScene(pivotScenePt);
	m_view->setTransform(QTransform().scale(want, want));
	m_view->centerOn(pivotScenePt);
	m_view->translate(m_view->viewport()->width() / 2.0 - vp.x(), m_view->viewport()->height() / 2.0 - vp.y());
	m_zoom = want; m_fitState = -1;
	if (m_view) m_view->viewport()->update();
	return m_zoom;
}
qreal PESvgEditor::zoomBy(qreal factor, const QPointF & pivotScenePt)
{
	if (!std::isfinite(factor) || factor <= 0.0) return m_zoom;
	return setZoom(m_zoom * factor, pivotScenePt);
}
qreal PESvgEditor::minZoom() { return kZoomMin; }
qreal PESvgEditor::maxZoom() { return kZoomMax; }
qreal PESvgEditor::viewTransformScale() const { return m_view ? m_view->transform().m11() : 1.0; }
QPointF PESvgEditor::viewMapFromScene(const QPointF & scenePt) const { return m_view ? m_view->mapFromScene(scenePt) : QPointF(0, 0); }
int PESvgEditor::viewportW() const { return m_view ? m_view->viewport()->width() : 0; }
int PESvgEditor::viewportH() const { return m_view ? m_view->viewport()->height() : 0; }
qreal PESvgEditor::sceneW() const { return m_scene ? m_scene->sceneRect().width() : 0.0; }
qreal PESvgEditor::sceneH() const { return m_scene ? m_scene->sceneRect().height() : 0.0; }
QPointF PESvgEditor::sceneCentreForZoom() const { return m_scene ? m_scene->sceneRect().center() : QPointF(0, 0); }
void PESvgEditor::zoomActualSize()
{
	// "Actual size" == the size the app renders the part at: its svg width/height converted to inches and
	// scaled by SVGDPI (90 user units/inch), so the on-canvas scale is physicalDpiX()/SvgDpi device px per
	// user unit -- matching the app's MainWindow::actualSize() (absoluteZoom(dpi*100/SVGDPI)). A user unit is
	// 1/90 inch, so scale 1.0 is NOT actual size (it would be ~90x too big); asserting dpi/SvgDpi is the point.
	int dpi = physicalDpiX();
	if (dpi <= 0) dpi = 96;
	const qreal want = static_cast<qreal>(dpi) / PEUnits::SvgDpi;
	setZoom(want, m_scene ? m_scene->sceneRect().center() : QPointF(0, 0));
}
void PESvgEditor::fitToWindow()
{
	if (m_scene->sceneRect().isEmpty()) return;
	m_view->fitInView(m_scene->sceneRect(), Qt::KeepAspectRatio);
	const qreal fitted = m_view->transform().m11();
	if (fitted > 0.0 && std::isfinite(fitted)) m_zoom = fitted;
	m_fitState = 1;
	m_needInitialFit = false;
}
void PESvgEditor::fitToWindowIfPending()
{
	if (m_needInitialFit && m_view->viewport()->width() > 1 && m_view->viewport()->height() > 1) fitToWindow();
}
void PESvgEditor::resizeEvent(QResizeEvent * event)
{
	QWidget::resizeEvent(event);
	// PE-11a: refreshChrome carries the whole re-pin contract (link chip, overlay geometry, ruler bands,
	// viewport repaint). Calling only relayoutLinkChip here left the overlay -- and everything pinned to
	// it -- holding the rectangle it was constructed with, which is the stale top strip.
	refreshChrome();
	if (m_needInitialFit && m_view->viewport()->width() > 1 && m_view->viewport()->height() > 1) fitToWindow();
}
void PESvgEditor::showEvent(QShowEvent * event)
{
	QWidget::showEvent(event);
	// PE-11a: a tab switch SHOWS this widget without resizing it, so everything resizeEvent re-pins --
	// the device-pinned link chip and the ruler bands -- must be re-pinned here too, and the viewport
	// forced to repaint. Without this the incoming tab keeps the previous page's pixels in its top
	// strip until a window resize happens to fix it, and the next tab switch brings it back. That is
	// exactly the reported "resize fixes it, changing tabs regresses it".
	refreshChrome();
	if (m_needInitialFit && m_view->viewport()->width() > 1 && m_view->viewport()->height() > 1) fitToWindow();
}
void PESvgEditor::refreshChrome()
{
	relayoutLinkChip();                                  // same contract as resizeEvent, on the show path
	// PE-11a: the overlay is a plain child with an EXPLICIT geometry set once at construction, so after
	// any resize (or a tab switch into a differently-sized page) it -- and the ruler bands pinned to it --
	// keep the rectangle they were built with. Re-pin it to the view, then re-lay-out the bands.
	if (m_view && m_dimOverlay) m_dimOverlay->setGeometry(m_view->rect());
	if (m_dimOverlay) m_dimOverlay->forceRelayout();     // re-pin the ruler bands to the current viewport
	if (m_view) { m_view->viewport()->update(); m_view->update(); }
}
QRect PESvgEditor::dimOverlayGeometry() const { return m_dimOverlay ? m_dimOverlay->geometry() : QRect(); }

// ---- file --------------------------------------------------------------------
QString PESvgEditor::uniquePartFile(const QString & currentPath)
{
	QFileInfo fi(currentPath);
	const QString dir = fi.absolutePath();
	const QString suffix = fi.suffix();
	QString base = fi.completeBaseName();
	if (base.isEmpty()) base = QStringLiteral("part");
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
	// Gate on isDirty(), NOT on m_dirty. The first cut of the fix corrected isDirty() and left this line
	// reading the raw flag, so the numeric-edit-does-not-prompt data loss survived the fix that claimed to
	// close it -- found by driving the real window (PE_BENCH_DIRTY + a WM close request), because every
	// golden up to that point asserted isDirty() rather than what closeEvent actually consults.
	if (!isDirty()) return true;
	auto ret = QMessageBox::question(parent, QObject::tr("Unsaved changes"),
	                                QObject::tr("You have unsaved changes. Save before closing?"),
	                                QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Save);
	if (ret == QMessageBox::Cancel) return false;
	if (ret == QMessageBox::Save) {
		if (!saveToPath()) {
			const QString start = m_filepath.isEmpty() ? QDir::homePath() : QFileInfo(m_filepath).absolutePath();
			const QString path = QFileDialog::getSaveFileName(parent, QObject::tr("Save As"), start, QObject::tr("SVG images (*.svg);;All files (*)"));
			if (path.isEmpty() || !saveToPath(path)) return false;
		}
	}
	return true;
}
int PESvgEditor::viewID() const { return m_viewId; }
bool PESvgEditor::saveToPath(const QString & path)
{
	const QString target = path.isEmpty() ? m_filepath : path;
	if (target.isEmpty()) return false;
	if (m_model.document().isNull()) return false;
	if (!TextUtils::writeUtf8(target, m_model.document().toString(0))) return false;
	m_filepath = target;
	m_model.setDirty(false);
	m_dirty = false;
	emit dirtyChanged(false);
	emit undoRedoChanged();
	emit saved(target);
	return true;
}


qreal PESvgEditor::snapTolerance() const
{
	const qreal s = (m_view && m_view->transform().m11() != 0.0) ? m_view->transform().m11() : 1.0;
	return kSnapPx / s;
}

void PESvgEditor::undo()
{
	if (!m_model.undo()) return;
	m_dirty = m_model.dirty();
	syncSelection();
	rebuildScene();
	// Undo can create or destroy a LINK (place / clear / drag an anchor are all undoable now), so the
	// per-tab chip and the linker dock must re-read PELink::build rather than keep counting a state the
	// canvas no longer has.
	emit dirtyChanged(m_dirty);
	emit linkStateChanged();
	// undoRedoChanged() is NOT emitted here: syncSelection() above is what announces history
	// changes to the shell (PEMainWindow connects it to updateEditActions), and
	// undoRedo_announcesHistoryEnablement pins that it does -- an extra emit here would just
	// double every menu refresh.
}
void PESvgEditor::redo()
{
	if (!m_model.redo()) return;
	m_dirty = m_model.dirty();
	syncSelection();
	rebuildScene();
	emit dirtyChanged(m_dirty);
	emit linkStateChanged();
	// undoRedoChanged() travels from syncSelection() above -- see undo(); it is not repeated
	// here, and undoRedo_announcesHistoryEnablement pins that the shell still hears about it.
}


// The engine (typed-tree) scene box of the leaf whose id == id, or an empty rect. This is the source of
// truth the editor renders/selects by; tests read it so their expectations match what the renderer draws.
QRectF PESvgEditor::sceneBoundsOf(const QString & id) const {
	PEGraphicsElement * n = m_model.findByRawId(id); if (!n) return QRectF();
	if (auto * g = dynamic_cast<PEGeometryElement*>(n)) { QPainterPath p; if (localPath(*g,p)) return PEScene::composedTransform(n).map(p).boundingRect(); return QRectF(); }
	if (auto * t = dynamic_cast<PETextElement*>(n)) return PEScene::composedTransform(n).map(t->localBounds()).boundingRect();
	return QRectF();
}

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

#include "peselfpaintitem.h"

#include <QPainter>
#include <QPainterPath>
#include <QPainterPathStroker>
#include <QStyleOptionGraphicsItem>
#include <QGraphicsScene>
#include <QGraphicsItem>
#include <QRegularExpression>
#include <QHash>
#include <QFont>
#include <QFontMetricsF>

#include "petransform.h"

// ---- style decode (the raw fill/stroke -> brush/pen logic PEGraphicsItem used, ItemBase-free) ----------

// Resolve one presentation property the way SVG actually defines it: on the element, else inherited from
// the nearest ancestor that declares it, else `fallback`.
//
// Crucially, a value may be carried either as a real attribute (stroke="#000") OR inside the CSS `style`
// attribute (style="fill:none;stroke:#000;stroke-width:1px"). Fritzing's own loader lifts the `style`
// properties into attributes (TextUtils::fixStyleAttribute) before rendering, but the sole-renderer works on
// the raw source-of-truth DOM, so it must read `style=` itself. A huge share of shipped library art -- the
// entire icon set included -- declares its colour ONLY in `style=`, so reading attributes alone resolved to
// NoPen+NoBrush and painted the art literally invisible: the persistent "Icon tab shows nothing" and blank
// schematic were this, not a planner or filter bug. A real attribute wins over `style=` per SVG's cascade.
// Resolve one presentation property the way SVG actually defines it: on the element, else inherited from
// the nearest ancestor that declares it, else `fallback`.
//
// The style value is matched with a regex, and the regex for a given property is COMPILED ONCE and cached
// (the old code constructed a QRegularExpression on EVERY property read). That is the real cause of the PCB
// "absurd" lag: shape() and boundingRect() call styleOf() on every hit-test and every repaint, and rebuildScene()
// (run on load, on EVERY commit, and on EVERY undo/redo) re-adds all ~18 PCB items, each of which re-runs
// shape()/boundingRect() -> a regex COMPILE per ancestor per primitive, thousands of times per rebuild. Qt also
// fires ItemChanged on every added item (Qt re-tests items under the item's rect when one moves) -> shape() per
// existing item -> the same storm. A per-thread static cache keyed by the (few, fixed) property names collapses
// every compile after the first into an O(1) hash lookup.
static QRegularExpression styleRegexFor(const QString & prop)
{
	static QHash<QString, QRegularExpression> cache;
	auto it = cache.constFind(prop);
	if (it != cache.constEnd()) return it.value();
	const QRegularExpression re(QStringLiteral("(^|[;\\s])%1\\s*:\\s*([^;]*)").arg(QRegularExpression::escape(prop)));
	cache.insert(prop, re);
	return re;
}

static QString propFromStyle(const QDomElement & e, const QString & prop)
{
	const QString style = e.attribute(QStringLiteral("style"));
	if (style.isEmpty()) return QString();
	// Match "prop : value" up to the next ';', tolerant of whitespace. Anchor on a non-identifier char so
	// "stroke" does not also match "stroke-width" (the leading class must not be a word char or '-').
	const QRegularExpressionMatch m = styleRegexFor(prop).match(style);
	return m.hasMatch() ? m.captured(2).trimmed() : QString();
}

static QString styleOf(const QDomElement & el, const QString & prop, const QString & fallback)
{
	for (QDomElement e = el; !e.isNull(); e = e.parentNode().toElement()) {
		const QString v = e.attribute(prop);           // real attribute wins (SVG cascade)
		if (!v.isEmpty()) return v;
		const QString s = propFromStyle(e, prop);       // else lift it out of the CSS style= attribute
		if (!s.isEmpty()) return s;
	}
	// SVG initial values for the presentation properties we honour. The default fill is BLACK and the
	// default stroke is NONE -- a shape that declares neither still fills black in a browser, and text fills
	// black unless told otherwise. Returning the raw `fallback` (empty) here made such art resolve to
	// NoBrush+NoPen and draw nothing; that is a classic "renders blank but the geometry is fine" trap.
	if (fallback.isEmpty()) {
		if (prop == QLatin1String("fill")) return QStringLiteral("black");
		if (prop == QLatin1String("stroke")) return QStringLiteral("none");
		if (prop == QLatin1String("stroke-width")) return QStringLiteral("1");
	}
	return fallback;
}

static Qt::FillRule fillRuleOf(const QDomElement & el) {
	const QString fr = styleOf(el, QStringLiteral("fill-rule"), QString());
	if (fr.compare(QStringLiteral("evenodd"), Qt::CaseInsensitive) == 0) return Qt::OddEvenFill;
	return Qt::WindingFill;
}

static void paintOne(QPainter * p, const QDomElement & el, const QPainterPath & path, const QString & displayColor) {
	const QString stroke = styleOf(el, QStringLiteral("stroke"), QString());
	bool sok = false;
	// stroke-width inherits too (attr or style=); a width that never resolves stays hairline.
	const double swv = styleOf(el, QStringLiteral("stroke-width"), QString()).toDouble(&sok);
	QPen pen;
	if (!stroke.isEmpty() && stroke.compare(QStringLiteral("none"), Qt::CaseInsensitive) != 0) {
		pen.setColor(displayColor.isEmpty() ? QColor(stroke) : QColor(displayColor));
		pen.setWidthF(sok ? swv : 0.0);
	} else {
		pen.setStyle(Qt::NoPen);
	}
	const QString fill = styleOf(el, QStringLiteral("fill"), QString());
	QBrush brush;
	if (fill.isEmpty() || fill.compare(QStringLiteral("none"), Qt::CaseInsensitive) == 0) {
		brush.setStyle(Qt::NoBrush);
	} else {
		brush = QBrush(displayColor.isEmpty() ? QColor(fill) : QColor(displayColor));
		brush.setStyle(Qt::SolidPattern);
	}
	QPainterPath styled = path;
	styled.setFillRule(fillRuleOf(el));
	p->setPen(pen);
	p->setBrush(brush);
	// A stroke-less, fill-less primitive would otherwise be stroked with the default black hairline (Qt
	// paints an open subpath even when the pen is NoPen). Only draw the outline when a pen was actually set.
	if (pen.style() != Qt::NoPen || brush.style() != Qt::NoBrush)
		p->drawPath(styled);
}

// Render an SVG <text> element. It is not a shape -- there is no QPainterPath for it -- so the generic
// paintOne (drawPath) silently dropped every label. That is why the schematic pin numbers ("1"/"2") were
// missing while the rest of the schematic drew. Position is the baseline (x,y); text-anchor shifts the box
// by the measured width; the fill colour follows the same SVG style resolution as every other primitive
// (default black), and displayColor (the PCB recolour) overrides the stroke for consistency.
static void paintText(QPainter * p, const QDomElement & el, const QString & displayColor)
{
	const QString content = el.text().trimmed();
	if (content.isEmpty()) return;

	bool ok = false;
	const double x = el.attribute(QStringLiteral("x")).toDouble(&ok);
	if (!ok) return;
	bool oky = false;
	const double y = el.attribute(QStringLiteral("y")).toDouble(&oky);
	if (!oky) return;

	QFont font = p->font();
	bool fok = false;
	const double fs = styleOf(el, QStringLiteral("font-size"), QString()).toDouble(&fok);
	if (fok && fs > 0.0) font.setPointSizeF(fs);
	const QString fam = styleOf(el, QStringLiteral("font-family"), QString());
	if (!fam.isEmpty()) {
		QStringList fams = fam.split(QLatin1Char(','), Qt::SkipEmptyParts);
		if (!fams.isEmpty()) font.setFamily(fams.first().trimmed().remove(QLatin1Char('\'')).remove(QLatin1Char('"')));
	}
	p->setFont(font);

	const QString anchor = styleOf(el, QStringLiteral("text-anchor"), QStringLiteral("start"));
	const QString color = !displayColor.isEmpty() ? displayColor : styleOf(el, QStringLiteral("fill"), QStringLiteral("black"));
	p->setPen(QColor(color));
	p->setBrush(Qt::NoBrush);

	const QFontMetricsF fm(font);
	const double w = fm.horizontalAdvance(content);
	double tx = x;
	if (anchor == QLatin1String("middle"))      tx = x - w / 2.0;
	else if (anchor == QLatin1String("end"))    tx = x - w;
	p->drawText(QPointF(tx, y), content);
}

// The painted box of a <text> element, computed from its font metrics directly (no QPainter available in
// boundingRect()). Used to keep boundingRect() honest for text-only units, which have no QPainterPath.
static QRectF textBoundsFor(const QDomElement & el)
{
	const QString content = el.text().trimmed();
	if (content.isEmpty()) return QRectF();
	bool ok = false;
	const double x = el.attribute(QStringLiteral("x")).toDouble(&ok);
	if (!ok) return QRectF();
	bool oky = false;
	const double y = el.attribute(QStringLiteral("y")).toDouble(&oky);
	if (!oky) return QRectF();
	QFont font;
	font.setStyleStrategy(QFont::StyleStrategy(QFont::PreferAntialias));
	bool fok = false;
	const double fs = styleOf(el, QStringLiteral("font-size"), QString()).toDouble(&fok);
	if (fok && fs > 0.0) font.setPointSizeF(fs);
	const QFontMetricsF fm(font);
	const double w = fm.horizontalAdvance(content);
	const double h = fm.height();
	const QString anchor = styleOf(el, QStringLiteral("text-anchor"), QStringLiteral("start"));
	double tx = x;
	if (anchor == QLatin1String("middle"))   tx = x - w / 2.0;
	else if (anchor == QLatin1String("end")) tx = x - w;
	return QRectF(tx, y - h, w, h);
}

// ---- PESelfPaintItem ---------------------------------------------------------------------------------

PESelfPaintItem::PESelfPaintItem(QGraphicsItem * parent)
	: QGraphicsObject()
{
	Q_UNUSED(parent)   // host adds us to the scene; kept in the signature for clarity
	setFlag(QGraphicsItem::ItemIsSelectable, false);
}

void PESelfPaintItem::setElement(const QDomElement & element)
{
	m_element = element;
	recompute();
}

void PESelfPaintItem::setEditable(bool editable)
{
	m_editable = editable;
	setFlag(QGraphicsItem::ItemIsSelectable, editable);
}

void PESelfPaintItem::recompute()
{
	prepareGeometryChange();
	m_subs.clear();
	m_hit = QPainterPath();
	if (m_element.isNull()) return;

	// The host (PESvgEditor::rebuildScene) flattens every primitive's inherited transform into its
	// geometry attrs (PETransform::flatten, idempotent) BEFORE binding it here, so all geometry attrs are
	// already absolute and there is no 'transform' left to compose. Thus every primitive we own decodes at
	// the identity transform and the item transform is identity -- the decoded local path IS absolute.
	QVector<QDomElement> work;
	work.append(m_element);
	while (!work.isEmpty()) {
		const QDomElement ce = work.takeFirst();
		QPainterPath local;
		if (PETransform::shapeFromElement(ce, local)) {
			Sub s; s.element = ce; s.path = local;
			m_subs.append(s);
			m_hit.addPath(local);
		} else if (ce.tagName() == QLatin1String("text")) {
			// <text> has no QPainterPath; keep it as a path-less sub so paint() can draw it via drawText.
			Sub s; s.element = ce;
			m_subs.append(s);
		} else {
			// A container (<g>): descend in document order (no transform -- already absorbed by flatten).
			for (QDomElement c = ce.firstChildElement(); !c.isNull(); c = c.nextSiblingElement())
				work.append(c);
		}
	}
}

QPainterPath PESelfPaintItem::hitShape() const
{
	return m_hit;
}

// Smallest-area id-bearing hit-test. See the header for the contract. Lives here (not in PESvgEditor) so it
// is golden-testable headless against a scene of PESelfPaintItems, and reused verbatim by the editor.
QString PESelfPaintItem::hitTestId(const QGraphicsScene * scene, const QPointF & point)
{
	QString best;
	qreal bestArea = 1e30;
	if (!scene) return best;
	const QList<QGraphicsItem *> candidates = scene->items();
	for (QGraphicsItem * it : candidates) {
		if (it->data(0).isNull()) continue;              // skip opaque groups + selection outline
		const QPointF local = it->mapFromScene(point);
		// Hit on shape() (the STROKED geometry, see shape() override) not boundingRect(): a <line> has a
		// zero-width/height bbox that fill-only contains() can never satisfy, which is exactly why the
		// silkscreen outline was unclickable even after it got an id. Smallest area still wins so overlapping
		// art resolves to the tightest shape under the cursor.
		if (!it->shape().contains(local)) continue;
		const qreal area = it->boundingRect().width() * it->boundingRect().height();
		if (area < bestArea) { bestArea = area; best = it->data(0).toString(); }
	}
	return best;
}

// The hit shape is the union of the unit's decoded paths STROKED at their authored width, so a hairline
// <line> (a silkscreen outline edge is 0.2032 units wide -- thinner than a pixel at fit zoom) is clickable
// along its length instead of needing a pixel-perfect click on a zero-area geometry line. Defaulting a zero
// stroke-width to 1.0 mirrors the SVG initial value used in paint, and the result is the authoritative shape
// for QGraphicsScene::items(point)/collidingItems, so hit-testing and any future rubber-band both work.
QPainterPath PESelfPaintItem::shape() const
{
	QPainterPath out = m_hit;   // m_hit is the union of the decoded fill/outline paths (absolute scene coords)
	for (const Sub & s : m_subs) {
		if (s.element.tagName() == QLatin1String("text")) {
			// A <text> has no QPainterPath; its clickable box is the font-metric bounds paint() draws into
			// (same source as boundingRect), so a click on a label's glyph box selects it. Without this,
			// overriding shape() would drop text from the hit region (m_hit omits text) and a label would
			// become unclickable.
			out.addRect(textBoundsFor(s.element));
			continue;
		}
		const QString sw = styleOf(s.element, QStringLiteral("stroke-width"), QString());
		bool ok = false;
		const double w = sw.toDouble(&ok);
		QPainterPathStroker stroker;
		stroker.setWidth((ok && w > 0.0) ? w : 1.0);   // SVG initial stroke-width == 1 (matches paint)
		// Use the path decoded ONCE at setElement()/recompute(); never re-parse 'd' here. shape() is called on
		// every hit-test and every item add/remove, so a re-parse would re-decode every path per action.
		out = out.united(stroker.createStroke(s.path));
	}
	return out;
}

QRectF PESelfPaintItem::boundingRect() const
{
	QRectF artRect = m_hit.boundingRect();
	for (const Sub & s : m_subs)
		if (s.element.tagName() == QLatin1String("text")) artRect = artRect.united(textBoundsFor(s.element));
	if (artRect.isEmpty()) return QRectF();
	// Expand by half the widest stroke among our primitives so a thin stroke isn't clipped. Read through the
	// SAME style resolution as paintOne (attribute OR CSS style=): a large share of library art declares
	// stroke-width only in style=, and if the bounding box ignored it, Qt's dirty-region bookkeeping would be
	// smaller than the pixels actually painted -- a changed stroke width would then leave stale paint (and
	// bleed into a neighbouring item's refresh) until the whole view was rebuilt by a later select/move.
	double halfStroke = 0.0;
	for (const Sub & s : m_subs) {
		const QString sw = styleOf(s.element, QStringLiteral("stroke-width"), QString());
		bool ok = false;
		const double v = sw.toDouble(&ok);
		if (ok && v > 0.0) halfStroke = qMax(halfStroke, v / 2.0);
	}
	return artRect.adjusted(-halfStroke, -halfStroke, halfStroke, halfStroke);
}

void PESelfPaintItem::paint(QPainter * painter, const QStyleOptionGraphicsItem * option, QWidget * widget)
{
	Q_UNUSED(option)
	Q_UNUSED(widget)
	if (m_subs.isEmpty()) return;

	painter->setRenderHint(QPainter::Antialiasing, true);
	// Paint each primitive we own with its own style, in document order. Because PEItemPlan assigned each
	// primitive to exactly one unit, and this unit is that unit, this is the ONLY paint those pixels get.
	// The style is read (via the cached-regex styleOf) from the stored element, and the geometry is the path
	// decoded ONCE in recompute() (s.path, already absolute) -- paint() must NOT re-parse 'd' or re-run
	// shapeFromElement: it runs on every viewport repaint, so a re-decode there was a second per-paint storm.
	for (const Sub & s : m_subs) {
		if (s.element.tagName() == QLatin1String("text"))
			paintText(painter, s.element, m_displayColor);
		else
			paintOne(painter, s.element, s.path, m_displayColor);
	}
}

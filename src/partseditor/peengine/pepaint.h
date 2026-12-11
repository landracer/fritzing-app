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

#ifndef PEENGINE_PEPAINT_H
#define PEENGINE_PEPAINT_H

#include <QColor>
#include <QString>

// ============================================================================
// peengine value layer -- S0 scaffold (docs/design/pe-engine-rewrite.md 2.1, 5).
//
// These are the TYPED VALUE types the new engine parses INTO at load, replacing
// the old stack's "read a raw string, regex it per paint" approach. They are the
// Qt-typed analogues of lunasvg's svgproperty.h value types (Color / Paint /
// Number / NumberPercentage / Rect / the enums). Nothing here touches the DOM or
// paints; they are pure value parsers so they golden-test headlessly. The parser
// (S1) builds a PELayoutState out of exactly these.
//
// The single most important rule (rewrite doc 5.1): a property is resolved ONCE,
// into the element's own style map, at load -- a fill/stroke is parsed into a
// PEPaint here, not re-resolved on every paint. `style="fill:#f7bd13"` is CSS,
// not an attribute fallback: the caller feeds the resolved value string here.
// ============================================================================
namespace PEEngine {

// The `fill-rule` / `clip-rule` enumerated values. SVG initial value: nonzero.
enum class PEFillRule { NonZero, EvenOdd };
inline PEFillRule parseFillRule(const QString & v);

// How a paint server (a referenced gradient/pattern) projects onto the geometry.
enum class PEMarkerUnits { UserSpaceOnUse, ObjectBoundingBox };
enum class PEUnitsType { UserSpaceOnUse, ObjectBoundingBox };

// Stroke line-cap / line-join enumerated values. SVG initial: butt / miter.
enum class PEStrokeLineCap { Butt, Round, Square };
enum class PEStrokeLineJoin { Miter, Round, Bevel };
inline PEStrokeLineCap parseLineCap(const QString & v);
inline PEStrokeLineJoin parseLineJoin(const QString & v);

// `display` (initial inline) and `visibility` (initial visible) gate rendering.
enum class PEDisplay { Inline, None };
enum class PEVisibility { Visible, Hidden, Collapse };
inline PEDisplay parseDisplay(const QString & v);
inline PEVisibility parseVisibility(const QString & v);

// Font enumerated values (font-weight initial normal/400, font-style initial normal).
enum class PEFontWeight { Normal, Bold, Bolder, Lighter };
enum class PEFontStyle { Normal, Italic, Oblique };
inline PEFontWeight parseFontWeight(const QString & v);
inline PEFontStyle parseFontStyle(const QString & v);

// `text-anchor` initial start -- the reference's anchor for centering text.
enum class PETextAnchor { Start, Middle, End };
inline PETextAnchor parseTextAnchor(const QString & v);

// A parsed <color> value: a solid color (with optional alpha). Transparent is the
// SVG initial value of `stroke` (paint nothing); black is that of `fill`.
struct PEColor {
    QColor value = QColor(0, 0, 0, 0);   // transparent = "none"/absent
    bool isVisible() const { return value.alpha() > 0; }
    // #rgb #rrggbb #rrggbbaa, rgb()/rgba(), hsl()/hsla(), named colors, `none`.
    static bool parse(const QString & text, PEColor * out);
};

// A `fill`/`stroke`: a solid color OR a paint-server reference (`url(#id)`) with an
// optional fallback color. Mirrors lunasvg `Paint`.
struct PEPaint {
    QString ref;              // url(#id) target id, empty for a solid color
    PEColor fallback;         // solid color, or the gradient/pattern fallback
    float opacity = 1.0f;     // fill-opacity / stroke-opacity, applied at paint
    bool isNone() const { return ref.isEmpty() && !fallback.isVisible(); }
    bool isReference() const { return !ref.isEmpty(); }
    // `none` | `url(#id)[ color]` | a bare color. `currentColor` is resolved to
    // the passed color (the caller owns the inherited `color`). false if unparsable.
    static bool parse(const QString & text, const QColor & currentColor, PEPaint * out);
};

// ---- inline enum parsers (pure, header-only, golden-tested) ----------------

inline PEFillRule parseFillRule(const QString & v) {
    return (v.compare(QLatin1String("evenodd"), Qt::CaseInsensitive) == 0)
        ? PEFillRule::EvenOdd : PEFillRule::NonZero;
}
inline PEStrokeLineCap parseLineCap(const QString & v) {
    if (v.compare(QLatin1String("round"), Qt::CaseInsensitive) == 0) return PEStrokeLineCap::Round;
    if (v.compare(QLatin1String("square"), Qt::CaseInsensitive) == 0) return PEStrokeLineCap::Square;
    return PEStrokeLineCap::Butt;
}
inline PEStrokeLineJoin parseLineJoin(const QString & v) {
    if (v.compare(QLatin1String("round"), Qt::CaseInsensitive) == 0) return PEStrokeLineJoin::Round;
    if (v.compare(QLatin1String("bevel"), Qt::CaseInsensitive) == 0) return PEStrokeLineJoin::Bevel;
    return PEStrokeLineJoin::Miter;
}
inline PEDisplay parseDisplay(const QString & v) {
    return (v.compare(QLatin1String("none"), Qt::CaseInsensitive) == 0)
        ? PEDisplay::None : PEDisplay::Inline;
}
inline PEVisibility parseVisibility(const QString & v) {
    if (v.compare(QLatin1String("hidden"), Qt::CaseInsensitive) == 0) return PEVisibility::Hidden;
    if (v.compare(QLatin1String("collapse"), Qt::CaseInsensitive) == 0) return PEVisibility::Collapse;
    return PEVisibility::Visible;
}
inline PEFontWeight parseFontWeight(const QString & v) {
    if (v.compare(QLatin1String("bold"), Qt::CaseInsensitive) == 0) return PEFontWeight::Bold;
    if (v.compare(QLatin1String("bolder"), Qt::CaseInsensitive) == 0) return PEFontWeight::Bolder;
    if (v.compare(QLatin1String("lighter"), Qt::CaseInsensitive) == 0) return PEFontWeight::Lighter;
    return PEFontWeight::Normal;
}
inline PEFontStyle parseFontStyle(const QString & v) {
    if (v.compare(QLatin1String("italic"), Qt::CaseInsensitive) == 0) return PEFontStyle::Italic;
    if (v.compare(QLatin1String("oblique"), Qt::CaseInsensitive) == 0) return PEFontStyle::Oblique;
    return PEFontStyle::Normal;
}
inline PETextAnchor parseTextAnchor(const QString & v) {
    if (v.compare(QLatin1String("middle"), Qt::CaseInsensitive) == 0) return PETextAnchor::Middle;
    if (v.compare(QLatin1String("end"), Qt::CaseInsensitive) == 0) return PETextAnchor::End;
    return PETextAnchor::Start;
}

} // namespace PEEngine

#endif // PEENGINE_PEPAINT_H

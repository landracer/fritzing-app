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

#ifndef PEENGINE_PELAYOUTSTATE_H
#define PEENGINE_PELAYOUTSTATE_H

#include "pepaint.h"
#include "pelength.h"

#include <QHash>
#include <QString>
#include <QVector>

// ============================================================================
// PELayoutState -- the INHERITED presentation state (rewrite doc 2.2). This is
// the single source of the cascade. It is computed ONCE per element, at load, by
// walking ancestors: child = resolve(parentState, element), then handed down. It
// is NEVER recomputed per-primitive per-paint (the old stack's error, rewrite 5.1).
//
// Construction contract (mirrors lunasvg SVGLayoutState(parent, element)): start
// from the parent's resolved values, then for each of THIS element's presentation
// attributes (raw `fill="..."` OR a `style="fill:..."` declaration -- the loader
// feeds both through here with the right specificity) override the field whose
// property-id matches. A value of `inherit` is a no-op (keep parent's); an absent
// property keeps the inherited/initial value. SVG initial values are the defaults.
// ============================================================================
namespace PEEngine {

// The presentation properties the cascade resolves, keyed by name. The loader maps
// each attribute / style declaration to one of these by name (pePropId()).
enum class PEPropId {
    Unknown = 0,
    Fill, Stroke, Color, StopColor,
    Opacity, FillOpacity, StrokeOpacity, StopOpacity,
    StrokeWidth, StrokeMiterlimit, StrokeDasharray, StrokeDashoffset,
    StrokeLinecap, StrokeLinejoin,
    FillRule, ClipRule, Display, Visibility, Overflow, PointerEvents,
    FontFamily, FontSize, FontWeight, FontStyle,
    LetterSpacing, WordSpacing, TextAnchor, WritingMode, Direction,
    Mask, ClipPath, MarkerStart, MarkerMid, MarkerEnd
};

// Which SVG property-id a given attribute/style-declaration name resolves to.
PEPropId pePropId(const QString & name);

// A resolved presentation declaration: id + raw value + specificity. A property
// with two sources keeps the higher specificity (the loader tags `!important`).
struct PEProp {
    PEPropId id = PEPropId::Unknown;
    QString value;
    int specificity = 0;
};

struct PELayoutState {
    // -- paint / color --
    PEPaint fill{{}, PEColor{QColor(0, 0, 0)}, 1.0f};        // initial: black
    PEPaint stroke{{}, PEColor{QColor(0, 0, 0, 0)}, 1.0f};   // initial: none (transparent)
    PEColor  color{QColor(0, 0, 0)};                         // initial: black
    PEColor  stopColor{QColor(0, 0, 0)};

    // -- opacity --
    float opacity = 1.0f;
    float fillOpacity = 1.0f;
    float strokeOpacity = 1.0f;
    float stopOpacity = 1.0f;

    // -- stroke geometry --
    PELength strokeWidth{1.0, PENumUnits::None};   // initial: 1
    float    strokeMiterlimit = 4.0f;              // initial: 4
    PENumberList strokeDasharray;
    PELength strokeDashoffset{0.0, PENumUnits::None};
    PEStrokeLineCap  strokeLinecap = PEStrokeLineCap::Butt;
    PEStrokeLineJoin strokeLinejoin = PEStrokeLineJoin::Miter;

    // -- rules / visibility --
    PEFillRule fillRule = PEFillRule::NonZero;
    PEFillRule clipRule = PEFillRule::NonZero;
    PEDisplay  display = PEDisplay::Inline;
    PEVisibility visibility = PEVisibility::Visible;
    bool overflowHidden = false;
    bool pointerEventsNone = false;

    // -- font / text --
    QString fontFamily;
    double fontSize = 12.0;                        // initial: 12
    PEFontWeight fontWeight = PEFontWeight::Normal;
    PEFontStyle  fontStyle = PEFontStyle::Normal;
    double letterSpacing = 0.0;
    double wordSpacing = 0.0;
    PETextAnchor textAnchor = PETextAnchor::Start;

    // -- references (id strings; resolved by S2) --
    QString maskRef, clipPathRef, markerStartRef, markerMidRef, markerEndRef;

    // Build a child state from `parent` and this element's resolved properties. An
    // `inherit` value keeps the parent's field; an unknown/empty value is a no-op.
    static PELayoutState resolve(const PELayoutState & parent,
                                 const QVector<PEProp> & props);

    // Convenience: build a child state directly from a node's stored raw attrs,
    // mapping each attribute name to its PEPropId (Unknown = geometry attr, skipped).
    static PELayoutState resolveAttrs(const PELayoutState & parent,
                                      const QHash<QString, QString> & attrs);
};

} // namespace PEEngine

#endif // PEENGINE_PELAYOUTSTATE_H


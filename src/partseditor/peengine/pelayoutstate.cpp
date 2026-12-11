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

#include "pelayoutstate.h"

#include <QLocale>

namespace PEEngine {

PEPropId pePropId(const QString & n) {
    if (n == QLatin1String("fill")) return PEPropId::Fill;
    if (n == QLatin1String("stroke")) return PEPropId::Stroke;
    if (n == QLatin1String("color")) return PEPropId::Color;
    if (n == QLatin1String("stop-color")) return PEPropId::StopColor;
    if (n == QLatin1String("opacity")) return PEPropId::Opacity;
    if (n == QLatin1String("fill-opacity")) return PEPropId::FillOpacity;
    if (n == QLatin1String("stroke-opacity")) return PEPropId::StrokeOpacity;
    if (n == QLatin1String("stop-opacity")) return PEPropId::StopOpacity;
    if (n == QLatin1String("stroke-width")) return PEPropId::StrokeWidth;
    if (n == QLatin1String("stroke-miterlimit")) return PEPropId::StrokeMiterlimit;
    if (n == QLatin1String("stroke-dasharray")) return PEPropId::StrokeDasharray;
    if (n == QLatin1String("stroke-dashoffset")) return PEPropId::StrokeDashoffset;
    if (n == QLatin1String("stroke-linecap")) return PEPropId::StrokeLinecap;
    if (n == QLatin1String("stroke-linejoin")) return PEPropId::StrokeLinejoin;
    if (n == QLatin1String("fill-rule")) return PEPropId::FillRule;
    if (n == QLatin1String("clip-rule")) return PEPropId::ClipRule;
    if (n == QLatin1String("display")) return PEPropId::Display;
    if (n == QLatin1String("visibility")) return PEPropId::Visibility;
    if (n == QLatin1String("overflow")) return PEPropId::Overflow;
    if (n == QLatin1String("pointer-events")) return PEPropId::PointerEvents;
    if (n == QLatin1String("font-family")) return PEPropId::FontFamily;
    if (n == QLatin1String("font-size")) return PEPropId::FontSize;
    if (n == QLatin1String("font-weight")) return PEPropId::FontWeight;
    if (n == QLatin1String("font-style")) return PEPropId::FontStyle;
    if (n == QLatin1String("letter-spacing")) return PEPropId::LetterSpacing;
    if (n == QLatin1String("word-spacing")) return PEPropId::WordSpacing;
    if (n == QLatin1String("text-anchor")) return PEPropId::TextAnchor;
    if (n == QLatin1String("writing-mode")) return PEPropId::WritingMode;
    if (n == QLatin1String("direction")) return PEPropId::Direction;
    if (n == QLatin1String("mask")) return PEPropId::Mask;
    if (n == QLatin1String("clip-path")) return PEPropId::ClipPath;
    if (n == QLatin1String("marker-start")) return PEPropId::MarkerStart;
    if (n == QLatin1String("marker-mid")) return PEPropId::MarkerMid;
    if (n == QLatin1String("marker-end")) return PEPropId::MarkerEnd;
    return PEPropId::Unknown;
}

static QString urlTarget(const QString & v) {
    const int lp = v.indexOf(QLatin1Char('('));
    const int hash = v.indexOf(QLatin1Char('#'));
    const int rp = v.indexOf(QLatin1Char(')'));
    if (lp < 0 || hash < 0 || rp < 0 || hash > rp) return QString();
    return v.mid(hash + 1, rp - hash - 1);
}
static float opToFloat(const QString & v, float def) {
    QString t = v.trimmed();
    if (t.endsWith(QLatin1Char('%'))) { const double p = t.left(t.size()-1).toDouble(); return float(p/100.0); }
    bool ok = false;
    const double d = QLocale::c().toDouble(t, &ok);
    return ok ? float(d) : def;
}

static void applyProp(PELayoutState & s, const PEProp & p) {
    if (p.id == PEPropId::Unknown) return;
    const QString v = p.value.trimmed();
    if (v.isEmpty() || v.compare(QLatin1String("inherit"), Qt::CaseInsensitive) == 0)
        return;   // `inherit` and empty both keep the inherited value
    const QColor cc = s.color.value;
    switch (p.id) {
    case PEPropId::Color: { PEColor c; if (PEColor::parse(v, &c)) s.color = c; break; }
    case PEPropId::StopColor: { PEColor c; if (PEColor::parse(v, &c)) s.stopColor = c; break; }
    case PEPropId::Fill: { PEPaint out; if (PEPaint::parse(v, cc, &out)) { out.opacity = s.fillOpacity; s.fill = out; } break; }
    case PEPropId::Stroke: { PEPaint out; if (PEPaint::parse(v, cc, &out)) { out.opacity = s.strokeOpacity; s.stroke = out; } break; }
    case PEPropId::Opacity: s.opacity = opToFloat(v, s.opacity); break;
    case PEPropId::FillOpacity: s.fillOpacity = opToFloat(v, s.fillOpacity); break;
    case PEPropId::StrokeOpacity: s.strokeOpacity = opToFloat(v, s.strokeOpacity); break;
    case PEPropId::StopOpacity: s.stopOpacity = opToFloat(v, s.stopOpacity); break;
    case PEPropId::StrokeWidth: { PELength l; if (PELength::parse(v, &l)) s.strokeWidth = l; break; }
    case PEPropId::StrokeMiterlimit: { double d=0; if (parseNumber(v, &d)) s.strokeMiterlimit = float(d); break; }
    case PEPropId::StrokeDasharray:
        if (v.compare(QLatin1String("none"), Qt::CaseInsensitive) == 0) s.strokeDasharray.clear();
        else s.strokeDasharray = parseNumberList(v);
        break;
    case PEPropId::StrokeDashoffset: { PELength l; if (PELength::parse(v, &l)) s.strokeDashoffset = l; break; }
    case PEPropId::StrokeLinecap: s.strokeLinecap = parseLineCap(v); break;
    case PEPropId::StrokeLinejoin: s.strokeLinejoin = parseLineJoin(v); break;
    case PEPropId::FillRule: s.fillRule = parseFillRule(v); break;
    case PEPropId::ClipRule: s.clipRule = parseFillRule(v); break;
    case PEPropId::Display: s.display = parseDisplay(v); break;
    case PEPropId::Visibility: s.visibility = parseVisibility(v); break;
    case PEPropId::Overflow: s.overflowHidden = (v.compare(QLatin1String("hidden"), Qt::CaseInsensitive) == 0); break;
    case PEPropId::PointerEvents: s.pointerEventsNone = (v.compare(QLatin1String("none"), Qt::CaseInsensitive) == 0); break;
    case PEPropId::FontFamily: s.fontFamily = v; break;
    case PEPropId::FontSize: { double d=0; if (parseNumber(v, &d)) s.fontSize = d; break; }
    case PEPropId::FontWeight: s.fontWeight = parseFontWeight(v); break;
    case PEPropId::FontStyle: s.fontStyle = parseFontStyle(v); break;
    case PEPropId::LetterSpacing: { PELength l; if (PELength::parse(v, &l)) s.letterSpacing = l.resolve(s.fontSize, 0.0); break; }
    case PEPropId::WordSpacing: { PELength l; if (PELength::parse(v, &l)) s.wordSpacing = l.resolve(s.fontSize, 0.0); break; }
    case PEPropId::TextAnchor: s.textAnchor = parseTextAnchor(v); break;
    case PEPropId::WritingMode: case PEPropId::Direction: break;
    case PEPropId::Mask: s.maskRef = urlTarget(v); break;
    case PEPropId::ClipPath: s.clipPathRef = urlTarget(v); break;
    case PEPropId::MarkerStart: s.markerStartRef = urlTarget(v); break;
    case PEPropId::MarkerMid: s.markerMidRef = urlTarget(v); break;
    case PEPropId::MarkerEnd: s.markerEndRef = urlTarget(v); break;
    case PEPropId::Unknown: break;
    }
}

PELayoutState PELayoutState::resolve(const PELayoutState & parent,
                                     const QVector<PEProp> & props) {
    PELayoutState s = parent;
    // Color first so currentColor resolves against it, then the rest in order.
    for (const PEProp & p : props)
        if (p.id == PEPropId::Color || p.id == PEPropId::StopColor) applyProp(s, p);
    for (const PEProp & p : props)
        if (p.id != PEPropId::Color && p.id != PEPropId::StopColor) applyProp(s, p);
    return s;
}

PELayoutState PELayoutState::resolveAttrs(const PELayoutState & parent,
                                          const QHash<QString, QString> & attrs) {
    QVector<PEProp> props;
    props.reserve(attrs.size());
    for (auto it = attrs.cbegin(); it != attrs.cend(); ++it) {
        PEProp p; p.id = pePropId(it.key()); p.value = it.value(); p.specificity = 0;
        props.push_back(p);
    }
    return resolve(parent, props);
}

} // namespace PEEngine


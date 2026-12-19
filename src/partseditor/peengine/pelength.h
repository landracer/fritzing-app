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

#ifndef PEENGINE_PELENGTH_H
#define PEENGINE_PELENGTH_H

#include <QPointF>
#include <QRectF>
#include <QRegularExpression>
#include <QVector>
#include <QString>
#include <QStringList>

// peengine value layer -- S0 scaffold. The typed length/number/point types the
// parser resolves an attribute's raw text INTO (rewrite doc 2.1 "Attribute -> typed
// value"). A Length carries its unit so a percentage (e.g. r="50%") or a px/em/in
// value is honored, not silently coerced to user units. Lists back the points/
// dasharray/d-number attributes. Pure, headless, golden-tested.
namespace PEEngine {

// The unit suffix on an SVG <length>. User = unitless user units (the common case).
enum class PENumUnits { None, Px, Em, Ex, Px2, Cm, Mm, Q, In, Pc, Pt, Percent };

// A scalar length with its unit, mirroring lunasvg `SVGLength`/`Length`.
struct PELength {
    double value = 0.0;
    PENumUnits units = PENumUnits::None;

    // Convert to absolute user units, given the current font size (for em/ex) and
    // the viewport diagonal (for %). This is where a unit is *resolved* -- it is
    // never silently dropped. (Matches PEUnits's user-unit convention: px==user unit.)
    double resolve(double emPx, double viewportDiagonalPx) const;

    static bool parse(const QString & text, PELength * out);
};

// A bare number (x, width, stroke-miterlimit, opacity ...).
inline bool parseNumber(const QString & text, double * out) {
    if (!out) return false;
    const QString t = text.trimmed();
    if (t.isEmpty()) return false;
    bool ok = false;
    const double d = t.toDouble(&ok);
    if (ok) *out = d;
    return ok;
}

// A number that may also be a percentage (stroke-dasharray, gradient offsets ...).
struct PENumberPercentage {
    double value = 0.0;
    bool isPercentage = false;
    static bool parse(const QString & text, PENumberPercentage * out);
};

using PENumberList = QVector<double>;
inline PENumberList parseNumberList(const QString & text) {
    PENumberList out;
    const QStringList parts = text.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    for (const QString & p : parts) {
        double d = 0.0;
        if (parseNumber(p, &d)) out.push_back(d);
    }
    return out;   // comma-or-space split is applied by the caller before this if needed
}

using PEPointList = QVector<QPointF>;
static inline PEPointList parsePointList(const QString & text);   // defined below

static inline PEPointList parsePointList(const QString & text) {
    // "x,y x,y" or "x y x y" -- numbers split on whitespace+comma, paired in order.
    PEPointList pts;
    const QStringList toks = text.split(QRegularExpression(QStringLiteral("[,\\s]+")), Qt::SkipEmptyParts);
    QVector<double> nums;
    for (const QString & t : toks) { bool ok; const double d = t.trimmed().toDouble(&ok); if (ok) nums.push_back(d); }
    for (int i = 0; i + 1 < nums.size(); i += 2) pts.push_back(QPointF(nums[i], nums[i + 1]));
    return pts;
}

} // namespace PEEngine

#endif // PEENGINE_PELENGTH_H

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

#include "pelength.h"

namespace PEEngine {

double PELength::resolve(double emPx, double viewportDiagonalPx) const {
    switch (units) {
    case PENumUnits::None:
    case PENumUnits::Px:
    case PENumUnits::Px2:
        return value;                                     // user unit == px (PEUnits)
    case PENumUnits::Em:  return value * emPx;
    case PENumUnits::Ex:  return value * emPx * 0.5;      // ex ~ half em (convention)
    case PENumUnits::Percent: return value * viewportDiagonalPx / 100.0;
    case PENumUnits::Cm:  return value * (72.0 / 2.54);   // 96dpi -> px; PEUnits uses 90 but
    case PENumUnits::Mm:  return value * (72.0 / 25.4);   // the svg user-unit space keeps the
    case PENumUnits::Q:   return value * (72.0 / 254.0);  // svg's own dpi; kept explicit here
    case PENumUnits::In:  return value * 72.0;
    case PENumUnits::Pc:  return value * 72.0 / 6.0;
    case PENumUnits::Pt:  return value * 1.0;
    }
    return value;
}

bool PELength::parse(const QString & text, PELength * out) {
    if (!out) return false;
    const QString t = text.trimmed();
    if (t.isEmpty()) return false;
    bool ok = false;
    const double v = t.toDouble(&ok);
    if (ok) { out->value = v; out->units = PENumUnits::None; return true; }
    // number + unit suffix
    struct SU { const char * s; PENumUnits u; };
    static const SU su[] = {
        {"%", PENumUnits::Percent}, {"px", PENumUnits::Px}, {"em", PENumUnits::Em},
        {"ex", PENumUnits::Ex}, {"cm", PENumUnits::Cm}, {"mm", PENumUnits::Mm},
        {"q", PENumUnits::Q}, {"in", PENumUnits::In}, {"pc", PENumUnits::Pc}, {"pt", PENumUnits::Pt},
    };
    const QString lower = t.toLower();
    for (const SU & e : su) {
        const QString suffix = QLatin1String(e.s);
        if (lower.endsWith(suffix)) {
            const QString num = t.left(t.size() - suffix.size()).trimmed();
            bool ok2 = false;
            const double d = num.toDouble(&ok2);
            if (ok2) { out->value = d; out->units = e.u; return true; }
        }
    }
    return false;
}

bool PENumberPercentage::parse(const QString & text, PENumberPercentage * out) {
    if (!out) return false;
    const QString t = text.trimmed();
    if (t.endsWith(QLatin1Char('%'))) {
        bool ok = false;
        const double d = t.left(t.size() - 1).toDouble(&ok);
        if (ok) { out->value = d; out->isPercentage = true; return true; }
        return false;
    }
    double d = 0.0;
    if (parseNumber(t, &d)) { out->value = d; out->isPercentage = false; return true; }
    return false;
}

} // namespace PEEngine

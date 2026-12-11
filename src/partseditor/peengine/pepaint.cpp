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

#include "pepaint.h"

#include <QLocale>
#include <QRegularExpression>
#include <QStringList>

namespace PEEngine {

// The CSS named colors. We deliberately do NOT rely on QColor's built-in name
// handling, which is locale/Qt-version sensitive and does not understand the
// full CSS set. This static table is the single source of truth.
static const QMap<QString, QColor> & namedColors() {
    static const QMap<QString, QColor> table = {
        {QStringLiteral("transparent"), QColor(0, 0, 0, 0)},
        {QStringLiteral("white"),       QColor(255, 255, 255)},
        {QStringLiteral("black"),       QColor(0, 0, 0)},
        {QStringLiteral("red"),         QColor(255, 0, 0)},
        {QStringLiteral("green"),       QColor(0, 128, 0)},
        {QStringLiteral("blue"),        QColor(0, 0, 255)},
        {QStringLiteral("yellow"),      QColor(255, 255, 0)},
        {QStringLiteral("cyan"),        QColor(0, 255, 255)},
        {QStringLiteral("magenta"),     QColor(255, 0, 255)},
        {QStringLiteral("orange"),      QColor(255, 165, 0)},
        {QStringLiteral("purple"),      QColor(128, 0, 128)},
        {QStringLiteral("silver"),      QColor(192, 192, 192)},
        {QStringLiteral("gray"),        QColor(128, 128, 128)},
        {QStringLiteral("grey"),        QColor(128, 128, 128)},
        {QStringLiteral("maroon"),      QColor(128, 0, 0)},
        {QStringLiteral("olive"),       QColor(128, 128, 0)},
        {QStringLiteral("navy"),        QColor(0, 0, 128)},
    };
    return table;
}

bool PEColor::parse(const QString & text, PEColor * out) {
    if (!out) return false;
    const QString t = text.trimmed();
    if (t.isEmpty() || t.compare(QLatin1String("none"), Qt::CaseInsensitive) == 0) {
        out->value = QColor(0, 0, 0, 0);   // explicit "paint nothing"
        return false;
    }
    const QString lower = t.toLower();

    // Hex: #rgb #rrggbb #rgba #rrggbbaa
    if (lower.startsWith(QLatin1Char('#'))) {
        const QString hex = lower.mid(1);
        auto nib = [](QChar c) { return c.unicode() < 128 ? QString(c).toInt(nullptr, 16) : 0; };
        auto pair = [&](int i) { return (nib(hex[i]) << 4) + nib(hex[i + 1]); };
        if (hex.size() == 3 || hex.size() == 4) {
            out->value = QColor(nib(hex[0]) * 17, nib(hex[1]) * 17, nib(hex[2]) * 17,
                               hex.size() == 4 ? nib(hex[3]) * 17 : 255);
            return true;
        }
        if (hex.size() == 6 || hex.size() == 8) {
            out->value = QColor(pair(0), pair(2), pair(4), hex.size() == 8 ? pair(6) : 255);
            return true;
        }
        return false;
    }

    // rgb()/rgba() and hsl()/hsla() functional forms.
    static const QRegularExpression func(
        QStringLiteral("^(rgb|rgba|hsl|hsla)\\(([^)]*)\\)$"), QRegularExpression::CaseInsensitiveOption);
    const auto m = func.match(lower);
    if (m.hasMatch()) {
        const QString fn = m.captured(1);
        const bool isHsl = fn.startsWith(QLatin1Char('h'));
        QStringList parts = m.captured(2).split(QLatin1Char(','), Qt::SkipEmptyParts);
        for (QString & p : parts) p = p.trimmed();
        if (parts.size() < 3) return false;
        int r, g, b;
        if (isHsl) {
            auto pct = [](QString s) { if (s.endsWith('%')) s.chop(1); return s.toFloat(); };
            const double h = parts[0].endsWith('%') ? pct(parts[0]) * 3.6 : parts[0].toFloat();
            const QColor c = QColor::fromHslF(h / 360.0, pct(parts[1]) / 100.0, pct(parts[2]) / 100.0);
            r = c.red(); g = c.green(); b = c.blue();
        } else {
            auto comp = [](QString s) {
                if (s.endsWith(QLatin1Char('%'))) { const double p = s.left(s.size() - 1).toDouble(); return int(p * 255.0 / 100.0); }
                return s.toInt();
            };
            r = comp(parts[0]); g = comp(parts[1]); b = comp(parts[2]);
        }
        int a = 255;
        if (parts.size() >= 4) {
            QString ap = parts[3];
            if (ap.endsWith(QLatin1Char('%'))) a = int(ap.left(ap.size() - 1).toDouble() * 2.55);
            else a = int(QLocale::c().toDouble(ap.trimmed()) * 255.0);
        }
        out->value = QColor(r, g, b, qBound(0, a, 255));
        return true;
    }

    const auto it = namedColors().constFind(lower);
    if (it != namedColors().constEnd()) { out->value = it.value(); return true; }
    return false;   // unknown token (e.g. a stray `currentColor`) -- caller decides
}

bool PEPaint::parse(const QString & text, const QColor & currentColor, PEPaint * out) {
    if (!out) return false;
    const QString t = text.trimmed();
    if (t.isEmpty()) return false;

    // url(#id) optional-fallback form.
    static const QRegularExpression urlRe(QStringLiteral("url\\(\\s*#([^)\\s]+)\\s*\\)"),
                                          QRegularExpression::CaseInsensitiveOption);
    const auto m = urlRe.match(t);
    if (m.hasMatch()) {
        out->ref = m.captured(1);
        const QString rest = (t.left(m.capturedStart()) + t.mid(m.capturedEnd())).trimmed();
        PEColor c;
        if (rest.isEmpty()) c.value = QColor(0, 0, 0, 0);   // no fallback => transparent
        else if (!PEColor::parse(rest, &c)) c.value = QColor(0, 0, 0, 0);
        out->fallback = c;
        return true;
    }
    if (t.compare(QLatin1String("none"), Qt::CaseInsensitive) == 0) {
        out->ref.clear(); out->fallback = PEColor{QColor(0, 0, 0, 0)}; return true;
    }
    if (t.compare(QLatin1String("currentColor"), Qt::CaseInsensitive) == 0) {
        out->ref.clear(); out->fallback = PEColor{currentColor}; return true;
    }
    PEColor c;
    if (!PEColor::parse(t, &c)) return false;
    out->ref.clear(); out->fallback = c;
    return true;
}

} // namespace PEEngine

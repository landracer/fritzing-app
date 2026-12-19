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

#include "petransform2d.h"

#include <QRegularExpression>
#include <QStringList>
#include <QtMath>

namespace PEEngine {

bool parseTransform(const QString & text, QTransform * out) {
    if (!out) return false;
    // SVG composes transform commands by pre-multiplication: an earlier command acts
    // as the *ancestor* frame of a later one (parent * child). In QTransform terms,
    // `m = local * m` so the running point is transformed by the LOCAL (right-most)
    // command first, then by each earlier one -- i.e. `translate(10,10) scale(2)` maps
    // a point by scaling it, then translating, independent of the scale (translate is
    // in the parent frame). Getting this backwards is the classic wrong-convention bug.
    QTransform m;
    bool any = false;

    // fn( args ) tokens, args whitespace/comma separated.
    static const QRegularExpression re(QStringLiteral(
        "(matrix|translate|scale|rotate|skewX|skewY)\\s*\\(([^)]*)\\)"),
        QRegularExpression::CaseInsensitiveOption);
    auto it = re.globalMatch(text);
    while (it.hasNext()) {
        const auto mm = it.next();
        const QString fn = mm.captured(1).toLower();
        const QString args = mm.captured(2);
        QStringList toks = args.split(QRegularExpression(QStringLiteral("[,\\s]+")), Qt::SkipEmptyParts);
        auto num = [&](int i) { return toks.value(i).toDouble(); };
        if (fn == QLatin1String("matrix") && toks.size() >= 6) {
            m = QTransform(num(0), num(1), num(2), num(3), num(4), num(5)) * m;
        } else if (fn == QLatin1String("translate")) {
            m = QTransform().translate(num(0), toks.size() >= 2 ? num(1) : 0.0) * m;
        } else if (fn == QLatin1String("scale")) {
            const double sx = num(0);
            m = QTransform().scale(sx, toks.size() >= 2 ? num(1) : sx) * m;
        } else if (fn == QLatin1String("rotate")) {
            const double a = num(0);
            if (toks.size() >= 3) {
                const double cx = num(1), cy = num(2);
                m = QTransform().translate(cx, cy).rotate(a).translate(-cx, -cy) * m;
            } else {
                m = QTransform().rotate(a) * m;
            }
        } else if (fn == QLatin1String("skewx")) {
            m = QTransform(1, 0, 1, qTan(qDegreesToRadians(num(0))), 0, 0) * m;
        } else if (fn == QLatin1String("skewy")) {
            m = QTransform(1, 0, 0, 0, 1, qTan(qDegreesToRadians(num(0)))) * m;
        } else {
            continue;
        }
        any = true;
    }
    if (out) *out = m;
    return any;
}

// Serialize a matrix to the SVG `transform` attribute text parseTransform reads back.
// A pure translation (the common case: a <path> move composes a translate) is written
// as `translate(tx,ty)` rather than `matrix(1,0,0,1,tx,ty)` so the attribute stays short
// and human-readable; anything else uses the full matrix form. An identity returns ""
// so the caller can drop the attribute entirely (an untransformed node carries none).
QString transformToString(const QTransform & t) {
    if (t.isIdentity()) return QString();
    // Pure translation: a==1 b==0 c==0 d==1, finite e,f.
    if (t.type() == QTransform::TxTranslate)
        return QStringLiteral("translate(%1,%2)").arg(t.dx()).arg(t.dy());
    return QStringLiteral("matrix(%1,%2,%3,%4,%5,%6)")
        .arg(t.m11()).arg(t.m12()).arg(t.m21()).arg(t.m22()).arg(t.m31()).arg(t.m32());
}

} // namespace PEEngine


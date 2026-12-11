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

#include "pepath.h"

#include <QVariant>
#include <QChar>

#include "../svg/svgpathlexer.h"
#include "../svg/svgpathparser.h"

// A number in the canonical Fritzing path form: trailing-zero-stripped decimal, no
// exponent (matches QString::number(double) used by the rest of the path plumbing).
static QString fmtNum(double d) {
    return QString::number(d);
}

// The end anchor of THIS segment, absolute, given the running pen position `cursor`. The PREVIOUS
// command `prevCommand` (upper) and its last control `prevControl` are threaded in for S/T smooth
// reflection (they affect the curve SHAPE, not a node's position, so they are accepted for signature
// stability but not needed to place an anchor). This is the shared path "guts" the authoring path uses;
// it must decode the SAME geometry the renderer draws (PEPathShapeAdapter::onCommand). It honours the
// SVG implicit-repeat continuation for EVERY command, not just M/L: an H/V run resolves to its LAST
// single value on the held axis; a pair-run (M/L/C/S/Q/T) or arc run (A) ends at its last coordinate pair.
QPointF PEPathSegment::anchor(const QPointF & cursor, QChar prevCommand, QPointF prevControl) const {
    Q_UNUSED(prevCommand);
    Q_UNUSED(prevControl);
    const QChar up = command.toUpper();
    if (up == QLatin1Char('Z')) return cursor;   // close: anchor unchanged
    if (up == QLatin1Char('H') || up == QLatin1Char('V')) {
        if (args.isEmpty()) return cursor;
        const double v = args.last();
        return (up == QLatin1Char('H'))
                   ? QPointF(relative ? cursor.x() + v : v, cursor.y())
                   : QPointF(cursor.x(), relative ? cursor.y() + v : v);
    }
    if (args.count() >= 2) {
        const double ax = args.at(args.count() - 2);
        const double ay = args.at(args.count() - 1);
        return relative ? QPointF(cursor.x() + ax, cursor.y() + ay) : QPointF(ax, ay);
    }
    return cursor;   // degenerate: anchor unchanged
}

PEPath PEPath::fromD(const QString & d) {
    PEPath path;

    QString dataCopy(d);
    if (dataCopy.isEmpty()) return path;
    if (!dataCopy.startsWith(QLatin1Char('M'), Qt::CaseInsensitive)) dataCopy.prepend(QLatin1Char('M'));
    while (dataCopy.endsWith(QLatin1Char(' ')) || dataCopy.endsWith(QLatin1Char('\n')) || dataCopy.endsWith(QLatin1Char('\r')))
        dataCopy.chop(1);
    // Normalize so the grammar has a single entry form (do not synthesize a close marker).
    SVGPathLexer lexer(dataCopy);
    SVGPathParser parser;
    if (!parser.parse(lexer)) {
        return path;   // ok() stays false
    }

    // Walk the symbol stack like SVGPathRunner::runPath, but stop at a real close: collect
    // every command + its arg list into segments (no synthetic close is emitted here).
    QVector<QVariant> & stack = parser.symStack();
    QVector<PEPathSegment> segs;
    PEPathSegment current;
    bool haveCurrent = false;

    for (const QVariant & v : stack) {
        if (v.typeId() == QMetaType::QChar) {
            QChar c = v.toChar();
            // Close markers (real 'z'/'Z') end the current subpath with no args.
            if (haveCurrent) segs.append(current);
            PEPathSegment close;
            close.command = c;
            close.relative = c.isLower();
            // z/Z: no args. Push immediately.
            if (c == QLatin1Char('z') || c == QLatin1Char('Z')) {
                segs.append(close);
                current = PEPathSegment{};
                haveCurrent = false;
                continue;
            }
            current = PEPathSegment{};
            current.command = c;
            current.relative = c.isLower();
            haveCurrent = true;
        } else if (v.typeId() == QMetaType::Double) {
            if (haveCurrent) current.args.append(v.toDouble());
        }
    }
    if (haveCurrent) segs.append(current);

    path.m_segments = segs;
    path.m_ok = true;
    return path;
}

PEPath PEPath::fromSegments(const QVector<PEPathSegment> & segments) {
    PEPath path;
    path.m_segments = segments;
    path.m_ok = true;
    return path;
}

QString PEPath::serialize() const {
    QString out;
    for (const PEPathSegment & s : m_segments) {
        out.append(s.command);
        for (int i = 0; i < s.args.count(); ++i) {
            if (i > 0) out.append(QLatin1Char(' '));
            out.append(fmtNum(s.args.at(i)));
        }
    }
    return out;
}

QVector<QPointF> PEPath::anchors() const {
    QVector<QPointF> out;
    QPointF cursor(0, 0);
    QChar prevCommand;          // prior segment's command (upper) -- for S/T context (unused for placement)
    QPointF prevControl(0, 0);  // prior segment's last control -- for S/T reflection (unused for placement)
    for (const PEPathSegment & s : m_segments) {
        const QPointF a = s.anchor(cursor, prevCommand, prevControl);
        out.append(a);
        // advance cursor to this segment's resolved anchor; track context for the next S/T.
        prevCommand = s.command.toUpper();
        // The segment's last control point is its last arg pair (a line/point's control == its anchor).
        prevControl = a;
        cursor = a;
    }
    return out;
}

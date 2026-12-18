/*******************************************************************

Part of the Fritzing project - http://fritzing.org
Copyright (c) 2007-2026 Fritzing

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

// Clean-room Excellon drill parser. Excellon is a public, prehistoric
// CNC format; no third-party code consulted.

#include "excellonparser.h"

#include <QRegularExpression>
#include <QtMath>

ExcellonParser::Result ExcellonParser::parse(const QString &text) const
{
	Result   r;
	double   unitScale     = 25.4;   // INCH default, 1.0 once METRIC seen
	int      decDigits     = 4;      // INCH default (00.0000)
	int      intDigits     = 2;
	bool     formatDeclared = false;         // saw an explicit II.FF in the header
	bool     trailingZeroSuppression = false;// set ONLY by an explicit TZ
	bool     decimalLiteral = false; // true once we see a literal '.'
	QHash<int, double> tools;        // tool# → diameter mm
	int      activeTool    = -1;
	QPointF  cursor(0, 0);
	bool     incremental   = false;  // G91: coordinates are deltas from the cursor

	const QStringList lines = text.split(QRegularExpression(QStringLiteral("[\\r\\n]+")),
	                                     Qt::SkipEmptyParts);

	QRegularExpression toolDef(QStringLiteral("^T(\\d+)C([\\d\\.]+)"));
	QRegularExpression toolSel(QStringLiteral("^T(\\d+)\\s*$"));
	QRegularExpression coord  (QStringLiteral("([XY])(-?[\\d\\.]+)"));
	QRegularExpression fmtSpec(QStringLiteral("(\\d+)\\.(\\d+)"));

	for (const QString &raw : lines) {
		QString s = raw.trimmed();
		if (s.isEmpty()) continue;
		if (s.startsWith(';') || s.startsWith('(')) continue;   // comment

		if (s == QLatin1String("M48") || s == QLatin1String("M30") ||
		    s == QLatin1String("M00") || s == QLatin1String("M02") ||
		    s.startsWith(QLatin1String("FMAT"))) continue;

		// G90 absolute / G91 incremental. Both are modal, and silently
		// ignoring G91 does not fail: every hole is plotted at an absolute
		// coordinate that looks perfectly plausible, so a whole drill
		// pattern drifts by the first coordinate. Handle it, then strip the
		// code in case the same line carries the first delta.
		if (s.startsWith(QLatin1String("G91")))      { incremental = true;  s = s.mid(3).trimmed(); }
		else if (s.startsWith(QLatin1String("G90"))) { incremental = false; s = s.mid(3).trimmed(); }
		if (s.isEmpty()) continue;

		if (s.contains(QLatin1String("METRIC")) || s.contains(QLatin1String("INCH"))) {
			const bool metric = s.contains(QLatin1String("METRIC"));
			unitScale = metric ? 1.0 : 25.4;
			decDigits = metric ? 3 : 4;
			intDigits = metric ? 3 : 2;
			if (s.contains(QLatin1String("LZ"))) trailingZeroSuppression = false;
			if (s.contains(QLatin1String("TZ"))) trailingZeroSuppression = true;
			// An explicit "000000.00000" style format beats our defaults:
			// guessing the fraction-digit count scales EVERY coordinate by a
			// power of ten, silently, and the preview still looks like a board.
			const auto fm = fmtSpec.match(s);
			if (fm.hasMatch()) {
				intDigits = fm.captured(1).length();
				decDigits = qBound(0, fm.captured(2).length(), 9);
				formatDeclared = true;
			}
			continue;
		}
		if (s == QLatin1String("LZ") || s == QLatin1String("TZ")) {
			trailingZeroSuppression = (s == QLatin1String("TZ"));
			continue;
		}

		// Tool definition: T01C0.035
		{
			auto m = toolDef.match(s);
			if (m.hasMatch()) {
				const int    n = m.captured(1).toInt();
				const double d = m.captured(2).toDouble() * unitScale;
				tools.insert(n, d);
				continue;
			}
		}
		// Tool select: T01
		{
			auto m = toolSel.match(s);
			if (m.hasMatch()) {
				activeTool = m.captured(1).toInt();
				continue;
			}
		}

		// End of the tool-definition block.
		if (s == QLatin1String("%")) continue;

		// Coordinate hit: X..Y..
		if (s.contains(QLatin1Char('X')) || s.contains(QLatin1Char('Y'))) {
			QPointF target = cursor;
			auto it = coord.globalMatch(s);
			while (it.hasNext()) {
				auto m = it.next();
				const QString axis = m.captured(1);
				const QString raw2 = m.captured(2);
				double v = 0.0;
				if (raw2.contains('.')) {
					decimalLiteral = true;
					v = raw2.toDouble() * unitScale;
				} else {
					// Implied decimal point. Under trailing-zero suppression
					// the fraction zeros were dropped off the RIGHT, so they
					// must be restored before scaling; leading-zero
					// suppression only drops digits that never changed the
					// value. Restore only when the file SAYS TZ — guessing it
					// would corrupt the short strings that plain
					// leading-zero-suppressed files legitimately emit.
					QString digits = raw2;
					const int width = intDigits + decDigits;
					if (trailingZeroSuppression && digits.length() < width) {
						digits = digits.leftJustified(width, QLatin1Char('0'));
					}
					if (formatDeclared && digits.length() > width) {
						// More digits than the declared format can hold means
						// our read of the header is wrong, and every number
						// from here is off by a power of ten. Say so once per
						// hit rather than render a quietly wrong board.
						r.warnings << QStringLiteral(
							"excellon: %1 has more digits than the declared %2.%3 format")
							.arg(raw2).arg(intDigits).arg(decDigits);
					}
					v = (digits.toDouble() / std::pow(10.0, decDigits)) * unitScale;
				}
				if (axis == QLatin1String("X")) target.setX(incremental ? cursor.x() + v : v);
				else                            target.setY(incremental ? cursor.y() + v : v);
			}
			cursor = target;

			ExcellonHit hit;
			hit.pos      = target;
			hit.diameter = tools.value(activeTool, 0.3);
			r.hits.append(hit);

			const QRectF box(target.x() - hit.diameter,
			                 target.y() - hit.diameter,
			                 hit.diameter * 2.0,
			                 hit.diameter * 2.0);
			r.bounds = r.bounds.isNull() ? box : r.bounds.united(box);
			continue;
		}

		r.warnings << QStringLiteral("excellon: unrecognised line: ") + s;
	}
	if (decimalLiteral && formatDeclared) {
		// A file that declares an implied-decimal format and then writes
		// literal decimals is self-contradictory. We honour the '.' (it is
		// unambiguous), but the mix usually means the header is a lie and
		// the rest of the file deserves a second look.
		r.warnings << QStringLiteral(
			"excellon: literal decimal coordinates seen despite a declared "
			"%1.%2 format; the decimals were used as written").arg(intDigits).arg(decDigits);
	}
	return r;
}

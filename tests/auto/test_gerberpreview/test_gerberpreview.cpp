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

#include <QtTest/QtTest>
#include <QImage>
#include <QPainter>

#include "gerberpreview/gerberparser.h"
#include "gerberpreview/gerberdocument.h"
#include "gerberpreview/gerberrenderer.h"
#include "gerberpreview/excellonparser.h"

// Golden RS-274X: 10 x 10 mm box outline (4 D01 strokes) + one
// rectangular flash at the centre, drawn with two simple apertures.
// Format: leading-zero suppression, absolute, 4-int / 6-dec, mm.
static const char * kGoldenGerber =
	"%FSLAX46Y46*%\n"
	"%MOMM*%\n"
	"%ADD10C,0.5*%\n"
	"%ADD11R,1.0X2.0*%\n"
	"G01*\n"
	"D10*\n"
	"X0Y0D02*\n"
	"X10000000Y0D01*\n"
	"X10000000Y10000000D01*\n"
	"X0Y10000000D01*\n"
	"X0Y0D01*\n"
	"D11*\n"
	"X5000000Y5000000D03*\n"
	"M02*\n";

// Minimal Excellon drill file — two 0.8 mm holes, literal decimals
// so the test does not depend on leading/trailing-zero defaults.
static const char * kGoldenExcellon =
	"M48\n"
	"METRIC\n"
	"T1C0.8\n"
	"%\n"
	"T1\n"
	"X5.0Y5.0\n"
	"X10.0Y10.0\n"
	"M30\n";

// Declared 000.000 format with trailing-zero suppression, and a G91
// incremental block. Under TZ the value 1.0 mm is written "001" (the
// trailing fraction zeros are gone), so a reader that divides by 1000
// without restoring them plots it at 0.001 mm.
static const char * kExcellonModes =
	"M48\n"
	"METRIC,TZ,000.000\n"
	"T1C0.8\n"
	"%\n"
	"T1\n"
	"X005000Y005000\n"   // absolute  (5.0 , 5.0)
	"G91\n"
	"X001\n"             // +1.0 X    (6.0 , 5.0)   Y is modal
	"Y002\n"             // +2.0 Y    (6.0 , 7.0)
	"G90\n"
	"X002500Y002500\n"   // absolute again (2.5, 2.5)
	"M30\n";

// A coordinate wider than the declared format: the header and the body
// disagree, so every number is suspect and the parser must say so.
static const char * kExcellonOverflow =
	"M48\n"
	"METRIC,TZ,000.000\n"
	"T1C0.8\n"
	"%\n"
	"T1\n"
	"X0050000Y0050000\n"
	"M30\n";

class TestGerberPreview : public QObject {
	Q_OBJECT

private slots:
	void parsesApertures();
	void parsesCommands();
	void apertureSelectForms();
	void boundsCoverBox();
	void rendererProducesNonEmptyImage();
	void excellonHits();
	void excellonHonoursG90G91AndZeroSuppression();
	void excellonFlagsCoordinatesThatOverflowTheDeclaredFormat();
};

void TestGerberPreview::parsesApertures() {
	GerberParser p;
	GerberDocument doc = p.parse(QString::fromLatin1(kGoldenGerber));
	// We declared D10 (circle) and D11 (rect). The parser must
	// surface both with their original codes and dimensions in mm.
	QVERIFY(doc.apertures.contains(10));
	QVERIFY(doc.apertures.contains(11));
	QCOMPARE(doc.apertures.value(10).kind, GerberAperture::Circle);
	QCOMPARE(doc.apertures.value(11).kind, GerberAperture::Rectangle);
	QVERIFY(qFuzzyCompare(doc.apertures.value(10).w, 0.5));
	QVERIFY(qFuzzyCompare(doc.apertures.value(11).w, 1.0));
	QVERIFY(qFuzzyCompare(doc.apertures.value(11).h, 2.0));
}

void TestGerberPreview::parsesCommands() {
	GerberParser p;
	GerberDocument doc = p.parse(QString::fromLatin1(kGoldenGerber));
	int strokes = 0, flashes = 0;
	for (const GerberCommand & c : doc.commands) {
		if (c.kind == GerberCommand::Stroke) ++strokes;
		else if (c.kind == GerberCommand::Flash) ++flashes;
	}
	// Four sides of the box = 4 strokes; one D03 = 1 flash.
	QCOMPARE(strokes, 4);
	QCOMPARE(flashes, 1);
}

void TestGerberPreview::apertureSelectForms() {
	// A stroke drawn after a bare "Dnn*" select (modern, G54 omitted)
	// and one drawn after the deprecated "G54Dnn*" select must both
	// resolve to the aperture that gives the correct trace width.
	// Regression for the preview rendering all traces at the 0.1 mm
	// fallback width when G54 was omitted.
	static const char * kBareSelect =
		"%FSLAX46Y46*%\n%MOMM*%\n%ADD10C,0.5*%\n"
		"G01*\nD10*\nX0Y0D02*\nX10000000Y0D01*\nM02*\n";
	static const char * kG54Select =
		"%FSLAX46Y46*%\n%MOMM*%\n%ADD10C,0.5*%\n"
		"G01*\nG54D10*\nX0Y0D02*\nX10000000Y0D01*\nM02*\n";

	GerberParser p;
	for (const char * src : { kBareSelect, kG54Select }) {
		GerberDocument doc = p.parse(QString::fromLatin1(src));
		const GerberCommand * stroke = nullptr;
		for (const GerberCommand & c : doc.commands) {
			if (c.kind == GerberCommand::Stroke) { stroke = &c; break; }
		}
		QVERIFY(stroke != nullptr);
		// Must reference D10, not the -1 "no aperture" fallback.
		QCOMPARE(stroke->apertureCode, 10);
		QVERIFY(doc.apertures.contains(stroke->apertureCode));
		QVERIFY(qFuzzyCompare(doc.apertures.value(stroke->apertureCode).strokeWidth(), 0.5));
	}
}

void TestGerberPreview::boundsCoverBox() {
	GerberParser p;
	GerberDocument doc = p.parse(QString::fromLatin1(kGoldenGerber));
	// Box runs (0,0) -> (10,10) mm; slack from aperture half-width
	// is allowed but the inner extremes must be inside the bounds.
	QVERIFY(doc.bounds.left()   <= 0.0);
	QVERIFY(doc.bounds.right()  >= 10.0);
	QVERIFY(doc.bounds.top()    <= 0.0);
	QVERIFY(doc.bounds.bottom() >= 10.0);
}

void TestGerberPreview::rendererProducesNonEmptyImage() {
	GerberParser p;
	GerberDocument doc = p.parse(QString::fromLatin1(kGoldenGerber));

	QImage img(200, 200, QImage::Format_ARGB32_Premultiplied);
	img.fill(Qt::white);
	{
		QPainter painter(&img);
		painter.setRenderHint(QPainter::Antialiasing, true);
		// World->pixel: 15 px per mm, Y-flip so Gerber +Y goes up.
		QTransform t;
		t.translate(20, 180);
		t.scale(15.0, -15.0);
		painter.setTransform(t);

		GerberRenderer r;
		r.render(painter, doc, QColor(184, 115, 51, 200));
	}

	// At least one pixel must differ from the white background;
	// catches accidental no-op renderers or wrong-colour fills.
	bool nonWhite = false;
	for (int y = 0; y < img.height() && !nonWhite; ++y) {
		const QRgb * row = reinterpret_cast<const QRgb *>(img.scanLine(y));
		for (int x = 0; x < img.width(); ++x) {
			if (row[x] != 0xFFFFFFFFu) { nonWhite = true; break; }
		}
	}
	QVERIFY(nonWhite);
}

void TestGerberPreview::excellonHits() {
	ExcellonParser p;
	ExcellonParser::Result r = p.parse(QString::fromLatin1(kGoldenExcellon));
	QCOMPARE(r.hits.size(), 2);
	QVERIFY(qFuzzyCompare(r.hits.first().diameter, 0.8));
	// First hit at (5, 5) mm — independent of zero-suppression mode
	// because the input uses explicit decimals.
	QVERIFY(qFuzzyCompare(r.hits.first().pos.x(), 5.0));
	QVERIFY(qFuzzyCompare(r.hits.first().pos.y(), 5.0));
}

void TestGerberPreview::excellonHonoursG90G91AndZeroSuppression() {
	ExcellonParser p;
	ExcellonParser::Result r = p.parse(QString::fromLatin1(kExcellonModes));
	QCOMPARE(r.hits.size(), 4);

	// G90 absolute, then G91 deltas that accumulate from the cursor, then
	// G90 returns to absolute. Ignoring G91 (what this parser used to do)
	// does not fail — it plots every hole at a plausible absolute position
	// and the whole pattern drifts.
	QVERIFY2(qFuzzyCompare(r.hits[0].pos.x(), 5.0) && qFuzzyCompare(r.hits[0].pos.y(), 5.0),
	         qPrintable(QStringLiteral("hit0 = %1,%2 want 5,5").arg(r.hits[0].pos.x()).arg(r.hits[0].pos.y())));
	QVERIFY2(qFuzzyCompare(r.hits[1].pos.x(), 6.0) && qFuzzyCompare(r.hits[1].pos.y(), 5.0),
	         qPrintable(QStringLiteral("hit1 = %1,%2 want 6,5 (G91 X delta, Y modal)")
	                    .arg(r.hits[1].pos.x()).arg(r.hits[1].pos.y())));
	QVERIFY2(qFuzzyCompare(r.hits[2].pos.x(), 6.0) && qFuzzyCompare(r.hits[2].pos.y(), 7.0),
	         qPrintable(QStringLiteral("hit2 = %1,%2 want 6,7").arg(r.hits[2].pos.x()).arg(r.hits[2].pos.y())));
	QVERIFY2(qFuzzyCompare(r.hits[3].pos.x(), 2.5) && qFuzzyCompare(r.hits[3].pos.y(), 2.5),
	         qPrintable(QStringLiteral("hit3 = %1,%2 want 2.5,2.5 (G90 restores absolute)")
	                    .arg(r.hits[3].pos.x()).arg(r.hits[3].pos.y())));

	// A well-formed file must not cry wolf.
	QVERIFY2(r.warnings.isEmpty(), qPrintable(QStringLiteral("unexpected warnings: %1")
	                                          .arg(r.warnings.join("; "))));
}

void TestGerberPreview::excellonFlagsCoordinatesThatOverflowTheDeclaredFormat() {
	ExcellonParser p;
	ExcellonParser::Result r = p.parse(QString::fromLatin1(kExcellonOverflow));
	QCOMPARE(r.hits.size(), 1);
	// Header says 000.000 (six digits); the body sends seven. The parser
	// cannot know which of the two is lying, so it must not silently plot a
	// coordinate that is a power of ten away from the truth.
	QVERIFY2(!r.warnings.isEmpty(), "an over-wide coordinate must be reported");
	QVERIFY2(r.warnings.join(' ').contains(QStringLiteral("more digits")),
	         qPrintable(QStringLiteral("warning should name the problem: %1")
	                    .arg(r.warnings.join("; "))));
}

QTEST_MAIN(TestGerberPreview)
#include "test_gerberpreview.moc"

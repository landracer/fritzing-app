# /*******************************************************************
# Part of the Fritzing project - http://fritzing.org
# Copyright (c) 2026 Fritzing
#
# Fritzing is free software: you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation, either version 3 of the License, or
# (at your option) any later version.
#
# Fritzing is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the GNU
# General Public License for more details.
#
# You should have received a copy of the GNU General Public License
# along with Fritzing. If not, see <http://www.gnu.org/licenses/>.
# ********************************************************************/

// Golden tests for the pick-and-place file contract (src/svg/pickandplace.h).
//
// The class is declared here, not in a sibling header, because CONFIG += testcase generates the
// in-source .moc rule by moc'ing THIS source -- a Q_OBJECT that lives only in a header emits no
// rule and the build dies with "No rule to make target 'test_pickandplace.moc'" (AGENTS.md 5).
//
// QTransform is pure math from Qt Gui, so this stays QTEST_GUILESS_MAIN: no window system, no
// platform plugin, and no link closure on the scene graph. That is the point of the seam -- the
// decisions that shape fab data get tested here instead of by eyeballing an exported board.

#include <QtTest>
#include <QTransform>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>

#include "svg/pickandplace.h"

using PickAndPlace::PinCoverage;
using PickAndPlace::Row;

class TestPickAndPlace : public QObject
{
	Q_OBJECT

private slots:
	void rotationIsCounterClockwiseInTheExportedFrame();
	void rotationStaysInsideTheRangeTheHeaderPromises();
	void rotationOfAnUnrotatedPartIsExactlyZero();
	void headerAndRotationsAgreeWithEachOther();
	void mountTechnologyReadsThePackageNameFirst();
	void mountTechnologyAsksThePinsWhenTheNameIsSilent();
	void mountTechnologyRefusesToGuessWithoutAPackage();
	void listsInFileNeedsAPinOnTheBoard();
	void rowFormatIsTheColumnContract();
	void sortOrdersSideThenMountThenPositionThenRefDes();
	void sortIsDeterministicWhateverTheInputOrder();
	void valueKeysAreTheHeaderDescriptionColumn();
	void mirroredTransformPinsItsKnownLimitation();
	void noFabWriterDerivesRotationOutsideThisUnit();
};

// ---------------------------------------------------------------- rotation

void TestPickAndPlace::rotationIsCounterClockwiseInTheExportedFrame()
{
	// The exporter writes Y as (boardBottom - y), i.e. a y-UP frame, and mirrors the rotation with
	// it. A part turned 30 degrees clockwise on screen is therefore 330 degrees in the file.
	// Upstream issue #4351: the emitted angle was the raw scene angle, so every rotated part was
	// reflected about the X axis on the pick-and-place machine.
	struct Case { double sceneDegrees; double expected; };
	const Case cases[] = {
		{    0.0,   0.0 },
		{   30.0, 330.0 },
		{  -30.0,  30.0 },
		{   90.0, 270.0 },
		{  -90.0,  90.0 },
		{  180.0, 180.0 },
		{ -180.0, 180.0 },
		{   45.5, 314.5 },
	};

	for (const Case &c : cases) {
		QTransform t;
		t.rotate(c.sceneDegrees);
		QCOMPARE(PickAndPlace::rotationDegrees(t), c.expected);
	}
}

void TestPickAndPlace::rotationStaysInsideTheRangeTheHeaderPromises()
{
	// The file header states "Rotation in degree (0-360, math. pos.)". Sweep well past one full
	// turn in both directions and hold that line: no negatives, nothing at or above 360.
	for (int sceneDegrees = -720; sceneDegrees <= 720; sceneDegrees += 7) {
		QTransform t;
		t.rotate(sceneDegrees);
		const double emitted = PickAndPlace::rotationDegrees(t);

		QVERIFY2(emitted >= 0.0 && emitted < 360.0,
				 qPrintable(QString("scene %1 emitted %2").arg(sceneDegrees).arg(emitted)));

		// Equivalent to negating the scene angle and folding it into one positive turn.
		double expected = std::fmod(360.0 - std::fmod(static_cast<double>(sceneDegrees), 360.0), 360.0);
		if (expected < 1e-9) {
			expected = 0.0;
		}
		QVERIFY2(qAbs(emitted - expected) < 1e-9,
				 qPrintable(QString("scene %1 emitted %2 expected %3")
							.arg(sceneDegrees).arg(emitted).arg(expected)));
	}
}

void TestPickAndPlace::rotationOfAnUnrotatedPartIsExactlyZero()
{
	QCOMPARE(PickAndPlace::rotationDegrees(QTransform()), 0.0);

	// A drag-rotated part can land a hair off zero. Emitting "3.5e-11" for a straight part is a
	// file that reads as broken even though the number is harmless, so near-zero is zero.
	QTransform hair;
	hair.rotate(-1e-11);
	QCOMPARE(PickAndPlace::rotationDegrees(hair), 0.0);
}

void TestPickAndPlace::headerAndRotationsAgreeWithEachOther()
{
	const QString header = PickAndPlace::fileHeader(QStringLiteral("myboard"),
													   QStringLiteral("6.0.0"),
													   QStringLiteral("12:34:56"));

	QVERIFY2(header.contains(QStringLiteral("# Project=myboard\n")), header.toUtf8().constData());
	QVERIFY2(header.contains(QStringLiteral("# Date=12:34:56\n")), header.toUtf8().constData());
	QVERIFY2(header.contains(QStringLiteral("# CreatedBy=Fritzing 6.0.0\n")), header.toUtf8().constData());
	QVERIFY2(header.contains(QStringLiteral("RefDes,Description,Package,X,Y,Rotation,Side,Mount\n")),
			 header.toUtf8().constData());

	// The promise the reader trusts, checked against the code that fills the column.
	QVERIFY2(header.contains(QStringLiteral("Rotation in degree (0-360, math. pos.)")),
			 QStringLiteral("the header no longer promises what rotationDegrees produces")
				 .toUtf8().constData());
	for (double sceneDegrees = 0; sceneDegrees < 360.0; sceneDegrees += 5.0) {
		QTransform t;
		t.rotate(sceneDegrees);
		QVERIFY2(PickAndPlace::rotationDegrees(t) < 360.0, "header/range drift");
	}
}

// -------------------------------------------------------- mount technology

void TestPickAndPlace::mountTechnologyReadsThePackageNameFirst()
{
	PinCoverage none;
	none.onBoard = true;
	none.everyPinPlated = false;   // deliberately contradicts the names below: the name must win

	QCOMPARE(PickAndPlace::mountTechnology(QStringLiteral("THT-8"), none), QString("THT"));
	QCOMPARE(PickAndPlace::mountTechnology(QStringLiteral("SMD-8"), none), QString("SMT"));
	QCOMPARE(PickAndPlace::mountTechnology(QStringLiteral("DIP-40"), none), QString("THT"));
	QCOMPARE(PickAndPlace::mountTechnology(QStringLiteral("TO-220"), none), QString("THT"));
	QCOMPARE(PickAndPlace::mountTechnology(QStringLiteral("SIP-4"), none), QString("THT"));
	// A leadless DIP has no leads to put through a hole.
	QCOMPARE(PickAndPlace::mountTechnology(QStringLiteral("DIP leadless"), none), QString("SMT"));
}

void TestPickAndPlace::mountTechnologyAsksThePinsWhenTheNameIsSilent()
{
	// A package name the tables do not know must not default to surface mount: upstream issue
	// #4353 is exactly a through-hole part whose package string said nothing.
	const QString mystery = QStringLiteral("PH-B4B-K");   // matches no THT/SMD/DIP token
	PinCoverage plated;
	plated.onBoard = true;
	plated.everyPinPlated = true;
	QCOMPARE(PickAndPlace::mountTechnology(mystery, plated), QString("THT"));

	PinCoverage smt;
	smt.onBoard = true;
	smt.everyPinPlated = false;    // one surface-mount pin among them makes it an SMT part
	QCOMPARE(PickAndPlace::mountTechnology(mystery, smt), QString("SMT"));
}

void TestPickAndPlace::mountTechnologyRefusesToGuessWithoutAPackage()
{
	// No package declared means we cannot know. "MANUAL" is the honest answer; guessing SMT would
	// silently route a through-hole part into a reflow oven.
	PinCoverage plated;
	plated.onBoard = true;
	plated.everyPinPlated = true;
	QCOMPARE(PickAndPlace::mountTechnology(QString(), plated), QString("MANUAL"));
	QCOMPARE(PickAndPlace::mountTechnology(QString(), PinCoverage()), QString("MANUAL"));
}

// ------------------------------------------------------------- row listing

void TestPickAndPlace::listsInFileNeedsAPinOnTheBoard()
{
	PinCoverage logo;
	logo.onBoard = false;
	logo.everyPinPlated = true;    // nonsense on its own; proves onBoard is the gate, not this
	QCOMPARE(PickAndPlace::listsInFile(logo), false);

	PinCoverage part;
	part.onBoard = true;
	part.everyPinPlated = false;
	QCOMPARE(PickAndPlace::listsInFile(part), true);
}

// ------------------------------------------------------------- file format

void TestPickAndPlace::rowFormatIsTheColumnContract()
{
	Row r;
	r.refDes = QStringLiteral("R1");
	r.description = QStringLiteral("220 ohm;mpn123;");
	r.package = QStringLiteral("0805");
	r.x = 100.0;
	r.y = 200.0;
	r.rotation = 330.0;
	r.side = QStringLiteral("Top");
	r.mount = QStringLiteral("SMT");

	QCOMPARE(r.toLine(), QString("R1,\"220 ohm;mpn123;\",\"0805\",100,200,330,Top,SMT\n"));
}

void TestPickAndPlace::sortOrdersSideThenMountThenPositionThenRefDes()
{
	auto make = [](const QString &refDes, const QString &side, const QString &mount, double at) {
		Row r;
		r.refDes = refDes;
		r.side = side;
		r.mount = mount;
		r.x = at;
		r.y = at;
		return r;
	};

	QList<Row> rows;
	rows << make(QStringLiteral("R9"), QStringLiteral("Top"), QStringLiteral("SMT"), 50.0);
	rows << make(QStringLiteral("D1"), QStringLiteral("Bottom"), QStringLiteral("SMT"), 10.0);
	rows << make(QStringLiteral("U1"), QStringLiteral("Top"), QStringLiteral("THT"), 5.0);
	rows << make(QStringLiteral("R2"), QStringLiteral("Top"), QStringLiteral("SMT"), 50.0);

	QStringList order;
	const QList<Row> sorted = PickAndPlace::sortRows(rows);
	for (const Row &r : sorted) {
		order << r.refDes;
	}

	// A placement machine works one side and one feeder type at a time, which is why side and
	// mount outrank geometry; position then reference break the remaining ties. The mount groups
	// come out in the string order the format has always used -- SMT ahead of THT -- pinned here
	// precisely because it is a comparison of two labels, not a rule anyone would guess.
	QCOMPARE(order, QStringList() << QStringLiteral("D1")				// bottom before top
									<< QStringLiteral("R2")				// then SMT ahead of THT, nearest first
									<< QStringLiteral("R9")				// same spot, so reference breaks the tie
									<< QStringLiteral("U1"));				// THT last
}

void TestPickAndPlace::sortIsDeterministicWhateverTheInputOrder()
{
	auto make = [](int i) {
		Row r;
		r.refDes = QString(QStringLiteral("R%1")).arg(i);
		r.side = (i % 2) ? QStringLiteral("Top") : QStringLiteral("Bottom");
		r.mount = (i % 3) ? QStringLiteral("SMT") : QStringLiteral("THT");
		r.x = (i * 37) % 11;
		r.y = (i * 17) % 7;
		return r;
	};

	QList<Row> forward, backward;
	for (int i = 0; i < 24; ++i) {
		forward << make(i);
		backward.prepend(make(i));
	}

	const QList<Row> a = PickAndPlace::sortRows(forward);

	const QList<Row> b = PickAndPlace::sortRows(backward);

	// The exact line order of the 24 generated parts, captured from the implementation.
	// Side group, then mount group, then x+y, then reference: if any of those four keys
	// changes meaning the file the fab house receives changes, so it is pinned rather than
	// described. Note the reference tie-break compares the labels as STRINGS, so "R2" sorts
	// ahead of "R14"; that is the historic behaviour and it only ever shows for parts that
	// sit at exactly the same spot.
	QStringList pinned;
	for (const Row &r : a) {
		pinned << r.refDes;
	}
	QCOMPARE(pinned, QStringList()
			   << "R14" << "R22" << "R20" << "R10" << "R4"  << "R8"
			   << "R2"  << "R16" << "R0"  << "R12" << "R6"  << "R18"
			   << "R17" << "R11" << "R7"  << "R1"  << "R23" << "R5"
			   << "R19" << "R13" << "R3"  << "R21" << "R15" << "R9");

	// Two runs over the same board must produce byte-identical files, or an export is not
	// reproducible. Without the reference-descriptor tie-break this follows scene order.
	QCOMPARE(a.size(), b.size());
	for (int i = 0; i < a.size(); ++i) {
		QCOMPARE(a.at(i).toLine(), b.at(i).toLine());
	}
}

void TestPickAndPlace::valueKeysAreTheHeaderDescriptionColumn()
{
	const QString header = PickAndPlace::fileHeader(QStringLiteral("p"),
													   QStringLiteral("v"),
													   QStringLiteral("t"));
	QString expected = QStringLiteral("Description: ");
	for (const QString &key : PickAndPlace::valueKeys()) {
		expected += key + QLatin1Char(';');
	}
	expected += QLatin1Char('\n');

	QVERIFY2(!PickAndPlace::valueKeys().isEmpty(), "valueKeys must not be empty");
	QVERIFY2(header.endsWith(expected),
			 QStringLiteral("header description column drifted from valueKeys()")
				 .toUtf8().constData());
}

// --------------------------------------------------------- documented limit

void TestPickAndPlace::mirroredTransformPinsItsKnownLimitation()
{
	// A mirrored part cannot be described by one angle: the format has no chirality column. What
	// the function returns -- and what this pins so nobody changes it by accident -- is the
	// direction its local +x axis points, which is what the pre-fix code emitted too.
	// Settling whether a bottom-side part needs anything else needs a real board measured against
	// real fab data; see docs/internal/upstream-sweep-2026-12.md.
	QTransform mirrored;
	mirrored.scale(-1, 1);
	QVERIFY(mirrored.determinant() < 0.0);
	QCOMPARE(PickAndPlace::rotationDegrees(mirrored), 180.0);

	QTransform flippedAndTurned;
	flippedAndTurned.scale(-1, 1);
	flippedAndTurned.rotate(90.0);
	const double emitted = PickAndPlace::rotationDegrees(flippedAndTurned);
	QVERIFY2(emitted >= 0.0 && emitted < 360.0, "even a mirrored part stays in the promised range");
}

QTEST_GUILESS_MAIN(TestPickAndPlace)
#include "test_pickandplace.moc"

// The rule this suite exists to protect is a FILE-FORMAT rule, so it applies to every writer that
// emits fab placement data -- not just the one that had the bug. Upstream #4351 reported the sign
// error in the legacy pick-and-place writer; the same `atan2(m12, m11)` into a mirrored-Y file had
// already been copied into our panelizer CPL writer (fabexporter.cpp) and into the IPC-D-356
// exporter, where nothing tested it. A test that only re-checks PickAndPlace's own arithmetic would
// have let both ship. So this slot scans the shipped sources: any place that derives a placement
// angle by hand is a second source of truth and fails the build.
void TestPickAndPlace::noFabWriterDerivesRotationOutsideThisUnit()
{
	// The rule this suite exists to protect is a FILE-FORMAT rule, so it binds every writer that
	// emits fab placement data -- not only the one that had the reported bug. Upstream #4351 filed
	// the sign error against the legacy pick-and-place writer, and the same `atan2(m12, m11)` fed
	// into a mirrored-Y file had already been copied into our panelizer CPL writer and into the
	// IPC-D-356 exporter, where nothing tested it. A suite that only re-checks PickAndPlace's own
	// arithmetic would have let both ship, so this slot reads the shipped sources: any writer that
	// derives a placement angle by hand is a second source of truth for the rotation column.
	QDir root(QCoreApplication::applicationDirPath());
	for (int i = 0; i < 8 && !root.isRoot(); ++i) {
		if (QFileInfo::exists(root.absoluteFilePath("phoenix.pro"))) {
			break;
		}
		if (!root.cdUp()) {
			break;
		}
	}
	// Deliberately a hard failure, not a QSKIP: a guard that quietly opts out is the silent-skip
	// trap this repo has already been bitten by. Building outside the repository is not a supported
	// configuration anyway -- AGENTS.md 3 builds out-of-tree at the REPO root (build/, build-tests/).
	QVERIFY2(QFileInfo::exists(root.absoluteFilePath("phoenix.pro")), qPrintable(
	    QStringLiteral("repository root not found from ") + QCoreApplication::applicationDirPath()
	    + QStringLiteral("; this guard reads shipped sources, so build inside the repository ")
	    + QStringLiteral("(AGENTS.md 3: out-of-tree at the repo root, e.g. build-tests/).")));

	const QStringList files = QStringList()
		<< QStringLiteral("src/svg/gerbergenerator.cpp")
		<< QStringLiteral("src/svg/fabexporter.cpp")
		<< QStringLiteral("src/ipc/ipc_d_356.cpp");

	// The pattern is the signature of the bug rather than one spelling of it: an atan2 over the
	// first column of a QTransform, measured clockwise in the scene and written into a file column
	// whose Y is mirrored.
	const QRegularExpression handRolled(QStringLiteral("atan2\\s*\\([^)]*m1[12]"),
	                                    QRegularExpression::CaseInsensitiveOption);
	for (const QString & rel : files) {
		const QString abs = root.absoluteFilePath(rel);
		// A writer that does not exist cannot be deriving the angle, and this list legitimately spans
		// forks: src/svg/fabexporter.cpp is ours (the panelizer CPL writer) and is absent from upstream.
		// Skipping a missing file costs the guard nothing -- the repo-root check above is still a hard
		// failure, which is the only way this slot could ever have silently stopped covering anything.
		if (!QFileInfo::exists(abs)) {
			continue;
		}
		QFile f(abs);
		QVERIFY2(f.open(QIODevice::ReadOnly), qPrintable(QStringLiteral("cannot read ") + rel));

		// Strip comments before matching. Without this the guard trips on the PROSE that explains
		// the bug (this file's own comments quote the bad expression), and a guard that cries wolf on
		// English gets deleted rather than fixed. "://" is excluded so URLs in string literals survive.
		QString code = QString::fromUtf8(f.readAll());
		code.remove(QRegularExpression(QStringLiteral("/\\*.*?\\*/"),
		                              QRegularExpression::DotMatchesEverythingOption));
		code.remove(QRegularExpression(QStringLiteral("(?<!:)//[^\n]*")));

		QStringList offenders;
		QRegularExpressionMatchIterator it = handRolled.globalMatch(code);
		while (it.hasNext()) {
			offenders << it.next().captured(0).simplified();
		}
		QVERIFY2(offenders.isEmpty(), qPrintable(rel
			+ QStringLiteral(" derives a placement angle by hand: ") + offenders.join(" | ")
			+ QStringLiteral(". That is a second source of truth for the rotation column; call "
			  "PickAndPlace::rotationDegrees so the sign, the wrap and the mirrored-Y frame are "
			  "decided once (upstream #4351).")));
	}
}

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

#ifndef PICKANDPLACE_H
#define PICKANDPLACE_H

#include <QString>
#include <QStringList>
#include <QList>
#include <QTransform>

/**
 * The pick-and-place (CPL / mountfile) file contract, as pure logic.
 *
 * A pick-and-place file drives a machine that puts physical parts on a physical board. There is no
 * way for the fab house to tell us we got it wrong: a wrong rotation sign places every rotated part
 * backwards, a wrong mount technology sends through-hole parts through a surface-mount reflow oven,
 * and a silently missing part is an open circuit on the assembled board. So the decisions that shape
 * those bytes live here, decoupled from the scene graph, where they can be golden-tested
 * (tests/auto/test_pickandplace) instead of being trusted because a loop looked right.
 *
 * The exported file header promises "Rotation in degree (0-360, math. pos.)". That promise and the
 * function that produces the angle are kept together on purpose: the header is the specification the
 * reader trusts, and a test can then check the bytes against the promise instead of against prose.
 */
namespace PickAndPlace {

	/**
	 * What a part's pins actually touch on the board. Computed by the caller from the connector
	 * items (the scene graph), and reduced to these two facts so the decision below is testable.
	 */
	struct PinCoverage {
		bool onBoard = false;
		///< true when at least one connector is realized in the PCB view (a logo or an image has none)
		bool everyPinPlated = false;
		///< true when EVERY connector carries copper on both copper layers, i.e. the pin goes
		///  through the board. A part with any surface-mount pin is not a through-hole part.
	};

	/**
	 * The "Mount" column: "SMT", "THT", or "MANUAL" when the part cannot be classified.
	 *
	 * The package name is asked first (it is what the library author declared), and the pin
	 * geometry only answers when the name says nothing. A part with no package at all is
	 * "MANUAL" rather than a guess: this file goes to a factory, and an invented default that
	 * reaches one is worse than an obvious question.
	 */
	QString mountTechnology(const QString &package, const PinCoverage &pins);

	/**
	 * True when the part belongs in the file at all.
	 *
	 * Not the same question as ItemBase::hasConnectors(): a part whose pins all live on a copper
	 * layer other than the item's own layer reports no connectors of its own, yet it is a real
	 * component that must be placed. Pass the PinCoverage::onBoard fact derived from the PCB view.
	 */
	bool listsInFile(const PinCoverage &pins);

	/**
	 * The "Rotation" column: degrees, counter-clockwise, in [0, 360).
	 *
	 * Scene coordinates point y DOWN, so a positive Qt rotation turns clockwise on screen. This
	 * export already mirrors the Y axis for the coordinates themselves (see the header text), and
	 * a mirror negates an angle, so the scene angle must be negated here too. fmod keeps the sign
	 * of its dividend, so the result is folded into [0, 360) explicitly.
	 *
	 * Caveat, pinned by a test rather than hidden: if the transform is mirrored (negative
	 * determinant) no single angle describes the part. The value returned is still the direction
	 * the part's local +x axis points, which is what the old code emitted. See
	 * docs/internal/upstream-sweep-2026-12.md before changing it -- settling it needs a real
	 * bottom-side part measured against real fab data, not another opinion.
	 */
	double rotationDegrees(const QTransform &transform);

	///< The property keys the free-text "Description" column is built from, in column order.
	const QStringList &valueKeys();

	/**
	 * The comment block and column line that head every pick-and-place file. Returned in one piece
	 * so a test can assert the emitted contract (mils, origin, 0-360 math-positive) against the
	 * code that writes the numbers under it.
	 */
	QString fileHeader(const QString &projectName, const QString &version, const QString &clockTime);

	/** One part, one line of the file. */
	struct Row {
		QString refDes;
		QString description;
		QString package;
		double x = 0.0;
		double y = 0.0;
		double rotation = 0.0;
		QString side;   ///< "Top" or "Bottom"
		QString mount;  ///< "SMT", "THT" or "MANUAL"

		QString toLine() const;
	};

	/**
	 * Feed order: side, then mount technology, then position, then reference. A placement machine
	 * works one side and one feeder type at a time, which is why side and mount outrank geometry.
	 * The final reference-descriptor tie-break is what makes two runs of the same board produce
	 * byte-identical files; without it the order depends on the scene's item iteration order.
	 */
	QList<Row> sortRows(QList<Row> rows);
}

#endif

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

#include "pickandplace.h"

#include <QtMath>

#include <algorithm>
#include <cmath>

namespace {
	constexpr double kHalfCircleDegrees = 180.0;
	constexpr double kFullCircleDegrees = 360.0;
	// atan2 of a rotation that should be exact lands a hair off the whole number; well inside the
	// tenth-of-a-degree a feeder can use, far outside anything a real part rotation could mean.
	constexpr double kAngleEpsilon = 1e-9;
}

namespace PickAndPlace {

	QString mountTechnology(const QString &package, const PinCoverage &pins)
	{
		if (package.isEmpty()) {
			return QStringLiteral("MANUAL");
		}

		if (package.contains(QStringLiteral("THT"), Qt::CaseInsensitive)) {
			return QStringLiteral("THT");
		}

		if (package.contains(QStringLiteral("SMD"), Qt::CaseInsensitive)) {
			return QStringLiteral("SMT");
		}

		// These packages are only through-hole if their leads are still leads.
		static const QStringList knownTHTPackages = {
			QStringLiteral("DIP"), QStringLiteral("TO-3"), QStringLiteral("TO-5"),
			QStringLiteral("TO-8"), QStringLiteral("TO-18"), QStringLiteral("TO-66"),
			QStringLiteral("TO-72"), QStringLiteral("TO-92"), QStringLiteral("TO92"),
			QStringLiteral("TO-99"), QStringLiteral("TO-100"), QStringLiteral("TO-126"),
			QStringLiteral("TO-218"), QStringLiteral("TO-220"), QStringLiteral("TO220"),
			QStringLiteral("TO-247"), QStringLiteral("TO-252"), QStringLiteral("TO-257"),
			QStringLiteral("TO-258"), QStringLiteral("TO-264"),
			QStringLiteral("PFM"), QStringLiteral("DIL"), QStringLiteral("ZIP"),
			QStringLiteral("SIP")
		};

		for (const QString &knownTHTPackage : knownTHTPackages) {
			if (package.contains(knownTHTPackage, Qt::CaseInsensitive)) {
				if (!package.contains(QStringLiteral("LEADLESS"), Qt::CaseInsensitive)) {
					return QStringLiteral("THT");
				}
				return QStringLiteral("SMT");
			}
		}

		// The name does not settle it, so ask the board: a part whose every pin is plated through
		// both copper layers cannot be placed by a surface-mount line. Defaulting this to SMT is
		// what made through-hole parts show up as SMT in the exported file.
		return pins.everyPinPlated ? QStringLiteral("THT") : QStringLiteral("SMT");
	}

	bool listsInFile(const PinCoverage &pins)
	{
		return pins.onBoard;
	}

	double rotationDegrees(const QTransform &transform)
	{
		// In scene coordinates y points down, so this angle is positive clockwise.
		const double sceneDegrees =
			qAtan2(transform.m12(), transform.m11()) * kHalfCircleDegrees / M_PI;

		// The file is written in a y-UP frame (the exporter flips Y for the coordinates), and
		// flipping an axis negates an angle: counter-clockwise-positive is what the header promises.
		double degrees = std::fmod(kFullCircleDegrees - sceneDegrees, kFullCircleDegrees);
		if (degrees < 0.0) {
			degrees += kFullCircleDegrees;   // std::fmod keeps the sign of the dividend
		}
		// Both ends of the circle mean "straight", and fmod lands a hair-off-zero input just above
		// zero rather than just below 360. Emitting "1.00044e-11" for an unrotated part is a file that
		// reads as broken even though the number is harmless, so near-zero is zero either way round.
		if (degrees < kAngleEpsilon || kFullCircleDegrees - degrees < kAngleEpsilon) {
			degrees = 0.0;                   // the contract is [0, 360), so 360 is never emitted
		}

		return degrees;
	}

	const QStringList &valueKeys()
	{
		static const QStringList keys = {
			QStringLiteral("resistance"), QStringLiteral("capacitance"), QStringLiteral("inductance"),
			QStringLiteral("voltage"), QStringLiteral("current"), QStringLiteral("power"),
			QStringLiteral("mpn"), QStringLiteral("mn")
		};
		return keys;
	}

	QString fileHeader(const QString &projectName, const QString &version, const QString &clockTime)
	{
		QString header = QStringLiteral("# Pick And Place List\n"
										"# eMail=\n"
										"#\n")
						 + QStringLiteral("# Project=%1\n").arg(projectName)
						 + QStringLiteral("# Date=%1\n").arg(clockTime)
						 + QStringLiteral("# CreatedBy=Fritzing %1\n").arg(version)
						 + QStringLiteral("#\n# Coordinates in mils, always center of component\n")
						 + QStringLiteral("# Origin 0/0=Lower left corner of PCB. "
										  "Rotation in degree (0-360, math. pos.)\n")
						 + QStringLiteral("RefDes,Description,Package,X,Y,Rotation,Side,Mount\n")
						 + QStringLiteral("Description: ");

		for (const QString &valueKey : valueKeys()) {
			header += valueKey + QLatin1Char(';');
		}
		header += QLatin1Char('\n');

		return header;
	}

	QString Row::toLine() const
	{
		return QStringLiteral("%1,\"%2\",\"%3\",%4,%5,%6,%7,%8\n")
			.arg(refDes)
			.arg(description)
			.arg(package)
			.arg(QString::number(x))
			.arg(QString::number(y))
			.arg(QString::number(rotation))
			.arg(side)
			.arg(mount);
	}

	QList<Row> sortRows(QList<Row> rows)
	{
		std::sort(rows.begin(), rows.end(), [](const Row &a, const Row &b) {
			if (a.side != b.side) {
				return a.side < b.side;
			}
			if (a.mount != b.mount) {
				return a.mount < b.mount;
			}
			if ((a.x + a.y) != (b.x + b.y)) {
				return (a.x + a.y) < (b.x + b.y);
			}
			return a.refDes < b.refDes;
		});

		return rows;
	}
}

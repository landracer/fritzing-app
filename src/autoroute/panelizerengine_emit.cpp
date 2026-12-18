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

#include "panelizerengine.h"
#include "panelizerseparators.h"

#include "../svg/fabexporter.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>

// ======================================================================
// The IO half of the engine: everything that touches the filesystem or
// the application spine lives here, deliberately split out of
// panelizerengine.cpp so that TU stays linkable headless for the layout
// goldens in tests/auto/test_panelizer. Keep it that way.
// ======================================================================

namespace PanelizerEngine {

/**
 * @brief Gerber emission implementation.
 *
 * Pattern: copy from MainWindow::exportToGerber() in
 * src/mainwindow/mainwindow_export.cpp#L1644.
 *
 * 1. For each PlacedBoard, call GerberGenerator::exportToGerber()
 *    with the placed board's ModelPart.
 * 2. Append synthetic elements:
 *    - V-cut lines → .gko layer
 *    - Mouse-bite holes → .txt drill layer
 *    - Mouse-bite slots → .gko layer
 *    - Fiducials → top copper + top soldermask
 *    - Tooling holes → .txt drill layer
 * 3. If savePanelFzz, create synthetic .fzz with PanelBoardItem.
 *
 * NOTE: This must run on the main thread (QGraphicsScene is not
 * thread-safe). Use ProcessEventBlocker for long phases.
 */
PanelizerEngine::Result emitPanel(const QList<PanelizerEngine::PlacedBoard*>& laidOut,
            const PanelizerEngine::PanelSpec&         spec,
            const PanelizerEngine::SeparationSpec&    sep,
            const PanelizerEngine::ExtrasSpec&        extras,
            const QString&           outputDir,
            FApplication*            app)
{
	// NOTE: Minimal first-stage emitter. Writes the separation +
	// extras SVG artifacts into outputDir so the user can verify
	// V-cut / mouse-bite geometry in any viewer.
	//
	// TODO(landracer): full GerberGenerator integration per board.
	// See MainWindow::exportToGerber() in mainwindow_export.cpp for
	// the pattern.
	(void)app;
	PanelizerEngine::Result result;

	// success must mean "the bundle we were asked to write is on disk and
	// it is real", not "this function reached its last line". Both halves
	// are tracked separately: artifactsOk for the panelizer's own SVGs,
	// bundleOk for the FabExporter production output. A caller that treats
	// a failed export as success ships an empty gerber set to a fab.
	bool artifactsOk = true;
	bool bundleOk    = true;

	if (laidOut.isEmpty()) {
		result.warnings << QObject::tr("emitPanel: no placed boards");
		return result;
	}

	QDir dir(outputDir);
	if (!dir.exists() && !dir.mkpath(".")) {
		result.warnings << QObject::tr("emitPanel: cannot create output dir %1").arg(outputDir);
		return result;
	}

	// Separation geometry → panel_separation.svg
	const QString sepSvg = separationSvg(laidOut, spec, sep);
	if (!sepSvg.isEmpty()) {
		QFile f(dir.filePath("panel_separation.svg"));
		if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
			f.write(sepSvg.toUtf8());
			f.close();
		} else {
			result.warnings << QObject::tr("emitPanel: cannot write panel_separation.svg");
			artifactsOk = false;
		}
	}

	// Extras (fiducials + tooling holes) → panel_extras.svg
	QString extrasSvg;
	if (extras.addFiducials) {
		extrasSvg += PanelizerSeparators::fiducialSvg(spec,
			extras.fiducialDiameterMils, extras.fiducialClearMils);
	}
	if (extras.addToolingHoles) {
		extrasSvg += PanelizerSeparators::toolingHoleSvg(spec,
			extras.toolingHoleDiameterInches);
	}
	if (!extrasSvg.isEmpty()) {
		QFile f(dir.filePath("panel_extras.svg"));
		if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
			f.write(extrasSvg.toUtf8());
			f.close();
		} else {
			result.warnings << QObject::tr("emitPanel: cannot write panel_extras.svg");
			artifactsOk = false;
		}
	}

	// Composite the full production bundle (Edge_Cuts.gbr + .drl +
	// placeholder copper/silk/mask + BOM/CPL + .gbrjob) via FabExporter.
	// NOTE: sketchBoard / sketchWidget are null in this code path because
	// emitPanel does not yet load the synthetic panel sketch. PR #G6
	// will surface them so per-board copper rendering can land.
	{
		FabExporter exporter;
		FabExporter::Spec fspec;
		fspec.profile     = FabExporter::JLCPCB;
		fspec.projectName = QFileInfo(outputDir).fileName();
		if (fspec.projectName.isEmpty()) fspec.projectName = QStringLiteral("panel");
		fspec.outputDir   = outputDir;
		FabExporter::Result fr = exporter.exportFromPanel(
			laidOut, spec, sep, extras,
			/*sketchBoard=*/nullptr, /*sketchWidget=*/nullptr, fspec);
		result.gerberFiles  = fr.written;
		result.warnings.append(fr.warnings);
		if (!fr.success) {
			result.warnings << QObject::tr("emitPanel: the production bundle was not written completely — "
										   "treat the output as incomplete, not as a finished panel");
			bundleOk = false;
		}
		// Prefer the production gerber directory over the artifact dir.
		if (!fr.productionDir.isEmpty()) {
			result.gerberDir = QDir(fr.productionDir).filePath("gerber");
		} else {
			result.gerberDir = dir.absolutePath();
		}
	}
	result.success = artifactsOk && bundleOk;
	return result;
}

} // namespace PanelizerEngine

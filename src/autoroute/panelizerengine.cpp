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

// This TU is the PURE half of the engine: geometry only, no file IO, no
// FApplication, no MainWindow, no FabExporter. That is deliberate — it is
// what lets tests/auto/test_panelizer link and golden-test layout() and
// separationSvg() headless (the emitting half lives in
// panelizerengine_emit.cpp). Do not add an app-spine include here: the
// moment you do, the engine goldens become unbuildable and the layout
// maths goes back to being untested. See AGENTS.md §1b(8).

#include "binpacking/GuillotineBinPack.h"
#include "binpacking/Rect.h"

#include <QFileInfo>
#include <qmath.h>
#include <algorithm>
#include <cmath>

// ======================================================================
// Internal helpers
// ======================================================================

namespace PanelizerEngine {

// Per-copy placement record. Mirrors only the fields the panel emitter
// needs (board name/path, physical size, final position and rotation);
// it deliberately carries none of the legacy corner-stitching machinery.
struct LegacyPanelItem {
    QString boardName;
    QString path;
    int required = 0;
    int maxOptional = 0;
    int optionalPriority = 0;
    int produced = 0;
    QSizeF boardSizeInches;
    long boardID = 0;
    double x = 0.0, y = 0.0;
    bool rotate90 = false;

    LegacyPanelItem() = default;
};

// Convert SourceBoard to LegacyPanelItem
static LegacyPanelItem sourceToLegacy(const SourceBoard& source, int index)
{
    LegacyPanelItem item;
    item.path = source.fzzPath;
    item.boardName = QFileInfo(source.fzzPath).completeBaseName();
    item.boardSizeInches = source.boardSizeInches;
    item.required = source.copies;
    item.maxOptional = 0;
    item.optionalPriority = 0;
    item.boardID = index;
    return item;
}

// Convert LegacyPanelItem to PlacedBoard
static PlacedBoard legacyToPlaced(const LegacyPanelItem& item, const SourceBoard& source)
{
    PlacedBoard board;
    board.positionInches = QPointF(item.x, item.y);
    board.rotated90 = item.rotate90;
    board.boardId = item.boardName;
    board.source = source;
    return board;
}

} // namespace PanelizerEngine

// ======================================================================
// PanelizerEngine::layout() — GuillotineBinPack bin packing
// ======================================================================

namespace PanelizerEngine {

/**
 * @brief Lay the requested board copies out on the panel.
 *
 * Uses rbp::GuillotineBinPack — the same production rectangle packer
 * Fritzing already uses to pack a sketch onto a board (see
 * PCBSketchWidget) — with the best-area-fit choice heuristic and the
 * minimize-area split heuristic.
 *
 * Algorithm:
 * 1. Expand every SourceBoard into one entry per requested copy.
 * 2. Inflate each board by one gutter (right/bottom), scale inches to
 *    integer mils, sort largest-area first and Insert() each into a
 *    bin sized to the usable panel area (panel minus border).
 * 3. Translate the packed integer rectangles back to panel-local
 *    inches (offset by the border) and record rotation.
 *
 * Rotation: the packer is told whether each board may be rotated at all
 * (SourceBoard::allowRotate90 is passed through as the packer's
 * allowsFlip), so an unrotated board is never placed sideways. Note two
 * things this replaced: (a) the old comment claimed RectBestAreaFit
 * "only rotates when it would not otherwise fit" — false, it rotates
 * whenever rotation improves the fit score; and (b) rotation used to be
 * *inferred* from the returned rectangle's dimensions after the insert,
 * which cannot be honoured (the free rects are already split) and is
 * ambiguous for a square board, where rotation changes the artwork but
 * not the footprint. A square is therefore always reported unrotated,
 * which is a sound packing either way.
 *
 * Board geometry: an unknown board size is a hard error, not a default.
 * Substituting a plausible size lays out a plausible-looking panel at
 * the wrong geometry, and a wrong-size panel shipped to a fab costs real
 * money. Callers must resolve real geometry (see
 * PanelizerInteractiveDialog::probeBoardSize) before calling layout().
 *
 * Coordinates are in inches throughout, converted to mils only for the
 * packer and back again immediately afterwards.
 */
bool layout(const QList<SourceBoard>& sources,
            const PanelSpec&        spec,
            QList<PlacedBoard*>&    outItems,
            QString*                errorOut)
{
    outItems.clear();

    if (sources.isEmpty()) {
        if (errorOut) {
            *errorOut = "No source boards specified";
        }
        return false;
    }

    // == Step 1: Load board geometries ==
    // For each source board, we need to determine its physical size.
    // If it's an open window, we can query the PCB sketch widget.
    // If it's a .fzz file, we need to extract the board geometry.

    QList<LegacyPanelItem> legacyItems;
    QList<SourceBoard> remainingSources;

    for (int i = 0; i < sources.size(); ++i) {
        const SourceBoard& source = sources[i];
        LegacyPanelItem item = sourceToLegacy(source, i);

        // Determine board size. An unknown size fails the layout: see the
        // function header for why a default here is not a kindness.
        if (source.boardSizeInches.width() <= 0 || source.boardSizeInches.height() <= 0) {
            if (errorOut) {
                *errorOut = QObject::tr(
                    "Could not determine the board size for %1. "
                    "Open the board in Fritzing, or save it, so its outline can be measured.")
                    .arg(source.fzzPath.isEmpty() ? QObject::tr("the current sketch")
                                                  : QFileInfo(source.fzzPath).fileName());
            }
            return false;
        }
        item.boardSizeInches = source.boardSizeInches;

        // Add all copies to the legacyItems list
        for (int c = 0; c < source.copies; ++c) {
            legacyItems.append(item);
            remainingSources.append(source);
        }
    }

    if (legacyItems.isEmpty()) {
        if (errorOut) {
            *errorOut = "No valid boards to place";
        }
        return false;
    }

    // == Step 2: GuillotineBinPack in integer mils ==
    //
    // Replaces the bespoke shelf packer (and the abandoned legacy
    // corner-stitching Tile engine) with rbp::GuillotineBinPack, the
    // packer Fritzing already ships and uses elsewhere. The packer works
    // in integer units, so inches are scaled to thousandths of an inch.
    //
    // Coordinate system: the bin's (0,0) is the usable panel top-left
    // (panel minus border on every side); placements are shifted back by
    // borderInches when written to LegacyPanelItem.

    const double usableW = qMax(0.0, spec.panelSizeInches.width()  - 2 * spec.borderInches);
    const double usableH = qMax(0.0, spec.panelSizeInches.height() - 2 * spec.borderInches);
    if (usableW <= 0.0 || usableH <= 0.0) {
        if (errorOut) {
            *errorOut = QObject::tr("Panel size (%1x%2 in) is smaller than 2x border (%3 in)")
                            .arg(spec.panelSizeInches.width())
                            .arg(spec.panelSizeInches.height())
                            .arg(spec.borderInches);
        }
        return false;
    }

    // 1000 integer units per inch keeps sub-mil board dimensions distinct
    // while staying comfortably inside int range for any realistic panel.
    constexpr double kUnitsPerInch = 1000.0;
    auto toUnits = [](double inches) {
        return static_cast<int>(std::lround(inches * kUnitsPerInch));
    };

    rbp::GuillotineBinPack binPack(toUnits(usableW), toUnits(usableH));

    // Each board is inflated by one gutter on the right/bottom so that
    // packed neighbours never touch; the trailing gutter is part of the
    // usable-area budget. Pack largest-area boards first.
    const double gutter = spec.gutterInches;

    struct Cand { int idx; int w, h; bool allowRotate90; };
    QList<Cand> work;
    work.reserve(legacyItems.size());
    for (int i = 0; i < legacyItems.size(); ++i) {
        Cand c;
        c.idx = i;
        c.w = toUnits(legacyItems[i].boardSizeInches.width()  + gutter);
        c.h = toUnits(legacyItems[i].boardSizeInches.height() + gutter);
        c.allowRotate90 = remainingSources[i].allowRotate90;
        work.append(c);
    }
    std::sort(work.begin(), work.end(), [](const Cand & a, const Cand & b) {
        return (static_cast<long long>(a.w) * a.h) > (static_cast<long long>(b.w) * b.h);
    });

    for (const Cand & c : work) {
        LegacyPanelItem & item = legacyItems[c.idx];

        rbp::Rect packed = binPack.Insert(
            c.w, c.h, /*merge*/ true,
            rbp::GuillotineBinPack::RectBestAreaFit,
            rbp::GuillotineBinPack::SplitMinimizeArea,
            /*allowsFlip=*/ c.allowRotate90);

        // A zero-area result means the board did not fit anywhere.
        if (packed.width == 0 || packed.height == 0) {
            if (errorOut) {
                *errorOut = QObject::tr("Failed to place board %1 (%2 x %3 in) on a %4 x %5 in panel")
                                .arg(item.boardName)
                                .arg(item.boardSizeInches.width())
                                .arg(item.boardSizeInches.height())
                                .arg(spec.panelSizeInches.width())
                                .arg(spec.panelSizeInches.height());
            }
            return false;
        }

        // The packer swaps width/height only when it rotates, and it is
        // now permitted to rotate only when the source allows it, so
        // there is no "it rotated anyway" branch left to handle: a board
        // with allowRotate90 == false is inserted with allowsFlip ==
        // false and cannot come back sideways. A square board reads
        // unrotated either way — its footprint is identical, so reporting
        // the packer's arbitrary tie-break would rotate the artwork for
        // no geometric gain (and the old dimension test could not have
        // told the two apart, which is what this replaces).
        item.x = spec.borderInches + packed.x / kUnitsPerInch;
        item.y = spec.borderInches + packed.y / kUnitsPerInch;
        item.rotate90 = (packed.width != c.w);
    }

    // == Step 3: Convert results to PlacedBoard ==
    for (int i = 0; i < legacyItems.size(); ++i) {
        PanelizerEngine::PlacedBoard* board = new PanelizerEngine::PlacedBoard();
        *board = legacyToPlaced(legacyItems[i], remainingSources[i]);
        outItems.append(board);
    }

    return true;
}

/**
 * @brief V-cut/mouse-bite SVG generation.
 *
 * V-cut:
 * - For each interior gutter line (vertical and horizontal),
 *   emit a single <line> in SVG into layer panel_vcut.
 * - Line extends border + epsilon past panel outline on each end.
 * - panel_vcut maps to Gerber .gko (board outline).
 *
 * Mouse-bites:
 * - Per gutter segment between two adjacent boards:
 *   1. Compute gutter midline.
 *   2. Lay out holesPerTab circles centered on midline.
 *   3. Emit two parallel arcs/lines on outline layer (slots).
 *   4. Holes go on .txt drill Gerber, slots on .gko.
 */
QString separationSvg(const QList<PanelizerEngine::PlacedBoard*>& items,
                      const PanelizerEngine::PanelSpec& spec,
                      const PanelizerEngine::SeparationSpec& sep)
{
	// Dispatch to the concrete separator implementation in
	// PanelizerSeparators. Each kind emits one <g id="edge_cuts">
	// group (and, for mouse-bites, an additional <g id="drill">).
	switch (sep.kind) {
	case PanelizerEngine::Separation::None:
		return QString();
	case PanelizerEngine::Separation::VCut:
		return PanelizerSeparators::vcutSvg(items, spec, sep);
	case PanelizerEngine::Separation::MouseBites:
		return PanelizerSeparators::mouseBiteSvg(items, spec, sep);
	}
	return QString();
}

} // namespace PanelizerEngine

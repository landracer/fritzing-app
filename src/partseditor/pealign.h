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

#ifndef PEALIGN_H
#define PEALIGN_H

#include <QString>
#include <QRectF>
#include <QPointF>
#include <QVector>

// R3 (docs/design/pe-editor-roadmap.md): the pure drag-in alignment / snapping core.
//
// Deliberately Qt Core/Gui only -- no QDomDocument, no QGraphics* -- for the same reason PEItemPlan and
// PEUnits are pure: the snap decision is the part that must be golden-tested exactly, and keeping it free
// of the widget/DOM stack means it is testable headlessly and the editor is a thin applier of its answer.
//
// Everything here works in SVG *user units* (px at 90 dpi -- the same space the DOM stores and the scene
// paints in, since PETransform::flatten makes planned geometry absolute). The caller passes boxes already
// in that space: the moving box in its CURRENT committed position, the PROPOSED box (where the drag would
// put it with no snapping), and the boxes of the sibling planned units. The result is the snapped box plus
// the guide lines to draw. Snapping never mutates anything -- it is a pure function of its inputs, so a
// drag that moves back and forth gets the same answer every time at the same proposed position.
//
// Two entry points, one per interaction:
//   snapMove()        -- a body drag: the whole box translates, so both axes are candidate snap axes and
//                        the correction is a delta applied to the whole box.
//   snapResizeEdge()  -- a grip drag: only the grabbed edge moves (the opposite edge is pinned), so there
//                        is one candidate coordinate, and the fixed edge is offered the same snap so an
//                        edge-aligned element stays aligned while it is resized.
namespace PEAlign {

// One guide line: a vertical line at `position` (x) or a horizontal one (y), spanning `extent` on the
// other axis. The extent is the union of the snapped and target boxes' span on that axis, so the line
// visibly reaches from the thing being dragged to the thing it snapped to.
struct Guide {
	enum class Orientation { Vertical, Horizontal };
	Orientation orientation = Orientation::Vertical;
	qreal position = 0.0;          // x when Vertical, y when Horizontal
	QPointF extent;                // span on the OTHER axis: extent.x() = min, extent.y() = max
	QString targetId;              // the sibling it snapped to; EMPTY for a grid snap (no element involved)
};

// The outcome of one snap query for a move. `snappedBox` is where the element should be drawn/written --
// identical to `proposedBox` when nothing was close enough (honest: no snap, no guide, no surprise).
struct AlignResult {
	QRectF snappedBox;
	qreal xDelta = 0.0;            // snappedBox.left() - proposedBox.left() (0 when not snapped in x)
	qreal yDelta = 0.0;            // snappedBox.top()  - proposedBox.top()  (0 when not snapped in y)
	QVector<Guide> guides;         // the guides to draw for the snaps that WON (empty when nothing snapped)
	bool snappedX = false;
	bool snappedY = false;
};

// A sibling box to snap against. `box` is the sibling's absolute bounds (same px space as the moving
// box); `id` is only echoed into Guide::targetId so the caller can attribute/report the snap.
struct SnapTarget {
	QRectF box;
	QString id;
};

// The R3 preference keys. Both are REAL preferences (AGENTS.md §4: feature toggles are real preferences,
// and tests must PIN them), read through the same QSettings store as the R2 unit preference.
//
//   partsEditorSnapEnabled   -- the master drag-in alignment toggle. On by default: guides + snapping are
//                               the point of R3, and an editor that silently never snaps is not a baseline
//                               vector editor.
//   partsEditorGridSnapMils  -- the optional grid, in MILS (the PCB convention; PEUnits already knows the
//                               unit). 0 (the default) means NO grid snap, so a fresh install snaps only
//                               to other graphics. Mils is a distance the user actually reasons about on a
//                               footprint, unlike a raw px count; it is converted to px once, here, and
//                               every downstream computation stays in px.
inline constexpr const char * kSnapPreferenceKey = "partsEditorSnapEnabled";
inline constexpr const char * kGridPreferenceKey = "partsEditorGridSnapMils";

bool readSnapPreference();
void writeSnapPreference(bool enabled);
double readGridPreference();          // the grid in px (SVG user units); 0 == grid snap off
void writeGridPreference(double mils);   // caller speaks mils; refused unless finite and > 0

// mils -> px and back at the Fritzing 90 dpi convention (PEUnits::SvgDpi). Exposed so a shell can label a
// grid field in mils without re-deriving the scale, and so the conversion is golden-tested in one place.
double milsToPx(double mils);
double pxToMils(double px);

// A body drag: translate `proposedBox` (the drag's un-snapped position, same size as `movingBox`) so that
// one of its left/center/right (x) or top/center/bottom (y) lines coincides with a sibling's, within
// `tolerancePx`.
//
// Rules, in order (each is a deliberate, testable decision):
//   1. Only the CLOSEST candidate on an axis may win -- a nearer edge never loses to a farther one.
//   2. At most ONE axis is snapped ("single-axis bias"). When both axes have a candidate, the closer one
//      wins and the other is left exactly where the user dragged. This is what makes a drag feel
//      deliberate instead of the element teleporting onto lines the user wasn't aiming for, and it keeps
//      the guide honest: one line, one snap.
//   3. If `gridPx` > 0 and no sibling candidate won on an axis, that axis falls back to the nearest grid
//      line (again within tolerance), with an empty Guide::targetId.
//   4. Nothing within tolerance -> the proposed box comes back untouched, with no guides.
// The grid (gridPx > 0) is measured against `grabPoint`, NOT against the box's three lines, and that is a
// deliberate model choice rather than an omission: a grid is a manufacturing pitch (this fork stores it in
// MILS, see kGridPreferenceKey), so the coordinate that must land on it is the point the user is dragging.
// Snapping a shape's CENTER line to a grid instead slides the shape by half its width -- which can throw a
// footprint's pad pitch off-grid while appearing to align it, the exact failure mode a grid snap exists to
// prevent. Element alignment keeps all three lines (edges AND center) because edge-to-edge and
// center-to-center are both real design intents; the grid is not an intent, it is a pitch.
// `grabPoint` is the pointer's un-snapped coordinate on THIS axis (the move-drag target); pass the
// proposed box's top-left for a resize/palette drop. gridPx <= 0 disables it.
//
// `movingBox` is the element's current committed box; it is only used to derive its size, so a caller may
// pass proposedBox for both. Degenerate input (invalid box, tolerance <= 0) yields the proposed box
// unchanged -- never a fabricated snap.
AlignResult snapMove(const QRectF & movingBox,
                     const QRectF & proposedBox,
                     const QVector<SnapTarget> & siblings,
                     qreal tolerancePx,
                     qreal gridPx = 0.0,
                     const QPointF & grabPoint = QPointF());

// The coordinate a resize drag should snap a single edge to. `edgeIsVertical` picks the axis (a left/right
// grip moves x, a top/bottom grip moves y). `proposedEdge` is where the grabbed edge wants to go, and
// `fixedEdge` is the opposite edge of the box, which the drag keeps pinned.
//
// The candidate set is the siblings' edges/centers on that axis, plus grid lines, plus -- crucially -- the
// FIXED edge's own edges/center: resizing a box that already shares an edge with a neighbour tends to pull
// that far edge off alignment, so offering the fixed edge the same snap means one grip drag can restore
// alignment on both sides.
//
// Out-params (either may be null):
//   *snappedEdgeIsGrid -- true when the returned coordinate came from the grid rather than an element.
//   *guide            -- the guide line for the MOVED edge (reset to an empty Guide when it did not snap).
//   *fixedDelta       -- the correction to apply to the PINNED edge (0 when it snapped to nothing). The
//                        grabbed edge always wins: a fixed-edge snap is reported only when applying it
//                        cannot invert the box, so a caller can never write a negative-size shape.
//   *fixedGuide       -- the guide line for the PINNED edge (empty when it did not snap).
//
// With nothing in range: returns `proposedEdge`, *guide and *fixedGuide are cleared, *fixedDelta is 0.
// Degenerate input (tolerance <= 0) behaves exactly the same.
qreal snapResizeEdge(bool edgeIsVertical,
                     qreal proposedEdge,
                     qreal fixedEdge,
                     const QVector<SnapTarget> & siblings,
                     qreal tolerancePx,
                     qreal gridPx,
                     qreal * fixedDelta = nullptr,
                     Guide * guide = nullptr,
                     Guide * fixedGuide = nullptr,
                     bool * snappedEdgeIsGrid = nullptr);

// Translate `box` by `delta` (componentwise). Trivial, but it is the single place a snap correction gets
// applied to a box, so a caller cannot accidentally apply it to the size instead of the origin.
QRectF applyDelta(const QRectF & box, const QPointF & delta);

} // namespace PEAlign

#endif // PEALIGN_H

// PEAlign -- the pure drag-in alignment / snapping core (R3, docs/design/pe-editor-roadmap.md).
// SPDX-License-Identifier: GPL-3.0-or-later   Copyright (c) 2026 Fritzing

#include "pealign.h"
#include "peunits.h"

#include <QSettings>
#include <algorithm>
#include <cmath>
#include <limits>

namespace {

constexpr int kAxisX = 0;
constexpr int kAxisY = 1;

// The three lines of a box on one axis that a user meaningfully aligns: the two edges and the center.
// (top/bottom on the y axis -- the caller asks for the axis it wants.) A box has no other
// alignment-worthy coordinate, and adding quarter-points would only invent snap targets nobody aims for.
void axisLines(const QRectF & box, int axis, qreal lines[3])
{
	if (axis == kAxisX) {
		lines[0] = box.left();
		lines[1] = box.center().x();
		lines[2] = box.right();
	}
	else {
		lines[0] = box.top();
		lines[1] = box.center().y();
		lines[2] = box.bottom();
	}
}

// One candidate the drag could snap to, with how far the proposed coordinate sits from it.
struct Candidate {
	bool valid = false;           // has anything been recorded yet (so an unset best never "wins")
	qreal distance = 0.0;
	qreal target = 0.0;       // the coordinate to snap TO (where the guide is drawn)
	int lineIndex = -1;       // which of the moving box's 3 lines matched (0 edge, 1 center, 2 edge)
	bool fromGrid = false;
	int targetIndex = -1;     // index into the caller's sibling list, -1 for a grid candidate
};

// True when `c` should replace the incumbent `best`. An unset best is always replaced; among set
// candidates a STRICTLY nearer one wins, and on an exact tie an element beats the grid (a graphic on
// screen outranks an invisible line). The tie otherwise keeps the incumbent, so the outcome stays a
// deterministic function of the input order (the caller's sibling order) and the goldens are stable.
bool betterThan(const Candidate & c, const Candidate & best)
{
	if (!best.valid) return true;
	if (!c.valid) return false;
	if (c.distance != best.distance) return c.distance < best.distance;
	// An exact distance tie: an element beats the grid, and any other pairing keeps the incumbent so the
	// outcome stays a deterministic function of the caller's sibling order (which keeps the goldens stable).
	if (c.fromGrid && !best.fromGrid) return false;
	if (best.fromGrid && !c.fromGrid) return true;
	return false;
}


// The closest candidate strictly within `tolerance`. Ties keep the incumbent, so the result is a
// deterministic function of the input order (the caller's sibling order) and the goldens are stable.
void consider(const QVector<Candidate> & candidates, qreal tolerance, Candidate * best)
{
	for (const Candidate & c : candidates) {
		if (c.distance > tolerance) continue;
		if (!betterThan(c, *best)) continue;
		*best = c;
	}
}

// The grid lines bracketing a coordinate, so a snap picks the NEAREST one rather than always the one below
// (which would bias every drag down/left).
void gridCandidates(qreal value, qreal gridPx, qreal tolerance, QVector<Candidate> * out)
{
	if (gridPx <= 0.0) return;
	const qreal k = std::floor(value / gridPx);
	for (int i = 0; i <= 1; ++i) {
		const qreal g = (k + i) * gridPx;
		if (qAbs(g - value) > tolerance) continue;
		Candidate c;
		c.valid = true;
		c.distance = qAbs(g - value);
		c.target = g;
		c.fromGrid = true;
		c.lineIndex = -1;
		out->append(c);
	}
}

// The guide line for a winning snap: at `position` on the snap axis, spanning the moving box and (when the
// snap is to an element) the target box on the OTHER axis, so the drawn line visibly connects the two.
PEAlign::Guide makeGuide(int axis, qreal position, const QRectF & movingBox,
                         const PEAlign::SnapTarget * target)
{
	PEAlign::Guide g;
	g.orientation = (axis == kAxisX) ? PEAlign::Guide::Orientation::Vertical
	                                : PEAlign::Guide::Orientation::Horizontal;
	g.position = position;
	qreal lo = 0.0, hi = 0.0;
	if (axis == kAxisX) { lo = movingBox.top();    hi = movingBox.bottom(); }
	else                { lo = movingBox.left();   hi = movingBox.right(); }
	if (target != nullptr && target->box.isValid()) {
		lo = (axis == kAxisX) ? qMin(lo, target->box.top())    : qMin(lo, target->box.left());
		hi = (axis == kAxisX) ? qMax(hi, target->box.bottom()) : qMax(hi, target->box.right());
	}
	if (lo > hi) std::swap(lo, hi);     // defensive: an inverted extent would draw a mirrored line
	g.extent = QPointF(lo, hi);
	if (target != nullptr) g.targetId = target->id;
	return g;
}

}   // namespace

// ---- preferences -------------------------------------------------------------------------------------

bool PEAlign::readSnapPreference()
{
	QSettings settings;
	// On by default: R3 exists to make dragging align. The off switch is a courtesy, not a migration risk.
	return settings.value(QLatin1String(kSnapPreferenceKey), true).toBool();
}

void PEAlign::writeSnapPreference(bool enabled)
{
	QSettings settings;
	settings.setValue(QLatin1String(kSnapPreferenceKey), enabled);
	settings.sync();
}

double PEAlign::milsToPx(double mils)
{
	// PEUnits is the single authority on the px<->unit scale (R2), so the grid can never drift from the
	// readout's idea of what a mil is.
	return PEUnits::unitsToPx(mils, QString::fromLatin1(PEUnits::kUnitMil));
}

double PEAlign::pxToMils(double px)
{
	return PEUnits::pxToUnits(px, QString::fromLatin1(PEUnits::kUnitMil));
}

double PEAlign::readGridPreference()
{
	QSettings settings;
	const double mils = settings.value(QLatin1String(kGridPreferenceKey), 0.0).toDouble();
	// 0, a negative, a NaN and a corrupt/legacy string all mean the same honest thing: grid snap is off.
	// (A plain `mils <= 0` test would let NaN through and hand the caller a NaN grid pitch.)
	if (!std::isfinite(mils) || mils <= 0.0) return 0.0;
	return milsToPx(mils);
}

void PEAlign::writeGridPreference(double mils)
{
	// Zero means "off" and is the documented default, so writing 0 is legitimate (it clears the grid);
	// anything else must be a real finite positive distance, or a bad caller could store a nonsense grid.
	if (mils != 0.0 && (!std::isfinite(mils) || mils < 0.0)) return;
	QSettings settings;
	settings.setValue(QLatin1String(kGridPreferenceKey), mils);
	settings.sync();
}

QRectF PEAlign::applyDelta(const QRectF & box, const QPointF & delta)
{
	if (delta.isNull()) return box;
	return box.translated(delta);
}


// ---- the move snap -----------------------------------------------------------------------------------

namespace {

struct AxisSnap {
	qreal distance = std::numeric_limits<qreal>::max();
	qreal delta = 0.0;
	bool hit = false;
	PEAlign::Guide guide;
};

// The best snap for one axis of a move: match each of the moving box's three lines against every sibling's
// three lines on that axis, and (as a fallback) against the grid. The delta returned is a correction to
// the WHOLE box, because a move translates it.
AxisSnap bestMoveAxisSnap(const QRectF & proposedBox, int axis,
                          const QVector<PEAlign::SnapTarget> & siblings,
                          qreal tolerancePx, qreal gridPx)
{
	AxisSnap out;
	qreal proposed[3];
	axisLines(proposedBox, axis, proposed);

	Candidate best;   // .valid == false until a candidate is recorded

	// Sibling candidates: every (moving line, sibling line) pairing on this axis.
	for (int si = 0; si < siblings.count(); ++si) {
		const PEAlign::SnapTarget & s = siblings.at(si);
		if (!s.box.isValid()) continue;
		qreal theirs[3];
		axisLines(s.box, axis, theirs);
		for (int mi = 0; mi < 3; ++mi) {
			for (int ti = 0; ti < 3; ++ti) {
				const qreal d = qAbs(proposed[mi] - theirs[ti]);
				if (d > tolerancePx) continue;
				Candidate c;
				c.valid = true;
				c.distance = d;
				c.target = theirs[ti];
				c.lineIndex = mi;
				c.fromGrid = false;
				c.targetIndex = si;
				if (betterThan(c, best)) best = c;
			}
		}
	}

	// The grid is the FALLBACK (rule 3): it is consulted only when no sibling line won this axis. Snapping
	// to an invisible grid in preference to a real graphic on screen would fight the useful behaviour.
	// A grid candidate that ties a sibling exactly loses (betterThan's tie rule), so the graphic is honoured.
	// Each grid candidate is tagged with the moving line that produced it, since that is what the delta is
	// measured against.
	{
		for (int mi = 0; mi < 3; ++mi) {
			QVector<Candidate> gridCands;
			gridCandidates(proposed[mi], gridPx, tolerancePx, &gridCands);
			for (Candidate & gc : gridCands) gc.lineIndex = mi;
			consider(gridCands, tolerancePx, &best);
		}
	}

	if (!best.valid) return out;    // rule 4: nothing in range -- no snap, no guide

	out.hit = true;
	out.distance = best.distance;
	out.delta = best.target - proposed[best.lineIndex];
	const PEAlign::SnapTarget * target = nullptr;
	if (!best.fromGrid && best.targetIndex >= 0 && best.targetIndex < siblings.count()) {
		target = &siblings.at(best.targetIndex);
	}
	// The guide is drawn at the SNAPPED coordinate, spanning the proposed (un-snapped) box so it reaches
	// the graphic the user is dragging even before the correction is applied.
	out.guide = makeGuide(axis, best.target, proposedBox, target);
	return out;
}

}   // namespace

PEAlign::AlignResult PEAlign::snapMove(const QRectF & movingBox,
                                       const QRectF & proposedBox,
                                       const QVector<SnapTarget> & siblings,
                                       qreal tolerancePx,
                                       qreal gridPx)
{
	AlignResult out;
	out.snappedBox = proposedBox;
	if (!proposedBox.isValid() || tolerancePx <= 0.0) return out;
	Q_UNUSED(movingBox);   // a move preserves the size, so the proposed box already carries it

	const AxisSnap sx = bestMoveAxisSnap(proposedBox, kAxisX, siblings, tolerancePx, gridPx);
	const AxisSnap sy = bestMoveAxisSnap(proposedBox, kAxisY, siblings, tolerancePx, gridPx);

	// Rule 2 (single-axis bias): the closer candidate wins outright and the other axis is left exactly
	// where the user dragged. Equal distances go to x, which keeps the outcome deterministic.
	if (sx.hit && (!sy.hit || sx.distance <= sy.distance)) {
		out.xDelta = sx.delta;
		out.snappedX = true;
		out.guides.append(sx.guide);
	}
	else if (sy.hit) {
		out.yDelta = sy.delta;
		out.snappedY = true;
		out.guides.append(sy.guide);
	}

	out.snappedBox = applyDelta(proposedBox, QPointF(out.xDelta, out.yDelta));
	return out;
}


// ---- the resize-edge snap ----------------------------------------------------------------------------

qreal PEAlign::snapResizeEdge(bool edgeIsVertical,
                              qreal proposedEdge,
                              qreal fixedEdge,
                              const QVector<SnapTarget> & siblings,
                              qreal tolerancePx,
                              qreal gridPx,
                              qreal * fixedDelta,
                              Guide * guide,
                              Guide * fixedGuide,
                              bool * snappedEdgeIsGrid)
{
	// Clear every out-param first, so an early return (or a no-snap) can never leave a stale guide or a
	// stale fixed-edge delta behind for the caller to draw / write.
	if (fixedDelta)        *fixedDelta = 0.0;
	if (guide)             *guide = Guide();
	if (fixedGuide)        *fixedGuide = Guide();
	if (snappedEdgeIsGrid) *snappedEdgeIsGrid = false;
	if (tolerancePx <= 0.0) return proposedEdge;

	const int axis = edgeIsVertical ? kAxisX : kAxisY;
	// A guide needs some box to derive its perpendicular extent from; a resize guide's extent is the
	// (unchanged) span on the other axis, which only the caller knows. An empty box makes makeGuide fall
	// back to a zero extent, which the caller replaces with its own span -- see PESvgEditor::updateSnapGuides.
	const QRectF probe;

	// --- the grabbed edge: nearest sibling line, else nearest grid line, within tolerance --------------
	Candidate best;   // .valid == false until a candidate is recorded
	for (int si = 0; si < siblings.count(); ++si) {
		const SnapTarget & s = siblings.at(si);
		if (!s.box.isValid()) continue;
		qreal theirs[3];
		axisLines(s.box, axis, theirs);
		for (int ti = 0; ti < 3; ++ti) {
			const qreal d = qAbs(proposedEdge - theirs[ti]);
			if (d > tolerancePx) continue;
			Candidate c;
			c.valid = true;
			c.distance = d;
			c.target = theirs[ti];
			c.fromGrid = false;
			c.targetIndex = si;
			if (betterThan(c, best)) best = c;
		}
	}

	// The grid is the fallback, as in snapMove -- and it only wins a call no element line won at all.
	if (!best.valid) {
		QVector<Candidate> gridCands;
		gridCandidates(proposedEdge, gridPx, tolerancePx, &gridCands);
		Candidate g;   // unset, so consider() can take the nearest grid line
		consider(gridCands, tolerancePx, &g);
		if (g.valid) best = g;
	}

	const qreal snappedEdge = best.valid ? best.target : proposedEdge;
	if (best.valid) {
		if (snappedEdgeIsGrid) *snappedEdgeIsGrid = best.fromGrid;
		if (guide) {
			const SnapTarget * t = (!best.fromGrid && best.targetIndex >= 0 && best.targetIndex < siblings.count())
			                             ? &siblings.at(best.targetIndex) : nullptr;
			*guide = makeGuide(axis, snappedEdge, probe, t);
		}
	}

	// --- the pinned edge gets the same offer, so one grip drag can align BOTH sides ---------------------
	// The candidate set here is ELEMENT lines only: re-snapping the edge the user did not grab to an
	// invisible grid would move geometry nobody asked to move. That omission is deliberate, not an oversight.
	if (fixedDelta) {
		Candidate fb;   // .valid == false until a candidate is recorded
		for (int si = 0; si < siblings.count(); ++si) {
			const SnapTarget & s = siblings.at(si);
			if (!s.box.isValid()) continue;
			qreal theirs[3];
			axisLines(s.box, axis, theirs);
			for (int ti = 0; ti < 3; ++ti) {
				const qreal d = qAbs(fixedEdge - theirs[ti]);
				if (d > tolerancePx) continue;
				Candidate c;
				c.valid = true;
				c.distance = d;
				c.target = theirs[ti];
				c.targetIndex = si;
				if (betterThan(c, fb)) fb = c;
			}
		}
		if (fb.valid) {
			// The grabbed edge always wins: the pinned edge may move ONLY if doing so cannot invert or
			// collapse the box, so a caller can never write a negative width/height out of a snap.
			const bool growsRightDown = (proposedEdge >= fixedEdge);
			const bool inverts = growsRightDown ? (fb.target >= snappedEdge) : (fb.target <= snappedEdge);
			if (!inverts) {
				*fixedDelta = fb.target - fixedEdge;
				if (fixedGuide) *fixedGuide = makeGuide(axis, fb.target, probe, &siblings.at(fb.targetIndex));
			}
		}
	}

	return snappedEdge;
}

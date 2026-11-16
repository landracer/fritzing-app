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

// The three lines of a box on one axis that a user meaningfully aligns: the two edges and the center
// (top/bottom on the y axis -- the caller asks for the axis it wants), in ASCENDING order. A box has no
// other alignment-worthy coordinate, and adding quarter-points would only invent snap targets nobody
// aims for.
//
// The box is normalized FIRST, and that is load-bearing rather than defensive tidying: QRectF stores
// top-left + size and does NOT canonicalize a negative size, so QRectF(10,0,-4,4).left() is 10 and
// .right() is 6 -- the geometry edges, not the bounding edges. A negative-size box is not exotic here:
// a resize drag that crosses the pinned edge produces one, and point-list kinds (polyline/polygon)
// reach us through a caller-built box. Reading the un-normalized rect would hand back the left and
// right edges swapped, so an align snap would pull a shape the WRONG way by (roughly) twice its width
// and the drawn guide would not be the line the element snapped to. normalized() is a no-op on the
// already-canonical input a plain rect gives, so this only ever fixes the broken case.
void axisLines(const QRectF & boxIn, int axis, qreal lines[3])
{
	const QRectF box = boxIn.normalized();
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

// True when `c` should replace the incumbent `best`.
//
//   1. An unset best is always replaced; an unset candidate never is.
//   2. A strictly NEARER candidate wins.
//   3. An exact distance tie is broken GEOGRAPHICALLY, never by scan order: the candidate whose target
//      line is nearest the moving box's own center wins, and a remaining tie goes to the smaller
//      coordinate (left/before-right, top/before-bottom).
//
// Rule 3 matters more than it looks. Scan order here is DOM order -- PEItemPlan emits planned units in
// document order, which for a footprint is pad-numbering order, an authoring detail with no geometric
// meaning. A tie decided by scan order would mean that adding, removing, or renumbering an unrelated pad
// could change which neighbour a drag snaps to: a reproducible-but-arbitrary answer that a user can never
// predict or reproduce by eye, and one that makes a golden depend on the shape of a fixture rather than on
// behaviour. Deciding by "which line is closest to where I'm dragging" is what a user reads as the natural
// winner, and it is invariant under any reordering of the sibling list.
//
// (The element-vs-grid case needs no rule of its own: siblings are scanned before the grid within an axis,
// so a grid candidate is never the incumbent while a graphic is in range -- rule 3 of the header contract
// is honoured by scan order, which is the one place scan order is the right tool, because it encodes a
// real preference rather than an accident of document layout.)
bool betterThan(const Candidate & c, const Candidate & best, qreal reference)
{
	if (!best.valid) return true;
	if (!c.valid) return false;
	if (c.distance != best.distance) return c.distance < best.distance;
	if (c.lineIndex != best.lineIndex) return c.lineIndex < best.lineIndex;   // leading edge before center
	// Ties only ever compare like-for-like from here on: same distance AND the same moving line is being
	// corrected, so the two targets are interchangeable from the user's point of view and picking either
	// is a coin flip unless the rule is geographic. `reference` is that shared line's own un-snapped
	// coordinate, so this reads "of the two equally-close lines I could land on, take the one nearer where
	// I already am" -- a nearer neighbour wins. It deliberately does NOT compare across line indices (that
	// would let a center-line candidate beat the edge the user was lining up, which is how the first cut of
	// this rule regressed the plain left-edge-to-left-edge case).
	const qreal dc = qAbs(c.target - reference);
	const qreal db = qAbs(best.target - reference);
	if (dc != db) return dc < db;
	return c.target < best.target;      // exact mirror image: lower/left coordinate, deterministically
}


// The closest candidate strictly within `tolerance`. Ties keep the incumbent, so the result is a
// deterministic function of the input order (the caller's sibling order) and the goldens are stable.
// `best` is an OUT-param (the running winner), so its inherited name-hiding of the free betterThan()
// above is what we want here -- keep the compiler from reading that as a member lookup.
void consider(const QVector<Candidate> & candidates, qreal tolerance, Candidate * best, qreal reference)
{
	for (const Candidate & c : candidates) {
		if (!c.valid) continue;              // an unset slot must never register as a distance-0 snap
		if (c.distance > tolerance) continue;
		if (!::betterThan(c, *best, reference)) continue;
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
	bool fromGrid = false;      // whether this axis's winner came from the grid, not an element
	PEAlign::Guide guide;
};

// The best snap for one axis of a move: match each of the moving box's three lines against every sibling's
// three lines on that axis, and (as a fallback) against the grid. The delta returned is a correction to
// the WHOLE box, because a move translates it.
AxisSnap bestMoveAxisSnap(const QRectF & proposedBox, int axis,
                          const QVector<PEAlign::SnapTarget> & siblings,
                          qreal tolerancePx, qreal gridPx, qreal grabValue)
{
	AxisSnap out;
	Candidate best;   // .valid == false until a candidate is recorded
	// Deterministic source order: proposed lines left->center->right (axisLines() emits them ascending)
	// crossed with siblings in the caller's order, crossed with their lines ascending. Scan order is the
	// ONLY tie-break (betterThan() keeps the incumbent on an equal distance), so it has to be part of the
	// documented contract rather than an accident of loop nesting: the previous loop order (sibling
	// outermost, moving line innermost) let the FIRST-LISTED neighbour beat a nearer line of a later one,
	// which made the winner depend on the order two unrelated parts happened to appear in the DOM. Now two
	// neighbours that are genuinely the same distance apart resolve identically whichever way they are
	// listed -- and test_pealign asserts exactly that, in both orders.
	qreal proposed[3];
	axisLines(proposedBox, axis, proposed);   // see axisLines(): the normalization is load-bearing

	// Sibling candidates: every (moving line, sibling line) pairing on this axis. The distance is measured
	// from the moving box's own line, because a MOVE translates the whole box -- the correction is
	// "how far must the box travel for THIS line to sit on THAT one", not "how far apart are the boxes".
	// Tie reference for betterThan(): the moving box's own center on this axis.
	const qreal reference = proposed[1];
	for (int mi = 0; mi < 3; ++mi) {
		for (int si = 0; si < siblings.count(); ++si) {
			const PEAlign::SnapTarget & s = siblings.at(si);
			if (!s.box.isValid()) continue;
			qreal theirs[3];
			axisLines(s.box, axis, theirs);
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
				if (::betterThan(c, best, proposed[mi])) best = c;
			}
		}
	}

	// The grid is the FALLBACK (rule 3): consulted ONLY when no graphic won this axis, so an element the
	// user is lining up against always beats an invisible line the pointer merely crossed. The previous
	// shape of this block fed the grid candidates into the SAME running best as the elements, which let a
	// grid line at distance 0.4 steal an axis from a graphic at 0.6.
	//
	// The grid is measured against the GRAB POINT alone (see the header note): a grid is a pitch, so the
	// point being dragged is what must land on it, and letting a box's center line claim the grid would
	// slide the shape by half its width and throw a pad pitch off-grid. The winning line index is reported
	// as the leading edge (0) so the caller can extend the guide from the box edge that now sits on it.
	if (!best.valid && gridPx > 0.0) {
		QVector<Candidate> gridCands;
		gridCandidates(grabValue, gridPx, tolerancePx, &gridCands);
		Candidate gridBest;   // .valid == false until a grid line is in range
		for (Candidate & gc : gridCands) gc.lineIndex = 0;
		consider(gridCands, tolerancePx, &gridBest, proposed[1]);
		if (gridBest.valid) best = gridBest;
	}

	if (!best.valid) return out;    // rule 4: nothing in range -- no snap, no guide

	out.hit = true;
	out.distance = best.distance;
	out.fromGrid = best.fromGrid;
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
                                       qreal gridPx,
                                       const QPointF & grabPoint)
{
	AlignResult out;
	out.snappedBox = proposedBox;
	if (!proposedBox.isValid() || tolerancePx <= 0.0) return out;
	Q_UNUSED(movingBox);   // a move preserves the size, so the proposed box already carries it

	const AxisSnap sx = bestMoveAxisSnap(proposedBox, kAxisX, siblings, tolerancePx, gridPx, grabPoint.x());
	const AxisSnap sy = bestMoveAxisSnap(proposedBox, kAxisY, siblings, tolerancePx, gridPx, grabPoint.y());

	// Rule 2 (single-axis bias): only ONE axis may move; the other stays exactly where the pointer went.
	// That is what keeps a drag deliberate instead of teleporting the element onto lines nobody aimed at.
	//
	// Ranking, best first -- the ORDER of these keys is the whole behaviour:
	//   1. an axis that needs NO correction (distance exactly 0: it already sits on a graphic or grid line)
	//      is SKIPPED. It is not a candidate for "what the user was aiming at": a component at an exact
	//      coordinate got there because of where the document was authored, not because of this drag.
	//      Letting it win is precisely the hijack this rule exists to stop -- a shape whose top edge
	//      happens to rest on a 10-px grid line would lock vertically and refuse every horizontal align.
	//      If BOTH axes need no correction there is nothing to correct at all, so the drag is left alone.
	//   2. an ELEMENT snap outranks a GRID snap on the other axis. A grid is a fallback, not a competitor:
	//      honouring the graphic the user lined up against is the point; snapping to an invisible line the
	//      pointer happened to cross is not. (Same "a graphic beats the grid" rule the per-axis scan
	//      applies, enforced across axes too -- otherwise an element can win *inside* an axis and still
	//      lose the axis itself to the other axis's grid line, which would make the two rules contradict.)
	//   3. the NEARER candidate wins; an exact tie goes to x, so the result stays deterministic.
	// Rule 2 (single-axis bias): only ONE axis may move; the other stays exactly where the pointer put it.
	// That is what keeps a drag deliberate instead of teleporting the element onto lines nobody aimed at,
	// and it is why a guide is a single line rather than a crosshair the shape snaps behind.
	//
	// Ranking, best first. The ORDER of these keys is the behaviour, and each one is here for a reason a
	// future reader can check against a user-visible symptom:
	//   1. an ELEMENT snap outranks a GRID snap. A graphic on screen is what the user was lining the shape
	//      up against; a grid line is a fallback pitch the pointer happened to cross. (The same rule the
	//      per-axis scan already enforces by only consulting the grid when no element won -- enforced here
	//      across axes too, or an element could win inside an axis and still lose the axis to the other
	//      axis's grid line.)
	//   2. the axis already sitting EXACTLY on a line (distance 0) is skipped. It got there from where the
	//      document was authored, not from this drag, so it is not "what the user is aiming at" -- letting
	//      it win locks that axis and silently defeats every align on the other one (a footprint pad whose
	//      top edge rests on the grid would refuse to snap sideways, forever, with no visible reason).
	//      If BOTH axes are exact there is nothing to correct, so the drag is left alone.
	//   3. the NEARER candidate wins, so the user's aim outranks a coincidental neighbour.
	//   4. an exact tie goes to x, which keeps the outcome deterministic instead of order-dependent.
	const bool sxActive = sx.hit && (sx.distance != 0.0);
	const bool syActive = sy.hit && (sy.distance != 0.0);
	bool xWins;
	if (!sxActive)                    xWins = false;
	else if (!syActive)               xWins = true;
	else if (sx.fromGrid != sy.fromGrid) xWins = !sx.fromGrid;          // key 1: element outranks grid
	else if (sx.distance != sy.distance) xWins = sx.distance < sy.distance; // key 3: nearer wins
	else                              xWins = true;                      // key 4: tie to x
	if (xWins) {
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
	// Tie reference for both edge scans below: the midpoint of the two live edges, i.e. where the box
	// being resized actually sits on this axis. See betterThan() for why ties are decided geographically.
	// Each scan below moves exactly ONE coordinate, so each passes its own coordinate as the tie
	// reference: candidates inside a single scan always correct the same line, which is the like-for-like
	// comparison betterThan() requires.
	const qreal grabbedRef = proposedEdge;
	const qreal fixedRef   = fixedEdge;

	// --- the grabbed edge: nearest sibling line, else nearest grid line, within tolerance --------------
	Candidate best;   // .valid == false until a candidate is recorded
	// All three lines (edges AND center), matching snapMove: lining the edge you are dragging up against a
	// neighbour's CENTRE is a real intent -- "make this pad's edge reach the middle of that one" -- so a
	// resize is allowed to centre-align exactly as a move is. The crossing hazard this raises (a grabbed
	// edge snapping past its own pinned edge) is handled honestly at the end of this function, where both
	// final edges are known, rather than by shrinking the candidate set and silently losing a useful snap.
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
			if (betterThan(c, best, grabbedRef)) best = c;
		}
	}

	// The grid is the fallback, as in snapMove -- and it only wins a call no element line won at all.
	if (!best.valid) {
		QVector<Candidate> gridCands;
		gridCandidates(proposedEdge, gridPx, tolerancePx, &gridCands);
		Candidate g;   // unset, so consider() can take the nearest grid line
		consider(gridCands, tolerancePx, &g, grabbedRef);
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
			// EDGES ONLY (indices 0 and 2), which is not the same candidate set as the grabbed edge above.
			// The grabbed edge may centre-align -- lining a shape up mid-neighbour is a real intent. The
			// edge the user did NOT grab is being moved as a side effect, and dragging it onto a sibling's
			// CENTRE would rest an edge on a coordinate that is not an edge of anything: it would silently
			// rewrite a dimension nobody touched, and (worse) it is how a pinned edge ends up dragged past
			// the grabbed one. Restricting this scan to real edges keeps the far-edge assist to "keep the
			// sides flush", which is the only thing it is allowed to do.
			for (int ti = 0; ti < 3; ti += 2) {
				const qreal d = qAbs(fixedEdge - theirs[ti]);
				if (d > tolerancePx) continue;
				Candidate c;
				c.valid = true;
				c.distance = d;
				c.target = theirs[ti];
				c.targetIndex = si;
				if (betterThan(c, fb, fixedRef)) fb = c;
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

	// Contract guard (see the header): the grabbed edge and the pinned edge after its own snap must never
	// end up crossed or collapsed, because the caller builds its box straight from the two and writes the
	// result into the DOM. The edge-only scans above make this unreachable for real geometry; if it ever
	// fires, the assist is WITHDRAWN (never the grabbed snap) -- the pinned edge simply stays exactly where
	// the user left it, so the worst case degrades to "no far-edge help on this drag" instead of writing a
	// negative-size element, and the grabbed edge the user actually dragged is never second-guessed.
	if (fixedDelta && *fixedDelta != 0.0) {
		const qreal pinned = fixedEdge + *fixedDelta;
		const bool crossed = (snappedEdge > fixedEdge) ? (pinned >= snappedEdge)
		                                               : (pinned <= snappedEdge);
		if (crossed) {
			*fixedDelta = 0.0;
			if (fixedGuide) *fixedGuide = Guide();
		}
	}

	return snappedEdge;
}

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

// Golden tests for the R3 drag-in alignment / snapping core (docs/design/pe-editor-roadmap.md R3).
//
// These pin the DECISION, not the plumbing: which neighbour line wins, how far away the pull stops, which
// axis is allowed to move, what the guide line reports, and -- equally important -- the cases where NOTHING
// may be snapped (beyond tolerance, degenerate input, a fixed-edge snap that would invert the box). The
// editor's wiring of these results into a live drag is covered by test_pesvgeditor, which links the widget
// stack; this suite stays pure (Qt Core/Xml + the preference store) so the goldens are exact.
//
// The preference tests PIN the store to a throwaway ini file (QSettings::setPath + setDefaultFormat) so
// they never read or write the developer's real config -- AGENTS.md §4 ("feature toggles are real
// preferences; tests must pin such settings to be deterministic").
//
// NOTE (AGENTS.md §5): CONFIG += testcase requires the Q_OBJECT test class to live IN this .cpp so qmake's
// in-source .moc rule keys on it; do not move it to a sibling header.

#include <QtTest>
#include <QTemporaryDir>

#include "pealign.h"

namespace {

// Point the default QSettings at a throwaway file, before any test constructs one. The dir is
// heap-allocated and intentionally never deleted: it must outlive every QSettings() the code creates.
void useScratchSettings()
{
	QSettings::setDefaultFormat(QSettings::IniFormat);
	QTemporaryDir * dir = new QTemporaryDir();
	Q_ASSERT(dir->isValid());
	QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, dir->path());
}

PEAlign::SnapTarget target(const QString & id, qreal x, qreal y, qreal w, qreal h)
{
	PEAlign::SnapTarget t;
	t.box = QRectF(x, y, w, h);
	t.id = id;
	return t;
}

}   // namespace

class TestPEAlign : public QObject
{
	Q_OBJECT

private slots:
	void initTestCase();

	// ---- snapMove: the edge/center alignment cases the roadmap names -------------------------------
	void snapMove_leftEdgeToSiblingLeftEdge();
	void snapMove_centerToCenter();
	void snapMove_nothingSnapsBeyondTolerance();
	void snapMove_closestCandidateWins();
	void snapMove_singleAxisBiasNearerAxisWins();
	void snapMove_verticalSnapProducesHorizontalGuide();
	void snapMove_guideReachesTheTarget();
	void snapMove_sizeIsPreservedExactly();
	void snapMove_ignoresInvalidTargetsAndDegenerateInput();

	// ---- snapMove: the optional grid ---------------------------------------------------------------
	void snapMove_gridFiresOnlyWhenNoGraphicMatched();
	void snapMove_gridPicksTheNearestLineNotTheLowerOne();
	void snapMove_gridRespectsToleranceAndCarriesNoTarget();
	void snapMove_graphicBeatsGridOnTheSameAxis();

	// ---- snapResizeEdge ----------------------------------------------------------------------------
	void snapResizeEdge_grabbedEdgeSnapsToSiblingEdge();
	void snapResizeEdge_fixedEdgeAlsoSnapsSoBothSidesAlign();
	void snapResizeEdge_fixedEdgeCannotInvertTheBox();
	void snapResizeEdge_horizontalAxisIsIndependent();
	void snapResizeEdge_noSnapLeavesEverythingCleared();
	void snapResizeEdge_gridFallbackForTheGrabbedEdgeOnly();

	// ---- helpers + preferences ---------------------------------------------------------------------
	void applyDelta_translatesWithoutTouchingSize();
	void milsToPx_matchesTheR2UnitScale();
	void snapPreferenceRoundTripsAndDefaultsToOn();
	void gridPreferenceIsMilsInPxOutAndOffByDefault();
	void gridPreferenceRejectsGarbageAndClearsWithZero();
};

// ---- snapMove ---------------------------------------------------------------------------------------

// The roadmap's named case: dragging so a pad's LEFT edge meets another pad's left edge must snap it and
// report a vertical guide attributed to that pad.
void TestPEAlign::snapMove_leftEdgeToSiblingLeftEdge()
{
	const PEAlign::SnapTarget pad = target("pad1", 20, 50, 10, 10);
	const QRectF proposed(20.8, 0, 5, 5);          // 0.8px off pad1's left edge == within a 4px grab

	const PEAlign::AlignResult r = PEAlign::snapMove(proposed, proposed, {pad}, 4.0);

	QVERIFY(r.snappedX);
	QVERIFY(!r.snappedY);
	QCOMPARE(r.snappedBox, QRectF(20, 0, 5, 5));   // pulled onto the neighbour's left edge
	QCOMPARE(r.guides.count(), 1);
	QCOMPARE(r.guides.at(0).orientation, PEAlign::Guide::Orientation::Vertical);
	QCOMPARE(r.guides.at(0).position, 20.0);
	QCOMPARE(r.guides.at(0).targetId, QStringLiteral("pad1"));
}

// Center-to-center is the other alignment users actually want when lining pads up in a row.
void TestPEAlign::snapMove_centerToCenter()
{
	// Target small pad centred at x=50. The moving box is wide (20) so its own LEFT/RIGHT edges (40.4 /
	// 60.4) sit 9.6px from any pad line -- comfortably out of a 4px grab -- leaving its CENTER (50.4) as the
	// only line in range (0.4 from the pad's centre at 50). So the snap is provably centre-to-centre.
	const PEAlign::SnapTarget pad = target("pad1", 48, 50, 4, 4);       // center x == 50
	const QRectF proposed(40.4, 0, 20, 6);                             // center x == 50.4

	const PEAlign::AlignResult r = PEAlign::snapMove(proposed, proposed, {pad}, 4.0);

	QVERIFY(r.snappedX);
	QVERIFY(qFuzzyCompare(r.snappedBox.center().x(), 50.0));           // centres now coincide
	QCOMPARE(r.guides.at(0).position, 50.0);
}

// Past the grab distance, nothing may move and no guide may appear: a snap the user did not ask for is a
// bug, and a guide for a snap that did not happen is a lie.
void TestPEAlign::snapMove_nothingSnapsBeyondTolerance()
{
	const PEAlign::SnapTarget pad = target("pad1", 20, 100, 4, 4);
	// Target x-lines are 20 / 22 / 24. The box's x-lines (5.0, 8.0, 11.0) are all >= 9px away, and its
	// y-lines (0, 2.5, 5) are ~95px away -- so NOTHING is within the 4px grab on either axis.
	const QRectF proposed(5.0, 0.0, 6.0, 5.0);

	const PEAlign::AlignResult r = PEAlign::snapMove(proposed, proposed, {pad}, 4.0);

	QVERIFY(!r.snappedX);
	QVERIFY(!r.snappedY);
	QCOMPARE(r.snappedBox, proposed);
	QCOMPARE(r.guides.count(), 0);
}

// A nearer edge must never lose to a farther one, whichever order the neighbours arrive in.
void TestPEAlign::snapMove_closestCandidateWins()
{
	// A genuine near-tie, which is the case that actually decides an alignment: near offers x-lines
	// 30/35/40 and far offers 30.4/35.4/40.4. Park the box's left edge at 30.2 so its leading edge is
	// nearer to near's 30 (0.2) than to far's 30.4 (0.4). Asserting BOTH neighbour orders is what pins the
	// invariant -- distance decides, and the order the neighbours were handed in never does.
	// (The previous version parked the box at left=29.0 and still expected the pad at 30. That input is a
	// near-tie in FAR's favour: the moving box's CENTER line (31) sits 0.6 from far's 30.4 and 1.0 from
	// near's 30, so the expectation contradicted the test's own geometry and the engine's 30.4 was right.)
	const PEAlign::SnapTarget nearPad = target("near", 30.0, 100, 10, 10);   // x-lines 30 / 35 / 40
	const PEAlign::SnapTarget farPad  = target("far",  30.4, 100, 10, 10);   // x-lines 30.4 / 35.4 / 40.4
	const QRectF proposed(30.2, 0, 4, 4);                                    // x-lines 30.2 / 32.2 / 34.2

	const PEAlign::AlignResult nearFirst = PEAlign::snapMove(proposed, proposed, {nearPad, farPad}, 4.0);
	QVERIFY(nearFirst.snappedX);
	QCOMPARE(nearFirst.snappedBox.left(), 30.0);
	QCOMPARE(nearFirst.guides.at(0).targetId, QStringLiteral("near"));

	// Same drag, neighbours handed in the opposite order: the SAME pad must win.
	const PEAlign::AlignResult farFirst = PEAlign::snapMove(proposed, proposed, {farPad, nearPad}, 4.0);
	QCOMPARE(farFirst.snappedBox.left(), 30.0);
	QCOMPARE(farFirst.guides.at(0).targetId, QStringLiteral("near"));

	// The mirror case: park the box clearly nearer far so far must win in BOTH orders too. Together with
	// the two asserts above, this is the whole invariant -- for a FIXED box position, the winning
	// neighbour must not depend on the order the neighbour list was assembled in.
	const QRectF towardFar(35.6, 0, 4, 4);   // x-lines 35.6 / 37.6 / 39.6: 0.2 off far's 35.4, 0.6 off 35
	const PEAlign::AlignResult farWins = PEAlign::snapMove(towardFar, towardFar, {nearPad, farPad}, 4.0);
	QCOMPARE(farWins.snappedBox.left(), 35.4);
	QCOMPARE(farWins.guides.at(0).targetId, QStringLiteral("far"));
	const PEAlign::AlignResult farWinsRev = PEAlign::snapMove(towardFar, towardFar, {farPad, nearPad}, 4.0);
	QCOMPARE(farWinsRev.snappedBox.left(), 35.4);
	QCOMPARE(farWinsRev.guides.at(0).targetId, QStringLiteral("far"));
}

// With a candidate on BOTH axes, exactly one axis may move -- the nearer one. The other stays where the
// pointer went. This is what keeps a drag deliberate instead of teleporting onto lines nobody aimed at.
void TestPEAlign::snapMove_singleAxisBiasNearerAxisWins()
{
	const PEAlign::SnapTarget pad = target("pad1", 40, 60, 10, 10);      // x-lines 40/45/50, y-lines 60/65/70
	const QRectF proposed(40.5, 80.0, 6, 6);   // x-lines 40.5/43.5/46.5 (40.5 is 0.5 off 40)
	                                           // y-lines 80/83/86 -- all >= 16px off any y-line
	const PEAlign::AlignResult nearX = PEAlign::snapMove(proposed, proposed, {pad}, 4.0);
	QVERIFY(nearX.snappedX);
	QVERIFY(!nearX.snappedY);
	QCOMPARE(nearX.guides.count(), 1);
	QCOMPARE(nearX.guides.at(0).orientation, PEAlign::Guide::Orientation::Vertical);

	// Flip it: now y is the near axis (y-line 59.5 is 0.5 off the pad's top 60) and every x-line is out of
	// range, so only the horizontal guide appears.
	const QRectF flipped(80.0, 59.5, 6, 6);
	const PEAlign::AlignResult nearY = PEAlign::snapMove(flipped, flipped, {pad}, 4.0);
	QVERIFY(!nearY.snappedX);
	QVERIFY(nearY.snappedY);
	QCOMPARE(nearY.guides.count(), 1);
	QCOMPARE(nearY.guides.at(0).orientation, PEAlign::Guide::Orientation::Horizontal);
}

void TestPEAlign::initTestCase()
{
	useScratchSettings();
}

// A vertical-axis snap must produce a HORIZONTAL guide, or the chrome points at the wrong axis.
void TestPEAlign::snapMove_verticalSnapProducesHorizontalGuide()
{
	const PEAlign::SnapTarget pad = target("pad1", 0, 0, 10, 10);        // y-lines 0 / 5 / 10
	// Box's y-lines 9.7 / 10.7 / 11.7 -- only 9.7 is in range (0.3 off the bottom line y=10). Its x-lines
	// (100 / 101 / 102) are 90px+ away, so this is unambiguously a vertical (y) snap.
	const QRectF proposed(100, 9.7, 2, 2);

	const PEAlign::AlignResult r = PEAlign::snapMove(proposed, proposed, {pad}, 4.0);

	QVERIFY(r.snappedY);
	QCOMPARE(r.snappedBox.top(), 10.0);
	QCOMPARE(r.guides.at(0).orientation, PEAlign::Guide::Orientation::Horizontal);
	QCOMPARE(r.guides.at(0).position, 10.0);
}

// A guide that stops at the dragged element is only half the feedback: it must visibly reach the graphic it
// snapped to, which is why the extent is the union of the two spans on the other axis.
void TestPEAlign::snapMove_guideReachesTheTarget()
{
	// Snap on x onto pad1's left edge (10). The guide is vertical, so its extent spans the OTHER (y) axis:
	// the union of the dragged box (y 0..4) and the target (y 100..110) = 0..110.
	const PEAlign::SnapTarget pad = target("pad1", 10, 100, 10, 10);
	const QRectF proposed(9.7, 0, 4, 4);          // left edge 9.7 is 0.3 off pad1's left 10

	const PEAlign::AlignResult r = PEAlign::snapMove(proposed, proposed, {pad}, 4.0);

	QVERIFY(r.snappedX);
	QCOMPARE(r.guides.at(0).extent, QPointF(0.0, 110.0));
}

// Snapping is a correction to a POSITION. It must never scale or skew the shape.
void TestPEAlign::snapMove_sizeIsPreservedExactly()
{
	const PEAlign::SnapTarget pad = target("pad1", 10, 100, 10, 10);     // left edge 10 (x only)
	const QRectF proposed(9.7, 7.25, 3.5, 2.5);   // left 9.7 -> snaps to 10; y-lines are far from pad1's

	const PEAlign::AlignResult r = PEAlign::snapMove(proposed, proposed, {pad}, 4.0);

	QVERIFY(r.snappedX);
	QCOMPARE(r.snappedBox.width(), 3.5);
	QCOMPARE(r.snappedBox.height(), 2.5);
	QCOMPARE(r.snappedBox.top(), 7.25);           // y untouched (the single-axis bias kept x)
}

// Two hazards the candidate set must exclude: a sibling whose bounds were not computable, and a degenerate
// proposed box / tolerance. Neither may produce a fabricated snap.
void TestPEAlign::snapMove_ignoresInvalidTargetsAndDegenerateInput()
{
	const QRectF proposed(10, 10, 4, 4);

	// A target list containing only an invalid box offers nothing to snap to.
	const PEAlign::AlignResult bad = PEAlign::snapMove(proposed, proposed, {target("junk", 10, 10, 0, 0)}, 4.0);
	QVERIFY(!bad.snappedX);
	QVERIFY(!bad.snappedY);
	QCOMPARE(bad.guides.count(), 0);

	// An invalid PROPOSED box comes back untouched rather than being "helpfully" manufactured into a snap.
	const QRectF invalid;
	const PEAlign::AlignResult none = PEAlign::snapMove(invalid, invalid, {target("pad1", 10, 10, 4, 4)}, 4.0);
	QCOMPARE(none.snappedBox, invalid);
	QVERIFY(!none.snappedX && !none.snappedY);

	// A zero tolerance means "snapping is off", not "snap to whatever".
	const PEAlign::AlignResult off = PEAlign::snapMove(proposed, proposed, {target("pad1", 10.1, 10, 4, 4)}, 0.0);
	QCOMPARE(off.snappedBox, proposed);
	QCOMPARE(off.guides.count(), 0);
}

// ---- snapMove: the optional grid --------------------------------------------------------------------

// The grid is the FALLBACK: a real graphic on screen always beats an invisible line.
void TestPEAlign::snapMove_gridFiresOnlyWhenNoGraphicMatched()
{
	const PEAlign::SnapTarget pad = target("pad1", 50, 50, 10, 10);   // far away on x
	const QRectF proposed(9.4, 200, 4, 4);                            // x 9.4 -> grid 10 (0.6px); y: nothing

	const PEAlign::AlignResult r = PEAlign::snapMove(proposed, proposed, {pad}, 4.0, 10.0, proposed.topLeft());

	QVERIFY(r.snappedX);
	QCOMPARE(r.snappedBox.left(), 10.0);
	QCOMPARE(r.guides.count(), 1);
	// A grid snap involves no element, so the guide must not claim one -- otherwise a shell would report
	// "aligned to pad1" for a snap that had nothing to do with pad1.
	QVERIFY(r.guides.at(0).targetId.isEmpty());
}

// Snapping must pick the NEAREST grid line, not always the lower one, or every drag would drift down/left.
void TestPEAlign::snapMove_gridPicksTheNearestLineNotTheLowerOne()
{
	const QRectF proposed(19.3, 0, 2, 2);      // x: 19.3 is 0.7 from 20 and 1.3 from 10 -- nearer to 20

	// The grab point is the box's leading corner, i.e. a plain whole-element drag where the element's
	// top-left tracks the cursor. See the header: the grid is a pitch, so it is measured against the point
	// actually being dragged.
	const PEAlign::AlignResult r = PEAlign::snapMove(proposed, proposed, {}, 4.0, 10.0, proposed.topLeft());

	QCOMPARE(r.snappedBox.left(), 20.0);
}

// Out of range of the grid means no grid snap (and no guide). The guide of a grid snap carries no target.
void TestPEAlign::snapMove_gridRespectsToleranceAndCarriesNoTarget()
{
	const QRectF proposed(6.0, 0, 2, 2);       // x: 6.0 is 4.0 from 10 -- exactly the tolerance, and the
	                                           // nearest is 10 (4.0) vs 0 (6.0): within, so it snaps
	const PEAlign::AlignResult inRange = PEAlign::snapMove(proposed, proposed, {}, 4.0, 10.0, proposed.topLeft());
	QCOMPARE(inRange.snappedBox.left(), 10.0);
	QVERIFY(inRange.guides.at(0).targetId.isEmpty());

	// Out of range on BOTH axes. The y axis matters as much as the x here: the box must not be parked on a
	// grid line either axis, or the "no snap" case silently snaps vertically. The earlier version used
	// y=0, whose top edge sits exactly on the y=0 grid line, so it produced a legitimate vertical guide --
	// the assertion was wrong about its own input, not about the engine.
	const QRectF far(7.0, 3.0, 2, 2);         // x-lines 7/8/9, y-lines 3/4/5: all >= 1.0 from a grid line
	const PEAlign::AlignResult out = PEAlign::snapMove(far, far, {}, 2.0, 10.0, far.topLeft());
	QCOMPARE(out.snappedBox, far);             // grab (7,3) is 3.0 from every grid line on either axis
	QCOMPARE(out.guides.count(), 0);
}

// When both a graphic and the grid could claim the axis, the graphic wins -- and it is the graphic's id the
// guide reports.
void TestPEAlign::snapMove_graphicBeatsGridOnTheSameAxis()
{
	const PEAlign::SnapTarget pad = target("pad1", 11.0, 50, 10, 10);  // left edge 11
	const QRectF proposed(10.6, 0, 3, 3);   // x: 0.6 from the grid line 10, 0.4 from pad1's edge 11

	const PEAlign::AlignResult r = PEAlign::snapMove(proposed, proposed, {pad}, 4.0, 10.0, proposed.topLeft());

	QCOMPARE(r.snappedBox.left(), 11.0);
	QCOMPARE(r.guides.at(0).targetId, QStringLiteral("pad1"));
}

// ---- snapResizeEdge ----------------------------------------------------------------------------------

// Grabbing the right grip and dragging onto a neighbour's edge must put the right edge exactly on it.
void TestPEAlign::snapResizeEdge_grabbedEdgeSnapsToSiblingEdge()
{
	const PEAlign::SnapTarget pad = target("pad1", 40, 0, 10, 10);      // left edge 40
	qreal fixedDelta = -1;
	PEAlign::Guide g, gf;
	bool isGrid = true;

	const qreal snapped = PEAlign::snapResizeEdge(true, 39.4, 20.0, {pad}, 4.0, 0.0,
	                                              &fixedDelta, &g, &gf, &isGrid);

	QCOMPARE(snapped, 40.0);
	QCOMPARE(isGrid, false);
	QCOMPARE(g.position, 40.0);
	QCOMPARE(g.targetId, QStringLiteral("pad1"));
	QCOMPARE(fixedDelta, 0.0);                 // the pinned edge had nothing near it
	QCOMPARE(gf.targetId, QString());
}

// Resizing a box that shares an edge with a neighbour tends to pull the FAR edge off alignment. Offering
// the pinned edge the same snap means one grip drag restores alignment on both sides.
void TestPEAlign::snapResizeEdge_fixedEdgeAlsoSnapsSoBothSidesAlign()
{
	const PEAlign::SnapTarget left  = target("leftEdge",  20, 0, 5, 5);   // left edge 20
	const PEAlign::SnapTarget right = target("rightEdge", 60, 0, 5, 5);   // left edge 60
	qreal fixedDelta = -1;
	PEAlign::Guide g, gf;

	// Drag the RIGHT edge of a box whose pinned LEFT edge is 20.3 onto rightEdge's left edge at 60, i.e.
	// the grabbed edge is PROPOSED AT the target and therefore inside the 4-px grab. (The earlier version
	// passed 45.0, which is 15px away from 60 and outside any sane grab, so "snapped == 60" could never be
	// true: the test contradicted its own comment -- "drag ... onto rightEdge (60)" -- and the engine's
	// 45.0, meaning "no snap", was the honest answer for that input.)
	const qreal snapped = PEAlign::snapResizeEdge(true, 60.0, 20.3, {left, right}, 4.0, 0.0,
	                                              &fixedDelta, &g, &gf);

	QCOMPARE(snapped, 60.0);                     // grabbed edge aligned onto rightEdge
	QCOMPARE(fixedDelta, 20.0 - 20.3);           // pinned edge pulled onto 20 as well
	QCOMPARE(gf.position, 20.0);
	QCOMPARE(gf.targetId, QStringLiteral("leftEdge"));
}

// The grabbed edge always wins: the pinned edge may only move if applying that snap cannot invert or
// collapse the box. A caller must never be handed a delta that yields a negative width.
void TestPEAlign::snapResizeEdge_fixedEdgeCannotInvertTheBox()
{
	const PEAlign::SnapTarget beyond = target("beyond", 100, 0, 5, 5);   // left edge 100
	qreal fixedDelta = -1;

	// Dragging the LEFT edge rightwards to ~50 while the pinned RIGHT edge is 60: snapping the right edge
	// to 100 would be fine, but here the candidate sits between the grabbed edge and the pinned one, which
	// WOULD invert the box, so it must be refused.
	const qreal snapped = PEAlign::snapResizeEdge(true, 50.0, 60.0, {beyond}, 4.0, 0.0, &fixedDelta);
	QCOMPARE(fixedDelta, 0.0);
	QCOMPARE(snapped, 50.0);                     // nothing was in tolerance for either edge

	// The inverting case, built so the REFUSAL is what is under test rather than the range check: the
	// candidate sits at 55.001, INSIDE the 6-px grab of the pinned edge at 60 (distance 4.999), so the
	// fixed-edge scan genuinely finds it -- but applying it would drag the pinned edge to 55.001 while the
	// grabbed edge has been pulled to 56.000, i.e. past it, inverting the box. The engine must refuse it.
	// (The earlier version used a candidate at 55 and a 6-px tolerance: 5 is INSIDE 6, so its comment's
	// claim that the candidate was "out of a 6px tolerance" was false, and the engine's fixedDelta == 5
	// was the correct answer for the input it was given.)
	// The inverting case, built so the REFUSAL is genuinely what is under test.
	//
	// The rule being checked: the pinned edge is the one the user did NOT grab, so its assist may only
	// ever be withdrawn -- never the grabbed edge's snap -- and it must never leave the two edges crossed,
	// because the caller writes both straight into the DOM.
	//
	// Geometry: the box is being dragged LEFT (grabbed edge proposed at 56, pinned RIGHT edge at 60, so
	// final width = 60 - 56 = 4). The sibling sits at 52..56, so it offers the lines 52 / 54 / 56.
	//   * grabbed edge: its own center-align candidate 56 is an exact hit (distance 0) -> snapped 56.
	//   * pinned edge: nearest sibling line is 56 (distance 4 < 6 tolerance) -> would move to 56.
	// Applying that would put BOTH edges at 56 -- a collapsed (zero-width) box, and in the neighbouring
	// cases an outright inversion. The guard must withdraw the pinned snap and leave the grabbed snap.
	qreal fd2 = -1;
	PEAlign::Guide g2, gf2;
	const qreal s2 = PEAlign::snapResizeEdge(true, 56.0, 60.0, {target("collide", 52, 0, 4, 5)}, 6.0, 0.0,
	                                         &fd2, &g2, &gf2);
	QCOMPARE(s2, 56.0);                          // the grabbed edge keeps ITS snap, untouched
	QCOMPARE(fd2, 0.0);                          // the pinned assist is withdrawn: it cannot be applied
	QCOMPARE(gf2.targetId, QString());           // and no guide may be drawn for a withdrawn snap

	// The same sibling where applying the pinned assist IS legal: drag the grabbed edge to 40 so the box
	// spans 40..60, and the pinned edge can move to 56 and stay on the far side of the grabbed one. This
	// proves the refusal above came from the guard and not from the candidate being out of reach.
	qreal fd3 = -1;
	PEAlign::Guide gf3;
	const qreal s3 = PEAlign::snapResizeEdge(true, 40.0, 60.0, {target("collide", 52, 0, 4, 5)}, 6.0, 0.0,
	                                         &fd3, nullptr, &gf3);
	QCOMPARE(s3, 40.0);
	QCOMPARE(fd3, 56.0 - 60.0);                  // pinned edge pulled onto the sibling's right edge
	QCOMPARE(gf3.targetId, QStringLiteral("collide"));
}

// A top/bottom grip snaps on y and must not be influenced by x-only alignment.
void TestPEAlign::snapResizeEdge_horizontalAxisIsIndependent()
{
	const PEAlign::SnapTarget pad = target("pad1", 0, 30, 10, 10);      // top y == 30
	PEAlign::Guide g;
	const qreal snapped = PEAlign::snapResizeEdge(false, 29.5, 10.0, {pad}, 4.0, 0.0,
	                                              nullptr, &g);
	QCOMPARE(snapped, 30.0);
	QCOMPARE(g.orientation, PEAlign::Guide::Orientation::Horizontal);
	QCOMPARE(g.position, 30.0);

	// The same call on the vertical axis must NOT snap to that y-only candidate.
	PEAlign::Guide gv;
	const qreal v = PEAlign::snapResizeEdge(true, 29.5, 10.0, {pad}, 4.0, 0.0, nullptr, &gv);
	QCOMPARE(v, 29.5);
	QCOMPARE(gv.targetId, QString());
}

// Nothing in range: the edge stays put and every out-param is CLEARED, so a caller cannot draw a stale
// guide or write a stale fixed-edge delta from the previous frame.
void TestPEAlign::snapResizeEdge_noSnapLeavesEverythingCleared()
{
	qreal fixedDelta = 123.0;
	PEAlign::Guide g;  g.position = 999;  g.targetId = "stale";
	PEAlign::Guide gf; gf.position = 999;  gf.targetId = "stale";
	bool isGrid = true;

	const qreal snapped = PEAlign::snapResizeEdge(true, 500.0, 20.0, {target("pad1", 0, 0, 10, 10)},
	                                              4.0, 0.0, &fixedDelta, &g, &gf, &isGrid);

	QCOMPARE(snapped, 500.0);
	QCOMPARE(fixedDelta, 0.0);
	QCOMPARE(g.position, 0.0);        QCOMPARE(g.targetId, QString());
	QCOMPARE(gf.position, 0.0);       QCOMPARE(gf.targetId, QString());
	QCOMPARE(isGrid, false);
}

// The grabbed edge falls back to the grid; the PINNED edge deliberately never does -- re-snapping an edge
// the user did not grab would move geometry nobody asked to move.
void TestPEAlign::snapResizeEdge_gridFallbackForTheGrabbedEdgeOnly()
{
	qreal fixedDelta = -1;
	PEAlign::Guide g, gf;
	bool isGrid = false;

	// Grid 10. grabbed 20.4 -> 20 (grid). pinned 40.4 also sits 0.4 off a grid line 40 -- and must NOT move.
	const qreal snapped = PEAlign::snapResizeEdge(true, 20.4, 40.4, {}, 4.0, 10.0,
	                                              &fixedDelta, &g, &gf, &isGrid);

	QCOMPARE(snapped, 20.0);
	QCOMPARE(isGrid, true);
	QCOMPARE(g.targetId, QString());          // a grid guide claims no element
	QCOMPARE(fixedDelta, 0.0);
	QCOMPARE(gf.targetId, QString());
}



// ---- helpers + preferences ---------------------------------------------------------------------------

void TestPEAlign::applyDelta_translatesWithoutTouchingSize()
{
	const QRectF b(10, 20, 30, 40);
	const QRectF m = PEAlign::applyDelta(b, QPointF(2.5, -3.5));
	QCOMPARE(m, QRectF(12.5, 16.5, 30, 40));
	// A zero delta must return the box untouched (identity, not a re-normalized copy).
	QCOMPARE(PEAlign::applyDelta(b, QPointF(0, 0)), b);
}

void TestPEAlign::milsToPx_matchesTheR2UnitScale()
{
	// 90 user units per inch, so 1 mil (0.001 in) == 0.09 user units. Pinned exactly, and it round-trips:
	// the grid must agree with the readout's idea of a mil (both go through PEUnits).
	QVERIFY(qFuzzyCompare(PEAlign::milsToPx(1.0), 0.09));
	QVERIFY(qFuzzyCompare(PEAlign::milsToPx(1000.0), 90.0));
	QVERIFY(qFuzzyCompare(PEAlign::pxToMils(90.0), 1000.0));
	QVERIFY(qFuzzyCompare(PEAlign::pxToMils(PEAlign::milsToPx(67.0)), 67.0));
}

// AGENTS.md §4: a feature toggle is a real preference, and the default matters -- snapping is ON unless the
// user switched it off, and the store round-trips both ways.
void TestPEAlign::snapPreferenceRoundTripsAndDefaultsToOn()
{
	QSettings s;
	s.remove(QLatin1String(PEAlign::kSnapPreferenceKey));

	QCOMPARE(PEAlign::readSnapPreference(), true);      // default ON
	PEAlign::writeSnapPreference(false);
	QCOMPARE(PEAlign::readSnapPreference(), false);
	PEAlign::writeSnapPreference(true);
	QCOMPARE(PEAlign::readSnapPreference(), true);
}

// The grid preference is authored in MILS (the PCB convention) but reported in px (the space everything
// downstream works in). Off (0) by default so a fresh install snaps only to real graphics.
void TestPEAlign::gridPreferenceIsMilsInPxOutAndOffByDefault()
{
	QSettings s;
	s.remove(QLatin1String(PEAlign::kGridPreferenceKey));

	QCOMPARE(PEAlign::readGridPreference(), 0.0);       // off by default

	PEAlign::writeGridPreference(100.0);                // 100 mil
	QVERIFY(qFuzzyCompare(PEAlign::readGridPreference(), 9.0));   // 100 * 90/1000 px
}

// A nonsense grid must not poison the store or hand the caller a NaN pitch; 0 legitimately clears it.
void TestPEAlign::gridPreferenceRejectsGarbageAndClearsWithZero()
{
	QSettings s;
	s.remove(QLatin1String(PEAlign::kGridPreferenceKey));

	PEAlign::writeGridPreference(-5.0);                 // refused: negative
	QCOMPARE(PEAlign::readGridPreference(), 0.0);
	QCOMPARE(s.value(QLatin1String(PEAlign::kGridPreferenceKey), 0.0).toDouble(), 0.0);

	PEAlign::writeGridPreference(std::numeric_limits<double>::quiet_NaN());   // refused: NaN
	QCOMPARE(PEAlign::readGridPreference(), 0.0);

	PEAlign::writeGridPreference(50.0);
	QCOMPARE(PEAlign::readGridPreference(), 4.5);
	PEAlign::writeGridPreference(0.0);                  // 0 legitimately clears the grid
	QCOMPARE(PEAlign::readGridPreference(), 0.0);

	// A corrupt stored value reads as "off", never as a NaN grid the caller would multiply into geometry.
	s.setValue(QLatin1String(PEAlign::kGridPreferenceKey), QStringLiteral("banana"));
	s.sync();
	QCOMPARE(PEAlign::readGridPreference(), 0.0);
}

QTEST_MAIN(TestPEAlign)
#include "test_pealign.moc"

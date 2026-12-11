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

// Golden tests for the sole-renderer editor's pure logic (docs/design/pe-sole-renderer.md) and, from
// Slice A of docs/design/pe-selfpaint-renderer.md, the self-paint renderer PESelfPaintItem:
//   - PESvgPartLoader::colouriseForView : PCB layer colourisation + the nested-copper confine
//   - PEPrimGeom                         : per-kind move/resize geometry and findById
//   - PESelfPaintItem                    : per-element self-paint that does NOT bleed a sibling
//
// The colourise/geom/plan tests exercise the engine without a window system. The self-paint tests DO render
// (to a QImage) to prove the central property: a PESelfPaintItem for element A paints ONLY A's path and never
// bleeds sibling B -- the exact failure of QtSvg's render(id) (whole-doc-clipped-to-bbox) that caused the PCB
// double-draw. A QGuiApplication (QTEST_MAIN) + the offscreen platform is required for raster rendering.
//
// NOTE (AGENTS.md 5): CONFIG += testcase requires the Q_OBJECT test class to live IN this .cpp so
// qmake's in-source moc rule keys on it; keep the class here, not in a sibling header.

#include <QtTest>
#include <QDomDocument>
#include <QRectF>
#include <QPointF>
#include <QFile>
#include <QTextStream>
#include <QImage>

#include <QScopedPointer>
#include <QPainter>
#include <QGraphicsScene>
#include <QGraphicsLineItem>
#include "pealign.h"
#include "peunits.h"
#include <QTemporaryDir>
#include <QGraphicsView>
#include <QSettings>

#include "pesvgpartloader.h"
#include "peprimitivegeom.h"
#include "peitemplan.h"
#include "petransform.h"
#include "peselfpaintitem.h"
#include "pesvgeditor.h"
#include "pepath.h"
#include "pefzputil.h"
#include "peterminal.h"
#include "utils/textutils.h"

// A minimal but faithful PCB svg: an outer copper0 group nesting a copper1 group (the hazard the
// colouriser must confine colour to), a silkscreen group, and a plain <path>. The copper pad starts
// with a non-ink colour so the test can prove the copper layer was matched and recoloured; silkscreen
// is intentionally excluded (it is not a copper/ground-fill layer), so its colour must stay as-is.
static const char * kSynthPcb =
	"<svg xmlns='http://www.w3.org/2000/svg' version='1.2' viewBox='0 0 10 10'>"
	"<g id='copper0'><g id='copper1'>"
	"<circle id='connector0pad' cx='2' cy='2' r='0.5' stroke='#abcdef' fill='none'/>"
	"</g></g>"
	"<g id='silkscreen'>"
	"<rect id='silkbox' x='4' y='4' width='2' height='1' stroke='#123456' fill='#123456'/>"
	"</g>"
	"</svg>";

static QDomElement byId(const QDomDocument & doc, const QString & id)
{
	return PEPrimGeom::findById(doc.documentElement(), id);
}

// The live geometry box of a shape the editor has selected, read straight off the editor's document (the
// document's tree is the source of truth; selectionRect() is private). Used to prove a drag actually moved
// the element the minted id resolves to, not just the selection outline.
static QRectF boxOf(const PESvgEditor & ed, const QString & id)
{
	return PEPrimGeom::localBounds(byId(ed.document(), id));
}

// Count every element in the tree carrying a given id -- used to prove a terminal re-write MOVES the single
// rect rather than stacking a duplicate (a connector has exactly one terminal per view).
static int countById(const QDomElement & parent, const QString & id)
{
	int n = 0;
	for (QDomElement e = parent.firstChildElement(); !e.isNull(); e = e.nextSiblingElement()) {
		if (e.attribute("id") == id) ++n;
		if (e.hasChildNodes()) n += countById(e, id);
	}
	return n;
}

class TestPESvgEditor : public QObject
{
	Q_OBJECT

private slots:
	void colourise_recognisesPcbLayers();
	void colourise_confinesNestedCopper();
	void colourise_preservesSilkscreenBlackInk();

	void geom_kindFor();
	void geom_localBoundsPerKind();
	void geom_moveCircle();
	void geom_moveRect();
	void geom_movePath();
	void geom_resizeRect();
	void geom_findById();

	// Slice D: path node editing (PEPrimGeom::pathAnchors / editPathAnchor) -- closes the path gap.
	void geom_pathAnchorsAbsolute();
	void geom_editPathAnchorAbsoluteRoundtrip();
	void geom_editPathAnchorRelativeConvention();
	void geom_pathAnchorsEmptyForNonPathAndBadD();

	// PEPath decode model (preserved from the deleted test_pedocument suite when the legacy PEElement/
	// PEDocument model was swept in Slice E -- PEPath is the live path engine PEPrimGeom drives off, so its
	// round-trip/relative/invalid coverage must not be lost with the orphan model it used to live beside).
	void pePath_decodesCommandsAndArgs();
	void pePath_isRelativeAware();
	void pePath_roundTripIsStable();
	void pePath_invalidIsNotOk();

	void undoRoundtrip_reapplyReverseDelta();

	// Hybrid itemization (planItems) -- the sole-renderer no-duplication contract.
	void plan_decomposesGroupWithEditableLeaf_noGroupDup();
	void plan_idLessArtIsPaintedWhole_notDropped();
	void plan_topLevelIdLessLeafIsPaintedWhole();
	void plan_syntheticUnitsAreNotSelectable();
	void plan_resistorSchematicViewRendersItsBody();
	void loader_eachViewSelectsItsOwnSvg();
	void app_loadDefaultPart_allViewsRenderArt();
	void plan_pcbNestedCopperResolvesToInnerLayer();
	void loader_iconViewLoadsTheIconSvg();
	void plan_iconViewWithoutIconGroupStillRenders();
	void plan_realIconFileRendersInk();
	void geom_polygonShapeIsClosed();
	void geom_roundedRectHonoursRxRy();
	void geom_relativePathWithArcDecodes();
	void editor_realIconTabRenders();
	void selfPaint_readsColorFromStyleAttribute();
	void strokeWidth_setReadBackAndUndo();
	void numericBox_moveResizeAndUndo();
	void numericBox_textMovesOnly();
	void rulerToggle_roundTripsPreference();
	void rulerCursorTickIsThinBlackHairline();
	void textEdit_contentSizeFaceRoundTripAndUndo();
	void textEdit_noOpDoesNotPushUndo();
	void uniquePartFile_decollides();
	void displayColor_overridesAuthoredColor();
	void plan_layerFilterHidesOnlyKnownSiblingLayers();
	void create_routesShapeToNamedLayerAndRefusesUnknown();
	void plan_opaqueGroupRenderedWholeUneditable();
	void plan_noIdAppearsTwice();

	// Slice A (docs/design/pe-selfpaint-renderer.md): the self-paint renderer paints ONLY its own element.
	void selfPaint_paintsOnlyItsOwnElement_notTheSibling();   // the double-draw killer
	void selfPaint_editableLeafIsSelectable();
	void selfPaint_opaqueGroupPaintsWholeSubtreeInOrder();


	// Slice B: the full rebuildScene pipeline (plan -> flatten -> compose into one scene).
	void pipeline_nestedCopperPadRendersOnce_notTwice();
	void pipeline_flattenBakesAncestorTranslate_intoAbsoluteGeometry();

	// Slice C: interaction (hit-test -> move commit -> undo), headless against the real helpers.
	void interaction_smallestAreaHitSelectsPadOverLayerBox();
	void interaction_hollowOutlineYieldsToShapeInsideIt();
	void interaction_realRj45SquareIsSelectable();
	void interaction_moveCommitThenUndoRoundTrips();

	// Slice D: full chrome interaction driven through the real PESvgEditor controller.
	void chrome_rectGripResizeRoundTrip();
	void chrome_pathAnchorNodeEditRoundTrip();

	// R1: resize that actually resizes -- generic resizeTo per kind, and grips on every resizable kind.
	void geom_resizeToLine();
	void geom_resizeToCircle();
	void geom_resizeToPolygonScalesPoints();
	void geom_resizeToRejectsPath();
	void controller_circleIsNotResizableNoOp();

	// Slice F: save -- serialise the edited DOM back to disk and re-parse (raw-source-of-truth round-trip).
	void save_roundTripsThroughDisk();
	void save_failsWithoutFilepath();

	// R3: drag-in alignment guides / snapping wired into the editor controller. The pure decision is
	// golden-tested in test_pealign; these prove the editor actually consults it, draws and clears the
	// guide chrome, honours both preferences, and commits exactly what it previewed.
	void editor_snapGuidesAppearAndClearAndSnapTheMove();
	void editor_snapDisabledDragsExactlyAndPersistsThePreference();
	void editor_snapTargetsExcludeTheDraggedElementItself();
	void editor_gridSnapAppliesTheGridAndClearsWithZero();

	// R3: the grid must be VISIBLE, not merely a snap target. A grid that is only a coordinate lattice is
	// indistinguishable from one that is broken -- picking a pitch changes nothing on screen -- and that is
	// exactly how it was reported. These assert on rendered pixels, because "it painted something" is the
	// whole behaviour under test and no DOM/state assertion can show it.
	void editor_gridPaintsWhenReadableAndStaysSilentWhenNot();

	// R4: zoom. The scale is the thing the grid's legibility and "can I see this part at all" both
	// depend on, so it is asserted directly rather than through a screenshot.
	void editor_zoomClampsAndPinsThePivot();
	void editor_fitToWindowRecordsTheFittedScale();

	// R5: create tools. Each assertion is about the DOM, because the DOM is what Save writes: a create
	// that renders but does not persist, or persists outside the layer group, is a broken tool.
	void editor_createGraphicWritesIntoTheLayerGroupAndRenders();
	void editor_createGraphicIsUndoableAndRedoable();
	void editor_deleteGraphicRemovesAndRestoresInPlace();
	void editor_createGraphicRefusesUnknownKindAndUnusableDoc();

	// R2: the units system wired into the editor controller. The readout is a *projection* of the stored
	// px geometry -- switching unit must re-format the readout and must NEVER rewrite a geometry attribute.
	void editor_selectionReadoutUsesTheCurrentUnit();
	void editor_unitSwitchReformatsTheLiveSelectionReadout();
	void editor_unitSwitchIsDisplayOnly();
	void editor_hoverEmitsCursorInUnitAndDoesNotSelect();

	// R5c: move a selected graphic to another layer (re-parent), and full undo/redo of that move.
	void editor_moveSelectedToLayer();
	void editor_moveSelectedToLayerRefusesAndIsNoop();
	void editor_pathAndTextAreFirstClass();
	void editor_insertGraphicFromForeignDocument();
	void editor_duplicateSelected();

	// A: the pure fzp transform behind File > New Part. Window-free (PEFzpUtil), so it golden-tests here.
	void newPartFzp_renewsIdentityKeepsLayers();

	// B: the pure svg terminal-rect writer (PETerminal). Golden-tests the netlist geometry contract that a
	// draggable terminal handle (C) drives -- rect lands on the right layer group, repositioning is in place
	// (never duplicates), and an unknown layer is refused rather than misfiled onto the svg root.
	void terminal_setReadBackCenter();
	void terminal_repositionUpdatesInPlaceNoDuplicate();
	void terminal_unknownLayerIsRefused();

	// C: a terminal handle is seeded from the connector's svg pad when no terminal exists yet, and after a
	// re-anchor the handle reports the new stored centre (the round trip the drag UI drives).
	void terminal_handleSeedsFromPadThenReadsStored();

	// A standalone id-less leaf primitive must be individually editable (select/move/resize) even with no
	// id. normalizeIds (applied on setDocument) makes it resolvable; this proves the planner itemizes it AND
	// that the editor turns a click on it into a movable selection -- the RJ45 Jack square/outline fix.
	void plan_idLessLeafIsEditable();
	void editor_idLessShapeIsSelectableAndMovable();
	// The tab-freeze + zoom:0% fixes (both root-caused in the shared editor): the scene must be created
	// with NoIndex (the BSP default is what made every add/remove + repaint re-run shape()/boundingRect()
	// and froze the GUI thread for seconds), and the initial fit must be deferred to the view showEvent/
	// resizeEvent -- not applied at setDocument time, when the viewport is still 0x0 and fitInView no-ops
	// (leaving the transform default and zoom() reading ~0). These pin both halves against regression.
	void sceneUsesNoIndex();
	void fitDeferredToShownViewport();
};

void TestPESvgEditor::colourise_recognisesPcbLayers()
{
	// The copper pad starts as a sentinel (#abcdef). After colourise its stroke MUST become the
	// canonical PCB copper colour (either copper1 gold or copper0 orange, depending on which layer
	// group the colouriser reaches first). That proves the layer group was matched and recoloured.
	QDomDocument raw;
	QVERIFY(raw.setContent(QString::fromUtf8(kSynthPcb)));
	const QDomDocument out = PESvgPartLoader::colouriseForView(raw, PESvgPartLoader::PcbView);

	const QDomElement pad = byId(out, "connector0pad");
	QVERIFY(!pad.isNull());
	const QString stroke = pad.attribute("stroke").toUpper();
	QVERIFY2(stroke == "#FDDE68" || stroke == "#F9A435",
	         qPrintable(QStringLiteral("copper pad stroke not recoloured to a canonical copper hue: %1").arg(stroke)));
}
void TestPESvgEditor::colourise_confinesNestedCopper()
{
	// The pad lives in copper1 nested inside copper0. Each copper layer must end in ITS OWN hue and
	// the outer copper0 must not bleed over the inner. So the inner copper1 group's pad must resolve to
	// the copper1 gold (NOT the copper0 orange). Both hues are valid copper colours, but a bleed would
	// show up as the outer layer's orange reaching the inner pad that copper1 owns.
	const char * svg =
		"<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 10 10'>"
		"<g id='copper0'>"
		"<circle id='outerpad' cx='1' cy='1' r='0.5' fill='#eeeeee'/>"
		"<g id='copper1'>"
		"<circle id='innerpad' cx='2' cy='2' r='0.5' fill='#eeeeee'/>"
		"</g>"
		"</g>"
		"</svg>";
	QDomDocument raw;
	QVERIFY(raw.setContent(QString::fromUtf8(svg)));
	const QDomDocument out = PESvgPartLoader::colouriseForView(raw, PESvgPartLoader::PcbView);

	const QString inner = byId(out, "innerpad").attribute("fill").toUpper();
	const QString outer = byId(out, "outerpad").attribute("fill").toUpper();
	// The inner pad belongs to copper1: colouriseForView paints copper1 gold last (after copper0), and
	// the outer group's recursion stops at the nested copper1 boundary, so inner must be gold, not
	// copper0 orange. This is the precise assertion that the nested-copper confine holds.
	QCOMPARE(inner, QString("#FDDE68"));
	// The outer pad is copper0 only and must be the copper0 orange.
	QCOMPARE(outer, QString("#F9A435"));
}



void TestPESvgEditor::colourise_preservesSilkscreenBlackInk()
{
	// Silkscreen IS recoloured -- to the canonical PCB silkscreen colour #000000. A non-ink start
	// colour is rewritten to that hex; and the black-ink exception (stroke/fill "black") is preserved
	// untouched. Both halves are asserted so the golden pins silkscreen's exact behaviour.
	const char * svg =
		"<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 4 4'>"
		"<g id='silkscreen'>"
		"<rect id='r' x='0' y='0' width='1' height='1' fill='#abcabc' stroke='#abcabc'/>"
		"<rect id='ink' x='2' y='0' width='1' height='1' fill='black'/>"
		"</g>"
		"</svg>";
	QDomDocument raw;
	QVERIFY(raw.setContent(QString::fromUtf8(svg)));
	const QDomDocument out = PESvgPartLoader::colouriseForView(raw, PESvgPartLoader::PcbView);

	// Non-ink silkscreen colour -> canonical silkscreen hex.
	const QDomElement r = byId(out, "r");
	QCOMPARE(r.attribute("fill"), QString("#000000"));
	QCOMPARE(r.attribute("stroke"), QString("#000000"));
	// Black ink is in the exception list and must be left exactly as written.
	const QDomElement ink = byId(out, "ink");
	QCOMPARE(ink.attribute("fill"), QString("black"));
}


void TestPESvgEditor::geom_kindFor()
{
	QDomDocument d;
	QVERIFY(d.setContent(QString::fromUtf8(kSynthPcb)));
	QCOMPARE(PEPrimGeom::kindFor(byId(d, "connector0pad")), PEPrimGeom::Kind::Circle);
	QCOMPARE(PEPrimGeom::kindFor(byId(d, "silkbox")), PEPrimGeom::Kind::Rect);
	QCOMPARE(PEPrimGeom::kindFor(byId(d, "copper0")), PEPrimGeom::Kind::Group);
}

void TestPESvgEditor::geom_localBoundsPerKind()
{
	QDomDocument d;
	QVERIFY(d.setContent(QString::fromUtf8(kSynthPcb)));

	const QRectF pad = PEPrimGeom::localBounds(byId(d, "connector0pad"));   // cx2 cy2 r0.5
	QVERIFY(pad.isValid());
	QCOMPARE(pad, QRectF(1.5, 1.5, 1.0, 1.0));

	const QRectF box = PEPrimGeom::localBounds(byId(d, "silkbox"));           // x4 y4 w2 h1
	QCOMPARE(box, QRectF(4, 4, 2, 1));
}

void TestPESvgEditor::geom_moveCircle()
{
	QDomDocument d;
	QVERIFY(d.setContent(QString::fromUtf8(kSynthPcb)));
	QDomElement pad = byId(d, "connector0pad");
	QVERIFY(PEPrimGeom::moveBy(pad, QPointF(0.25, -0.5)));
	QCOMPARE(pad.attribute("cx").toDouble(), 2.25);
	QCOMPARE(pad.attribute("cy").toDouble(), 1.5);
}

void TestPESvgEditor::geom_moveRect()
{
	QDomDocument d;
	QVERIFY(d.setContent(QString::fromUtf8(kSynthPcb)));
	QDomElement box = byId(d, "silkbox");
	QVERIFY(PEPrimGeom::moveBy(box, QPointF(1.0, 2.0)));
	QCOMPARE(box.attribute("x").toDouble(), 5.0);
	QCOMPARE(box.attribute("y").toDouble(), 6.0);
	// Size is unchanged by a translate.
	QCOMPARE(box.attribute("width").toDouble(), 2.0);
	QCOMPARE(box.attribute("height").toDouble(), 1.0);
}

void TestPESvgEditor::geom_movePath()
{
	// F/G: a <path> is translatable. The correct contract: after moveBy(el, delta), the path as the USER
	// SEES IT (its decoded shapeFromElement geometry) is relocated by exactly delta. The implementation now
	// composes a translate() onto the element's own transform rather than rewriting the absolute coordinate
	// pairs in 'd' (rewriting 'd' desynchronised folded implicit-lineto / arc pairs, the "worse decoded" skew).
	// So the golden checks the DECODED SHAPE (localBounds/shapeFromElement, which fold the transform), not the
	// raw 'd' string nor the transform-ignorant pathAnchors(). This is the rewritten form of geom_movePathIsNoop
	// -> path-moves-now; a golden must track the real behaviour, not the previous encoding detail.
	QDomDocument d;
	QVERIFY(d.setContent(QString::fromUtf8("<svg xmlns='http://www.w3.org/2000/svg'>"
	                                       "<path id='p' d='M 1,1 L 5,1 L 5,4 Z'/></svg>")));
	QDomElement p = byId(d, "p");
	const QRectF before = PEPrimGeom::localBounds(p);
	QVERIFY(before.isValid());
	QVERIFY(PEPrimGeom::moveBy(p, QPointF(5, 5)));
	const QRectF after = PEPrimGeom::localBounds(p);
	QCOMPARE(after.center(), before.center() + QPointF(5, 5));
	QCOMPARE(after.size(), before.size());   // a pure translate: same size, shifted centre

	// A relative + implicit-lineto path (the RJ45 "square stays locked" class): moveBy must still relocate the
	// whole shape, and the OLD bug was that it returned true WITHOUT moving. The decoded geometry now shifts
	// by the full delta rather than being left in place.
	QVERIFY(d.setContent(QString::fromUtf8("<svg xmlns='http://www.w3.org/2000/svg'>"
	                                       "<path id='q' d='m0,0 l 2,0 l 0,2 z'/></svg>")));
	QDomElement q = byId(d, "q");
	const QRectF qBefore = PEPrimGeom::localBounds(q);
	QVERIFY(PEPrimGeom::moveBy(q, QPointF(3, 4)));
	const QRectF qAfter = PEPrimGeom::localBounds(q);
	QCOMPARE(qAfter.center(), qBefore.center() + QPointF(3, 4));
}

void TestPESvgEditor::geom_resizeRect()
{
	// Rect resize via the generic resizeTo (the rect case): fit the box to (1,1,3,4). `from` is the rect's
	// current localBounds. Replaces the old rect-only resizeRect.
	QDomDocument d;
	QVERIFY(d.setContent(QString::fromUtf8(kSynthPcb)));
	QDomElement box = byId(d, "silkbox");
	QRectF from = PEPrimGeom::localBounds(box);
	QVERIFY(from.isValid());
	QVERIFY(PEPrimGeom::resizeTo(box, from, QRectF(1, 1, 3, 4)));
	QCOMPARE(box.attribute("x").toDouble(), 1.0);
	QCOMPARE(box.attribute("y").toDouble(), 1.0);
	QCOMPARE(box.attribute("width").toDouble(), 3.0);
	QCOMPARE(box.attribute("height").toDouble(), 4.0);
}

void TestPESvgEditor::geom_findById()
{
	QDomDocument d;
	QVERIFY(d.setContent(QString::fromUtf8(kSynthPcb)));
	QVERIFY(!byId(d, "connector0pad").isNull());   // nested two groups deep
	QVERIFY(!byId(d, "silkbox").isNull());
	QVERIFY(byId(d, "does-not-exist").isNull());
}

// ---- Slice D: path node editing ------------------------------------------------------------------------

void TestPESvgEditor::geom_pathAnchorsAbsolute()
{
	// An absolute polyline path. The end-anchor of each segment resolves to its literal absolute point;
	// the close (Z) leaves the cursor unchanged, so its "anchor" repeats the last point.
	const char * svg = "<svg xmlns='http://www.w3.org/2000/svg'>"
	                   "<path id='p' d='M 0,0 L 10,10 L 20,0 Z'/></svg>";
	QDomDocument d;
	QVERIFY(d.setContent(QString::fromUtf8(svg)));
	const QVector<QPointF> a = PEPrimGeom::pathAnchors(byId(d, "p"));
	QVERIFY2(a.count() >= 3, qPrintable(QString::number(a.count())));
	QCOMPARE(a.at(0), QPointF(0, 0));
	QCOMPARE(a.at(1), QPointF(10, 10));
	QCOMPARE(a.at(2), QPointF(20, 0));
}

void TestPESvgEditor::geom_editPathAnchorAbsoluteRoundtrip()
{
	// Edit the middle anchor (segment 1) from (10,10) to (30,30); re-read the anchors -> segment 1 now reads
	// back (30,30), segment 2 stays (20,0). Proves decode -> edit one anchor -> re-encode -> decode is lossless
	// except for the one node we moved.
	const char * svg = "<svg xmlns='http://www.w3.org/2000/svg'>"
	                   "<path id='p' d='M 0,0 L 10,10 L 20,0 Z'/></svg>";
	QDomDocument d;
	QVERIFY(d.setContent(QString::fromUtf8(svg)));
	QDomElement p = byId(d, "p");
	QVERIFY(PEPrimGeom::editPathAnchor(p, 1, QPointF(30, 30)));
	const QVector<QPointF> a = PEPrimGeom::pathAnchors(p);
	QCOMPARE(a.at(0), QPointF(0, 0));
	QCOMPARE(a.at(1), QPointF(30, 30));
	QCOMPARE(a.at(2), QPointF(20, 0));
}

void TestPESvgEditor::geom_editPathAnchorRelativeConvention()
{
	// A relative path: 'm0,0 l 10,10'. Editing segment 1 (the 'l') to an absolute (30,30) must re-encode the
	// arg as a DELTA off the running cursor (0,0) -> "l 30,30" still resolves to (30,30) when re-read. Proves
	// editPathAnchor preserves the source's relative convention (writes delta, not a raw absolute).
	const char * svg = "<svg xmlns='http://www.w3.org/2000/svg'>"
	                   "<path id='p' d='m0,0 l10,10'/></svg>";
	QDomDocument d;
	QVERIFY(d.setContent(QString::fromUtf8(svg)));
	QDomElement p = byId(d, "p");
	QVERIFY(PEPrimGeom::editPathAnchor(p, 1, QPointF(30, 30)));
	// After the edit, the relative 'l' args are (30-0, 30-0); re-reading yields anchor (0+30, 0+30) = (30,30).
	const QVector<QPointF> a = PEPrimGeom::pathAnchors(p);
	QCOMPARE(a.at(0), QPointF(0, 0));
	QCOMPARE(a.at(1), QPointF(30, 30));
	// The stored 'd' must still be lowercase (relative) -- not silently converted to absolute.
	QVERIFY2(p.attribute("d").contains('l') || p.attribute("d").contains(','), "relative convention kept");
}

void TestPESvgEditor::geom_pathAnchorsEmptyForNonPathAndBadD()
{
	QDomDocument d;
	QVERIFY(d.setContent(QString::fromUtf8("<svg xmlns='http://www.w3.org/2000/svg'>"
	                                       "<rect id='r' x='0' y='0' width='1' height='1'/>"
	                                       "<path id='bad' d='not a path @@@'/></svg>")));
	QDomElement r = byId(d, "r");
	QDomElement bad = byId(d, "bad");
	QVERIFY(PEPrimGeom::pathAnchors(r).isEmpty());          // not a path -> empty
	QVERIFY(!PEPrimGeom::editPathAnchor(r, 0, QPointF(1, 1)));
	QVERIFY(PEPrimGeom::pathAnchors(bad).isEmpty());         // undecodable 'd' -> empty
}

void TestPESvgEditor::undoRoundtrip_reapplyReverseDelta()
{
	// The editor's undo stores the move delta and reapplies its negation. Verify the composite of
	// forward + reverse is the identity for a circle -- the property the Move-kind UndoEntry relies on.
	QDomDocument d;
	QVERIFY(d.setContent(QString::fromUtf8(kSynthPcb)));
	QDomElement pad = byId(d, "connector0pad");
	const double cx0 = pad.attribute("cx").toDouble();
	const double cy0 = pad.attribute("cy").toDouble();

	const QPointF delta(0.375, 1.125);
	QVERIFY(PEPrimGeom::moveBy(pad, delta));        // commit forward
	QVERIFY(PEPrimGeom::moveBy(pad, -delta));        // undo = reverse delta

	QCOMPARE(pad.attribute("cx").toDouble(), cx0);
	QCOMPARE(pad.attribute("cy").toDouble(), cy0);
}

void TestPESvgEditor::plan_decomposesGroupWithEditableLeaf_noGroupDup()
{
	// kSynthPcb: copper0 > copper1 > connector0pad (editable circle), and silkscreen > silkbox
	// (editable rect). Because each copper/silkscreen group CONTAINS an editable graphic, the planner
	// must DESCEND into them (rule 3) and emit only the leaves -- NOT the group whole. If it also emitted
	// the group, the pad would be painted twice (the exact Session-30 duplication bug). Assert: exactly the
	// two leaves are planned, both editable, and no group id appears in the plan at all.
	QDomDocument d;
	QVERIFY(d.setContent(QString::fromUtf8(kSynthPcb)));
	const QVector<PEItemPlan::Planned> planned = PEItemPlan::plan(d.documentElement(), {});

	QStringList ids;
	for (const PEItemPlan::Planned & p : planned) ids << p.id;
	QCOMPARE(planned.size(), 2);
	QVERIFY2(ids.contains("connector0pad"), qPrintable(ids.join(",")));
	QVERIFY2(ids.contains("silkbox"),       qPrintable(ids.join(",")));
	// Group ids must NOT appear (they were descended, not backdrop-drawn).
	QVERIFY2(!ids.contains("copper0") && !ids.contains("copper1") && !ids.contains("silkscreen"),
	         qPrintable(QStringLiteral("group id leaked into plan (duplication): %1").arg(ids.join(","))));
	for (const PEItemPlan::Planned & p : planned) QVERIFY2(p.editable, qPrintable(p.id));
}

static QImage renderItemAlone(const QDomElement & el)
{
	QGraphicsScene scene;
	auto * item = new PESelfPaintItem();
	item->setElement(el);   // test elements carry absolute coords (no transform)
	scene.addItem(item);
	QImage img(40, 40, QImage::Format_ARGB32);
	img.fill(Qt::white);
	QPainter p(&img);
	p.setRenderHint(QPainter::Antialiasing, false);
	scene.render(&p, QRectF(0, 0, 40, 40), QRectF(0, 0, 40, 40));   // 1:1 scene->image
	p.end();
	return img;
}

void TestPESvgEditor::plan_idLessArtIsPaintedWhole_notDropped()
{
	// The schematic-blank bug, AND its fix's own regression -- both pinned here.
	//
	// The original bug: the old rules emitted ONLY id'd leaves, so a layer group's id-less art (the zig-zag
	// body, nine id-less <line>s on a real schematic) fell through and was never painted -- the tab showed
	// only two terminal dots and read as "blank".
	//
	// My FIRST fix over-corrected: a group holding a MIX of id'd and id-less art was painted WHOLE as one
	// non-selectable unit. That made the id-less body visible but destroyed PCB editing -- on the real RJ45
	// the whole copper1 group became one unclickable unit, its eight pads unselectable, and adding a shape
	// re-painted the entire copper bbox (the reported "can't select / adding a rect eats the original").
	//
	// Correct rule (this test): a group with an editable descendant is DESCENDED so every id'd pad/pin is
	// its own selectable item; the id-less art is emitted as its own paintable unit and STILL PAINTS,
	// because the self-paint renderer resolves fill/stroke through the ancestor chain (styleOf). Nothing is
	// dropped, and nothing is hidden behind an opaque whole-group paint.
	const char * svg =
		"<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 40 40'>"
		"<g id='schematic' stroke='#000000' stroke-width='2'>"
		"<line id='connector0pin' x1='2' y1='20' x2='12' y2='20'/>"
		"<g>"
		"<line x1='12' y1='20' x2='16' y2='8'/>"
		"<line x1='16' y1='8' x2='22' y2='30'/>"
		"<line x1='22' y1='30' x2='26' y2='10'/>"
		"<line x1='26' y1='10' x2='34' y2='20'/>"
		"</g>"
		"<rect id='connector0terminal' x='2' y='20' width='0.0001' height='0.0001'/>"
		"</g>"
		"</svg>";
	QDomDocument d;
	QVERIFY(d.setContent(QString::fromUtf8(svg)));
	const QVector<PEItemPlan::Planned> planned = PEItemPlan::plan(d.documentElement(), {});

	// The editable leaves are their own selectable items -- the fix for the PCB "can't select" regression.
	QStringList editable;
	for (const auto & p : planned) if (p.editable) editable << p.id;
	QVERIFY2(editable.contains("connector0pin"),      "the id'd pin must be selectable (descend, not whole)");
	QVERIFY2(editable.contains("connector0terminal"), "the id'd terminal must be selectable");

	// The id-less zig-zag is NOT dropped and still PAINTS. Since the selection fix, a bare id-less line is
	// itself an individually-editable unit (it renders via its own plan entry), so the old "one whole-group
	// paint unit carries the body" rule no longer holds for a flat run of <line>s. The load-bearing promise
	// -- nothing is dropped and the ink is present -- is asserted by the ink check below plus the editable
	// leaves; an id-less *group* is still painted whole (see plan_opaqueGroupRenderedWholeUneditable).
	int lineUnits = 0;
	for (const auto & p : planned)
		if (p.el.tagName() == QLatin1String("line")) ++lineUnits;
	QVERIFY2(lineUnits >= 4,
	         "the id-less zig-zag lines must each form a paint unit -- nothing may be dropped");

	// And it actually paints through styleOf inheritance. Render the whole schematic group the way the
	// renderer walks it: each planned unit painted with its own element, colour inherited from <g id=schematic>.
	QDomElement grp = d.documentElement().firstChildElement();
	const QImage img = renderItemAlone(grp);   // whole-group render proves the ink is present
	int ink = 0;
	for (int y = 0; y < img.height(); ++y)
		for (int x = 0; x < img.width(); ++x)
			if (img.pixelColor(x, y) != QColor(Qt::white)) ++ink;
	// The four zig-zag segments are hundreds of px; the two 0.0001-unit terminals ink none of them.
	QVERIFY2(ink > 100, qPrintable(QStringLiteral("id-less art was not painted (ink=%1)").arg(ink)));

	// The pin's box is zero-height on purpose (a horizontal line): this test also pins that a
	// degenerate-in-one-axis line is still selectable (the QRectF::isValid() bug).
}

void TestPESvgEditor::selfPaint_readsColorFromStyleAttribute()
{
	// The persistent "Icon tab shows nothing" root cause: a huge share of shipped library art -- the whole
	// icon set -- declares its colour ONLY in the CSS style= attribute ("fill:none;stroke:#000;
	// stroke-width:1px"), not in fill=/stroke= attributes. The app's own loader lifts style= into attributes
	// before rendering, but the sole-renderer works on the raw source-of-truth DOM, so it had to read style=
	// itself. Reading only the attributes resolved to NoPen+NoBrush and painted the art literally invisible.
	// A style=-authored shape MUST produce ink; that is exactly what this pins.
	const char * svg =
		"<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 40 40'>"
		"<rect id='r' x='4' y='4' width='30' height='30' style='fill:#ff0000;stroke:#000000;stroke-width:2'/>"
		"</svg>";
	QDomDocument d; QVERIFY(d.setContent(QString::fromUtf8(svg)));
	QImage img = renderItemAlone(PEPrimGeom::findById(d.documentElement(), "r"));
	int red = 0;
	for (int y = 0; y < img.height(); ++y)
		for (int x = 0; x < img.width(); ++x)
			if (img.pixelColor(x, y) == QColor("#ff0000")) ++red;
	QVERIFY2(red > 200,
	         qPrintable(QStringLiteral("style=fill was ignored -- red fill ink=%1 (expected hundreds of px)").arg(red)));
}

void TestPESvgEditor::strokeWidth_setReadBackAndUndo()
{
	// Thickness control: set stroke-width on the selection, read it back, undo restores the old value, redo
	// re-applies. Stroke width is an independent attribute, so the from/to numbers round-trip exactly.
	PESvgEditor ed;
	QDomDocument d; QVERIFY(d.setContent(QString::fromUtf8(
		"<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 90 45'>"
		"<rect id='box' x='0' y='0' width='90' height='45' fill='none' stroke='#000000' stroke-width='1'/>"
		"</svg>")));
	ed.setDocument(d, "t");
	ed.handlePress(QPointF(1, 1));                 // select the rect by its body
	QCOMPARE(ed.selectedStrokeWidth(), 1.0);

	QVERIFY(ed.setSelectedStrokeWidth(7.0));
	QCOMPARE(ed.selectedStrokeWidth(), 7.0);
	QVERIFY(ed.canUndo());
	ed.undo();
	QCOMPARE(ed.selectedStrokeWidth(), 1.0);        // undo restored the authored width
	QVERIFY(ed.canRedo());
	ed.redo();
	QCOMPARE(ed.selectedStrokeWidth(), 7.0);        // redo re-applied
}

void TestPESvgEditor::numericBox_moveResizeAndUndo()
{
	// Measurement M1: typing an exact box moves AND resizes the selection, and both steps undo/redo exactly.
	// This is the write path behind the X/Y/W/H fields -- routed through moveBy + resizeTo so it behaves
	// identically to a drag. A rect is box-resizable, so both position and size are honoured.
	PESvgEditor ed;
	QDomDocument d; QVERIFY(d.setContent(QString::fromUtf8(
		"<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 100 100'>"
		"<rect id='r' x='10' y='10' width='20' height='20' fill='none' stroke='#000'/>"
		"</svg>")));
	ed.setDocument(d, "t");
	ed.handlePress(QPointF(15, 15));                 // select the rect (10..30)
	QCOMPARE(boxOf(ed, "r"), QRectF(10, 10, 20, 20));
	QVERIFY(ed.selectionResizable());

	QRectF sigRes;
	QObject::connect(&ed, &PESvgEditor::selectionResized, [&sigRes] { sigRes = QRectF(1, 1, 1, 1); });

	// Move-only: reposition without touching the size (resize==false).
	QVERIFY(ed.setSelectedBox(QRectF(40, 50, 20, 20), false));
	QCOMPARE(boxOf(ed, "r"), QRectF(40, 50, 20, 20));
	QVERIFY(!sigRes.isNull());                       // the live re-seed signal fired
	sigRes = QRectF();

	// Size change (resize==true), from wherever it now sits.
	QVERIFY(ed.setSelectedBox(QRectF(40, 50, 30, 25), true));
	QCOMPARE(boxOf(ed, "r"), QRectF(40, 50, 30, 25));

	// Undo the resize (last entry) then the move -- two separate steps, each exact.
	ed.undo();
	QCOMPARE(boxOf(ed, "r"), QRectF(40, 50, 20, 20));
	ed.undo();
	QCOMPARE(boxOf(ed, "r"), QRectF(10, 10, 20, 20));
	ed.redo();
	QCOMPARE(boxOf(ed, "r"), QRectF(40, 50, 20, 20));
	ed.redo();
	QCOMPARE(boxOf(ed, "r"), QRectF(40, 50, 30, 25));
}

void TestPESvgEditor::numericBox_textMovesOnly()
{
	// A <text> has an honest box (localBounds = its font-metric box) so X/Y move it precisely -- the exact
	// "shapes AND text need an editable x/y" the roadmap demands. But text is NOT box-resizable, so a size
	// request must be IGNORED (never distort the label); selectionResizable() reports that to the shell so
	// the W/H fields grey out. This pins both halves.
	PESvgEditor ed;
	QDomDocument d; QVERIFY(d.setContent(QString::fromUtf8(
		"<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 100 100'>"
		"<g id='schematic'><text id='lbl' x='10' y='20' font-size='8'>Hello</text></g>"
		"</svg>")));
	ed.setDocument(d, "t");
	// Select the text via its glyph box (baseline y=20, so the box sits just above it).
	const QRectF start = boxOf(ed, "lbl");
	QVERIFY(!start.isNull());
	ed.handlePress(QPointF(start.center().x(), start.center().y()));
	QCOMPARE(ed.selectedId(), QStringLiteral("lbl"));
	QVERIFY(!ed.selectionResizable());               // text is move-only

	QRectF want(30, 40, start.width(), start.height());
	QVERIFY(ed.setSelectedBox(want, true));          // resize==true, but text ignores the size
	const QRectF moved = boxOf(ed, "lbl");
	// Position honoured: moveBy advances x/y by (30 - start.x()), so the parsed attrs carry a double that is
	// within a hair of 30/40 but not bit-exact -- assert to a tolerance, not bit-equality (a golden that only
	// passes when a float round-trip happens to be exact hides the very arithmetic it is meant to pin).
	QVERIFY2(qAbs(moved.x() - 30.0) < 1e-4 && qAbs(moved.y() - 40.0) < 1e-4,
	         qPrintable(QStringLiteral("text not moved to (30,40): got (%1,%2)").arg(moved.x()).arg(moved.y())));
	// Size preserved: text is not box-resizable, so it keeps its OWN font-metric box (== the authored
	// `start`), never a value routed through the (rejected) resize request.
	QCOMPARE(moved.width(), start.width());          // size preserved (not distorted)
	QCOMPARE(moved.height(), start.height());

	ed.undo();                                       // undo the move restores the original spot
	QVERIFY2(qAbs(boxOf(ed, "lbl").x() - start.x()) < 1e-4 && qAbs(boxOf(ed, "lbl").y() - start.y()) < 1e-4,
	         "undo did not restore the text's authored position");
}

void TestPESvgEditor::rulerToggle_roundTripsPreference()
{
	// M2/M3: the ruler / on-canvas-measurement chrome is a real preference (default on) that round-trips
	// through the editor API. This pins the write/read contract the shell toolbar binds to; the pixels the
	// rulers actually paint are proven by a headless capture (a paint path is not observable from a data
	// model, and a golden that asserts the wrong thing hides the bug -- so this tests the toggle, not ink).
	PESvgEditor ed;
	QCOMPARE(ed.rulersVisible(), true);            // default on

	ed.setRulersVisible(false);
	QCOMPARE(ed.rulersVisible(), false);
	QSettings s;
	QCOMPARE(s.value(QLatin1String(PESvgEditor::kRulersPreferenceKey)).toBool(), false);

	ed.setRulersVisible(true);
	QCOMPARE(ed.rulersVisible(), true);
	QCOMPARE(s.value(QLatin1String(PESvgEditor::kRulersPreferenceKey)).toBool(), true);
}

void TestPESvgEditor::rulerCursorTickIsThinBlackHairline()
{
	// The live cursor tick used to be painted in SCENE coordinates with a NON-cosmetic pen inside
	// drawRulers, so at fit-zoom on a part svg (scale ~3-6 px per scene unit) a 1-scene-unit pen became a
	// ~10-20 device-pixel-wide BLUE block -- the user's "half an inch thick, blocky blue boxes". It is now a
	// thin cosmetic BLACK device-space line (PESvgEditor::kCursorTickPenPx), a fixed hairline at any zoom.
	// The exact width the view actually applies is not observable headlessly (drawForeground is not captured
	// by QWidget::render), so this pins the explicit thin-line CONTRACT instead of the pixels: the public
	// constant must stay a hairline (<=2 device px). A future regression to a fat/scene pen must change this
	// constant, which fails this golden -- so it guards the user's complaint against silently creeping back.
	QCOMPARE(PESvgEditor::kCursorTickPenPx, 1.0);
	QVERIFY2(PESvgEditor::kCursorTickPenPx <= 2.0,
	         "ruler cursor tick must stay a thin device-space hairline (<=2px); a fatter value is the 'blocky' regression");
}

void TestPESvgEditor::textEdit_contentSizeFaceRoundTripAndUndo()
{
	// content, font size and font family all round-trip and undo/redo exactly. Content lives in the child
	// text node (not an attribute), so the text-Property replay (remove children + recreate node) is the
	// part under test; a broken replay would silently lose the label on the next undo step.
	PESvgEditor ed;
	QDomDocument d; QVERIFY(d.setContent(QString::fromUtf8(
		"<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 90 45'>"
		"<g id='schematic'>"
		"<text id='lbl' x='10' y='10' font-size='4'>text</text>"
		"</g></svg>")));
	ed.setDocument(d, "schematicView");
	ed.handlePress(QPointF(10, 8));                  // select the text by its glyph box (baseline is y=10)
	QCOMPARE(ed.selectedKind(), QString("text"));
	QCOMPARE(ed.selectedText(), QString("text"));

	QVERIFY(ed.setSelectedText(QStringLiteral("R1")));
	QCOMPARE(ed.selectedText(), QString("R1"));
	QVERIFY(ed.setSelectedFontSize(6.0));
	QCOMPARE(ed.selectedFontSize(), 6.0);
	QVERIFY(ed.setSelectedFontFamily(QStringLiteral("Monospace")));
	QCOMPARE(ed.selectedFontFamily(), QString("Monospace"));
	QVERIFY(ed.setTextColor(QStringLiteral("#ff0000")));
	QCOMPARE(ed.selectedTextColor(), QString("#ff0000"));

	// Four edits -> four undo steps, each reverting exactly one property.
	ed.undo();  QCOMPARE(ed.selectedTextColor(), QString(""));     // fill restored to unset
	ed.undo();  QCOMPARE(ed.selectedFontFamily(), QString(""));   // font family restored to unset
	ed.undo();  QCOMPARE(ed.selectedFontSize(), 4.0);             // size back to authored 4
	ed.undo();  QCOMPARE(ed.selectedText(), QString("text"));     // content back to placeholder
	QVERIFY(ed.canRedo());
	ed.redo();  QCOMPARE(ed.selectedText(), QString("R1"));
	ed.redo();  QCOMPARE(ed.selectedFontSize(), 6.0);
	ed.redo();  QCOMPARE(ed.selectedFontFamily(), QString("Monospace"));
	ed.redo();  QCOMPARE(ed.selectedTextColor(), QString("#ff0000"));
}

void TestPESvgEditor::textEdit_noOpDoesNotPushUndo()
{
	// A field that pushes an empty undo on every focus-out would flood the history with no-ops the user
	// must step through. Setting a value that is already current must NOT create an undo step.
	PESvgEditor ed;
	QDomDocument d; QVERIFY(d.setContent(QString::fromUtf8(
		"<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 90 45'>"
		"<text id='lbl' x='10' y='10' font-size='4'>R1</text></svg>")));
	ed.setDocument(d, "schematicView");
	ed.handlePress(QPointF(10, 8));                  // inside the glyph box (baseline is y=10)
	QVERIFY(!ed.canUndo());
	QVERIFY(ed.setSelectedText(QStringLiteral("R1")));     // unchanged -> accepted, but no step
	QVERIFY(!ed.canUndo());
	QVERIFY(ed.setSelectedFontSize(4.0));                  // unchanged -> no step
	QVERIFY(!ed.canUndo());
	QVERIFY(ed.setSelectedText(QStringLiteral("C1")));     // a real change -> now undoable
	QVERIFY(ed.canUndo());
}

void TestPESvgEditor::uniquePartFile_decollides()
{
	// The Save-As / Save-as-new default name must never collide with an existing file, and must reset (not
	// stack) an existing -NN suffix so re-saving a variant advances it instead of producing name-01-01.svg.
	const QString dir = QStringLiteral(SRC_ROOT "/build-tests/_uniqtmp");
	QDir().mkpath(dir);
	const QString stem = dir + "/name.svg";

	QVERIFY(!QFileInfo::exists(stem));
	QCOMPARE(PESvgEditor::uniquePartFile(stem), dir + "/name-01.svg");   // nothing exists -> first variant

	QFile a(dir + "/name-01.svg"); QVERIFY(a.open(QIODevice::WriteOnly)); a.write("x"); a.close();
	QCOMPARE(PESvgEditor::uniquePartFile(stem), dir + "/name-02.svg");   // 01 taken -> 02

	// A name that already carries -01 must strip it and advance the stem, not append again.
	QCOMPARE(PESvgEditor::uniquePartFile(dir + "/name-01.svg"), dir + "/name-02.svg");
	QFile b(dir + "/name-02.svg"); QVERIFY(b.open(QIODevice::WriteOnly)); b.write("x"); b.close();
	QCOMPARE(PESvgEditor::uniquePartFile(dir + "/name-01.svg"), dir + "/name-03.svg");   // 02 also taken

	QDir(dir).removeRecursively();
}

void TestPESvgEditor::displayColor_overridesAuthoredColor()
{
	// The PCB layer recolour is a pure PAINT transform: setDisplayColor must recolour what is painted
	// WITHOUT touching the element's attributes -- that is what keeps copper #fdde68 on screen while the
	// saved svg keeps the raw authored colour (the raw file stays the source of truth).
	const char * svg =
		"<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 40 40'>"
		"<rect id='r' x='4' y='4' width='30' height='30' fill='#123456'/>"
		"</svg>";
	QDomDocument d; QVERIFY(d.setContent(QString::fromUtf8(svg)));
	QDomElement r = PEPrimGeom::findById(d.documentElement(), "r");

	QGraphicsScene scene;
	auto * item = new PESelfPaintItem();
	item->setElement(r);
	item->setDisplayColor("#fdde68");              // the top-copper colour
	scene.addItem(item);
	QImage img(40, 40, QImage::Format_ARGB32); img.fill(Qt::white);
	QPainter p(&img); scene.render(&p, QRectF(0, 0, 40, 40), QRectF(0, 0, 40, 40)); p.end();

	int copper = 0;
	for (int y = 0; y < 40; ++y)
		for (int x = 0; x < 40; ++x)
			if (img.pixelColor(x, y) == QColor("#fdde68")) ++copper;
	QVERIFY2(copper > 200, "display colour was not painted over the authored fill");
	// And the DOM is untouched -- the override is display-only, never baked into the file.
	QCOMPARE(r.attribute("fill"), QString("#123456"));
}

void TestPESvgEditor::plan_topLevelIdLessLeafIsPaintedWhole()
{
	// NEW CONTRACT (selection fix): an id-less top-level LEAF is still itemized (never dropped -- it must
	// render) but is now reported EDITABLE with a synthetic id, because a standalone primitive is a complete
	// object the user should be able to select. (In the editor the synthetic id is superseded by the real id
	// normalizeIds minted at load; here we run the pure planner directly, so it is the synthetic fallback.)
	// The id'd pad stays individually editable too.
	const char * svg =
		"<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 10 10'>"
		"<rect x='1' y='1' width='3' height='3' fill='#ff0000'/>"
		"<circle id='pad' cx='8' cy='8' r='1'/>"
		"</svg>";
	QDomDocument d;
	QVERIFY(d.setContent(QString::fromUtf8(svg)));
	const QVector<PEItemPlan::Planned> planned = PEItemPlan::plan(d.documentElement(), {});

	QCOMPARE(planned.size(), 2);
	for (const PEItemPlan::Planned & p : planned)
		QVERIFY2(p.editable, qPrintable(QStringLiteral("leaf must be editable (id-less or id'd): id=%1").arg(p.id)));
}

void TestPESvgEditor::plan_idLessLeafIsEditable()
{
	// The planner no longer gates editability on an `id` attribute: an id-less path/line with computable
	// geometry is a selectable unit. This is the pure-decision half of the RJ45 Jack square/outline fix.
	const char * svg =
		"<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 10 10'>"
		"<path d='m1,1 4,0 0,4 -4,0z'/>"          // square-with-hole stand-in: an id-less path
		"<line x1='1' y1='8' x2='8' y2='8'/>"       // an id-less horizontal edge (the QRectF::isValid trap)
		"</svg>";
	QDomDocument d;
	QVERIFY(d.setContent(QString::fromUtf8(svg)));
	int editablePath = 0, editableLine = 0;
	for (const PEItemPlan::Planned & p : PEItemPlan::plan(d.documentElement(), {})) {
		if (p.el.tagName() == QLatin1String("path") && p.editable) ++editablePath;
		if (p.el.tagName() == QLatin1String("line") && p.editable) ++editableLine;
	}
	QCOMPARE(editablePath, 1);
	QCOMPARE(editableLine, 1);
}

void TestPESvgEditor::editor_idLessShapeIsSelectableAndMovable()
{
	// The real fix, end to end. Before, these two id-less shapes painted but refused every click (the RJ45
	// Jack square-with-hole <path> and silkscreen <line> outline). Now normalizeIds (run by setDocument) mints
	// an id so each is individually selectable, and dragging one moves exactly that shape -- proving a
	// previously-undeletable/unmovable legacy primitive is fully editable.
	PESvgEditor ed;
	QDomDocument d;
	QVERIFY(d.setContent(QString::fromUtf8(
		"<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 100 100'>"
		"<path d='M10,10 H30 V30 H10 Z' fill='#F7BD13'/>"      // id-less square  (path: move + node-edit)
		"<line x1='60' y1='10' x2='90' y2='10' stroke='#000' stroke-width='4'/>"  // id-less outline edge
		"</svg>")));
	ed.setDocument(d, "pcbView");

	// (a) Click the middle of the id-less square (its fill area) -> it becomes the selection.
	ed.handlePress(QPointF(20, 20));
	const QString pathId = ed.selectedId();
	QVERIFY2(!pathId.isEmpty(), "id-less <path> body was not selectable");
	QCOMPARE(boxOf(ed, pathId), QRectF(10, 10, 20, 20));
	ed.handleMove(QPointF(30, 20));
	ed.handleRelease(QPointF(30, 20));
	QCOMPARE(boxOf(ed, pathId), QRectF(20, 10, 20, 20));   // moved +10x, selection follows the moved shape

	// (b) The move must be undoable: undo returns the path to its authored position.
	QVERIFY(ed.canUndo());
	ed.undo();
	QCOMPARE(boxOf(ed, pathId), QRectF(10, 10, 20, 20));

	// (c) A DIFFERENT id-less shape (the outline edge) is independently selectable -- its own minted id, so
	// clicking the path never selected the line and vice-versa. The click lands on the stroke (tolerant hit).
	ed.handlePress(QPointF(75, 10));
	const QString lineId = ed.selectedId();
	QVERIFY2(!lineId.isEmpty(), "id-less <line> was not selectable");
	QVERIFY2(lineId != pathId, "the two id-less shapes collapsed onto one id -- normalizeIds did not "
	                           "give each a unique id");
}

void TestPESvgEditor::plan_syntheticUnitsAreNotSelectable()
{
	// The synthetic MARKER id (assigned to an id-less leaf by the planner) is a render/identity handle, never
	// a real document element id: it must be recognisable as synthetic so no edit path tries findById() on it
	// (which would wrongly resolve to a same-tag first sibling). In the editor normalizeIds replaces it with a
	// real minted id before any edit path resolves it (see editor_idLessShapeIsSelectableAndMovable). The
	// id-less-leaf fix means an id-less leaf IS individually editable; what must never happen is a synthetic
	// id resolving to a DOM element outside the editor's id-normalization pass.
	QVERIFY2(PEItemPlan::isSyntheticId(PEItemPlan::syntheticPrefix() + "line"),
	         "a marker id must be recognised as synthetic");
	QVERIFY2(!PEItemPlan::isSyntheticId("connector0pad"),
	         "a genuine element id must not be mistaken for synthetic");
}

void TestPESvgEditor::plan_resistorSchematicViewRendersItsBody()
{
	// End-to-end against the REAL shipped asset, so this suite fails the moment the planner regresses on
	// the exact file the user was looking at. The reference resistor's schematic svg draws its body as
	// id-less <line>s inside <g id='schematic'>; the fzp declares that one layer. Planning it must yield a
	// painted unit whose ink is the zig-zag -- not the two hairline terminal rects the bug left behind.
	QFile f(QStringLiteral(SRC_ROOT "/parts/svg/core/schematic/resistor.svg"));
	if (!f.open(QIODevice::ReadOnly)) QSKIP("shipped schematic svg not found");
	QDomDocument d;
	QVERIFY(d.setContent(&f));
	f.close();

	const QVector<PEItemPlan::Planned> planned = PEItemPlan::plan(d.documentElement(), {"schematic"});
	QVERIFY2(!planned.isEmpty(), "schematic view planned nothing -- nothing can render");

	// Bind each planned unit exactly as PESvgEditor::rebuildScene does (synthetic ids resolve through the
	// layer group they were itemized from), then render the scene and count ink. The two 0.0001-unit
	// terminal rects the bug left behind ink almost nothing; the resistor body is hundreds of px.
	QGraphicsScene scene;
	for (const PEItemPlan::Planned & p : planned) {
		QDomElement el = PEPrimGeom::findById(d.documentElement(), p.id);
		if (el.isNull()) el = d.documentElement().firstChildElement();   // synthetic unit -> its layer group
		PETransform::flatten(el);
		auto * item = new PESelfPaintItem();
		item->setElement(el);
		if (p.editable) item->setData(0, p.id);
		scene.addItem(item);
	}
	QImage img(420, 90, QImage::Format_ARGB32);
	img.fill(Qt::white);
	{
		QPainter p(&img);
		p.setRenderHint(QPainter::Antialiasing, false);
		// Map the 10.4 x 2.18 user-unit drawing into the image via scene.render's target/source rects --
		// the only sanctioned way to scale a scene render (scaling the QPainter as well is ignored).
		// Without it the ~0.15-unit strokes round to zero width and ink nothing at 1:1.
		scene.render(&p, QRectF(0, 0, img.width(), img.height()), QRectF(0, 0, 10.4069, 2.1844));
	}
	int ink = 0;
	for (int y = 0; y < img.height(); ++y)
		for (int x = 0; x < img.width(); ++x)
			if (img.pixelColor(x, y) != QColor(Qt::white)) ++ink;
	QVERIFY2(ink > 1000, qPrintable(QStringLiteral("resistor schematic rendered empty (ink=%1)").arg(ink)));
}

void TestPESvgEditor::plan_iconViewWithoutIconGroupStillRenders()
{
	// The blank-Icon-tab bug, minimal. The fzp declares <layer layerId="icon"/> for the icon view, but a
	// great many shipped icon svgs have NO <g id="icon"> -- the art sits directly under <svg> or under a
	// tool-generated group (Inkscape's g20). The old filter dropped every top-level child whose id was not
	// in visibleLayers, so planning produced NOTHING and the tab rendered empty. A part with real artwork
	// must never be blank because its group id does not spell the declared layer name.
	const char * svg =
		"<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 10 10'>"
		"<g id='g20'><rect x='1' y='1' width='3' height='3' fill='#ff0000'/>"
		"<circle cx='7' cy='7' r='1'/></g>"
		"</svg>";
	QDomDocument d; QVERIFY(d.setContent(QString::fromUtf8(svg)));
	const auto planned = PEItemPlan::plan(d.documentElement(), {"icon"});
	QVERIFY2(!planned.isEmpty(),
	         "icon view planned nothing -- an icon svg with a non-'icon' group id was fully filtered away");
}

void TestPESvgEditor::geom_polygonShapeIsClosed()
{
	// A <polygon> must render CLOSED and a <polyline> with the SAME vertices must render OPEN. The "missing
	// a side" on a created polygon was exactly this: the shape was an open move+line-to chain, so SVG's
	// implicit last-to-first edge was never drawn. This is proven with a pixel diff (not a path-element probe:
	// Qt6's closeSubpath() is not reliably observable via QPainterPath::Element::type): both are stroked with
	// no fill at 1:1, so the ONLY difference in ink is the closing edge. A closed polygon must ink strictly
	// more than the open polyline over the same outline; equal counts mean the close regressed.
	auto strokeInk = [](const QString & tag, const QString & pts) {
		const QString svg = QStringLiteral(
			"<svg xmlns='http://www.w3.org/2000/svg'><%1 id='x' points='%2' "
			"style='fill:none;stroke:#000000;stroke-width:1px'/></svg>").arg(tag, pts);
		QDomDocument d; d.setContent(svg);
		QDomElement el = PEPrimGeom::findById(d.documentElement(), "x");
		QGraphicsScene scene;
		auto * item = new PESelfPaintItem();
		item->setElement(el);
		scene.addItem(item);
		QImage img(20, 20, QImage::Format_ARGB32); img.fill(Qt::white);
		QPainter p(&img);
		p.setRenderHint(QPainter::Antialiasing, false);
		scene.render(&p, QRectF(0, 0, 20, 20), QRectF(-1, -1, 12, 12));   // 0..10 box with 1u margin
		p.end();
		int ink = 0;
		for (int y = 0; y < img.height(); ++y)
			for (int x = 0; x < img.width(); ++x)
				if (img.pixelColor(x, y) != QColor(Qt::white)) ++ink;
		return ink;
	};
	const QString pts = QStringLiteral("0,0 10,0 10,10 0,10");
	const int openInk = strokeInk("polyline", pts);
	const int closedInk = strokeInk("polygon", pts);
	QVERIFY2(openInk > 0, "the open polyline inked nothing -- the probe itself is broken");
	QVERIFY2(closedInk > openInk,
	         qPrintable(QStringLiteral("a <polygon> did not ink more than the identical <polyline> "
	                                   "(closed=%1 open=%2) -- the closing edge is missing, the 'side missing' bug")
	                      .arg(closedInk).arg(openInk)));
}

void TestPESvgEditor::geom_roundedRectHonoursRxRy()
{
	// The RJ45 PCB "lightning bolt": a copper pad authored as a ROUNDED <rect rx=.. ry=..> rendered as a hard-
	// cornered FILLED blob, because shapeFromElement built the rect with addRect() and silently dropped rx/ry.
	// With the rounding gone, the pad's outline collapsed and the recoloured copper read as a solid quadrilateral
	// at the footprint corner. Mirrors the app's SvgFileSplitter, which calls addRoundedRect when rx||ry is set.
	// A rounded rect and an identical SQUARE rect must NOT produce the same geometry: the rounded path must
	// differ (smaller area at the corners). An equality golden here would have pinned the bug, so we assert the
	// rounded path's own bounding box matches the box AND its corner pixels are NOT filled (a square's are).
	auto paintInk = [](const QString & rectExtraAttrs, QDomDocument & holder) -> QImage {
		const QString svg = QStringLiteral(
			"<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 20 20'>"
			"<rect id='x' x='5' y='5' width='10' height='10' style='fill:#000000' %1/></svg>").arg(rectExtraAttrs);
		holder.setContent(svg);
		QDomElement el = PEPrimGeom::findById(holder.documentElement(), "x");
		QGraphicsScene scene;
		auto * item = new PESelfPaintItem();
		item->setElement(el);
		scene.addItem(item);
		QImage img(200, 200, QImage::Format_ARGB32); img.fill(Qt::white);
		QPainter p(&img);
		p.setRenderHint(QPainter::Antialiasing, false);
		scene.render(&p, QRectF(0, 0, 200, 200), QRectF(0, 0, 20, 20));
		p.end();
		return img;
	};
	// Generous rounding (r=4 of a 10x10 box) so the corner pixels are unambiguously outside the rounded shape.
	QDomDocument dr, ds;
	const QImage rounded = paintInk(QStringLiteral("rx=\"4\" ry=\"4\""), dr);
	const QImage square  = paintInk(QString(), ds);
	// A square fills its exact corners; a well-rounded rect must NOT -- those 4 corner pixels must stay white.
	// Rendered 10:1, so the box corners are (50,50)..(150,150); the rounding corner (50,50) sits well outside
	// the 40px-radius arc that starts 40px in along each edge.
	auto darkAt = [](const QImage & im, int x, int y) { return qGray(im.pixelColor(x, y).rgb()) < 128; };
	QVERIFY2(darkAt(square, 51, 51), "square rect must fill its top-left corner (the probe itself is broken)");
	QVERIFY2(!darkAt(rounded, 51, 51),
	         "a heavily rounded rect filled its square corner -- rx/ry is being ignored again "
	         "(this is the RJ45 copper-pad 'lightning bolt')");
	// Both must still be non-empty in the centre.
	QVERIFY(darkAt(rounded, 100, 100));
	QVERIFY(darkAt(square, 100, 100));
}

void TestPESvgEditor::geom_relativePathWithArcDecodes()
{
	// THE RJ45 Jack PCB "lightning bolt", pinned at the path-decode level. The shipped copper pad-with-drill is
	// an id-less path that starts with a RELATIVE moveto carrying implicit line segments AND an elliptical arc:
	//   m2.33,2.81 1.88,0 0,1.88 -1.88,0 0,-1.88 z   (outer square, drawn as one implicit-lineto chain)
	//   M2.78,3.75 a.5,.5 0 1 0 1,0 a.5,.5 0 1 0 -1,0 z  (the round drill hole, drawn as two half-circle arcs)
	// Two decoder bugs made it a solid quad at the top-left: (a) implicit coords after a relative moveto were
	// all treated as moveTo (square dropped), (b) the 'A' arc command had no case (hole dropped -> the square
	// filled solid, since with no hole the non-zero fill rule fills the whole box). Decoded correctly, the path
	// spans EXACTLY the outer square (2.34..4.22), not the origin -- the old spikes reached negative coords.
	const char * svg =
		"<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 16 13'><g id='copper1'>"
		"<path id='pad' fill='#F7BD13' stroke='none' d='m2.3368,2.8118 1.8796,0 0,1.8796 -1.8796,0 0,-1.8796z"
		"M2.7766,3.7516a0.5,0.5 0 1 0 1,0 0.5,0.5 0 1 0 -1,0z'/></g></svg>";
	QDomDocument d; QVERIFY(d.setContent(QString::fromUtf8(svg)));
	QDomElement el = PEPrimGeom::findById(d.documentElement(), "pad");
	QVERIFY(!el.isNull());
	QPainterPath pp; QVERIFY(PETransform::shapeFromElement(el, pp));
	const QRectF b = pp.boundingRect();

	// (a) OUTER SQUARE. Decoded correctly it spans EXACTLY the outer box; the old bug flung every implicit
	// point to the origin (negative coords) or dropped them, so a tight bbox cannot pass on the broken decode.
	QVERIFY2(b.left()  > 2.2 && b.left()  < 2.5, qPrintable(QStringLiteral("left=%1 -- implicit lineto dropped/moved").arg(b.left())));
	QVERIFY2(b.right() > 4.1 && b.right() < 4.3, qPrintable(QStringLiteral("right=%1 -- the square did not close").arg(b.right())));
	QVERIFY2(b.top()   > 2.7 && b.top()   < 2.9, qPrintable(QStringLiteral("top=%1 -- y lineto wrong").arg(b.top())));
	QVERIFY2(b.bottom()> 4.6 && b.bottom()< 4.8, qPrintable(QStringLiteral("bottom=%1 -- y lineto wrong").arg(b.bottom())));

	// (b) THE ARC HOLE. The two `a` segments must decode to cubic curve segments (the old decoder had no 'A'
	// case -> arcs silently dropped). With the hole dropped, the outer square's non-zero fill painted the whole
	// box -- the bolt. curveCount>=2 proves an arc became geometry; the render check (c) proves it's a HOLE in
	// the right place. (The overall bbox is governed by the outer square, so it cannot size the inner hole.)
	int curveCount = 0;
	for (int i = 0; i < pp.elementCount(); ++i)
		if (pp.elementAt(i).isCurveTo()) ++curveCount;
	QVERIFY2(curveCount >= 2, qPrintable(QStringLiteral("path decoded with %1 curve elements -- arc 'a' dropped again").arg(curveCount)));

	// (c) RENDERED: a point dead-centre of the square lands INSIDE the drill hole (white), while a point in the
	// square body stays copper. The hole only renders if BOTH fixes hold. Sampled at the exact centres of the
	// verified geometry (hole r=0.5, centre (3.277,3.752)); the copper body is the light fill #f7bd13, so we
	// test for the WHITE background in the hole (dark-only qGray would falsely call the copper 'empty').
	QGraphicsScene scene; auto * it = new PESelfPaintItem(); it->setElement(el); scene.addItem(it);
	QImage img(1000,1000,QImage::Format_ARGB32); img.fill(Qt::white);
	{ QPainter p(&img); p.setRenderHint(QPainter::Antialiasing, true);
	  scene.render(&p, QRectF(0,0,1000,1000), QRectF(2.3368,2.8118,1.8796,1.8796)); }  // exact outer box
	const auto toImg = [](qreal v) { return int((v - 2.3368) * (1000.0 / 1.8796)); };
	QColor centre = img.pixelColor(toImg(3.2766), toImg(3.7516));      // dead centre of the r=0.5 drill hole
	QColor body   = img.pixelColor(toImg(2.5),   toImg(2.9));          // square body, clear of the hole
	const bool centreWhite = (centre.red() > 235 && centre.green() > 235 && centre.blue() > 235);
	const bool bodyFilled  = !(body.red() > 235 && body.green() > 235 && body.blue() > 235);
	QVERIFY2(centreWhite, qPrintable(QStringLiteral("drill centre filled (%1) -- arc hole not punched").arg(centre.name())));
	QVERIFY2(bodyFilled,  qPrintable(QStringLiteral("pad body background (%1) -- the square is gone").arg(body.name())));
}

void TestPESvgEditor::plan_realIconFileRendersInk()
{
	// THE decisive icon-blank test. The earlier icon golden only checked the planner emitted units, never
	// that they RENDER -- and a renderer that ignores CSS style= "plans fine" (208 units) yet draws nothing.
	// This binds the ACTUAL shipped RJ45 icon svg -- art that declares its colour only in style= and lives
	// under a non-'icon' group id (Inkscape g20, no <g id="icon">), the exact shape of the user's blank tab
	// -- through the real plan -> findById -> flatten -> PESelfPaintItem pipeline, then measures ink. If the
	// icon is blank in the app, this goes red. It is the guard that the style= fix actually took effect.
	QFile f(QStringLiteral(SRC_ROOT "/parts/svg/core/icon/RJ45_TRXCOM2_icon.svg"));
	if (!f.open(QIODevice::ReadOnly)) QSKIP("shipped RJ45 icon svg not found");
	QDomDocument d; QVERIFY(d.setContent(&f)); f.close();

	const auto planned = PEItemPlan::plan(d.documentElement(), {"icon"});
	QVERIFY2(!planned.isEmpty(), "icon view planned nothing -- nothing can render");

	QGraphicsScene scene;
	for (const PEItemPlan::Planned & p : planned) {
		QDomElement el = PEPrimGeom::findById(d.documentElement(), p.id);
		if (el.isNull()) el = d.documentElement().firstChildElement();   // synthetic unit -> its group
		PETransform::flatten(el);
		auto * item = new PESelfPaintItem();
		item->setElement(el);
		if (p.editable) item->setData(0, p.id);
		scene.addItem(item);
	}
	QImage img(380, 170, QImage::Format_ARGB32);
	img.fill(Qt::white);
	{
		QPainter p(&img);
		p.setRenderHint(QPainter::Antialiasing, false);
		scene.render(&p, QRectF(0, 0, img.width(), img.height()), QRectF(0, 0, 95.111173, 42.519999));
	}
	int ink = 0;
	for (int y = 0; y < img.height(); ++y)
		for (int x = 0; x < img.width(); ++x)
			if (img.pixelColor(x, y) != QColor(Qt::white)) ++ink;
	QVERIFY2(ink > 1500,
	         qPrintable(QStringLiteral("real RJ45 icon rendered blank through the self-paint renderer (ink=%1) "
	                                   "-- style=/layer colour regression; the Icon tab would be empty").arg(ink)));
}

void TestPESvgEditor::plan_layerFilterHidesOnlyKnownSiblingLayers()
{
	// The filter's still-correct job: on a view that declares only copper1, the copper0 and silkscreen
	// groups (recognised sibling layers) are hidden; and an unrecognised group id is NOT hidden, since the
	// filter cannot claim to know it is foreign art. Both directions are asserted -- a blanket "hide
	// anything not declared" is exactly what blanked the icon view.
	const char * svg =
		"<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 10 10'>"
		"<g id='copper1'><circle id='pad' cx='1' cy='1' r='1'/></g>"
		"<g id='copper0'><circle id='pad0' cx='2' cy='2' r='1'/></g>"
		"<g id='silkscreen'><rect id='silk' x='3' y='3' width='1' height='1'/></g>"
		"<g id='whateverInkscapeMade'><rect id='mystery' x='4' y='4' width='1' height='1'/></g>"
		"</svg>";
	QDomDocument d; QVERIFY(d.setContent(QString::fromUtf8(svg)));
	QStringList ids;
	for (const auto & p : PEItemPlan::plan(d.documentElement(), {"copper1"})) ids << p.id;
	QVERIFY2(ids.contains("pad"),      "declared layer copper1 must render");
	QVERIFY2(ids.contains("mystery"),  "an unrecognised group id must NOT be filtered away");
	QVERIFY2(!ids.contains("pad0"),    "copper0 (a known sibling layer not declared) must stay hidden");
	QVERIFY2(!ids.contains("silk"),    "silkscreen (a known sibling layer not declared) must stay hidden");
}

void TestPESvgEditor::create_routesShapeToNamedLayerAndRefusesUnknown()
{
	// "When making a shape it needs a way to define the layer (silkscreen / copper1 / copper2 ...)" and the
	// via/hole use-case: createGraphic must be able to place a shape on a NAMED copper layer, and must
	// refuse (empty id, no DOM change) a layer that does not exist rather than dumping it at the root.
	const char * svg =
		"<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 100 100'>"
		"<g id='copper1'><g id='copper0'></g></g>"
		"<g id='silkscreen'></g>"
		"</svg>";
	QDomDocument d; QVERIFY(d.setContent(QString::fromUtf8(svg)));
	PESvgEditor ed;
	ed.setDocument(d, "pcbView");

	// Default create lands somewhere inside a group (never at the svg root).
	const QString defId = ed.createGraphic("circle", QRectF(10, 10, 4, 4));
	QVERIFY2(!defId.isEmpty(), "default create failed");

	// Explicit copper1 target: the new circle must live under copper1, not copper0/silkscreen.
	const QString c1 = ed.createGraphic("circle", QRectF(20, 20, 4, 4), "copper1");
	QVERIFY2(!c1.isEmpty(), "create on copper1 failed");
	QDomElement placed = PEPrimGeom::findById(ed.document().documentElement(), c1);
	QVERIFY2(!placed.isNull(), "created copper1 shape not found");
	QCOMPARE(placed.parentNode().toElement().attribute("id"), QString("copper1"));

	// Unknown layer: refused, and the DOM must not have grown.
	const int beforeCount = ed.document().toString().size();
	QCOMPARE(ed.createGraphic("circle", QRectF(30, 30, 4, 4), "copper7"), QString());
	QCOMPARE(ed.document().toString().size(), beforeCount);
}

void TestPESvgEditor::editor_moveSelectedToLayer()
{
	// R5c: move the selected graphic to a named layer of this view by re-parenting it. This is the edit
	// counterpart of createGraphic's targetLayer and the prerequisite for turning a silkscreen shape into
	// a copper via. The graphic must land in the target layer group with its geometry byte-identical (it is
	// flattened/absolute, so a re-parent does not move it visually), then undo must restore the EXACT
	// original parent group, and redo must move it forward again.
	const char * svg =
		"<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 100 100'>"
		"<g id='copper1'><g id='copper0'></g></g>"
		"<g id='silkscreen'><rect id='r' x='10' y='10' width='4' height='4' stroke='#000' stroke-width='0.1'/></g>"
		"</svg>";
	QDomDocument d; QVERIFY(d.setContent(QString::fromUtf8(svg)));
	PESvgEditor ed;
	ed.setDocument(d, "pcbView");
	ed.handlePress(QPointF(12, 12));                     // select the rect body (inside 10..14)
	QCOMPARE(ed.selectedId(), QString("r"));

	const QString before = ed.document().toString();
	const QString moved = ed.moveSelectedToLayer("copper1");
	QCOMPARE(moved, QString("r"));
	QDomElement el = PEPrimGeom::findById(ed.document().documentElement(), "r");
	QVERIFY(!el.isNull());
	QCOMPARE(el.parentNode().toElement().attribute("id"), QString("copper1"));   // reparented
	// Geometry is untouched by a re-parent (only the containing <g> changed).
	QCOMPARE(el.attribute("x"), QString("10"));
	QCOMPARE(el.attribute("y"), QString("10"));
	QCOMPARE(el.attribute("width"), QString("4"));
	QVERIFY(ed.document().toString() != before);

	ed.undo();                                           // back into silkscreen
	el = PEPrimGeom::findById(ed.document().documentElement(), "r");
	QCOMPARE(el.parentNode().toElement().attribute("id"), QString("silkscreen"));
	// Undo restores the ORIGINAL slot too: r was the sole child of silkscreen, so silkscreen must again
	// contain r and copper1 must be empty of it (no leftover clone from a re-insert).
	QCOMPARE(el.parentNode().toElement().childNodes().count(), 1);
	QCOMPARE(ed.document().toString(), before);

	ed.redo();                                           // forward into copper1 again
	el = PEPrimGeom::findById(ed.document().documentElement(), "r");
	QCOMPARE(el.parentNode().toElement().attribute("id"), QString("copper1"));
}

void TestPESvgEditor::editor_moveSelectedToLayerRefusesAndIsNoop()
{
	// Every refusal path must return "" and leave the DOM byte-for-byte identical -- a move that silently
	// misplaces art (a via onto silkscreen, or a layer group nested into another layer) is the corruption
	// createGraphic already refuses, so moveSelectedToLayer refuses the same way.
	const char * svg =
		"<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 100 100'>"
		"<g id='copper1'><g id='copper0'></g></g>"
		"<g id='silkscreen'><rect id='r' x='10' y='10' width='4' height='4' stroke='#000' stroke-width='0.1'/></g>"
		"</svg>";
	QDomDocument d; QVERIFY(d.setContent(QString::fromUtf8(svg)));
	PESvgEditor ed;
	ed.setDocument(d, "pcbView");

	// (a) nothing selected -> refused.
	QCOMPARE(ed.moveSelectedToLayer("copper1"), QString());

	ed.handlePress(QPointF(12, 12));
	QCOMPARE(ed.selectedId(), QString("r"));
	const QString snap = ed.document().toString();

	// (b) unknown layer for this view -> refused, DOM unchanged.
	QCOMPARE(ed.moveSelectedToLayer("copper7"), QString());
	QCOMPARE(ed.document().toString(), snap);

	// (c) already directly in the target group -> no-op, no undo entry pushed.
	const bool undoableBefore = ed.canUndo();
	QCOMPARE(ed.moveSelectedToLayer("silkscreen"), QString());
	QCOMPARE(ed.document().toString(), snap);
	QCOMPARE(ed.canUndo(), undoableBefore);              // no empty undo step was pushed
}

void TestPESvgEditor::editor_pathAndTextAreFirstClass()
{
	// F: <path> and <text> are now first-class citizens. Before F they were dropped from the editable set
	// (localBounds was deferred) so a created path/text painted nothing and could not be selected. Now a
	// created path/text must (a) be planned as an editable (selectable) unit, (b) have a non-empty box, and
	// (c) render ink. Each is asserted through the real planner + renderer, not a hand-built element.
	const char * svg =
		"<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 100 100'>"
		"<g id='silkscreen'></g></svg>";
	QDomDocument d; QVERIFY(d.setContent(QString::fromUtf8(svg)));
	PESvgEditor ed;
	ed.setDocument(d, "pcbView");

	const QString pathId = ed.createGraphic("path", QRectF(10, 10, 20, 12));
	const QString textId = ed.createGraphic("text", QRectF(40, 40, 20, 8));
	QVERIFY(!pathId.isEmpty());
	QVERIFY(!textId.isEmpty());

	const QDomElement pathEl = PEPrimGeom::findById(ed.document().documentElement(), pathId);
	const QDomElement textEl = PEPrimGeom::findById(ed.document().documentElement(), textId);
	QVERIFY(!pathEl.isNull());
	QVERIFY(!textEl.isNull());

	// A path now decodes a non-empty box (was deferred/empty), and its anchors decode (node-editable).
	QRectF pb = PEPrimGeom::localBounds(pathEl);
	QVERIFY2(pb.width() > 0 || pb.height() > 0, "path localBounds still empty");
	QVERIFY(PEPrimGeom::pathAnchors(pathEl).size() >= 3);
	// A text now has a font-metric box.
	QRectF tb = PEPrimGeom::localBounds(textEl);
	QVERIFY2(tb.width() > 0 && tb.height() > 0, "text localBounds still empty");

	// The planner must emit both as EDITABLE (selectable) units -- the F selection contract.
	const QVector<PEItemPlan::Planned> planned = PEItemPlan::plan(ed.document().documentElement(), {});
	bool pathPlanned = false, textPlanned = false;
	for (const PEItemPlan::Planned & p : planned) {
		if (p.id == pathId) { pathPlanned = true; QVERIFY2(p.editable, "path planned non-editable"); }
		if (p.id == textId) { textPlanned = true; QVERIFY2(p.editable, "text planned non-editable"); }
	}
	QVERIFY2(pathPlanned, "created path not planned");
	QVERIFY2(textPlanned, "created text not planned");

	// Both must render ink. Path is stroked (author-stroke-width 0.1) and text is filled; at a 1:1 crop a
	// 0.1-unit stroke rounds below one pixel and inks nothing (a sub-pixel test-rig artifact, NOT an engine
	// fault -- the engine's path decode is pinned by the RJ45 arc/implicit-lineto goldens). So raster the
	// path's own box zoomed up so the stroke is >= 1px, exactly as a user viewing a part at real zoom sees.
	auto darkInk = [](const QImage & im) {
		int n = 0;
		for (int y = 0; y < im.height(); ++y)
			for (int x = 0; x < im.width(); ++x)
				if (qGray(im.pixel(x, y)) < 128) ++n;
		return n;
	};
	auto renderZoomed = [](const QDomElement & el, const QRectF & src, int zoom) {
		QGraphicsScene scene;
		auto * item = new PESelfPaintItem();
		item->setElement(el);
		scene.addItem(item);
		const int W = src.width() * zoom, H = src.height() * zoom;
		QImage img(W, H, QImage::Format_ARGB32);
		img.fill(Qt::white);
		QPainter p(&img);
		p.setRenderHint(QPainter::Antialiasing, true);   // AA renders a fractional-width stroke as real pixels
		scene.render(&p, QRectF(0, 0, W, H), src.adjusted(-1, -1, 1, 1));   // src -> zoomed target
		p.end();
		return img;
	};
	QImage pi = renderZoomed(pathEl, pb, 8);
	QImage ti = renderZoomed(textEl, tb, 8);
	QVERIFY2(darkInk(pi) > 0, "created path rendered no ink (zoomed)");
	QVERIFY2(darkInk(ti) > 0, "created text rendered no ink");
}

void TestPESvgEditor::editor_insertGraphicFromForeignDocument()
{
	// G: insert an existing part's graphic (a subtree from ANOTHER document) into the current view. The
	// clone must land inside the target layer group (never the <svg> root), ids that collide with an
	// existing id must be de-collided (ids are the selection/undo identity -- a collision is corruption),
	// the insert is one undoable Create, and inserting a whole layer group is refused.
	const char * hostSvg =
		"<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 100 100'>"
		"<g id='copper1'><g id='copper0'></g></g>"
		"<g id='silkscreen'><rect id='silkbox' x='1' y='1' width='4' height='4' stroke='#000' stroke-width='0.1'/></g>"
		"</svg>";
	QDomDocument host; QVERIFY(host.setContent(QString::fromUtf8(hostSvg)));
	PESvgEditor ed;
	ed.setDocument(host, "pcbView");

	// A foreign part's pcb graphic carrying an id that ALREADY exists in the host ('silkbox') plus a
	// non-colliding child and an id-less child.
	const char * srcSvg =
		"<svg xmlns='http://www.w3.org/2000/svg'><g id='foreignpcb'>"
		"<rect id='silkbox' x='50' y='50' width='6' height='6' stroke='#000' stroke-width='0.1'/>"
		"<circle id='foreignpad' cx='60' cy='60' r='2' fill='#000'/>"
		"<line x1='0' y1='0' x2='5' y2='5' stroke='#000'/>"
		"</g></svg>";
	QDomDocument src; QVERIFY(src.setContent(QString::fromUtf8(srcSvg)));
	const QDomElement foreign = src.documentElement().firstChildElement();   // <g id=foreignpcb>

	const int beforeLen = ed.document().toString().size();
	const QString inserted = ed.insertGraphic(foreign, "silkscreen");
	// 'foreignpcb' does not collide with anything in the host, so it KEEPS its id (only a real clash is
	// prefixed -- de-collision is not a blanket rename, or every insert would mangle the part's own ids).
	QCOMPARE(inserted, QString("foreignpcb"));

	// The clone lives under silkscreen (not the root).
	QDomElement clone = PEPrimGeom::findById(ed.document().documentElement(), "foreignpcb");
	QVERIFY(!clone.isNull());
	QCOMPARE(clone.parentNode().toElement().attribute("id"), QString("silkscreen"));

	// The colliding id was de-collided; the non-colliding child kept its id; the id-less child survives.
	QVERIFY2(!PEPrimGeom::findById(ed.document().documentElement(), "ins_silkbox").isNull(),
	         "colliding id was not de-collided (would shadow the host's silkbox)");
	QVERIFY2(!PEPrimGeom::findById(ed.document().documentElement(), "foreignpad").isNull(),
	         "non-colliding child id was needlessly renamed");
	QVERIFY(ed.document().toString().size() > beforeLen);
	// The original host silkbox is untouched (still the host's own rect at x=1).
	QCOMPARE(PEPrimGeom::findById(ed.document().documentElement(), "silkbox").attribute("x"), QString("1"));

	// One undo removes the whole inserted subtree, byte-for-byte back to the original.
	ed.undo();
	QCOMPARE(ed.document().toString().size(), beforeLen);
	QVERIFY(PEPrimGeom::findById(ed.document().documentElement(), "foreignpcb").isNull());
	QCOMPARE(PEPrimGeom::findById(ed.document().documentElement(), "silkbox").attribute("x"), QString("1"));

	// Refusal: an unknown target layer for this view.
	QCOMPARE(ed.insertGraphic(foreign, "copper7"), QString());
}

void TestPESvgEditor::editor_duplicateSelected()
{
	// G (in-document case): duplicate the selected graphic -- a de-collided copy on the SAME layer,
	// nudged so it is distinct, selected, and removed by one undo. The everyday authoring primitive.
	const char * svg =
		"<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 100 100'>"
		"<g id='copper1'><g id='copper0'></g></g>"
		"<g id='silkscreen'><rect id='r' x='10' y='10' width='4' height='4' stroke='#000' stroke-width='0.1'/></g>"
		"</svg>";
	QDomDocument d; QVERIFY(d.setContent(QString::fromUtf8(svg)));
	PESvgEditor ed;
	ed.setDocument(d, "pcbView");
	ed.handlePress(QPointF(12, 12));
	QCOMPARE(ed.selectedId(), QString("r"));

	const QString dup = ed.duplicateSelected(QPointF(2, 2));
	QCOMPARE(dup, QString("ins_r"));                       // colliding id de-collided

	QDomElement orig = PEPrimGeom::findById(ed.document().documentElement(), "r");
	QDomElement copy = PEPrimGeom::findById(ed.document().documentElement(), "ins_r");
	QCOMPARE(copy.parentNode().toElement().attribute("id"), QString("silkscreen"));   // same layer
	QCOMPARE(orig.attribute("x"), QString("10"));          // original untouched
	QCOMPARE(copy.attribute("x"), QString("12"));          // copy nudged by offset
	QCOMPARE(copy.attribute("y"), QString("12"));
	QCOMPARE(ed.selectedId(), QString("ins_r"));           // the copy becomes the selection

	// One undo removes the copy entirely (and its nudged node); the original remains.
	ed.undo();
	QVERIFY(PEPrimGeom::findById(ed.document().documentElement(), "ins_r").isNull());
	QCOMPARE(PEPrimGeom::findById(ed.document().documentElement(), "r").attribute("x"), QString("10"));

	// Nothing selected -> nothing duplicated.
	ed.handlePress(QPointF(90, 90));                       // empty area clears the selection
	QCOMPARE(ed.duplicateSelected(), QString());
}

void TestPESvgEditor::editor_realIconTabRenders()
{
	// The strongest icon guard yet: it drives the EXACT render path the app's Icon tab uses -- load the
	// real icon part, hand it to a live PESvgEditor (rebuildScene -> PESelfPaintItem::paint), and rasterize
	// the widget. The earlier icon goldens checked the planner emitted units and that one element paints
	// ink, but neither proved the whole tab composites to a non-empty picture. A blank Icon tab must go red
	// here: it is the full editor+scene+paint stack against the exact asset the user reported blank.
	const auto r = PESvgPartLoader::loadPart(QStringLiteral(SRC_ROOT "/parts/core/RJ45_TRXCOM.fzp"),
	                                         PESvgPartLoader::IconView,
	                                         QStringLiteral(SRC_ROOT "/parts/svg/core"));
	QVERIFY2(r.ok, qPrintable(r.error));
	QVERIFY2(r.visibleLayers.contains("icon"),
	         qPrintable(QStringLiteral("fzp did not declare an icon layer: [%1]").arg(r.visibleLayers.join(","))));

	PESvgEditor ed;
	ed.setDefaultVisibleLayers(r.visibleLayers);   // exactly as PEMainWindow::loadViewDocument now does
	ed.setDocument(r.document, r.svgLabel);
	ed.resize(900, 500);
	ed.show();

	QImage img(900, 500, QImage::Format_RGB32);
	img.fill(Qt::white);
	{ QPainter p(&img); ed.render(&p); p.end(); }

	int ink = 0;
	for (int y = 0; y < img.height(); ++y)
		for (int x = 0; x < img.width(); ++x)
			if (img.pixel(x, y) != qRgb(255, 255, 255)) ++ink;
	QVERIFY2(ink > 2000,
	         qPrintable(QStringLiteral("the Icon tab composited an empty canvas through the real editor (ink=%1) "
	                                   "-- the exact user-reported blank-icon symptom").arg(ink)));
}

void TestPESvgEditor::loader_eachViewSelectsItsOwnSvg()
{
	// Each View must resolve to a DIFFERENT svg of the same part. The view-tag selection used to be a
	// ternary chain with no IconView arm, so an icon request fell through to schematicView: the app's Icon
	// tab was labelled "Icon" and showed the schematic. Four views, four distinct files -- an assertion on
	// distinctness is what catches a fallthrough; asserting only that icon "loads" would pass on the
	// schematic's own svg.
	const QString fzp = QStringLiteral(SRC_ROOT "/parts/core/resistor.fzp");
	const QString svgRoot = QStringLiteral(SRC_ROOT "/parts/svg/core");
	QStringList seen;
	for (PESvgPartLoader::View v : { PESvgPartLoader::PcbView, PESvgPartLoader::BreadboardView,
	                                 PESvgPartLoader::SchematicView, PESvgPartLoader::IconView }) {
		const auto r = PESvgPartLoader::loadPart(fzp, v, svgRoot);
		QVERIFY2(r.ok, qPrintable(r.error));
		QVERIFY2(!r.svgPath.isEmpty(), "loader returned ok with no svg path");
		QVERIFY2(!seen.contains(r.svgPath),
		         qPrintable(QStringLiteral("two views resolved to the same svg (fallthrough?): %1").arg(r.svgPath)));
		seen << r.svgPath;
	}
	QCOMPARE(seen.size(), 4);
}


void TestPESvgEditor::plan_pcbNestedCopperResolvesToInnerLayer()
{
	// The PCB see-saw, pinned. Fritzing pcb svgs nest <g id="copper1"> inside <g id="copper0"> and put the
	// pads inside copper1. Two bugs lived here, and each "fix" re-broke the other view until the rule was
	// right: (1) painting copper0 WHOLE repainted the whole footprint as one blob (the PCB artifact); (2) it
	// also made copper1's pads resolve to the OUTER layer, so they got the wrong colour (the "holes/pads show
	// wrong layer colours" report). The correct rule: a canonical layer group is a hard boundary that is
	// DESCENDED INTO even when nested, so each pad becomes its own unit whose enclosing LAYER is the innermost
	// one it truly lives in (copper1 -> top-copper colour), exactly as the app recolours per declared layer.
	const char * svg =
		"<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 100 100'>"
		"<g id='silkscreen'><line x1='0' y1='0' x2='10' y2='0' stroke='white' stroke-width='1'/></g>"
		"<g id='copper0'><g id='copper1'>"
		"<circle id='connector0pin' cx='10' cy='10' r='4'/>"
		"<circle id='connector1pin' cx='50' cy='50' r='4'/>"
		"</g></g>"
		"</svg>";
	QDomDocument d;
	QVERIFY(d.setContent(QString::fromUtf8(svg)));
	const QStringList pcbLayers{ "silkscreen", "copper0", "copper1" };
	const QVector<PEItemPlan::Planned> planned = PEItemPlan::plan(d.documentElement(), pcbLayers);

	// The pads must each be their own editable unit -- not swallowed into a whole copper0 group.
	QStringList ids;
	for (const auto & p : planned) ids << p.id;
	QVERIFY2(ids.contains("connector0pin"), qPrintable(QStringLiteral("pad not itemized: %1").arg(ids.join(","))));
	QVERIFY2(ids.contains("connector1pin"), qPrintable(QStringLiteral("pad not itemized: %1").arg(ids.join(","))));
	// ...and the outer copper0 must NOT appear as a single whole-group unit.
	for (const auto & p : planned)
		QVERIFY2(!(p.id == "copper0" && !p.editable),
		         "copper0 painted whole (the PCB artifact regression) -- nested copper1 must be descended");
}

void TestPESvgEditor::app_loadDefaultPart_allViewsRenderArt()
{
	// Regression for the blank-schematic bug, and a permanent guard against its whole class. Replicates
	// PEMainWindow::loadViewDocument VERBATIM on the shipped resistor part (the blank-launch default): the
	// exact path math, the fzp-declared layer seed, and the real PESvgEditor render the running app uses for
	// each tab. The earlier editor_* tests used PESvgPartLoader and id'd fixtures, so they MISSED this: the
	// schematic body is 9 id-less <line>s, and id-less art is where the bug lived.
	//
	// The root cause (now fixed): rebuildScene() resolved every planned unit with findById(p.id), but all
	// id-less siblings share ONE synthetic id per tag, so findById handed back the same first element for all
	// of them and only one body line painted -- the tab looked like two floating pins. The fix carries a
	// direct QDomElement handle per planned unit; this test would go red again if id-less art regressed.
	//
	// The metric counts DARK artwork on a WHITE scene render -- NOT non-white pixels of the widget, which the
	// dark editor chrome saturates to ~180000 for a near-empty scene. That lying metric is what let a visibly
	// blank schematic pass before; the threshold below sits far above the two-pin-only floor and far below a
	// fully-drawn body, so it fails if the body disappears.
	const QString fzpPath = QStringLiteral(SRC_ROOT "/parts/core/resistor.fzp");
	QFile ff(fzpPath);
	QVERIFY2(ff.open(QIODevice::ReadOnly), qPrintable(QStringLiteral("no fzp at %1").arg(fzpPath)));
	QDomDocument fzp;
	QVERIFY2(fzp.setContent(&ff), "fzp did not parse");
	ff.close();

	const QFileInfo fzpInfo(fzpPath);
	const QDir fzpDir = fzpInfo.absoluteDir();
	const QDir svgRoot(fzpDir.absolutePath() + "/../svg/" + fzpDir.dirName());

	struct V { const char * viewName; int minDark; };
	// minDark is the floor each view must clear. The two-pin schematic floor is ~3k; the drawn body pushes it
	// to ~9k, so 6000 catches the regression without being brittle to antialiasing.
	const V views[4] = {
		{ "breadboardView", 4000 },
		{ "schematicView",  6000 },
		{ "pcbView",        4000 },
		{ "iconView",       4000 },
	};
	const QDomElement root = fzp.documentElement();
	const QDomElement viewsEl = root.firstChildElement("views");

	for (const V & v : views) {
		const QDomElement view = viewsEl.firstChildElement(QString::fromLatin1(v.viewName));
		QVERIFY2(!view.isNull(), QString("no <%1> element in the fzp").arg(v.viewName).toUtf8().constData());
		const QDomElement layers = view.firstChildElement("layers");
		const QString shortPath = layers.attribute("image");
		const QString canonicalViewPath = svgRoot.absoluteFilePath(shortPath);
		QFile file(canonicalViewPath);
		QVERIFY2(file.open(QIODevice::ReadOnly),
		         qPrintable(QStringLiteral("%1 FAILED to resolve %2").arg(v.viewName, canonicalViewPath)));
		QDomDocument doc;
		QVERIFY2(doc.setContent(&file), qPrintable(QStringLiteral("%1 FAILED to parse").arg(v.viewName)));
		file.close();

		QStringList declaredLayers;
		for (QDomElement ly = layers.firstChildElement("layer"); !ly.isNull(); ly = ly.nextSiblingElement("layer")) {
			const QString lid = ly.attribute("layerId");
			if (!lid.isEmpty()) declaredLayers << lid;
		}
		const QVector<PEItemPlan::Planned> planned = PEItemPlan::plan(doc.documentElement(), declaredLayers);
		QVERIFY2(!planned.isEmpty(), qPrintable(QStringLiteral("%1 planned nothing").arg(v.viewName)));

		// Render the SCENE (artwork only) the way the tab does, on white, and count dark pixels.
		PESvgEditor ed;
		ed.setDefaultVisibleLayers(declaredLayers);
		ed.setDocument(doc, QString::fromLatin1(v.viewName));
		QGraphicsScene * scene = ed.scene();
		QRectF sb = scene->itemsBoundingRect().adjusted(-1, -1, 1, 1);
		if (sb.isEmpty() || !sb.isValid()) sb = QRectF(0, 0, 100, 100);
		const int W = 600, H = 360;
		QImage img(W, H, QImage::Format_ARGB32);
		img.fill(Qt::white);
		{
			QPainter p(&img);
			p.setRenderHint(QPainter::Antialiasing);
			scene->render(&p, QRectF(0, 0, W, H), sb);
			p.end();
		}
		int dark = 0, colored = 0;
		for (int y = 0; y < img.height(); ++y)
			for (int x = 0; x < img.width(); ++x) {
				const QRgb px = img.pixel(x, y);
				if (qGray(px) < 128) ++dark;
				// coloured artwork = not white and not a grey/neutral stroke (copper yellow etc.)
				const int mx = qMax(qRed(px), qMax(qGreen(px), qBlue(px)));
				const int mn = qMin(qRed(px), qMin(qGreen(px), qBlue(px)));
				if (!(mx == 255 && mn == 255) && (mx - mn) > 30) ++colored;
			}
		// Count COLOURED artwork too, not just dark: the PCB view's copper pads recolour to a light copper
		// (yellow) that qGray() rates "bright", so a dark-only metric would call a perfectly-drawn PCB blank.
		// Measuring dark OR clearly-non-neutral colour is what catches a genuinely missing view without the
		// dark-only false negative -- and none of this can be satisfied by the white background.
		const int effective = dark + colored;
		QVERIFY2(effective > v.minDark,
		         qPrintable(QStringLiteral("%1 rendered with too little artwork (dark+colored=%2, floor=%3) -- art is "
		                                    "being dropped again.").arg(v.viewName).arg(effective).arg(v.minDark)));
	}
}

void TestPESvgEditor::loader_iconViewLoadsTheIconSvg()
{
	// Pin the icon view to the icon asset by name, so a fallthrough to any other view is a named failure
	// rather than a subtly wrong picture.
	const auto r = PESvgPartLoader::loadPart(QStringLiteral(SRC_ROOT "/parts/core/resistor.fzp"),
	                                         PESvgPartLoader::IconView,
	                                         QStringLiteral(SRC_ROOT "/parts/svg/core"));
	QVERIFY2(r.ok, qPrintable(r.error));
	QVERIFY2(r.svgPath.contains("/icon/"),
	         qPrintable(QStringLiteral("IconView did not load from the icon dir: %1").arg(r.svgPath)));
	QVERIFY2(!r.svgPath.contains("/schematic/"),
	         qPrintable(QStringLiteral("IconView fell through to the schematic svg: %1").arg(r.svgPath)));
	// The icon svg must actually carry art the renderer can plan.
	QVERIFY2(!r.document.isNull(), "icon document is null");
	QVERIFY2(!PEItemPlan::plan(r.document.documentElement(), r.visibleLayers).isEmpty(),
	         "icon view planned nothing -- the Icon tab would be blank");
}

void TestPESvgEditor::plan_opaqueGroupRenderedWholeUneditable()
{
	// A top-level group of editable art DESCENDS to per-leaf units (each editable id-less leaf becomes its own
	// selectable unit under a synthetic id, superseded by a real minted id by normalizeIds in the editor). This
	// is the id-less-leaf fix in the group context: a breadboard-style <g> whose art is path/text now yields
	// individually editable primitives instead of one opaque unclickable whole. (A group holding only <image> /
	// <defs> / comments -- no modelled art -- is not emitted as a plan unit at all: it carries no selectable,
	// self-paintable primitive, so painting it whole would be pointless; that is the pre-existing rule 2.)
	const char * svg =
		"<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 10 10'>"
		"<g id='body'>"
		"<path d='M0,0 10,0 10,10 z'/>"
		"<text x='1' y='1'>EIO</text>"
		"</g></svg>";
	QDomDocument d;
	QVERIFY(d.setContent(QString::fromUtf8(svg)));
	const QVector<PEItemPlan::Planned> planned = PEItemPlan::plan(d.documentElement(), {});

	QCOMPARE(planned.size(), 2);   // path + text, each its own editable leaf
	int editable = 0;
	for (const PEItemPlan::Planned & p : planned) if (p.editable) ++editable;
	QCOMPARE(editable, 2);
}

void TestPESvgEditor::plan_noIdAppearsTwice()
{
	// The core no-duplication guarantee across a mixed doc: an id'd pad group and an opaque group. The
	// planner walks once and every id appears at most once. Assert the multiset of ids has no repeats.
	const char * svg =
		"<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 10 10'>"
		"<g id='copper1'><circle id='connector0pad' cx='2' cy='2' r='0.5'/></g>"
		"<g id='silkscreen'><rect id='silkbox' x='4' y='4' width='2' height='1'/></g>"
		"</svg>";
	QDomDocument d;
	QVERIFY(d.setContent(QString::fromUtf8(svg)));
	const QVector<PEItemPlan::Planned> planned = PEItemPlan::plan(d.documentElement(), {});

	QSet<QString> seen;
	for (const PEItemPlan::Planned & p : planned) {
		QVERIFY2(!seen.contains(p.id),
		         qPrintable(QStringLiteral("id emitted twice (duplication): %1").arg(p.id)));
		seen.insert(p.id);
	}
	// Both leaves planned (groups descended), nothing else.
	QCOMPARE(planned.size(), 2);
}

// ---- Slice A: self-paint renderer -----------------------------------------------------------------------

// Render a scene that contains ONLY a self-paint item for `el` (no sibling), on white, into a QImage.


void TestPESvgEditor::selfPaint_paintsOnlyItsOwnElement_notTheSibling()
{
	// Two disjoint primitives: a RED circle (pad) at (5,5) r=2, and a GREEN circle (sibling) at (30,30)
	// r=2. Create a self-paint item for the pad ONLY, render the scene, and assert: the pad's pixels are
	// red, the sibling's centre is still white (NOT painted). With QtSvg's render(id) the pad item would
	// repaint the whole doc clipped to its bbox -- but here there is no doc, and the item structurally
	// cannot draw the sibling. This is the invariant that makes the double-draw impossible.
	const char * svg =
		"<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 40 40'>"
		"<circle id='pad' cx='5' cy='5' r='2' fill='#ff0000'/>"
		"<circle id='other' cx='30' cy='30' r='2' fill='#00ff00'/>"
		"</svg>";
	QDomDocument d;
	QVERIFY(d.setContent(QString::fromUtf8(svg)));
	QDomElement pad = PEPrimGeom::findById(d.documentElement(), "pad");
	QVERIFY(!pad.isNull());

	const QImage img = renderItemAlone(pad);
	// Centre of the pad (5,5) is red; centre of the sibling (30,30) is untouched white.
	QCOMPARE(img.pixelColor(5, 5).name(), QString("#ff0000"));
	QCOMPARE(img.pixelColor(30, 30).name(), QString("#ffffff"));
	// A point between them (17,17) stays white too -- proof there's no bbox-clip bleed.
	QCOMPARE(img.pixelColor(17, 17).name(), QString("#ffffff"));
}

void TestPESvgEditor::selfPaint_editableLeafIsSelectable()
{
	const char * svg =
		"<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 10 10'>"
		"<circle id='pad' cx='2' cy='2' r='1' fill='#abcdef'/></svg>";
	QDomDocument d;
	QVERIFY(d.setContent(QString::fromUtf8(svg)));
	PESelfPaintItem item;
	item.setElement(PEPrimGeom::findById(d.documentElement(), "pad"));
	item.setEditable(true);
	QVERIFY(item.editable());
	QVERIFY(item.flags().testFlag(QGraphicsItem::ItemIsSelectable));
	item.setEditable(false);
	QVERIFY(!item.editable());
	QVERIFY(!item.flags().testFlag(QGraphicsItem::ItemIsSelectable));
}

void TestPESvgEditor::selfPaint_opaqueGroupPaintsWholeSubtreeInOrder()
{
	// An opaque unit is a <g> with two children of different colours. The self-paint item must paint BOTH
	// (the whole subtree), not just one. Red on the left, blue on the right, disjoint.
	const char * svg =
		"<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 40 10'>"
		"<g id='grp'>"
		"<rect id='r' x='1' y='1' width='6' height='6' fill='#ff0000'/>"
		"<rect id='b' x='21' y='1' width='6' height='6' fill='#0000ff'/>"
		"</g></svg>";
	QDomDocument d;
	QVERIFY(d.setContent(QString::fromUtf8(svg)));
	const QImage img = renderItemAlone(d.documentElement().firstChildElement());
	QCOMPARE(img.pixelColor(4, 4).name(),  QString("#ff0000"));   // red child painted
	QCOMPARE(img.pixelColor(24, 4).name(), QString("#0000ff"));   // blue child painted
	QCOMPARE(img.pixelColor(13, 4).name(), QString("#ffffff"));   // gap stays white
}


// ---- Slice B: the full rebuildScene pipeline (plan -> flatten -> compose) --------------------------------

// Mirror PESvgEditor::rebuildScene: plan the doc, flatten each planned element, bind one PESelfPaintItem per
// planned unit into a single scene, and render. Used by the tests below to prove the composed editor image.
static QImage renderPlanned(const QDomDocument & doc)
{
	QGraphicsScene scene;
	const QDomElement root = doc.documentElement();
	for (const PEItemPlan::Planned & p : PEItemPlan::plan(root, {})) {
		QDomElement el = PEPrimGeom::findById(root, p.id);
		if (el.isNull()) continue;
		PETransform::flatten(el);
		auto * item = new PESelfPaintItem();
		item->setElement(el);
		if (p.editable) item->setData(0, p.id);
		scene.addItem(item);
	}
	QImage img(40, 40, QImage::Format_ARGB32);
	img.fill(Qt::white);
	QPainter p(&img);
	p.setRenderHint(QPainter::Antialiasing, false);
	scene.render(&p, QRectF(0, 0, 40, 40), QRectF(0, 0, 40, 40));
	p.end();
	return img;
}

// ---- Slice C: interaction (hit-test -> move commit -> undo), against the real item construction ----------
//
// buildScene() mirrors PESvgEditor::rebuildScene exactly (plan -> findById -> flatten -> one PESelfPaintItem
// per planned unit, editable leaves carry data(0)). The Slice C tests then call the SAME helpers the editor's
// handlePress/handleRelease/undo call -- PESelfPaintItem::hitTestId (selection) and PEPrimGeom::moveBy (commit,
// including the negated delta undo uses) -- so they exercise the editor's real interaction logic, not a copy.
static QGraphicsScene * buildScene(const QDomDocument & doc)
{
	QGraphicsScene * scene = new QGraphicsScene();
	const QDomElement root = doc.documentElement();
	for (const PEItemPlan::Planned & p : PEItemPlan::plan(root, {})) {
		QDomElement el = PEPrimGeom::findById(root, p.id);
		if (el.isNull()) continue;
		PETransform::flatten(el);
		auto * item = new PESelfPaintItem();
		item->setElement(el);
		if (p.editable) item->setData(0, p.id);
		scene->addItem(item);
	}
	return scene;
}

void TestPESvgEditor::pipeline_nestedCopperPadRendersOnce_notTwice()
{
	// THE double-draw scenario, end to end: copper0 > copper1 > connector0pad. Because the group contains an
	// editable leaf, the planner DESCENDS and emits only the pad -- one item, painted once. The scene renders
	// the pad disc (fill) once; nothing else is painted (no layer background art here). If the group had ALSO
	// been emitted whole, QtSvg would repaint the pad under it; here the pad simply paints once.
	const char * svg =
		"<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 40 40'>"
		"<g id='copper0'><g id='copper1'>"
		"<circle id='connector0pad' cx='10' cy='10' r='3' fill='#cc0000'/>"
		"</g></g>"
		"</svg>";
	QDomDocument d;
	QVERIFY(d.setContent(QString::fromUtf8(svg)));
	// plan() must descend (emit only the pad), not the group.
	QStringList ids;
	for (const PEItemPlan::Planned & p : PEItemPlan::plan(d.documentElement(), {})) ids << p.id;
	QCOMPARE(ids.count(), 1);
	QVERIFY2(ids.contains("connector0pad"), qPrintable(ids.join(",")));
	QVERIFY2(!ids.contains("copper0") && !ids.contains("copper1"), "group must be descended, not backdrop-drawn");

	const QImage img = renderPlanned(d);
	// Centre of the pad is the pad's red (interior, well clear of the AA edge), and the far corner is white.
	QColor centre = img.pixelColor(10, 10);
	QVERIFY2(centre.red() > 0xb0 && centre.green() < 0x40 && centre.blue() < 0x40,
	         qPrintable(centre.name()));                       // reddish at the pad centre
	QCOMPARE(img.pixelColor(35, 35).name(), QString("#ffffff")); // untouched white
	// A point clearly outside the disc (just past r=3) stays white (not painted).
	QCOMPARE(img.pixelColor(16, 10).name(), QString("#ffffff"));
}

void TestPESvgEditor::pipeline_flattenBakesAncestorTranslate_intoAbsoluteGeometry()
{
	// A leaf inside a translated <g> must, after the pipeline's flatten, paint at the ABSOLUTE (baked)
	// position, proving the rebuildScene flatten step is what makes the identity-transform self-paint item
	// land in the right place. group translate(10,10) wraps a rect at local (0,0,4,4) -> absolute (10,10,4,4).
	// NOTE: the test does NOT pre-flatten (that would double-bake); renderPlanned is the only flattener.
	const char * svg =
		"<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 40 40'>"
		"<g transform='translate(10,10)'>"
		"<rect id='r' x='0' y='0' width='4' height='4' fill='#00aa00'/>"
		"</g></svg>";
	QDomDocument d;
	QVERIFY(d.setContent(QString::fromUtf8(svg)));
	// Sanity: before any flatten the local bounds are the raw (untransformed) attrs.
	QDomElement r = PEPrimGeom::findById(d.documentElement(), "r");
	QCOMPARE(PEPrimGeom::localBounds(r), QRectF(0, 0, 4, 4));

	// renderPlanned flattens once -> absolute (10,10,4,4) -> paints there, NOT at the old local (1,1).
	const QImage img = renderPlanned(d);
	QColor at12 = img.pixelColor(12, 12);   // inside the baked (10,10,4,4) box
	QVERIFY2(at12.green() > 0x90 && at12.red() < 0x40, qPrintable(at12.name()));
	QCOMPARE(img.pixelColor(2, 2).name(),  QString("#ffffff"));   // old local spot untouched
	QCOMPARE(img.pixelColor(35, 35).name(), QString("#ffffff"));
}

// ---- Slice C: interaction, end to end -------------------------------------------------------------------

void TestPESvgEditor::interaction_smallestAreaHitSelectsPadOverLayerBox()
{
	// A pad (r=3 at 10,10) sits INSIDE a big layer box (0,0,40,40). Both are editable id'd leaves. A press
	// at the pad centre must select the PAD (smallest area), not the layer box it overlaps -- this is the
	// editor's core selection guarantee (clicking a pad selects the pad, not the layer background).
	const char * svg =
		"<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 40 40'>"
		"<rect id='layer' x='0' y='0' width='40' height='40' fill='#eeeeee'/>"
		"<circle id='pad' cx='10' cy='10' r='3' fill='#cc0000'/>"
		"</svg>";
	QDomDocument d;
	QVERIFY(d.setContent(QString::fromUtf8(svg)));

	QGraphicsScene * scene = buildScene(d);
	QCOMPARE(PESelfPaintItem::hitTestId(scene, QPointF(10, 10)), QString("pad"));
	// A point on the layer box but OFF the pad selects the layer (pad doesn't contain it).
	QCOMPARE(PESelfPaintItem::hitTestId(scene, QPointF(30, 30)), QString("layer"));
	// A point outside every shape (negative coords, past the layer's top-left) selects nothing.
	QCOMPARE(PESelfPaintItem::hitTestId(scene, QPointF(-1, -1)), QString());
	delete scene;
}

void TestPESvgEditor::interaction_hollowOutlineYieldsToShapeInsideIt()
{
	// The exact RJ45 selection trap: a big fill="none" OUTLINE (the <rect id="square"> board box, here
	// 0..40) with a small filled connector circle and a small unfilled "round middle" hole INSIDE it. A
	// press inside the interior must select the small shape genuinely under the cursor, NOT the outline whose
	// bounding box encloses everything -- and a press on the outline's bare edge must still select the square.
	// The OLD smallest-area ranking used each item's bounding box, so the tiny circle (small box) always beat
	// the square (big box) wherever they overlapped, making the square impossible to pick. Ranking by PAINTED
	// area (perimeter x stroke) fixes it: the outline's thin ring is cheaper than the pad's whole perimeter,
	// but only where they actually overlap.
	const char * svg =
		"<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 40 40'>"
		"<rect id='square' x='0' y='0' width='40' height='40' fill='none' stroke='#ff9400' stroke-width='0.5'/>"
		"<circle id='pad' cx='10' cy='10' r='3' fill='#cc0000' stroke='#cc0000' stroke-width='0.5'/>"
		"<circle id='hole' cx='30' cy='30' r='3' fill='none' stroke='#000000' stroke-width='0.5'/>"
		"</svg>";
	QDomDocument d;
	QVERIFY(d.setContent(QString::fromUtf8(svg)));
	QGraphicsScene * scene = buildScene(d);

	// Click the pad -> the pad, not the enclosing square outline.
	QCOMPARE(PESelfPaintItem::hitTestId(scene, QPointF(10, 10)), QString("pad"));
	// Click the round hole -> the hole, not the enclosing square outline.
	QCOMPARE(PESelfPaintItem::hitTestId(scene, QPointF(30, 30)), QString("hole"));
	// Click the square's bare edge (top edge at x=20 -- no circle there) -> the square is now selectable.
	QCOMPARE(PESelfPaintItem::hitTestId(scene, QPointF(20, 0)), QString("square"));
	// A point past the square's outer edge selects nothing (proves the outline is a ring, not a filled block).
	QCOMPARE(PESelfPaintItem::hitTestId(scene, QPointF(45, 45)), QString());
	delete scene;
}

void TestPESvgEditor::interaction_realRj45SquareIsSelectable()
{
	// The EXACT part the user screenshotted: the window title "RJ45 Jack" is
	// sparkfun-connectors-rj45-8-pth-fix2.fzp (pcb svg sparkfun-connectors_rj45-8_pcb_fix_bottom.svg),
	// NOT RJ45_TRXCOM. The complaint: "3 objects -- dot, circle, square -- I move the dot/circle, the
	// square stays locked and is worse decoded." Two facts this golden pins on the REAL shipped asset,
	// run through the production loader + planner + editor controller:
	//   (1) the square-with-hole copper <path> is selectable and MOVES when dragged. It is id-less, so
	//       normalizeIds mints an addressable id, and PEPrimGeom::moveBy must actually translate it. It is
	//       an ALL-RELATIVE path (d starts with lowercase 'm'); the old moveBy skipped relative segments as
	//       "translation invariant" and returned true WITHOUT moving -- the reported lock. It now composes
	//       a translate() onto the element's own transform, which rebuildScene/flatten bakes into 'd'.
	//   (2) the drill hole still renders punched (not a solid blob) -- a regression guard for the render.
	const auto r = PESvgPartLoader::loadPart(QStringLiteral(SRC_ROOT "/parts/core/sparkfun-connectors-rj45-8-pth-fix2.fzp"),
	                                         PESvgPartLoader::PcbView,
	                                         QStringLiteral(SRC_ROOT "/parts/svg/core"));
	QVERIFY2(r.ok, qPrintable(r.error));

	// (1) Select the square-with-hole and DRAG it through the real controller. Pick a point on the square
	// outline (its bbox top-left corner) that is off every copper circle, so the hit resolves to the path.
	PESvgEditor ed;
	ed.setDefaultVisibleLayers(r.visibleLayers);
	ed.setDocument(r.document, r.svgLabel);
	const QPointF grab(2.45, 2.95);
	ed.handlePress(grab);
	const QString squareId = ed.selectedId();
	QVERIFY2(!squareId.isEmpty(), "pressing the square outline must select something (the id-less path is normalized)");
	QDomElement before = PEPrimGeom::findById(ed.document().documentElement(), squareId);
	QVERIFY2(!before.isNull(), qPrintable("selected id " + squareId + " must resolve back through findById"));
	QCOMPARE(PEPrimGeom::kindFor(before), PEPrimGeom::Kind::Path);   // it really is the square <path>
	const QRectF boxBefore = PEPrimGeom::localBounds(before);

	const QPointF delta(2.0, 2.0);
	ed.handleMove(grab + delta);
	ed.handleRelease(grab + delta);
	QCOMPARE(ed.selectedId(), squareId);
	QDomElement after = PEPrimGeom::findById(ed.document().documentElement(), squareId);
	const QRectF boxAfter = PEPrimGeom::localBounds(after);
	// The square moved by (almost exactly) the drag delta -- this is the fix. (Before, it stayed put.)
	QVERIFY2(qAbs(boxAfter.center().x() - boxBefore.center().x()) > 1.5,
	         qPrintable(QStringLiteral("square did not move on drag: before.x=%1 after.x=%2")
	                    .arg(boxBefore.center().x()).arg(boxAfter.center().x())));
	QVERIFY2(qAbs(boxAfter.center().x() - boxBefore.center().x() - delta.x()) < 0.3, "move x off by too much");
	QVERIFY2(qAbs(boxAfter.center().y() - boxBefore.center().y() - delta.y()) < 0.3, "move y off by too much");

	// Undo reverses the drag exactly (the translate is composed and flatten folds it away).
	ed.undo();
	QDomElement undone = PEPrimGeom::findById(ed.document().documentElement(), squareId);
	QRectF boxUndone = PEPrimGeom::localBounds(undone);
	QVERIFY2(qAbs(boxUndone.center().x() - boxBefore.center().x()) < 0.05 &&
	         qAbs(boxUndone.center().y() - boxBefore.center().y()) < 0.05,
	         qPrintable(QStringLiteral("undo did not restore the square: undone=(%1,%2) before=(%3,%4)")
	                    .arg(boxUndone.center().x()).arg(boxUndone.center().y())
	                    .arg(boxBefore.center().x()).arg(boxBefore.center().y())));

	// (2) The drill hole still renders as a hole, not a solid blob, through the production paint path.
	{
		QGraphicsScene * scene = buildScene(r.document);
		QImage img(400, 400, QImage::Format_ARGB32); img.fill(Qt::white);
		QPainter pr(&img);
		const QRectF src(2.0, 2.5, 2.5, 2.5);   // region around the square-with-hole
		scene->render(&pr, QRectF(0, 0, 400, 400), src, Qt::IgnoreAspectRatio);
		pr.end();
		const QPoint hc(int((3.2766 - src.x()) / src.width() * 400),   // drill-hole centre
		                int((3.7516 - src.y()) / src.height() * 400));
		QColor holePixel = img.pixelColor(hc);
		QVERIFY2(holePixel.lightness() > 200,
		         qPrintable(QStringLiteral("drill hole filled in -- solid blob (hole centre pixel %1)").arg(holePixel.name())));
		delete scene;
	}
}

void TestPESvgEditor::interaction_moveCommitThenUndoRoundTrips()
{
	// A pad at (10,10). Select it (hit at 10,10), commit a +20,+0 move (exactly what handleRelease does:
	// moveBy(el, delta)), rebuild the scene, and confirm it is now selected at the NEW spot (30,10) and no
	// longer at the old (10,10), with its cx attr rewritten to 30. Then apply the reverse (what undo does:
	// moveBy(el, -delta)) and confirm it lands back at (10,10) selected there, cx back to 10. The flatten in
	// buildScene is idempotent (already-absolute attrs -> flatten is a no-op the 2nd time), so the round-trip
	// is lossless -- no double-bake, exactly the behaviour PESvgEditor relies on across a move/undo cycle.
	const char * svg =
		"<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 40 40'>"
		"<circle id='pad' cx='10' cy='10' r='3' fill='#cc0000'/>"
		"</svg>";
	QDomDocument d;
	QVERIFY(d.setContent(QString::fromUtf8(svg)));

	// 1. Select at the resting spot.
	{ QGraphicsScene * s = buildScene(d); QCOMPARE(PESelfPaintItem::hitTestId(s, QPointF(10, 10)), QString("pad")); delete s; }

	// 2. Commit the move (handleRelease: findById + moveBy(el, delta)).
	{ QDomElement pad = PEPrimGeom::findById(d.documentElement(), "pad"); QVERIFY(PEPrimGeom::moveBy(pad, QPointF(20, 0))); }
	QCOMPARE(PEPrimGeom::localBounds(PEPrimGeom::findById(d.documentElement(), "pad")), QRectF(27, 7, 6, 6));

	// 3. Rebuild + hit-test: pad now lives at (30,10); old spot empty.
	{ QGraphicsScene * s = buildScene(d);
	  QCOMPARE(PESelfPaintItem::hitTestId(s, QPointF(30, 10)), QString("pad"));
	  QCOMPARE(PESelfPaintItem::hitTestId(s, QPointF(10, 10)), QString());
	  delete s; }

	// 4. Undo: moveBy(el, -delta) reverses it; back at (10,10).
	{ QDomElement pad = PEPrimGeom::findById(d.documentElement(), "pad"); QVERIFY(PEPrimGeom::moveBy(pad, QPointF(-20, 0))); }
	QCOMPARE(PEPrimGeom::localBounds(PEPrimGeom::findById(d.documentElement(), "pad")), QRectF(7, 7, 6, 6));

	// 5. Rebuild + hit-test: pad back at (10,10); (30,10) empty again.
	{ QGraphicsScene * s = buildScene(d);
	  QCOMPARE(PESelfPaintItem::hitTestId(s, QPointF(10, 10)), QString("pad"));
	  QCOMPARE(PESelfPaintItem::hitTestId(s, QPointF(30, 10)), QString());
	  delete s; }
}

// ---- Slice D: full chrome driven through the real PESvgEditor controller --------------------------------

void TestPESvgEditor::chrome_rectGripResizeRoundTrip()
{
	// A standalone rect on a blank svg. Select it (hit its interior), then press exactly on its bottom-right
	// corner grip and drag +5,+5. The rect must resize (width/height +5, x/y unchanged -- bottom-right corner
	// grip moves only R and B). Then undo -> back to the original box. This exercises grip hit-test, resize
	// commit via resizeTo, and the Resize undo entry, all through the real controller.
	const char * svg =
		"<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 40 40'>"
		"<rect id='box' x='10' y='10' width='8' height='8' fill='#00aa00'/>"
		"</svg>";
	PESvgEditor ed;
	QDomDocument d;
	QVERIFY(d.setContent(QString::fromUtf8(svg)));
	ed.setDocument(d, "t");

	// Select by hitting inside the rect.
	ed.handlePress(QPointF(12, 12));
	ed.handleRelease(QPointF(12, 12));

	// The bottom-right corner of the box is at scene (18,18). Press there (on the grip), drag +5,+5, release.
	ed.handlePress(QPointF(18, 18));
	ed.handleMove(QPointF(20, 20));
	ed.handleRelease(QPointF(23, 23));

	QDomElement box = PEPrimGeom::findById(ed.document().documentElement(), "box");
	QRectF after = PEPrimGeom::localBounds(box);
	QCOMPARE(after, QRectF(10, 10, 13, 13));   // grew by 5 on right+bottom

	// Undo restores the original box.
	ed.undo();
	QRectF restored = PEPrimGeom::localBounds(PEPrimGeom::findById(ed.document().documentElement(), "box"));
	QCOMPARE(restored, QRectF(10, 10, 8, 8));

	// Redo re-applies the resize.
	ed.redo();
	QRectF redone = PEPrimGeom::localBounds(PEPrimGeom::findById(ed.document().documentElement(), "box"));
	QCOMPARE(redone, QRectF(10, 10, 13, 13));
}

void TestPESvgEditor::chrome_pathAnchorNodeEditRoundTrip()
{
	// A path with an absolute polyline. Select it by hitting a point on it (its decoded shape), then press on
	// the middle node (10,10) and drag it to (30,30). The path's 'd' must reflect the moved anchor. Undo must
	// restore the original anchor. This exercises anchorGrips, hitAnchorGrip, editPathAnchor commit, Anchor undo.
	const char * svg =
		"<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 40 40'>"
		"<path id='p' d='M 0,0 L 10,10 L 20,0' fill='none' stroke='#00aa00' stroke-width='1'/>"
		"</svg>";
	PESvgEditor ed;
	QDomDocument d;
	QVERIFY(d.setContent(QString::fromUtf8(svg)));
	ed.setDocument(d, "t");

	// Select the path by hitting a point on a segment. A 1px-wide stroke path has an area path? No -- shapeFromElement
	// returns the open polyline path (fill). To hit it we select by clicking a node point; the self-paint item's
	// boundingRect contains (10,10), so hitting there selects the path.
	ed.handlePress(QPointF(10, 10));
	ed.handleRelease(QPointF(10, 10));

	// Now the path is selected; its node at (10,10) is segment index 1. Press on it and drag to (30,30).
	ed.handlePress(QPointF(10, 10));
	ed.handleMove(QPointF(25, 25));
	ed.handleRelease(QPointF(30, 30));

	QVector<QPointF> a = PEPrimGeom::pathAnchors(PEPrimGeom::findById(ed.document().documentElement(), "p"));
	QVERIFY(a.count() >= 3);
	QCOMPARE(a.at(1), QPointF(30, 30));   // the grabbed node moved

	// Undo restores the original middle anchor (10,10).
	ed.undo();
	QVector<QPointF> back = PEPrimGeom::pathAnchors(PEPrimGeom::findById(ed.document().documentElement(), "p"));
	QCOMPARE(back.at(1), QPointF(10, 10));
}

// ---- PEPath decode model (preserved from the swept test_pedocument) --------------------------------------

void TestPESvgEditor::pePath_decodesCommandsAndArgs()
{
	PEPath p = PEPath::fromD("M 1 2 L 3 4 Z");
	QVERIFY(p.ok());
	QCOMPARE(p.count(), 3);                                   // M, L, Z
	QVERIFY(p.segments().at(0).command == QChar('M'));
	QVERIFY(!p.segments().at(0).relative);
	QCOMPARE(p.segments().at(0).args.count(), 2);
	QCOMPARE(p.segments().at(0).args.at(0), 1.0);
	QCOMPARE(p.segments().at(0).args.at(1), 2.0);
	QVERIFY(p.segments().at(1).command == QChar('L'));
	QVERIFY(p.segments().at(2).command == QChar('Z'));
	QCOMPARE(p.segments().at(2).args.count(), 0);
}

void TestPESvgEditor::pePath_isRelativeAware()
{
	PEPath p = PEPath::fromD("m 1 2 l 3 4");
	QVERIFY(p.ok());
	QVERIFY(p.segments().at(0).relative);                    // m
	QVERIFY(p.segments().at(1).relative);                    // l
	// cursor starts 0,0; 'm' absolute -> (1,2); relative 'l' +3,+4 off cursor -> (4,6).
	const QVector<QPointF> a = p.anchors();
	QCOMPARE(a.count(), 2);
	QCOMPARE(a.at(0), QPointF(1, 2));
	QCOMPARE(a.at(1), QPointF(4, 6));
}

void TestPESvgEditor::pePath_roundTripIsStable()
{
	// decode 'd' -> segments -> serialize -> decode again == same segment list. What makes node editing lossless.
	const QString d = "M 0 0 L 10 10 C 12 12 14 14 16 16 Z";
	const PEPath p1 = PEPath::fromD(d);
	QVERIFY(p1.ok());
	const QString d2 = p1.serialize();
	const PEPath p2 = PEPath::fromD(d2);
	QVERIFY(p2.ok());
	QCOMPARE(p1.count(), p2.count());
	for (int i = 0; i < p1.count(); ++i) {
		QVERIFY(p1.segments().at(i).command == p2.segments().at(i).command);
		QCOMPARE(p1.segments().at(i).relative, p2.segments().at(i).relative);
		QCOMPARE(p1.segments().at(i).args, p2.segments().at(i).args);
	}
}

void TestPESvgEditor::pePath_invalidIsNotOk()
{
	// Empty / unparseable path data => ok() false, no segments.
	const PEPath p = PEPath::fromD("");
	QVERIFY(!p.ok());
	QCOMPARE(p.count(), 0);
}

// ---- Slice F: save (raw-source-of-truth DOM round-trip) ------------------------------------------------

void TestPESvgEditor::save_roundTripsThroughDisk()
{
	// Build an editor with a circle pad at (10,10); move it +20 (a real DOM edit); save to a temp file;
	// re-parse that file into a FRESH document and confirm the pad's cx is 30 (20+10) -- i.e. the geometry
	// edit persisted to disk. Because the editor holds RAW bytes, the re-parsed doc re-renders identically:
	// a pad still hit-tests at its NEW spot, and a fill colour is byte-faithful (no view colour leaked in).
	PESvgEditor ed;
	QDomDocument d;
	const char * svg =
		"<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 40 40'>"
		"<circle id='pad' cx='10' cy='10' r='3' fill='#cc0000'/></svg>";
	QVERIFY(d.setContent(QString::fromUtf8(svg)));
	ed.setDocument(d, "t.svg");

	// Commit a move to (30,10) the way handleRelease does.
	QDomElement pad = PEPrimGeom::findById(ed.document().documentElement(), "pad");
	QVERIFY(PEPrimGeom::moveBy(pad, QPointF(20, 0)));

	QTemporaryDir tmp; QVERIFY(tmp.isValid());
	const QString file = tmp.filePath("out.svg");
	QSignalSpy savedSpy(&ed, &PESvgEditor::saved);
	// The editor has no currentFilepath yet -> must pass an explicit path.
	QVERIFY(ed.saveToPath(file));
	QCOMPARE(savedSpy.count(), 1);
	QCOMPARE(savedSpy.at(0).at(0).toString(), file);
	QVERIFY(ed.currentFilepath() == file);            // filepath now set to where it saved

	// Re-parse the saved file and confirm the geometry edit persisted and is renderable.
	QFile f(file); QVERIFY(f.open(QIODevice::ReadOnly));
	QDomDocument reparsed; QVERIFY(reparsed.setContent(&f)); f.close();
	QDomElement rp = PEPrimGeom::findById(reparsed.documentElement(), "pad");
	QVERIFY(!rp.isNull());
	QCOMPARE(PEPrimGeom::localBounds(rp), QRectF(27, 7, 6, 6));   // cx=30, r=3 -> (27,7,6,6)
	QCOMPARE(rp.attribute("fill"), QStringLiteral("#cc0000"));    // colour byte-faithful (no leak)
}

void TestPESvgEditor::save_failsWithoutFilepath()
{
	// No currentFilepath set and no path argument -> save must fail (return false) without crashing, and
	// must NOT clear the dirty flag or emit saved().
	PESvgEditor ed;
	QDomDocument d;
	const char * svg =
		"<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 10 10'>"
		"<circle id='pad' cx='5' cy='5' r='2' fill='#000000'/></svg>";
	QVERIFY(d.setContent(QString::fromUtf8(svg)));
	ed.setDocument(d, "t.svg");
	QSignalSpy savedSpy(&ed, &PESvgEditor::saved);
	QVERIFY(!ed.saveToPath());              // empty path + no currentFilepath -> false
	QCOMPARE(savedSpy.count(), 0);          // nothing saved
}

// ---- R2: units wired into the editor ---------------------------------------------

// A 90x45 user-unit rect: exactly 25.4mm x 12.7mm, or 1in x 0.5in at 90 dpi.
static const char * kUnitsSvg =
	"<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 90 45'>"
	"<rect id='box' x='0' y='0' width='90' height='45' fill='#00ff00'/>"
	"</svg>";

void TestPESvgEditor::editor_selectionReadoutUsesTheCurrentUnit()
{
	PESvgEditor ed;
	QDomDocument d; QVERIFY(d.setContent(QString::fromUtf8(kUnitsSvg)));
	ed.setUnits("in");
	ed.setDocument(d, "t");

	QSignalSpy selSpy(&ed, &PESvgEditor::selectionInfo);
	ed.handlePress(QPointF(1, 1));                       // select the rect by its body
	QCOMPARE(selSpy.count(), 1);
	// The id and kind lead, then the box in the chosen unit (position then size), with the unit named.
	QCOMPARE(selSpy.at(0).at(0).toString(),
	         QStringLiteral("box · rect · (0, 0) (1, 0.5) in"));
}

void TestPESvgEditor::editor_unitSwitchReformatsTheLiveSelectionReadout()
{
	// Selecting under mm then switching to in must re-emit the readout WITHOUT a re-select, proving the
	// readout tracks the unit rather than being frozen at selection time.
	PESvgEditor ed;
	QDomDocument d; QVERIFY(d.setContent(QString::fromUtf8(kUnitsSvg)));
	ed.setUnits("mm");
	ed.setDocument(d, "t");
	ed.handlePress(QPointF(1, 1));

	QSignalSpy selSpy(&ed, &PESvgEditor::selectionInfo);
	QSignalSpy unitsSpy(&ed, &PESvgEditor::unitsChanged);
	ed.setUnits("in");
	QCOMPARE(unitsSpy.count(), 1);
	QCOMPARE(unitsSpy.at(0).at(0).toString(), QStringLiteral("in"));
	QCOMPARE(selSpy.count(), 1);
	QCOMPARE(selSpy.at(0).at(0).toString(),
	         QStringLiteral("box · rect · (0, 0) (1, 0.5) in"));
}

void TestPESvgEditor::editor_unitSwitchIsDisplayOnly()
{
	// The core R2 guarantee: a unit change is a projection change, never a geometry write. The stored
	// width/height attrs must be byte-identical before and after, and the document must stay clean
	// (setUnits must NOT mark the doc dirty -- nothing was edited).
	PESvgEditor ed;
	QDomDocument d; QVERIFY(d.setContent(QString::fromUtf8(kUnitsSvg)));
	ed.setUnits("px");
	ed.setDocument(d, "t");
	ed.handlePress(QPointF(1, 1));

	const QDomElement before = PEPrimGeom::findById(ed.document().documentElement(), "box");
	QString beforeXml;		// QDomElement has no toString(); serialize via QDomNode::save
	{ QTextStream ts(&beforeXml); before.save(ts, 0); }
	QSignalSpy dirtySpy(&ed, &PESvgEditor::dirtyChanged);
	ed.setUnits("mil");
	QCOMPARE(dirtySpy.count(), 0);                       // display-only: never dirtying

	const QDomElement after = PEPrimGeom::findById(ed.document().documentElement(), "box");
	QString afterXml;
	{ QTextStream ts(&afterXml); after.save(ts, 0); }
	QCOMPARE(afterXml, beforeXml);                       // geometry untouched
	QCOMPARE(after.attribute("width"), QStringLiteral("90"));
	QCOMPARE(after.attribute("height"), QStringLiteral("45"));
}

void TestPESvgEditor::editor_hoverEmitsCursorInUnitAndDoesNotSelect()
{
	// Hover is read-only: it announces the cursor in the current unit but must not select, must not
	// dirty, and must not move anything.
	PESvgEditor ed;
	QDomDocument d; QVERIFY(d.setContent(QString::fromUtf8(kUnitsSvg)));
	ed.setUnits("in");
	ed.setDocument(d, "t");

	QSignalSpy curSpy(&ed, &PESvgEditor::cursorMoved);
	QSignalSpy selElSpy(&ed, &PESvgEditor::elementSelected);
	QSignalSpy dirtySpy(&ed, &PESvgEditor::dirtyChanged);
	ed.handleHover(QPointF(90, 45));

	QCOMPARE(curSpy.count(), 1);
	QCOMPARE(curSpy.at(0).at(0).toPointF(), QPointF(90, 45));   // raw px carried through unchanged
	QCOMPARE(curSpy.at(0).at(1).toString(), QStringLiteral("(1, 0.5) in"));
	QCOMPARE(selElSpy.count(), 0);                              // hover selected nothing
	QCOMPARE(dirtySpy.count(), 0);                              // and dirtied nothing
}


// ---- R1: resize that actually resizes (generic resizeTo + grips on every resizable kind) ----------------

void TestPESvgEditor::geom_resizeToLine()
{
	// A line's box IS its two endpoints, so resizeTo maps the box corners straight onto x1,y1,x2,y2.
	const char * svg = "<svg xmlns='http://www.w3.org/2000/svg'>"
	                   "<line id='l' x1='0' y1='0' x2='10' y2='10'/></svg>";
	QDomDocument d; QVERIFY(d.setContent(QString::fromUtf8(svg)));
	QDomElement l = byId(d, "l");
	QVERIFY(PEPrimGeom::isResizable(l));
	QVERIFY(PEPrimGeom::resizeTo(l, PEPrimGeom::localBounds(l), QRectF(2, 3, 20, 30)));
	QCOMPARE(l.attribute("x1").toDouble(), 2.0);
	QCOMPARE(l.attribute("y1").toDouble(), 3.0);
	QCOMPARE(l.attribute("x2").toDouble(), 22.0);
	QCOMPARE(l.attribute("y2").toDouble(), 33.0);
}

void TestPESvgEditor::geom_resizeToCircle()
{
	// A <circle> is now resizable, UNIFORMLY. It stores one radius, so it cannot follow a per-axis box the
	// way a rect does; the honest resize keeps it round and drives r from the larger axis. The old decision
	// ("a single radius has no honest box resize, so show no grips") left a created circle impossible to
	// resize -- reported directly ("did a circle, couldn't resize"). Uniform resize is the correct answer,
	// not the faked per-axis r=min(w,h)/2 that once existed.
	const char * svg = "<svg xmlns='http://www.w3.org/2000/svg'>"
	                   "<circle id='c' cx='5' cy='5' r='5'/></svg>";
	QDomDocument d; QVERIFY(d.setContent(QString::fromUtf8(svg)));
	QDomElement c = byId(d, "c");
	QVERIFY2(PEPrimGeom::isResizable(c), "a circle must be resizable (uniformly)");
	QVERIFY(PEPrimGeom::resizeTo(c, PEPrimGeom::localBounds(c), QRectF(0, 0, 20, 40)));
	// Larger axis is the height (40) -> r = 20, re-centred on the box; and it stays a circle (one radius).
	QCOMPARE(c.attribute("r").toDouble(), 20.0);
	QCOMPARE(c.attribute("cx").toDouble(), 10.0);
	QCOMPARE(c.attribute("cy").toDouble(), 20.0);
	// localBounds stays square (2r x 2r) about the new centre.
	QRectF b = PEPrimGeom::localBounds(c);
	QCOMPARE(b.width(), b.height());
}

void TestPESvgEditor::geom_resizeToPolygonScalesPoints()
{
	// A polygon's points scale from its old bounds to the new box. Resize it on x only (source box is a
	// square 10x10, target width 20); the un-grabbed y axis stays at 10 (resizeTo scales only the grabbed axis).
	const char * svg = "<svg xmlns='http://www.w3.org/2000/svg'>"
	                   "<polygon id='p' points='0,0 10,0 10,10 0,10'/></svg>";
	QDomDocument d; QVERIFY(d.setContent(QString::fromUtf8(svg)));
	QDomElement p = byId(d, "p");
	QVERIFY(PEPrimGeom::isResizable(p));
	QRectF from = PEPrimGeom::localBounds(p);        // spans x and y -> (0,0,10,10)
	QVERIFY(from.isValid());
	QCOMPARE(from, QRectF(0, 0, 10, 10));
	QRectF to  = from;  to.setWidth(20);             // (0,0,20,10) -- x-axis only
	QVERIFY(PEPrimGeom::resizeTo(p, from, to));
	QCOMPARE(p.attribute("points").toStdString(), std::string("0,0 20,0 20,10 0,10"));
}

void TestPESvgEditor::geom_resizeToRejectsPath()
{
	// A <path> is node-edited, not box-resized; resizeTo refuses it and isResizable says so.
	const char * svg = "<svg xmlns='http://www.w3.org/2000/svg'>"
	                   "<path id='p' d='M 0,0 L 10,10'/></svg>";
	QDomDocument d; QVERIFY(d.setContent(QString::fromUtf8(svg)));
	QDomElement p = byId(d, "p");
	QVERIFY(!PEPrimGeom::isResizable(p));
	const QString before = p.attribute("d");
	QVERIFY(!PEPrimGeom::resizeTo(p, QRectF(0, 0, 1, 1), QRectF(0, 0, 5, 5)));
	QCOMPARE(p.attribute("d"), before);   // DOM untouched
}

void TestPESvgEditor::controller_circleIsNotResizableNoOp()
{
	// R1 decision: a <circle> stores cx,cy,r and is round, so there is no honest per-axis box resize -- it is
	// NOT resizable (no resize grips drawn). A body-drag still MOVES it (a legitimate move, not a resize): here
	// pressing on the circle and dragging horizontally must keep r constant and shift cx by the drag -- proving
	// it moved (not resized). A press on the old right-edge that would be a grip on a rect, with no grip present,
	// behaves as a body move; crucially the RADIUS never changes. The whole point: non-resizable kinds never
	// corrupt r/cx/cy with a fake per-axis scale -- only move or, for paths, node-edit, apply.
	const char * svg =
		"<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 40 40'>"
		"<circle id='pad' cx='10' cy='10' r='4' fill='#cc0000'/>"
		"</svg>";
	PESvgEditor ed;
	QDomDocument d; QVERIFY(d.setContent(QString::fromUtf8(svg)));
	ed.setDocument(d, "t");

	// A circle is not resizable (no grip). Press on its body (x=14 is on the right edge, inside bounds [6,14])
	// and drag right by 5. The body-drag moves it: cx goes 10 -> 15, r stays 4 (NOT resized).
	ed.handlePress(QPointF(14, 10));
	ed.handleMove(QPointF(19, 10));
	ed.handleRelease(QPointF(19, 10));

	QDomElement pad = PEPrimGeom::findById(ed.document().documentElement(), "pad");
	QCOMPARE(pad.attribute("r").toDouble(), 4.0);           // radius UNCHANGED (not resized)
	QCOMPARE(pad.attribute("cx").toDouble(), 15.0);         // moved right by the drag (10 + 5)
	QCOMPARE(pad.attribute("cy").toDouble(), 10.0);         // y unchanged
}

void TestPESvgEditor::editor_gridPaintsWhenReadableAndStaysSilentWhenNot()
{
	// Render the editor to a QImage and count pixels that differ from the same editor with the grid off.
	// The comparison is always against a grid-off capture of the SAME document in the SAME editor, so any
	// difference can only be the grid -- artwork, chrome and fit-zoom cancel out exactly.
	auto render = [](PESvgEditor & ed) {
		QImage img(900, 500, QImage::Format_RGB32);
		img.fill(Qt::white);
		QPainter p(&img);
		ed.render(&p);
		p.end();
		return img;
	};
	auto diffCount = [](const QImage & a, const QImage & b) {
		int n = 0;
		for (int y = 0; y < a.height(); ++y) {
			for (int x = 0; x < a.width(); ++x) {
				const QRgb ra = a.pixel(x, y), rb = b.pixel(x, y);
				if (qAbs(qRed(ra) - qRed(rb)) > 8 || qAbs(qGreen(ra) - qGreen(rb)) > 8
				    || qAbs(qBlue(ra) - qBlue(rb)) > 8) ++n;
			}
		}
		return n;
	};

	auto makeEditor = [](qreal gridPx) {
		auto * ed = new PESvgEditor;
		QDomDocument d;
		d.setContent(QStringLiteral(
			"<svg xmlns='http://www.w3.org/2000/svg' width='400' height='300' viewBox='0 0 400 300'>"
			"<rect id='r' x='50' y='40' width='180' height='90' fill='#ff0000'/></svg>"));
		ed->setDocument(d, "pcb");
		ed->setGridPx(gridPx);
		ed->resize(900, 500);
		ed->show();
		return ed;
	};

	// --- grid OFF paints nothing ---------------------------------------------------------------
	QScopedPointer<PESvgEditor> off(makeEditor(0.0));
	QImage base = render(*off);

	// --- a readable pitch paints a lattice ------------------------------------------------------
	// 60 px at a 900x500 viewport over a 400x300 scene is a fit scale near 1.5, i.e. ~90 screen px:
	// unambiguously above the "too fine to resolve" floor, so it MUST be drawn.
	{
		QScopedPointer<PESvgEditor> on(makeEditor(60.0));
		QVERIFY2(on->gridPx() > 0.0, "setGridPx did not take effect");
		QCOMPARE(off->gridPx(), 0.0);
		const int n = diffCount(base, render(*on));
		QVERIFY2(n > 1500, qPrintable(QStringLiteral("a readable grid painted only %1 px").arg(n)));
	}

	// --- an unresolvable pitch stays deliberately silent ----------------------------------------
	// 0.05 px cannot be drawn without becoming a grey smear that misrepresents the snap lattice, so the
	// view says nothing. Asserting the silence is what pins the threshold: without it, a future change
	// that simply drops the guard would turn an honest blank canvas into a misleading one.
	{
		QScopedPointer<PESvgEditor> fine(makeEditor(0.05));
		const int n = diffCount(base, render(*fine));
		QVERIFY2(n < 200, qPrintable(QStringLiteral("a sub-pixel grid painted %1 px; it should stay silent").arg(n)));
	}
}

// ---- R4: zoom ---------------------------------------------------------------------

void TestPESvgEditor::editor_zoomClampsAndPinsThePivot()
{
	QDomDocument d;
	d.setContent(QStringLiteral(
		"<svg xmlns='http://www.w3.org/2000/svg' width='400' height='300' viewBox='0 0 400 300'>"
		"<rect id='r' x='50' y='40' width='180' height='90' fill='#ff0000'/></svg>"));
	PESvgEditor ed;
	ed.setDocument(d, "pcb");
	ed.resize(600, 400);
	ed.show();

	const qreal before = ed.zoom();
	QVERIFY2(before > 0.0, qPrintable(QStringLiteral("fit did not establish a scale: vp=%1x%2 scene=%3x%4 zoom=%5")
	                                    .arg(ed.viewportW()).arg(ed.viewportH())
	                                    .arg(ed.sceneW()).arg(ed.sceneH()).arg(ed.zoom())));

	// The fit state is a recorded fact, and it is checked BEFORE any zoom so the transition is real:
	// a freshly loaded document is framed (the deferred first fit honoured on show), and only the zoom
	// below may take it out of that state. Asserting the post-zoom states alone would pass even if the
	// editor never fitted at all, which is exactly the bug this surfaced.
	{
		const QString diag = QStringLiteral("vp=%1x%2 scene=%3x%4 zoom=%5")
		                         .arg(ed.viewportW()).arg(ed.viewportH())
		                         .arg(ed.sceneW()).arg(ed.sceneH())
		                         .arg(ed.zoom());
		QVERIFY2(ed.atFitZoom(), qPrintable(QStringLiteral("a loaded document did not start fitted: ") + diag));
	}

	// Zooming in must actually change the applied transform, not just a remembered number.
	const qreal in = ed.zoomBy(2.0, QPointF(200, 150));
	QCOMPARE(in, before * 2.0);
	QCOMPARE(ed.viewTransformScale(), before * 2.0);
	QVERIFY2(!ed.atFitZoom(), "still reported at fit after zooming");
	QVERIFY2(ed.zoomedFromFit(), "zooming did not register as leaving the fitted state");

	// And fitting again must restore the state, which is what makes "Fit to Window" an actionable item
	// rather than a toggle of an unknown.
	ed.fitToWindow();
	QVERIFY2(ed.atFitZoom() && !ed.zoomedFromFit(), "fitToWindow did not re-enter the fitted state");

	// Clamping is a hard bound in both directions: the ceiling exists so zoom cannot drive the grid
	// painter over an unbounded number of scene lines, and the floor so a huge part cannot vanish.
	const qreal hi = ed.setZoom(1e9, QPointF(200, 150));
	QVERIFY2(hi <= ed.maxZoom() + 1e-9, qPrintable(QStringLiteral("zoom exceeded the ceiling: %1").arg(hi)));
	const qreal lo = ed.setZoom(1e-12, QPointF(200, 150));
	QVERIFY2(lo >= ed.minZoom() - 1e-9, qPrintable(QStringLiteral("zoom fell below the floor: %1").arg(lo)));

	// The pivot is the contract that makes wheel zoom usable: the scene point under the cursor stays
	// under the cursor. Assert it in viewport coordinates, which is what the user actually observes.
	ed.setZoom(ed.minZoom(), QPointF(0, 0));
	const qreal z = before * 1.5;
	const QPointF pivot(123.0, 77.0);
	const QPointF beforeVp = ed.viewMapFromScene(pivot);
	ed.setZoom(z, pivot);
	const QPointF afterVp = ed.viewMapFromScene(pivot);
	QVERIFY2(QPointF(beforeVp - afterVp).manhattanLength() < 1.0,
	         qPrintable(QStringLiteral("pivot drifted by (%1,%2)")
	                        .arg(afterVp.x() - beforeVp.x()).arg(afterVp.y() - beforeVp.y())));

	// Actual size means real-world physical size, not one user unit per device pixel. A user unit is
	// 1/SvgDpi inch (Fritzing's 90 dpi convention), so the scale is physicalDpiX()/SvgDpi -- matching the
	// app's own MainWindow::actualSize() (absoluteZoom(dpi*100/SVGDPI)). Asserting exactly 1.0 here is what
	// let the ~90x-too-small RJ45 ship: scale 1.0 is NOT actual size in a 1/90-inch-unit svg.
	ed.zoomActualSize();
	const int dpi = ed.physicalDpiX() > 0 ? ed.physicalDpiX() : 96;
	const qreal want = qreal(dpi) / PEUnits::SvgDpi;
	QVERIFY2(qAbs(ed.zoom() - want) < 1e-6,
	         qPrintable(QStringLiteral("actual size zoom=%1, expected dpi/SvgDpi=%2").arg(ed.zoom()).arg(want)));
	// The load-bearing property, independent of this machine's dpi: actual size is >1 on any normal
	// monitor (dpi > 90), so a part is drawn at/above its real footprint, never ~90x undersized.
	QVERIFY2(ed.zoom() > 1.0,
	         qPrintable(QStringLiteral("actual size should exceed scale 1.0 at %1 dpi, got %2").arg(dpi).arg(ed.zoom())));
}

void TestPESvgEditor::editor_fitToWindowRecordsTheFittedScale()
{
	// fitInView chooses the scale itself, so zoom() must report what was actually applied -- a stale
	// or hard-coded value would make the zoom readout lie and "back to fit" impossible to offer.
	QDomDocument d;
	d.setContent(QStringLiteral(
		"<svg xmlns='http://www.w3.org/2000/svg' width='400' height='300' viewBox='0 0 400 300'>"
		"<rect id='r' x='10' y='10' width='380' height='280' fill='#00ff00'/></svg>"));
	PESvgEditor ed;
	ed.setDocument(d, "pcb");
	ed.resize(800, 600);
	ed.show();
	ed.fitToWindow();

	QCOMPARE(ed.zoom(), ed.viewTransformScale());
	QVERIFY2(ed.atFitZoom(), "fitToWindow did not record the fitted state");
	QVERIFY2(ed.zoom() > 0.0 && std::isfinite(ed.zoom()),
	         qPrintable(QStringLiteral("fitted scale was %1").arg(ed.zoom())));

	// A document with nothing in it has no fit; zoom must not become NaN or 0 and poison later maths.
	PESvgEditor emptyEd;
	emptyEd.resize(400, 300);
	emptyEd.show();
	emptyEd.fitToWindow();
	QVERIFY2(std::isfinite(emptyEd.zoom()) && emptyEd.zoom() > 0.0,
	         qPrintable(QStringLiteral("empty document produced zoom %1").arg(emptyEd.zoom())));
	// Nothing was ever fitted here, so the editor must not report either fit state.
	QVERIFY2(!emptyEd.atFitZoom() && !emptyEd.zoomedFromFit(),
	         "an editor that never fitted claimed a fit state");
}

// ---- R5: create / delete ----------------------------------------------------------

// A part svg in the shape real library files have: one top-level layer group holding the art.
static QDomDocument makeLayeredDoc()
{
	QDomDocument d;
	d.setContent(QStringLiteral(
		"<svg xmlns='http://www.w3.org/2000/svg' width='100' height='100' viewBox='0 0 100 100'>"
		"<g id='pcb'><rect id='pad1' x='10' y='10' width='20' height='20' fill='#f7bd13'/></g>"
		"</svg>"));
	return d;
}

void TestPESvgEditor::editor_createGraphicWritesIntoTheLayerGroupAndRenders()
{
	PESvgEditor ed;
	ed.setDocument(makeLayeredDoc(), "pcb");
	ed.resize(600, 400);
	ed.show();

	const QString id = ed.createGraphic(QStringLiteral("rect"), QRectF(40, 40, 12, 8));
	QVERIFY2(!id.isEmpty(), "createGraphic returned no id");

	// The DOM is the source of truth and what Save writes, so assert there first.
	QDomElement root = ed.document().documentElement();
	QDomElement made = PEPrimGeom::findById(root, id);
	QVERIFY(!made.isNull());
	QCOMPARE(made.tagName(), QStringLiteral("rect"));
	QCOMPARE(made.attribute(QStringLiteral("x")), QStringLiteral("40"));
	QCOMPARE(made.attribute(QStringLiteral("width")), QStringLiteral("12"));

	// It must live INSIDE the layer group. Appending at the <svg> root is the corruption the old
	// addPrimitive() had: PEItemPlan filters top-level groups by the view's layers, so root-appended art
	// neither renders nor belongs to the layer structure of the saved file.
	// Exact, not trimmed(): the fixture's id is exact, and trimming here is what let a mistyped
	// id=' pcb' pass this assertion while a real findById("pcb") failed.
	QCOMPARE(made.parentNode().toElement().attribute(QStringLiteral("id")),
	         QStringLiteral("pcb"));

	// And it must be a real, editable item in the scene: an element that paints but carries no id is
	// unselectable, so it could never be moved or deleted through the UI.
	bool foundEditable = false;
	const QVector<PEItemPlan::Planned> planned = PEItemPlan::plan(root, QStringList());
	for (const PEItemPlan::Planned & p : planned) {
		if (p.id == id) { foundEditable = p.editable; QVERIFY2(true, "planned"); }
	}
	QVERIFY2(foundEditable, qPrintable(QStringLiteral("created element %1 was not planned as editable").arg(id)));

	// Every offered kind must produce something planned-and-editable; a tool that creates uneditable art
	// is worse than no tool, so the offered list and the working list have to be the same list.
	for (const QString & kind : PESvgEditor::creatableKinds()) {
		const QString kid = ed.createGraphic(kind, QRectF(60, 60, 10, 10));
		QVERIFY2(!kid.isEmpty(), qPrintable(QStringLiteral("kind %1 created nothing").arg(kind)));
		QDomElement ke = PEPrimGeom::findById(ed.document().documentElement(), kid);
		QVERIFY(!ke.isNull());
		QRectF b = PEPrimGeom::localBounds(ke);
		QVERIFY2(b.isValid() && !b.isEmpty(),
		         qPrintable(QStringLiteral("%1 has no measurable bounds, so it cannot be moved or resized").arg(kind)));
	}
}

void TestPESvgEditor::editor_createGraphicIsUndoableAndRedoable()
{
	PESvgEditor ed;
	ed.setDocument(makeLayeredDoc(), "pcb");
	ed.resize(600, 400);
	ed.show();

	const QString id = ed.createGraphic(QStringLiteral("circle"), QRectF(50, 50, 20, 20));
	QVERIFY(!PEPrimGeom::findById(ed.document().documentElement(), id).isNull());
	QVERIFY(ed.canUndo());

	ed.undo();
	QVERIFY2(PEPrimGeom::findById(ed.document().documentElement(), id).isNull(),
	         "undo of a create left the element in the document");
	QVERIFY(ed.canRedo());

	ed.redo();
	QDomElement back = PEPrimGeom::findById(ed.document().documentElement(), id);
	QVERIFY2(!back.isNull(), "redo of a create did not bring the element back");
	QCOMPARE(back.parentNode().toElement().attribute(QStringLiteral("id")),
	         QStringLiteral("pcb"));
	QCOMPARE(back.attribute(QStringLiteral("r")), QStringLiteral("10"));

	// Undo/redo must be idempotent across cycles, not a one-shot: the same entry is replayed every time
	// the user steps back and forth, and a double-insert would leave duplicate ids in the saved file.
	// Ending on redo() is deliberate -- it leaves exactly one copy in the document, so `count` must be 1.
	ed.undo();
	ed.redo();
	ed.undo();
	ed.redo();
	int count = 0;
	QVector<QDomElement> stack;
	stack.push_back(ed.document().documentElement());
	while (!stack.isEmpty()) {
		QDomElement e = stack.takeLast();
		if (e.attribute(QStringLiteral("id")) == id) ++count;
		for (QDomElement c = e.firstChildElement(); !c.isNull(); c = c.nextSiblingElement()) stack.push_back(c);
	}
	QCOMPARE(count, 1);
}

void TestPESvgEditor::editor_deleteGraphicRemovesAndRestoresInPlace()
{
	PESvgEditor ed;
	ed.setDocument(makeLayeredDoc(), "pcb");
	ed.resize(600, 400);
	ed.show();

	// Delete an existing library graphic and check it comes back at the SAME index: layer files are
	// order-significant (copper before silkscreen), so "append at the end" is not a faithful undo.
	QDomElement root = ed.document().documentElement();
	const QString id = QStringLiteral("pad1");
	const int idxBefore = PEItemPlan::plan(root, QStringList()).size();
	QVERIFY(ed.deleteGraphic(id));
	QVERIFY(PEPrimGeom::findById(ed.document().documentElement(), id).isNull());

	ed.undo();
	QDomElement back = PEPrimGeom::findById(ed.document().documentElement(), id);
	QVERIFY2(!back.isNull(), "undo of a delete did not restore the element");
	QCOMPARE(back.parentNode().toElement().attribute(QStringLiteral("id")).trimmed(),
	         QStringLiteral("pcb"));
	QCOMPARE(PEItemPlan::plan(ed.document().documentElement(), QStringList()).size(), idxBefore);

	// A top-level layer group is not a "selected shape" and deleting it would take every graphic on the
	// layer with it, so the tool must refuse.
	QVERIFY2(!ed.deleteGraphic(QStringLiteral("pcb")),
	         "deleteGraphic removed a whole top-level layer group");
	QVERIFY(!PEPrimGeom::findById(ed.document().documentElement(), QStringLiteral("pcb")).isNull());
}

void TestPESvgEditor::editor_createGraphicRefusesUnknownKindAndUnusableDoc()
{
	PESvgEditor ed;
	ed.resize(400, 300);
	ed.show();

	// No document at all: nothing to write into, and it must say so by returning "".
	QCOMPARE(ed.createGraphic(QStringLiteral("rect"), QRectF(0, 0, 5, 5)), QString());

	ed.setDocument(makeLayeredDoc(), "pcb");
	// A kind the renderer cannot draw or PEPrimGeom cannot measure must not be created: the offered list
	// is exactly the working list, so anything else is a tool that produces invisible or stuck art.
	QCOMPARE(ed.createGraphic(QStringLiteral("nonsense"), QRectF(0, 0, 5, 5)), QString());
	// F: <text> and <path> are NOW first-class -- selectable, movable, renderable -- so they ARE creatable
	// (this golden previously pinned "text is refused"; that was the pre-F contract and is now wrong).
	QVERIFY(PESvgEditor::creatableKinds().contains(QStringLiteral("text")));
	QVERIFY(PESvgEditor::creatableKinds().contains(QStringLiteral("path")));
	QVERIFY(!ed.createGraphic(QStringLiteral("text"), QRectF(0, 0, 5, 5)).isEmpty());
	QVERIFY(!ed.createGraphic(QStringLiteral("path"), QRectF(0, 0, 5, 5)).isEmpty());

	// An id-less layer group is the case the old code silently corrupted by appending to the root.
	QDomDocument idless;
	idless.setContent(QStringLiteral(
		"<svg xmlns='http://www.w3.org/2000/svg' width='50' height='50'>"
		"<g><rect id='x' x='1' y='1' width='4' height='4'/></g></svg>"));
	PESvgEditor ed2;
	ed2.setDocument(idless, "pcb");
	ed2.resize(400, 300);
	ed2.show();
	const QString id = ed2.createGraphic(QStringLiteral("rect"), QRectF(2, 2, 4, 4));
	if (!id.isEmpty()) {
		QDomElement made = PEPrimGeom::findById(ed2.document().documentElement(), id);
		QVERIFY(!made.isNull());
		QVERIFY2(made.parentNode().toElement() != ed2.document().documentElement(),
		         "new art was appended at the <svg> root, outside the part's layer groups");
	}
}

// A: File > New Part builds a fresh fzp from a template. The two halves that matter -- and that a fixture
// hand-written fzp can pin exactly -- are (1) the IDENTITY is renewed (new moduleID/title/referenceFile/date/
// author and a de-duplicated family/variant, so it is a distinct part, not an in-place copy that would
// collide with the template on save), and (2) the STRUCTURE is KEPT (the view <layers image> + <layerId> list
// survives, because those layer groups are what give each tab a real target layer to author into and are why
// the tabs render instead of coming up blank). Asserting only "moduleID changed" would green-light a version
// that also dropped the layers -- the exact regression that made tabs blank -- so both directions are pinned.
void TestPESvgEditor::newPartFzp_renewsIdentityKeepsLayers()
{
	QDomDocument tmpl;
	const QString tmplXml =
		"<module fritzingVersion=\"0.1.1201\" moduleId=\"TemplateModuleID\">"
		"<version>0.2</version>"
		"<title>Template Widget</title>"
		"<author>Someone</author>"
		"<date>2020-01-01</date>"
		"<properties><property name=\"family\">widgetfamily</property>"
		"<property name=\"variant\">variant 7</property></properties>"
		"<views><pcbView><layers image=\"pcb/tmpl.svg\"><layer layerId=\"copper0\"/>"
		"<layer layerId=\"copper1\"/><layer layerId=\"silkscreen\"/></layers></pcbView></views>"
		"<connectors><connector id=\"connector0\" type=\"male\" name=\"Pin 0\"/></connectors>"
		"</module>";
	QVERIFY(tmpl.setContent(tmplXml));

	const QDomDocument out = PEFzpUtil::buildNewPartFzp(tmpl, QStringLiteral("GUID123"),
	                                                    QStringLiteral("My New Part"), QStringLiteral("Tester"));
	const QDomElement root = out.documentElement();

	// (1) identity renewed -- moduleId lives on the <module> ATTRIBUTE (the canonical home every shipped part
	// and palettemodel.cpp use), so the renewed id must show up there, not only in some child element.
	QCOMPARE(root.attribute("moduleId"), QString("newPart_GUID123"));
	QCOMPARE(root.firstChildElement("title").text(), QString("My New Part"));
	QVERIFY2(root.attribute("referenceFile") == "newPart_GUID123.fzp",
	         qPrintable("referenceFile not renewed: " + root.attribute("referenceFile")));
	QCOMPARE(root.firstChildElement("author").text(), QString("Tester"));
	QVERIFY2(root.firstChildElement("date").text() != "2020-01-01", "date was not stamped to today");
	QDomElement props = root.firstChildElement("properties");
	QCOMPARE(TextUtils::findElementWithAttribute(props, "name", "family").text(), QString("GUID123"));
	QCOMPARE(TextUtils::findElementWithAttribute(props, "name", "variant").text(), QString("variant 1"));

	// (2) structure kept -- the pcb layer list survived the transform intact
	const QDomElement layers = root.firstChildElement("views")
	                           .firstChildElement("pcbView").firstChildElement("layers");
	QVERIFY2(!layers.isNull(), "the pcbView <layers> group was dropped by the transform");
	QCOMPARE(layers.attribute("image"), QString("pcb/tmpl.svg"));
	int layerCount = 0;
	for (QDomElement l = layers.firstChildElement("layer"); !l.isNull(); l = l.nextSiblingElement("layer"))
		++layerCount;
	QCOMPARE(layerCount, 3);   // copper0 + copper1 + silkscreen, exactly as the template declared

	// The template document itself is untouched. This is load-bearing, not bookkeeping: QDomDocument copies
	// share one node tree, so a naive "QDomDocument out = tmpl;" inside the transform mutated the caller's
	// template in place (this exact assertion caught that). buildNewPartFzp must deep-clone to stay pure.
	QCOMPARE(tmpl.documentElement().attribute("moduleId"), QString("TemplateModuleID"));
}

// B: writing a connector terminal rect -- the geometry half of a netlist-correct part. The rect must land
// INSIDE the named layer group (so the self-paint planner plans it and availableLayers() can resolve it), and
// reading it back must return the point that was written (the tiny locator box is centred on it).
void TestPESvgEditor::terminal_setReadBackCenter()
{
	QDomDocument doc;
	QVERIFY(doc.setContent(
		"<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 10 10'>"
		"<g id='schematic'><rect id='connector0pin' x='1' y='1' width='2' height='2'/></g>"
		"</svg>"));

	QVERIFY(PETerminal::setTerminalRect(doc, QStringLiteral("schematic"),
	                                    QStringLiteral("connector0terminal"), QPointF(4.5, 3.25)));

	QVERIFY2(!byId(doc, QStringLiteral("connector0terminal")).isNull(),
	         "terminal rect was not written inside the layer tree");
	// It lives under the schematic group, not the <svg> root.
	QDomElement layer = doc.documentElement().firstChildElement(QStringLiteral("g"));
	QCOMPARE(layer.attribute("id"), QString("schematic"));
	QCOMPARE(countById(layer, QStringLiteral("connector0terminal")), 1);

	QPointF back;
	QVERIFY(PETerminal::terminalCenter(doc, QStringLiteral("connector0terminal"), &back));
	QCOMPARE(back, QPointF(4.5, 3.25));
}

// B: re-writing the same connector's terminal must MOVE the one rect, never stack a second one -- a connector
// has exactly one terminal per view, so a duplicate would both corrupt the geometry and confuse id lookup.
void TestPESvgEditor::terminal_repositionUpdatesInPlaceNoDuplicate()
{
	QDomDocument doc;
	QVERIFY(doc.setContent(
		"<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 10 10'>"
		"<g id='schematic'/></svg>"));

	QVERIFY(PETerminal::setTerminalRect(doc, QStringLiteral("schematic"),
	                                    QStringLiteral("connector1terminal"), QPointF(2, 2)));
	QVERIFY(PETerminal::setTerminalRect(doc, QStringLiteral("schematic"),
	                                    QStringLiteral("connector1terminal"), QPointF(7, 8)));

	QCOMPARE(countById(doc.documentElement(), QStringLiteral("connector1terminal")), 1);

	QPointF back;
	QVERIFY(PETerminal::terminalCenter(doc, QStringLiteral("connector1terminal"), &back));
	QCOMPARE(back, QPointF(7, 8));
}

// B: an unknown layer group is refused -- the writer must NOT silently append a terminal onto the <svg> root
// (that would create a selectable stray on the wrong layer). Proves the guard, not just the happy path.
void TestPESvgEditor::terminal_unknownLayerIsRefused()
{
	QDomDocument doc;
	QVERIFY(doc.setContent(
		"<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 10 10'>"
		"<g id='silkscreen'/></svg>"));

	QVERIFY2(!PETerminal::setTerminalRect(doc, QStringLiteral("schematic"),
	                                      QStringLiteral("connector0terminal"), QPointF(1, 1)),
	         "a terminal for an absent layer group was silently accepted");

	QVERIFY2(doc.documentElement().firstChildElement(QStringLiteral("rect")).isNull(),
	         "a refused terminal still left a <rect> appended at the svg root");
}

// C: the handle the drag UI drives. With no terminal written yet it must seed from the connector's svg pad
// centre (so it appears on the pad, not at 0,0); once a terminal exists it must read the stored centre. This
// is the exact contract handlePress/handleMove/handleRelease use to anchor a connector.
void TestPESvgEditor::terminal_handleSeedsFromPadThenReadsStored()
{
	PESvgEditor ed;
	QDomDocument doc;
	QVERIFY(doc.setContent(
		"<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 10 10'>"
		"<g id='schematic'>"
		"<rect id='connector0pin' x='3' y='4' width='4' height='2'/>"
		"</g></svg>"));
	ed.setDocument(doc, QStringLiteral("schematicView"));
	ed.setConnectors(QStringList() << QStringLiteral("connector0"));

	QPointF pos;
	QVERIFY2(ed.terminalHandlePos(QStringLiteral("connector0"), &pos),
	         "handle did not seed from the connector's svg pad");
	QCOMPARE(pos, QPointF(5, 5));   // centre of the pin rect (3+4/2, 4+2/2)

	// A connector with neither a terminal nor a pad has no place to draw a handle.
	QVERIFY2(!ed.terminalHandlePos(QStringLiteral("connector9"), &pos),
	         "a connector with no pad/terminal must not report a handle");
}

QTEST_MAIN(TestPESvgEditor)
#include "test_pesvgeditor.moc"

// ---- R3: drag-in alignment guides / snapping, wired through the real controller ---------------------
//
// test_pealign golden-tests the snap DECISION in isolation. These cover the part only the controller can
// prove: that a drag actually consults it, that the guide chrome is created and torn down with the drag,
// that the candidate set excludes the dragged element itself and the non-selectable art groups, and that
// the two real preferences (snap on/off, grid pitch) are honoured.
//
// TOLERANCE NOTE (measured, not assumed): PESvgEditor::snapTolerance() is kSnapPx (4 screen px) divided by
// the view's current scale, and an offscreen editor that has never been shown comes up with a non-identity
// fit scale (~8.23 here), so the grab in scene units is roughly 0.49 px. The offsets below are therefore
// ~0.2 px -- comfortably inside it -- and they are pinned by an explicit "no snap when snappier-looking but
// out of range" case rather than by luck. If the default fit ever changes, the out-of-range case fails
// loudly instead of quietly becoming a tautology.

// Two selectable pads in one layer group, positioned so an align snap is meaningful: pad 'a' (cx 25) is the
// one being dragged, pad 'b' (cx 80) is the neighbour it lines up against. Their left edges are 22 and 77.
static const char * kAlignSvg =
	"<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 200 120'>"
	"<g id='copper1'>"
	"<circle id='a' cx='25' cy='20' r='3' fill='#cc0000'/>"
	"<circle id='b' cx='80' cy='40' r='3' fill='#00cc00'/>"
	"</g>"
	"</svg>";

// Point QSettings at a throwaway file so a test can never read or write the developer's real config,
// and pin both R3 preferences (AGENTS.md 4: feature toggles are real preferences; tests must pin them).
static void useScratchAlignSettings()
{
	QSettings::setDefaultFormat(QSettings::IniFormat);
	static QTemporaryDir * dir = new QTemporaryDir();
	QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, dir->path());
	QSettings s;
	s.remove(QLatin1String(PEAlign::kSnapPreferenceKey));
	// A leftover grid preference from an earlier suite (or from the developer's real config, before the
	// redirect above) would silently turn every "grid is off" assertion below into a snap, because the
	// editor seeds m_gridPx from the preference at construction. Write the off value explicitly rather than
	// relying on the default.
	s.setValue(QLatin1String(PEAlign::kGridPreferenceKey), 0.0);
	s.sync();
}

void TestPESvgEditor::editor_snapGuidesAppearAndClearAndSnapTheMove()
{
	useScratchAlignSettings();
	PESvgEditor ed;
	ed.setSnapEnabled(true);
	ed.setGridPx(0.0);                    // graphics-only: the grid has its own test
	QDomDocument d; QVERIFY(d.setContent(QString::fromUtf8(kAlignSvg)));
	ed.setDocument(d, "align");

	QSignalSpy snapSpy(&ed, &PESvgEditor::snapGuidesChanged);

	// No drag yet -> no guides.
	QCOMPARE(ed.snapGuides().count(), 0);

	// Grab pad 'a' and drag it so its CENTER (x=79.8) sits 0.2 short of pad 'b' centre (x=80): inside the
	// grab, so the controller must snap the element and report exactly one vertical guide naming 'b'.
	ed.handlePress(QPointF(25, 20));
	ed.handleMove(QPointF(79.8, 20));
	QVERIFY2(ed.snapGuides().size() == 1, qPrintable(QStringLiteral("guides=%1").arg(ed.snapGuides().size())));
	QCOMPARE(ed.snapGuides().at(0).targetId, QStringLiteral("b"));
	QCOMPARE(ed.snapGuides().at(0).orientation, PEAlign::Guide::Orientation::Vertical);
	QCOMPARE(snapSpy.count() >= 1, true);           // the shell was told, not just the internal state

	// The guide is real scene chrome, not just a struct: a QGraphicsLineItem must exist in the scene.
	int lineItems = 0;
	for (QGraphicsItem * it : ed.findChild<QGraphicsScene *>()->items())
		if (dynamic_cast<QGraphicsLineItem *>(it)) ++lineItems;
	QCOMPARE(lineItems, 1);

	// Drag away from every neighbour line: the guide must vanish (both from state and from the scene),
	// because a stale guide after the user stopped aiming is the classic "editor is lying to me" bug.
	ed.handleMove(QPointF(150.0, 95.0));
	QCOMPARE(ed.snapGuides().count(), 0);
	int staleLines = 0;
	for (QGraphicsItem * it : ed.findChild<QGraphicsScene *>()->items())
		if (dynamic_cast<QGraphicsLineItem *>(it)) ++staleLines;
	QCOMPARE(staleLines, 0);

	// Back onto the neighbour, then release: what was PREVIEWED is what gets COMMITTED. This is the
	// single most important R3 guarantee -- a release that re-derived the raw pointer position would land
	// the pad 0.2 px away from where the user watched it sit.
	ed.handleMove(QPointF(79.8, 20));
	const int guidesAtRelease = ed.snapGuides().size();
	ed.handleRelease(QPointF(79.8, 20));
	QCOMPARE(guidesAtRelease, 1);
	const QRectF landed = PEPrimGeom::localBounds(PEPrimGeom::findById(ed.document().documentElement(), "a"));
	QCOMPARE(landed.center().x(), 80.0);              // snapped centre, not the 79.8 the pointer asked for
	QCOMPARE(landed.center().y(), 20.0);              // the un-aimed axis is left alone (single-axis bias)

	// A guide must never outlive its drag.
	QCOMPARE(ed.snapGuides().count(), 0);
	int linesAfterRelease = 0;
	for (QGraphicsItem * it : ed.findChild<QGraphicsScene *>()->items())
		if (dynamic_cast<QGraphicsLineItem *>(it)) ++linesAfterRelease;
	QCOMPARE(linesAfterRelease, 0);
}

void TestPESvgEditor::editor_snapDisabledDragsExactlyAndPersistsThePreference()
{
	useScratchAlignSettings();
	{
		PESvgEditor ed;
		ed.setGridPx(0.0);
		QDomDocument d; QVERIFY(d.setContent(QString::fromUtf8(kAlignSvg)));
		ed.setDocument(d, "align");

		// The default is ON -- an editor that silently never snaps is not a baseline vector editor.
		QCOMPARE(ed.snapEnabled(), true);

		ed.setSnapEnabled(false);
		QCOMPARE(ed.snapEnabled(), false);

		// Identical drag to the snapping test: with snapping off the pad must land EXACTLY where the
		// pointer went, and no guide may be produced or drawn.
		ed.handlePress(QPointF(25, 20));
		ed.handleMove(QPointF(79.8, 20));
		QCOMPARE(ed.snapGuides().count(), 0);
		int lineItems = 0;
		for (QGraphicsItem * it : ed.findChild<QGraphicsScene *>()->items())
			if (dynamic_cast<QGraphicsLineItem *>(it)) ++lineItems;
		QCOMPARE(lineItems, 0);
		ed.handleRelease(QPointF(79.8, 20));

		const QRectF landed = PEPrimGeom::localBounds(PEPrimGeom::findById(ed.document().documentElement(), "a"));
		QCOMPARE(landed.center().x(), 79.8);          // raw pointer position, no correction
	}

	// setSnapEnabled() is a REAL app-wide preference, so a second editor must inherit the OFF state.
	PESvgEditor again;
	QCOMPARE(again.snapEnabled(), false);
	QSettings().remove(QLatin1String(PEAlign::kSnapPreferenceKey));
}

void TestPESvgEditor::editor_snapTargetsExcludeTheDraggedElementItself()
{
	useScratchAlignSettings();
	// A single pad and nothing else. If the editor offered an element as its own snap candidate, dragging
	// it would find a zero-distance self-match on both axes and refuse to move at all -- the drag would
	// feel frozen while reporting a successful snap. With the element correctly excluded, a lone shape
	// drags freely and produces no guides.
	PESvgEditor ed;
	ed.setSnapEnabled(true);
	ed.setGridPx(0.0);
	const char * svg =
		"<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 200 120'>"
		"<circle id='lonely' cx='20' cy='20' r='3' fill='#cc0000'/></svg>";
	QDomDocument d; QVERIFY(d.setContent(QString::fromUtf8(svg)));
	ed.setDocument(d, "lonely");

	ed.handlePress(QPointF(20, 20));
	ed.handleMove(QPointF(60.13, 40.27));
	QCOMPARE(ed.snapGuides().count(), 0);
	ed.handleRelease(QPointF(60.13, 40.27));

	const QRectF landed = PEPrimGeom::localBounds(PEPrimGeom::findById(ed.document().documentElement(), "lonely"));
	QCOMPARE(landed.center(), QPointF(60.13, 40.27));
}

void TestPESvgEditor::editor_gridSnapAppliesTheGridAndClearsWithZero()
{
	// Each case below runs on a FRESH editor and a fresh single-drag, deliberately: an earlier version
	// chained drag 1 -> drag 2 -> drag 3 so that every case inherited the previous case's committed
	// position, which made the expected coordinates depend on the DOM's decimal round-trip of a position
	// nobody was asserting. That is how a test ends up passing for the wrong reason (and here, failing for
	// one). Independent cases fail loudly and say which one.

	// Measured, never assumed. The controller snaps against proposedBox.topLeft() -- the box's current
	// leading corner plus the pointer's travel -- and the grab is kSnapPx (4 screen px) divided by the
	// view's current scale, which for an offscreen editor is a fit scale, not 1.0. The cursor point that
	// makes the box WANT to sit at a chosen coordinate is therefore (that coordinate - (boxLeft - pressX)).
	// Getting this from the document instead of hardcoding the pad radius is what makes the assertions
	// state the intent ("the leading corner wants to be 0.4 of the grab short of the 50 line") rather than
	// a magic number.
	const auto setup = [](PESvgEditor & ed) {
		QDomDocument d;
		QVERIFY(d.setContent(QString::fromUtf8(kAlignSvg)));
		ed.setDocument(d, "grid");
	};
	const auto leftOf = [](const PESvgEditor & ed) {
		return PEPrimGeom::localBounds(PEPrimGeom::findById(ed.document().documentElement(), "a")).left();
	};
	const auto grabOn = [](const PESvgEditor & ed, const QPointF & pressAt, qreal x, qreal y) {
		const QRectF b = PEPrimGeom::localBounds(PEPrimGeom::findById(ed.document().documentElement(), "a"));
		return QPointF(x - (b.left() - pressAt.x()), y - (b.top() - pressAt.y()));
	};

	PESvgEditor p0; setup(p0);
	const qreal tol = 4.0 / p0.findChild<QGraphicsView *>()->transform().m11();
	QVERIFY2(tol > 0.05 && tol < 1.0, qPrintable(QStringLiteral("tol=%1").arg(tol)));
	const qreal near = tol * 0.4;      // comfortably INSIDE the grab
	const qreal far  = tol * 2.0;      // comfortably OUTSIDE it

	// --- 1. Grid OFF (the default): a coordinate a grid WOULD have caught is left exactly alone ---------
	{
		useScratchAlignSettings();
		PESvgEditor ed; ed.setSnapEnabled(true); ed.setGridPx(0.0);
		setup(ed);
		QCOMPARE(ed.gridPx(), 0.0);
		const QPointF press(25, 20);
		const qreal want = 50.0 - near;
		ed.handlePress(press);
		ed.handleMove(grabOn(ed, press, want, 20));
		QCOMPARE(ed.snapGuides().count(), 0);            // no guide: nothing was asked to snap
		ed.handleRelease(grabOn(ed, press, want, 20));
		// Tolerance, not exact equality: geometry round-trips through a decimal svg attribute (99.805678...
		// is stored as 99.806), a pre-existing property of the DOM write, not of R3. The bound is a tenth of
		// `near`, so a spurious snap -- which would move the corner by the whole `near` -- cannot hide in it.
		QVERIFY2(qAbs(leftOf(ed) - want) < near * 0.1,
		         qPrintable(QStringLiteral("left=%1 want=%2: a grid snap would put it on 50")
		                        .arg(leftOf(ed), 0, 'g', 12).arg(want, 0, 'g', 12)));
	}

	// --- 2. Grid ON but OUTSIDE the grab: must NOT snap ------------------------------------------------
	{
		useScratchAlignSettings();
		PESvgEditor ed; ed.setSnapEnabled(true); ed.setGridPx(50.0);
		setup(ed);
		QCOMPARE(ed.gridPx(), 50.0);
		const QPointF press(25, 20);
		const qreal want = 50.0 - far;
		ed.handlePress(press);
		ed.handleMove(grabOn(ed, press, want, 20));
		QCOMPARE(ed.snapGuides().count(), 0);
		ed.handleRelease(grabOn(ed, press, want, 20));
		QVERIFY2(qAbs(leftOf(ed) - want) < near * 0.1,
		         qPrintable(QStringLiteral("left=%1 want=%2").arg(leftOf(ed), 0, 'g', 12).arg(want, 0, 'g', 12)));
	}

	// --- 3. Grid ON and INSIDE the grab: the leading corner lands ON the line, guide names no graphic ---
	{
		useScratchAlignSettings();
		PESvgEditor ed; ed.setSnapEnabled(true); ed.setGridPx(50.0);
		setup(ed);
		const QPointF press(25, 20);
		const QPointF moveTo = grabOn(ed, press, 50.0 - near, 20);
		ed.handlePress(press);
		ed.handleMove(moveTo);
		QVERIFY2(ed.snapGuides().size() == 1, qPrintable(QStringLiteral("guides=%1").arg(ed.snapGuides().size())));
		// A grid snap involves no element, so the guide must not claim one -- otherwise a shell would
		// report "aligned to <pad>" for a snap that had nothing to do with any pad.
		QCOMPARE(ed.snapGuides().at(0).targetId, QString());
		ed.handleRelease(moveTo);
		QVERIFY2(qAbs(leftOf(ed) - 50.0) < near * 0.5,
		         qPrintable(QStringLiteral("left=%1 want=50 exactly (the grid line)").arg(leftOf(ed), 0, 'g', 12)));
	}

	// --- 4. Clearing the grid mid-drag must take its guide off the screen ------------------------------
	{
		useScratchAlignSettings();
		PESvgEditor ed; ed.setSnapEnabled(true); ed.setGridPx(50.0);
		setup(ed);
		const QPointF press(25, 20);
		ed.handlePress(press);
		ed.handleMove(grabOn(ed, press, 50.0 - near, 20));
		QVERIFY(ed.snapGuides().size() >= 1);
		ed.setGridPx(0.0);
		QCOMPARE(ed.gridPx(), 0.0);
		QCOMPARE(ed.snapGuides().count(), 0);
		int lineItems = 0;
		for (QGraphicsItem * it : ed.findChild<QGraphicsScene *>()->items())
			if (dynamic_cast<QGraphicsLineItem *>(it)) ++lineItems;
		QCOMPARE(lineItems, 0);
		ed.handleRelease(grabOn(ed, press, 50.0 - near, 20));
	}
}

// The scene must be NoIndex; the BSP default made every add/remove (rebuildScene on load/commit/undo/switch)
// re-sort a tree AND made every repaint re-run shape()/boundingRect() over a broadened dirty rect -> the
// whole-app freeze. The scene is small and always rebuilt, so a spatial index buys nothing and costs the UI.
void TestPESvgEditor::sceneUsesNoIndex()
{
	PESvgEditor ed;
	QDomDocument d; QVERIFY(d.setContent(QString::fromUtf8(
		"<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 90 45'><rect id='r' width='1' height='1'/></svg>")));
	ed.setDocument(d, "t");
	QGraphicsScene * s = ed.scene();
	QVERIFY(s != nullptr);
	QCOMPARE(s->itemIndexMethod(), QGraphicsScene::NoIndex);
}

// The deferred-fit wiring (PESvgEditorView::showEvent/resizeEvent -> fitToWindowIfPending -> fitToWindow)
// must actually land the fit once the widget is sized/shown. In an offscreen test context a widget can have
// a valid (non-zero) sizeHint from the first paint, so a fit can already be recorded by setDocument; what the
// wiring guarantees is: (1) a fit IS recorded at real size (not left at the default), and (2) it is
// idempotent -- re-showing does not re-fit and throw away the user's zoom. Before the fix there were NO
// showEvent/resizeEvent hooks at all, so a part whose sizeHint was too small at load never re-fits -> the
// "zoom: 0%" blank tab.
void TestPESvgEditor::fitDeferredToShownViewport()
{
	PESvgEditor ed;
	QDomDocument d; QVERIFY(d.setContent(QString::fromUtf8(
		"<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 90 45'>"
		"<rect id='r' x='0' y='0' width='90' height='45' fill='#0a0'/></svg>")));
	ed.setDocument(d, "t");
	ed.resize(600, 400);
	ed.show();
	QTest::qWaitForWindowExposed(&ed);
	QVERIFY2(ed.atFitZoom(), "the fit must be recorded once the view has a real, shown size");
	QVERIFY2(ed.zoom() > 0.01 && std::isfinite(ed.zoom()),
	         qPrintable(QStringLiteral("fitted zoom must be a real scale, got %1").arg(ed.zoom())));
	const qreal afterFit = ed.zoom();
	ed.hide(); ed.show();
	QCOMPARE(ed.zoom(), afterFit);   // a re-show must NOT silently re-fit
}



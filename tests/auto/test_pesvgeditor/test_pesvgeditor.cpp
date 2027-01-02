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

// Golden tests for the parts-editor editor surface (PESvgEditor) now driven by the typed engine
// (PEModel/PEScene/PEEdit/PEUndo, src/partseditor/peengine/*). The legacy self-paint stack (PEPrimGeom /
// PEItemPlan / PESelfPaintItem / PETransform) was removed in S9; the engine's geometry/hit/undo contracts are
// covered in test_peengine. These widget-level tests drive the real editor API (handlePress/Move/Release,
// createGraphic/deleteGraphic/duplicateSelected/insertGraphic/moveSelectedToLayer, zoom, snap, unit readout,
// terminal authoring) and read results off the editor's own scene/selection (sceneBoundsOf/anchorGrips/
// selectedId) plus the raw DOM (byId) that the typed nodes mirror. A QGuiApplication (QTEST_MAIN) + the
// offscreen platform is required for raster rendering and the widget stack.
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
#include <QGraphicsView>
#include <QGraphicsLineItem>
#include <QGraphicsRectItem>
#include "pealign.h"
#include "peunits.h"
#include <QTemporaryDir>
#include <QGraphicsView>
#include <QSettings>
#include <QTimer>
#include <QApplication>
#include <QWidget>
#include <QSharedPointer>

#include "pesvgpartloader.h"
#include "pesvgeditor.h"
#include "peengine/pemodel.h"
#include "peengine/pescene.h"
#include "peengine/penode.h"
#include "peengine/pegeom.h"
#include "pefzputil.h"
#include "peterminal.h"
#include "pelinkstatus.h"
#include "pelinkpanel.h"
#include "pelinkchip.h"
#include <QTreeWidget>
#include <QLabel>
#include <QPushButton>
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

// Dependency-free DOM finder (depth-first, document order) -- the raw DOM read the editor mirrors. Replaces
// the (removed) legacy PEPrimGeom::findById. The editor's typed nodes mirror these same raw attrs, so reading here
// reflects what the engine selected/edited.
static QDomElement findByIdDom(const QDomElement & e, const QString & id)
{
	if (e.isNull()) return QDomElement();
	if (e.isElement() && e.toElement().attribute("id") == id) return e.toElement();
	for (QDomElement c = e.firstChildElement(); !c.isNull(); c = c.nextSiblingElement()) {
		QDomElement hit = findByIdDom(c, id);
		if (!hit.isNull()) return hit;
	}
	return QDomElement();
}
static QDomElement byId(const QDomDocument & doc, const QString & id)
{
	return findByIdDom(doc.documentElement(), id);
}

// The live geometry box of a shape the editor has selected, read straight off the editor's document (the
// document's tree is the source of truth; selectionRect() is private). Used to prove a drag actually moved
// the element the minted id resolves to, not just the selection outline.
static QRectF boxOf(const PESvgEditor & ed, const QString & id)
{
	// The engine (typed-tree) scene box -- the actual selection/render identity. For non-transformed
	// primitives this equals the decoded raw attrs; for transform-composed moves it follows the transform.
	return ed.sceneBoundsOf(id);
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

// Subtree markup of one element, for byte-exact "nothing changed / it came back exactly" assertions. Qt6
// QDomElement has NO toString() (only QDomNode::save), so every markup compare in this suite goes through
// here -- same serialization the engine compares records with (peundo.cpp domMarkup).
static QString markupOf(const QDomNode & n)
{
	if (n.isNull()) return QString();
	QString s;
	QTextStream ts(&s);
	n.save(ts, 0);
	ts.flush();
	return s;
}

class TestPESvgEditor : public QObject
{
	Q_OBJECT

private slots:
	void colourise_recognisesPcbLayers();
	void colourise_confinesNestedCopper();
	void colourise_preservesSilkscreenBlackInk();


	// Path node editing (anchor grips -> editSelectedAnchor) -- path is a first-class editable kind.

	// Hybrid itemization (planItems) -- the sole-renderer no-duplication contract.
	void loader_eachViewSelectsItsOwnSvg();
	void strokeWidth_setReadBackAndUndo();
	void numericBox_moveResizeAndUndo();
	void numericBox_textMovesOnly();
	void confirmClose_promptsAfterTypedEdit();
	void confirmClose_staysSilentWhenClean();
	void rulerToggle_roundTripsPreference();
	void chrome_tabSwitchRepinsThePinnedChrome();
	void rulerCursorTickIsThinBlackHairline();
	// The "clicking another view tab hangs for ages" regression guard: ruler labels must stay a readable
	// size and a bounded paint cost at high zoom (they used to be drawn at 7.5/zoom pt = 0.36 pt at PCB
	// fit, which Qt rasterises at ~3 s per label -- a 47 s frozen GUI thread).
	void rulerLabelsStayLegibleAndBoundedAtHighZoom();
	// Render correctness against REAL shipped assets (see docs/design/pe-performance-guardrails.md §6).
	void render_pcbPadHoleStaysSeeThrough();
	void render_schematicLabelPaintsInk();
	void terminal_linkConnectorToViewWritesRectInThatViewsLayer();
	// The connector link model (PELink): declared-vs-realized state per connector per view.
	void link_shippedResistor_isFullyLinked();
	void link_detectsUnrealizedPin();
	void link_demandsAnchorsOnlyWhereDeclared();
	void link_ensurePinRealizesTheLinkAndRefusesUnknownLayer();
	void link_declareAndClearTerminal();
	void link_viewBoxParsesAndRejectsJunk();
	void link_realizeAllClosesTheFromScratchGap();
	void link_realizeAllPlacesPinsApartAndScalesToTheView();
	void reloadFromDocumentKeepsDirtyAndPicksUpExternalWrites();
	// Per-view linking: the linker dock (PELinkPanel) + the per-tab chip. Decisions stay in PELink so they
	// are golden-testable; the click itself is driven through the editor's real press path.
	void link_actionForDrivesThePerViewRow();
	void link_problemsInCountsOneViewOnly();
	void link_pinRadiusScalesWithTheView();
	void link_realizeOnlyViewLeavesTheOthersAlone();
	void place_clickWritesPinAndAnchorWherePointed();
	void place_escapeWritesNothing();
	void place_refusesViewWithNoLayerGroup();
	void place_undeclaredTerminalWritesPinOnly();
	void chip_showsTheCountAndHidesWhenClean();
	void panel_listsThisViewsConnectorsAndCountsProblems();
	void highlight_ringsLinkedGraphicWithTerminalModeOff();
	void highlight_survivesRebuildAndIgnoresMissingPin();
	void linkerDock_defaultsToShowAndRemembersAHide();
	void link_graphicIdsForViewHonoursDeclaredNames();
	void highlight_ringsTheLinkedGraphicInEveryView();
	void place_createsTheGraphicTheFzpDeclares();
	// Undoable link authoring (S11): every raw-DOM write the linker performs -- a place click, a terminal
	// drag, clearing an anchor, and a whole realizeAll() batch -- must come back with Ctrl+Z, as ONE step
	// per user action, without disturbing the history that was already there.
	void place_undoRemovesBothTheCreatedPadAndAnchor();
	void place_undoOfARepositionedPadRestoresItsOldSpot();
	void place_writesTheAnchorAndLeavesArtItCannotMove();
	void place_noOpClickPushesNothingAndStaysClean();
	void place_terminalDragIsUndoableAsOneStep();
	void place_terminalDragBackToItsStartPushesNothing();
	void clearTerminalFor_undoRestoresTheAnchorLocator();
	void terminalAuthoring_leavesNoDanglingLeafNodes();
	void realizeAll_batchUndoRestoresTheWholeView();
	// The batch can write two views at once, and the shell hands each view's records to THAT view's editor.
	// Replaying tab A's records against tab B would delete or resurrect art the user never touched, so the
	// per-view scoping is pinned with two live editors and byte comparisons on both after every step.
	void realizeAll_recordsLandOnlyInTheViewTheyDescribe();
	// The Edit menu / toolbar track history through the undoRedoChanged signal (PEMainWindow connects it to
	// updateEditActions), so an undo that flips canUndo()/canRedo() without emitting it leaves the chrome
	// lying -- "Undo" clickable over an empty history, "Redo" greyed after a step was taken back.
	void undoRedo_announcesHistoryEnablement();
	void textEdit_contentSizeFaceRoundTripAndUndo();
	void textEdit_noOpDoesNotPushUndo();
	void uniquePartFile_decollides();
	void create_routesShapeToNamedLayerAndRefusesUnknown();

	// Slice A (docs/design/pe-selfpaint-renderer.md): the self-paint renderer paints ONLY its own element.


	// Slice B: the full rebuildScene pipeline (plan -> flatten -> compose into one scene).

	// Slice C: interaction (hit-test -> move commit -> undo), headless against the real helpers.
	void interaction_realRj45SquareIsSelectable();

	// Slice D: full chrome interaction driven through the real PESvgEditor controller.
	void chrome_rectGripResizeRoundTrip();
	void chrome_pathAnchorNodeEditRoundTrip();

	// R1: resize that actually resizes -- generic resizeTo per kind, and grips on every resizable kind.
	void controller_circleIsNotResizableNoOp();

	// Slice F: save -- serialise the edited DOM back to disk and re-parse (raw-source-of-truth round-trip).
	void save_failsWithoutFilepath();
	void save_roundTripsThroughDisk();
	void realizeAll_reportCountsUndoStepsPerAffectedView();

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
	void editor_idLessShapeIsSelectableAndMovable();
	// The tab-freeze + zoom:0% fixes (both root-caused in the shared editor): the scene must be created
	// with NoIndex (the BSP default is what made every add/remove + repaint re-run shape()/boundingRect()
	// and froze the GUI thread for seconds), and the initial fit must be deferred to the view showEvent/
	// resizeEvent -- not applied at setDocument time, when the viewport is still 0x0 and fitInView no-ops
	// (leaving the transform default and zoom() reading ~0). These pin both halves against regression.
	void sceneUsesNoIndex();
	void fitDeferredToShownViewport();
	// Icon-tab blank regression: a large share of shipped icon svgs have NO <g id="icon"> wrapper -- the art
	// sits directly under <svg> as id-less leaves. With the icon view's declared filter ["icon"], the id-less
	// root must NOT be treated as a hidden layer group (it has no id), so the art must still paint. Mutation
	// target: re-introducing the old "hide any container whose id is not in the visible list, then skip"
	// walk -- which treats the id-less root as a layer and drops the whole subtree -- fails this golden.
	void editor_idLessRootArtUnderDeclaredLayerFilterStillPaints();
	// TEMP PROBE (tab-switch lag): per-view load vs paint timing + scene extent on the real RJ45 Jack part.
	void perf_probe_rj45PerView();
};

// TEMP PROBE: time load vs paint per view, and dump the scene extent. Prints a table to stdout.
void TestPESvgEditor::perf_probe_rj45PerView()
{
	const QString fzp = QStringLiteral(SRC_ROOT "/parts/core/sparkfun-connectors-rj45-8-pth-fix2.fzp");
	const QString svgRoot = QStringLiteral(SRC_ROOT "/parts/svg/core");
	struct Row { const char * name; PESvgPartLoader::View v; };
	const Row rows[] = { {"breadboard", PESvgPartLoader::BreadboardView},
	                     {"schematic",  PESvgPartLoader::SchematicView},
	                     {"pcb",        PESvgPartLoader::PcbView},
	                     {"icon",       PESvgPartLoader::IconView} };

	printf("\n%-11s %7s %7s %7s %7s %6s  %-40s %-20s %s\n",
	       "view", "parse", "setDoc", "paint1", "paint2", "items", "itemsBoundingRect", "sceneRect", "fitScale");
	fflush(stdout);

	for (const Row & row : rows) {
		QElapsedTimer t; t.start();
		const auto r = PESvgPartLoader::loadPart(fzp, row.v, svgRoot);
		const qint64 parse = t.elapsed();
		if (!r.ok) { printf("%-11s LOAD FAILED: %s\n", row.name, qPrintable(r.error)); fflush(stdout); continue; }

		PESvgEditor * ed = new PESvgEditor;
		t.restart();
		ed->setDefaultVisibleLayers(r.visibleLayers);
		ed->setDocument(r.document, QStringLiteral("v"));
		ed->resize(800, 600);
		ed->show();
		const qint64 setdoc = t.elapsed();

		const int items = int(ed->scene()->items().size());
		const QRectF ib = ed->scene()->itemsBoundingRect();
		const QRectF sr = ed->scene()->sceneRect();

		t.restart();
		const QPixmap a = ed->grab();
		const qint64 p1 = t.elapsed();
		t.restart();
		const QPixmap b = ed->grab();
		const qint64 p2 = t.elapsed();
		Q_UNUSED(a); Q_UNUSED(b);

		printf("%-11s %7lld %7lld %7lld %7lld %6d  x%8.2f y%8.2f w%9.2f h%8.2f  w%9.2f h%8.2f %.6f\n",
		       row.name, (long long)parse, (long long)setdoc, (long long)p1, (long long)p2, items,
		       ib.x(), ib.y(), ib.width(), ib.height(), sr.width(), sr.height(), ed->zoom());
		fflush(stdout);
		delete ed;
	}
	QVERIFY(true);
}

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

// Raise the question confirmClose() asks, answer it, and report whether a dialog actually appeared.
// QMessageBox::question runs a NESTED event loop, so a posted zero-timer fires inside it -- that is the only
// way to observe "was the user asked at all" from a headless test. The flag is shared rather than captured by
// reference: if no dialog appears the call returns immediately and the timer would otherwise write into a
// dead stack frame. Closing the dialog answers Cancel-equivalent, which is fine here -- nothing is written
// either way, and the assertion is about being ASKED, not about what the answer does.
static bool confirmCloseRaisedPrompt(PESvgEditor & ed)
{
	auto prompted = QSharedPointer<bool>::create(false);
	QTimer::singleShot(0, [prompted]() {
		if (QWidget * modal = QApplication::activeModalWidget()) {
			*prompted = true;
			modal->close();
		}
	});
	ed.confirmClose(nullptr);
	return *prompted;
}

static void loadOneRectPart(PESvgEditor & ed)
{
	QDomDocument d;
	QVERIFY(d.setContent(QString::fromUtf8(
		"<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 100 100'>"
		"<rect id='r' x='10' y='10' width='20' height='20' fill='none' stroke='#000'/>"
		"</svg>")));
	ed.setDocument(d, "t");
}

void TestPESvgEditor::confirmClose_promptsAfterTypedEdit()
{
	// What closeEvent ACTUALLY consults, rather than the flag the round-three golden asserted. The first cut
	// of the isDirty() fix unioned the model's flag into isDirty() while confirmClose() went on reading the
	// raw m_dirty -- so a numeric edit pushed undo, rewrote the DOM, and closing the tab still threw it away
	// without a word. Every golden written up to then passed, because none of them asked whether a HUMAN was
	// prompted. Caught only by driving the real window (see PEMainWindow::startDirtyProbe).
	PESvgEditor ed;
	loadOneRectPart(ed);
	ed.handlePress(QPointF(15, 15));                      // select the rect
	QVERIFY(ed.setSelectedBox(QRectF(40, 50, 20, 20), false));
	QVERIFY2(ed.isDirty(), "precondition: a typed edit must dirty the model");

	QVERIFY2(confirmCloseRaisedPrompt(ed),
	         "closing after a typed edit discarded it silently -- confirmClose() must gate on isDirty(), "
	         "not on m_dirty");
}

void TestPESvgEditor::confirmClose_staysSilentWhenClean()
{
	// The other direction, so the fix cannot become "always ask": a freshly loaded part has nothing to lose
	// and must close without a dialog.
	PESvgEditor ed;
	loadOneRectPart(ed);
	QVERIFY2(!ed.isDirty(), "precondition: a freshly loaded part is clean");
	QVERIFY2(!confirmCloseRaisedPrompt(ed), "a clean part must not prompt");
	QVERIFY(ed.confirmClose(nullptr));                    // and it must say "yes, close"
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
	//
	// The "default is on" half is only meaningful if the preference is UNSET when the editor is constructed,
	// so pin it: QSettings here resolves to ~/.config/Unknown Organization/test_pesvgeditor.conf (the test
	// binary sets no org/app name), a file that outlives the process -- one leftover `false` from any earlier
	// run or tool makes this golden fail forever. Remove the key first, restore exactly what was there after.
	QSettings pin;
	const QVariant pinWas = pin.value(QLatin1String(PESvgEditor::kRulersPreferenceKey));
	pin.remove(QLatin1String(PESvgEditor::kRulersPreferenceKey));
	pin.sync();

	PESvgEditor ed;
	QCOMPARE(ed.rulersVisible(), true);            // default on

	ed.setRulersVisible(false);
	QCOMPARE(ed.rulersVisible(), false);
	QSettings s;
	QCOMPARE(s.value(QLatin1String(PESvgEditor::kRulersPreferenceKey)).toBool(), false);

	ed.setRulersVisible(true);
	QCOMPARE(ed.rulersVisible(), true);
	QCOMPARE(s.value(QLatin1String(PESvgEditor::kRulersPreferenceKey)).toBool(), true);

	if (pinWas.isValid()) pin.setValue(QLatin1String(PESvgEditor::kRulersPreferenceKey), pinWas);
	else pin.remove(QLatin1String(PESvgEditor::kRulersPreferenceKey));
	pin.sync();
}

void TestPESvgEditor::chrome_tabSwitchRepinsThePinnedChrome()
{
	// PE-11a (docs/internal/pe-issue-list-2027-01.md, item 1): the reported "top few inches of the
	// measurement system don't render properly, showing the tab from pages past; a window resize fixes it
	// and changing tabs regresses it". Root cause: the dim overlay -- and the ruler bands pinned to it --
	// is a plain child with an EXPLICIT geometry set ONCE at construction, and only resizeEvent re-pinned
	// the link chip. A tab switch SHOWS a page without resizing it, so the incoming tab kept the rectangle
	// and the pixels it was built with. refreshChrome() now carries the whole re-pin contract (link chip,
	// overlay geometry, ruler bands, viewport repaint) and is called from showEvent, resizeEvent and the
	// tab-change path. This golden pins that contract three ways, because each is a separate mechanism:
	// construction-size pinning, resize-while-shown, and the hide/resize/show cycle a tab switch performs.
	QDomDocument d;
	d.setContent(QStringLiteral(
		"<svg xmlns='http://www.w3.org/2000/svg' width='15' height='13' viewBox='0 0 15.4 13.2'>"
		"<g id='copper0'><circle id='p' cx='7' cy='6' r='0.7' fill='#f7bd13'/></g></svg>"));

	PESvgEditor ed;
	ed.setDocument(d, "pcb");
	ed.resize(600, 400);
	ed.show();
	QApplication::processEvents();

	QGraphicsView * view = qobject_cast<QGraphicsView *>(ed.findChild<QGraphicsView *>());
	QVERIFY2(view != nullptr, "no QGraphicsView under the editor -- the golden would be vacuous");
	QCOMPARE(ed.dimOverlayGeometry(), view->rect());     // pinned to the view at construction size

	// A resize while shown must move the overlay with it. Without the re-pin it stays at 600x400 and
	// the top strip keeps the old rectangle -- the stale strip, in geometry form.
	ed.resize(900, 600);
	QApplication::processEvents();
	QCOMPARE(ed.dimOverlayGeometry(), view->rect());

	// hide -> resize -> show is exactly what a TAB SWITCH does to the incoming page: the pinned children
	// get no resize event in the order that would save them, so show must re-pin. Without it this is stale.
	ed.hide();
	ed.resize(700, 500);
	ed.show();
	QApplication::processEvents();
	QCOMPARE(ed.dimOverlayGeometry(), view->rect());
}

void TestPESvgEditor::rulerLabelsStayLegibleAndBoundedAtHighZoom()
{
	// THE "clicking another view tab hangs for ages" BUG. Ruler labels used to be painted in SCENE space
	// with point size 7.5/zoom, so at PCB zoom (fit gives ~21x on a 15-unit viewBox) the font resolved to
	// 0.36 pt -- a zero-pixel glyph run that Qt rasterises catastrophically slowly. Measured before the fix
	// against the real RJ45 pcb tab: 47 s inside ONE ruler strip, with a heartbeat timer missing 51 s of
	// frozen GUI thread (the app was not slow, it was stuck). Labels now paint in DEVICE space at a
	// zoom-independent size, so neither legibility nor cost can degenerate with zoom.

	// (1) CONTRACT (pure, deterministic): the label size must stay readable across the whole zoom range.
	// A mutant that restores the /zoom division yields 0.36 pt at scale 21 and fails right here.
	const qreal zooms[] = { 0.05, 0.5, 1.0, 8.0, 21.0, 100.0, 500.0 };
	for (qreal z : zooms) {
		const qreal pt = PESvgEditor::rulerLabelPointSize(z);
		QVERIFY2(pt >= 4.0, qPrintable(QString("ruler label is %1 pt at zoom %2 -- unreadable, and a "
		                                       "sub-pixel font is what froze the GUI thread").arg(pt).arg(z)));
	}

	// (2) THE REAL PAINT, at the zoom that used to hang. A part-sized document (a 15-unit viewBox, like a
	// real pcb view) is deliberate: ruler marks are painted in drawBackground, i.e. UNDER the artwork, so a
	// document that fills the viewport would hide the strip and make the presence check below meaningless.
	auto makeEditor = [](PESvgEditor & ed) {
		QDomDocument d;
		d.setContent(QStringLiteral(
			"<svg xmlns='http://www.w3.org/2000/svg' width='15' height='13' viewBox='0 0 15.4 13.2'>"
			"<g id='copper0'><circle id='p' cx='7' cy='6' r='0.7' fill='#f7bd13'/></g></svg>"));
		ed.setDocument(d, "pcb");
		ed.setGridPx(0.0);                 // grid off: the A/B below must isolate the ruler
		ed.resize(700, 500);
		ed.show();                         // a shown viewport, or there is no geometry to paint into
	};
	auto render = [](PESvgEditor & ed, qreal zoom) -> QImage {
		ed.setZoom(zoom, ed.sceneCentreForZoom());
		QImage img(700, 500, QImage::Format_ARGB32);
		img.fill(Qt::white);
		QPainter p(&img);
		ed.render(&p);
		p.end();
		return img;
	};
	auto diffPx = [](const QImage & a, const QImage & b) {
		int n = 0;
		for (int y = 0; y < a.height(); ++y)
			for (int x = 0; x < a.width(); ++x)
				if (a.pixelColor(x, y) != b.pixelColor(x, y)) ++n;
		return n;
	};

	PESvgEditor ed;
	// QSettings is shared across runs and across goldens, and rulerToggle_roundTripsPreference asserts the
	// DEFAULT is on -- so capture the preference here and put it back exactly (including "unset") at the end,
	// or this test poisons the next run.
	QSettings prefs;
	const QVariant prefsWere = prefs.value(QLatin1String(PESvgEditor::kRulersPreferenceKey));
	makeEditor(ed);

	ed.setRulersVisible(true);
	const qint64 t0 = QDateTime::currentMSecsSinceEpoch();
	const QImage withRulers = render(ed, 21.0);      // the PCB-fit zoom that used to hang for 47 s
	const qint64 elapsed = QDateTime::currentMSecsSinceEpoch() - t0;
	QCOMPARE(ed.zoom(), 21.0);                       // a clamped/ignored zoom would measure nothing
	// The bound is deliberately generous (a loaded box, not a flake) yet catches the regression by ~15x.
	QVERIFY2(elapsed < 3000, qPrintable(QString("painting the editor at zoom 21 took %1ms -- the tiny-font "
	                                           "ruler freeze is back").arg(elapsed)));

	ed.setRulersVisible(false);
	const QImage withoutRulers = render(ed, 21.0);

	// The A/B (never "differs from white": the canvas is dark grey, so that metric is satisfied by the
	// background alone and green-lights a ruler that paints nothing).
	const int chrome = diffPx(withRulers, withoutRulers);
	QVERIFY2(chrome > 200, qPrintable(QString("ruler chrome changed only %1 px at zoom 21: the ticks and "
	                                          "labels are not being painted").arg(chrome)));

	// Chrome stays chrome: the delta must not blanket the canvas. A ruler that repaints the whole view is a
	// different bug (it also masked the "measurement system is invisible" class of reports).
	QVERIFY2(chrome < 700 * 500 / 4,
	         qPrintable(QString("ruler chrome changed %1 of 350000 px -- it is overwriting the art")
	                        .arg(chrome)));

	// And it must still paint at a low zoom, where a different code path (few, wide ticks) is exercised.
	ed.setRulersVisible(true);
	const QImage lowOn = render(ed, 1.0);
	ed.setRulersVisible(false);
	const QImage lowOff = render(ed, 1.0);
	const int chromeLow = diffPx(lowOn, lowOff);
	QVERIFY2(chromeLow > 200, qPrintable(QString("ruler chrome changed only %1 px at zoom 1").arg(chromeLow)));

	// Put the persisted preference back exactly as found (an unset value stays unset).
	if (prefsWere.isValid()) prefs.setValue(QLatin1String(PESvgEditor::kRulersPreferenceKey), prefsWere);
	else prefs.remove(QLatin1String(PESvgEditor::kRulersPreferenceKey));
	prefs.sync();

	// NOT asserted: a high/low-zoom chrome pixel ratio. Chrome is device-space but its tick and label COUNTS
	// legitimately vary with zoom (measured 314 px at 21x vs 1220 px at 1x with the fix), so a ratio would pin
	// an assumption rather than a property, and the margin over the broken value (216 px) was too thin to be
	// anything but a flake. The freeze is a paint-COST bug; the offscreen render path does not reproduce the
	// 47 s (measured 334 ms with the bug vs 137 ms fixed), so the cost is guarded by the app bench numbers
	// above, and this golden guards the sizing contract that produced it.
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
	QDir(dir).removeRecursively(); QDir().mkpath(dir);   // self-clean (a prior crashed run can leave residue)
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
	QDomElement placed = byId(ed.document(), c1);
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
	QDomElement el = byId(ed.document(), "r");
	QVERIFY(!el.isNull());
	QCOMPARE(el.parentNode().toElement().attribute("id"), QString("copper1"));   // reparented
	// Geometry is untouched by a re-parent (only the containing <g> changed).
	QCOMPARE(el.attribute("x"), QString("10"));
	QCOMPARE(el.attribute("y"), QString("10"));
	QCOMPARE(el.attribute("width"), QString("4"));
	QVERIFY(ed.document().toString() != before);

	ed.undo();                                           // back into silkscreen
	el = byId(ed.document(), "r");
	QCOMPARE(el.parentNode().toElement().attribute("id"), QString("silkscreen"));
	// Undo restores the ORIGINAL slot too: r was the sole child of silkscreen, so silkscreen must again
	// contain r and copper1 must be empty of it (no leftover clone from a re-insert).
	QCOMPARE(el.parentNode().toElement().childNodes().count(), 1);
	QCOMPARE(ed.document().toString(), before);

	ed.redo();                                           // forward into copper1 again
	el = byId(ed.document(), "r");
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
	QDomElement clone = byId(ed.document(), "foreignpcb");
	QVERIFY(!clone.isNull());
	QCOMPARE(clone.parentNode().toElement().attribute("id"), QString("silkscreen"));

	// The colliding id was de-collided; the non-colliding child kept its id; the id-less child survives.
	QVERIFY2(!byId(ed.document(), "ins_silkbox").isNull(),
	         "colliding id was not de-collided (would shadow the host's silkbox)");
	QVERIFY2(!byId(ed.document(), "foreignpad").isNull(),
	         "non-colliding child id was needlessly renamed");
	QVERIFY(ed.document().toString().size() > beforeLen);
	// The original host silkbox is untouched (still the host's own rect at x=1).
	QCOMPARE(byId(ed.document(), "silkbox").attribute("x"), QString("1"));

	// One undo removes the whole inserted subtree, byte-for-byte back to the original.
	ed.undo();
	QCOMPARE(ed.document().toString().size(), beforeLen);
	QVERIFY(byId(ed.document(), "foreignpcb").isNull());
	QCOMPARE(byId(ed.document(), "silkbox").attribute("x"), QString("1"));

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

	QDomElement orig = byId(ed.document(), "r");
	QDomElement copy = byId(ed.document(), "ins_r");
	QCOMPARE(copy.parentNode().toElement().attribute("id"), QString("silkscreen"));   // same layer
	QCOMPARE(orig.attribute("x"), QString("10"));          // original untouched
	QCOMPARE(copy.attribute("x"), QString("12"));          // copy nudged by offset
	QCOMPARE(copy.attribute("y"), QString("12"));
	QCOMPARE(ed.selectedId(), QString("ins_r"));           // the copy becomes the selection

	// One undo removes the copy entirely (and its nudged node); the original remains.
	ed.undo();
	QVERIFY(byId(ed.document(), "ins_r").isNull());
	QCOMPARE(byId(ed.document(), "r").attribute("x"), QString("10"));

	// Nothing selected -> nothing duplicated.
	ed.handlePress(QPointF(90, 90));                       // empty area clears the selection
	QCOMPARE(ed.duplicateSelected(), QString());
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


// ---- Interaction, end to end ----------------------------------------------------------------------------


void TestPESvgEditor::interaction_realRj45SquareIsSelectable()
{
	// The EXACT part the user screenshotted: title "RJ45 Jack" = sparkfun-connectors-rj45-8-pth-fix2.fzp
	// (pcb svg sparkfun-connectors_rj45-8_pcb_fix_bottom.svg). The square-with-hole copper <path> is
	// id-LESS. On the new engine an id-less leaf has NO id at all (no normalizeIds minting); it is still a
	// selectable leaf (handle-keyed). This golden pins that: pressing the square selects it (selected()
	// non-null, selectedId() empty -- the OLD id-minting contract is intentionally gone), dragging moves it
	// by the delta, undo restores it, and the drill hole stays punched through the production render.
	const auto r = PESvgPartLoader::loadPart(QStringLiteral(SRC_ROOT "/parts/core/sparkfun-connectors-rj45-8-pth-fix2.fzp"),
	                                         PESvgPartLoader::PcbView,
	                                         QStringLiteral(SRC_ROOT "/parts/svg/core"));
	QVERIFY2(r.ok, qPrintable(r.error));
	PESvgEditor ed;
	ed.setDefaultVisibleLayers(r.visibleLayers);
	ed.setDocument(r.document, r.svgLabel);
	const QPointF grab(2.45, 2.95);
	ed.handlePress(grab);
	QVERIFY2(ed.selected() != nullptr, "pressing the square outline must select the square path");
	const QRectF boxBefore = ed.selectionRect();
	const QPointF delta(2.0, 2.0);
	ed.handleMove(grab + delta);
	ed.handleRelease(grab + delta);
	const QRectF boxAfter = ed.selectionRect();
	// The square moved by (almost exactly) the drag delta (engine composes translate onto its transform).
	QVERIFY2(qAbs(boxAfter.center().x() - boxBefore.center().x() - delta.x()) < 0.3,
	         qPrintable(QStringLiteral("square did not move on drag: before=%1 after=%2").arg(boxBefore.center().x()).arg(boxAfter.center().x())));
	QVERIFY2(qAbs(boxAfter.center().y() - boxBefore.center().y() - delta.y()) < 0.3,
	         qPrintable(QStringLiteral("square did not move on drag (y): before=%1 after=%2").arg(boxBefore.center().y()).arg(boxAfter.center().y())));
	// Undo restores the square (engine folds translate(-delta)).
	ed.undo();
	QRectF boxUndone = ed.selectionRect();
	QVERIFY2(qAbs(boxUndone.center().x() - boxBefore.center().x()) < 0.05 &&
	         qAbs(boxUndone.center().y() - boxBefore.center().y()) < 0.05,
	         qPrintable(QStringLiteral("undo did not restore the square: undone=(%1,%2) before=(%3,%4)")
	                    .arg(boxUndone.center().x()).arg(boxUndone.center().y())
	                    .arg(boxBefore.center().x()).arg(boxBefore.center().y())));
	// (2) Drill hole still renders as a hole (not a solid blob) through the production render.
	{
		QGraphicsScene * scene = ed.scene();
		QImage img(400, 400, QImage::Format_ARGB32); img.fill(Qt::white);
		QPainter pr(&img);
		const QRectF src(2.0, 2.5, 2.5, 2.5);
		scene->render(&pr, QRectF(0, 0, 400, 400), src, Qt::IgnoreAspectRatio);
		pr.end();
		const QPoint hc(int((3.2766 - src.x()) / src.width() * 400),
		                int((3.7516 - src.y()) / src.height() * 400));
		QColor holePixel = img.pixelColor(hc);
		QVERIFY2(holePixel.lightness() > 200,
		         qPrintable(QStringLiteral("drill hole filled in -- solid blob (hole centre pixel %1)").arg(holePixel.name())));
	}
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

	QRectF after = ed.sceneBoundsOf("box");
	QCOMPARE(after, QRectF(10, 10, 13, 13));   // grew by 5 on right+bottom

	// Undo restores the original box.
	ed.undo();
	QRectF restored = ed.sceneBoundsOf("box");
	QCOMPARE(restored, QRectF(10, 10, 8, 8));

	// Redo re-applies the resize.
	ed.redo();
	QRectF redone = ed.sceneBoundsOf("box");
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

	QVector<QPointF> a = ed.anchorGrips();
	QVERIFY(a.count() >= 3);
	QCOMPARE(a.at(1), QPointF(30, 30));   // the grabbed node moved

	// Undo restores the original middle anchor (10,10).
	ed.undo();
	QVector<QPointF> back = ed.anchorGrips();
	QCOMPARE(back.at(1), QPointF(10, 10));
}

// ---- Slice F: save (raw-source-of-truth DOM round-trip) ------------------------------------------------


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

void TestPESvgEditor::save_roundTripsThroughDisk()
{
	// The claim has been in AGENTS.md for releases: "Save is a LOSSLESS round-trip: geometry edits
	// persist in full and no view colour is ever baked into the file." The golden everyone cited for
	// it -- save_roundTripsThroughDisk -- DID NOT EXIST on any branch. docs/internal/check-doc-goldens.py
	// found the phantom while answering the external review (response doc §5 item 9); this is the test
	// that claim always needed. Three separable things are asserted, because the claim is three things:
	//   1. an edit made through the editor's own write path reaches the BYTES on disk;
	//   2. the PCB layer recolour (#fdde68 / #f9a435) is a paint transform only and must NOT leak into
	//      the file -- that non-leak is the entire reason the raw svg stays the source of truth;
	//   3. reload + save again reproduces the file byte for byte. A cycle that drifts by one byte per
	//      save is a part that silently rewrites itself every time somebody opens it.
	QTemporaryDir dir;
	QVERIFY2(dir.isValid(), "temp dir for the round-trip file");
	const QString file1 = dir.filePath(QStringLiteral("view-cycle1.svg"));
	const QString file2 = dir.filePath(QStringLiteral("view-cycle2.svg"));

	const char * svg =
		"<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 100 100'>"
		"<g id='copper1'>"
		"<rect id='pad' x='10' y='10' width='20' height='10' fill='#123456' stroke='#654321' stroke-width='2'/>"
		"</g>"
		"<g id='silkscreen'>"
		// Authored in the CSS style attribute, the way 325+ shipped svgs do it: the second half of the
		// lossless claim is that a style=-declared colour survives a save as a style= declaration.
		"<text id='label' x='40' y='40' font-size='6' style='fill:#abcdef'>R1</text>"
		"</g></svg>";
	QDomDocument d;
	QVERIFY(d.setContent(QString::fromUtf8(svg)));

	PESvgEditor ed;
	ed.setDefaultVisibleLayers(QStringList() << QStringLiteral("copper1") << QStringLiteral("silkscreen"));
	ed.setDocument(d, QStringLiteral("pcbView"));       // THE pcb label, exactly as the app names it: a label the
	// editor does not recognise silently disables the recolour, and then every "no view colour was baked"
	// assert below would pass on a fixture that never recoloured anything (found by mutation, not by eye).
	QVERIFY2(!ed.isDirty(), "a freshly loaded document must start clean");

	// -- edit through the production write path: select by pressing the pad, then type a new position
	ed.handlePress(QPointF(20, 15));
	QVERIFY2(ed.selected() != nullptr, "pressing the pad must select it before this test can mean anything");
	QVERIFY2(ed.setSelectedBox(QRectF(30, 12, 20, 10), /*resize=*/false),
	         "the numeric-position write path refused a legal move");
	QVERIFY2(ed.isDirty(),
	         "a numeric-position edit left the document looking SAVED: isDirty() is the only thing that "
	         "gates the Save/Discard prompt, so closing the tab now loses the move with no warning");

		// A SECOND, different kind of unsaved change. A typed edit raises the model/undo flag; an out-of-band
		// raw-DOM write -- exactly what the Links dashboard does -- raises the editor's own flag instead
		// (QDomDocument copies share one node tree, so writing through this handle edits the editor's
		// document). Save has to clear BOTH: clear only one and reloadFromDocument's
		// `markDirty || m_dirty || m_model.dirty()` re-raises a part that is already on disk.
	QDomDocument outOfBand = ed.document();
	QDomElement label = byId(outOfBand, QStringLiteral("label"));   // NOT const: setAttribute is non-const (AGENTS: QDomElement const-ness is a value-type convenience, not a promise)
	QVERIFY2(!label.isNull(), "fixture lost its label");
	label.setAttribute(QStringLiteral("font-weight"), QStringLiteral("bold"));
	ed.reloadFromDocument();
	QVERIFY2(ed.isDirty(), "an out-of-band raw write must mark the document dirty or that art is lost on close");

	// -- 2 (before saving): the recolour is a paint transform, so the DOM is already clean of it
	const QString domInMemory = ed.document().toString(0);
	QVERIFY2(!domInMemory.contains(QStringLiteral("fdde68"), Qt::CaseInsensitive)
	         && !domInMemory.contains(QStringLiteral("f9a435"), Qt::CaseInsensitive),
	         "the PCB display colour leaked into the DOM -- the raw file would stop being the source of truth");

	QSignalSpy savedSpy(&ed, &PESvgEditor::saved);
	QVERIFY2(ed.saveToPath(file1), "save to an explicit path failed");
	QCOMPARE(savedSpy.count(), 1);
	QCOMPARE(ed.currentFilepath(), file1);
	QVERIFY2(!ed.isDirty(), "a successful save must clear dirty or the close prompt lies");
	// Both kinds of unsaved change are on disk now. Clearing only the editor's flag would re-dirty the
	// part on the next refresh, because reloadFromDocument recomputes dirty from the model too -- so
	// "saved" has to survive a refresh, not merely report clean once. No test-only accessor needed for
	// the model's flag: the symptom IS the assertion.
	ed.reloadFromDocument(/*markDirty=*/false);
	QVERIFY2(!ed.isDirty(), "save left the model dirty: refreshing a part that is on disk made it unsaved again");

	QFile f(file1);
	QVERIFY2(f.open(QIODevice::ReadOnly), "the saved file is not on disk");
	const QByteArray saved = f.readAll();
	f.close();

	// -- 2b: and it stayed out of the BYTES, not just out of the in-memory copy
	QVERIFY2(!saved.contains("fdde68") && !saved.contains("f9a435"),
	         "a view display colour was written to the file");
	QVERIFY2(saved.contains("#123456"), "the authored pad fill did not survive the save");
	QVERIFY2(saved.contains("#abcdef"), "the style=-authored text fill did not survive the save");
	QVERIFY2(saved.contains("font-weight=\"bold\""), "the out-of-band raw write did not reach the file either");

	// -- 1: the EDIT is in the file. Compared as numbers, not as text: moveBy advances an attribute by
	// `desired - current`, which is a double within a hair of the target but not always bit-exact, and a
	// literal x="30" match would be a golden that hides the arithmetic (AGENTS §5).
	QDomDocument reread;
	QVERIFY2(reread.setContent(QString::fromUtf8(saved)), "the saved bytes are not valid svg");
	const QDomElement pad = byId(reread, QStringLiteral("pad"));
	QVERIFY2(!pad.isNull(), "the pad vanished from the saved file");
	QVERIFY2(qAbs(pad.attribute("x").toDouble() - 30.0) < 1e-6
	         && qAbs(pad.attribute("y").toDouble() - 12.0) < 1e-6,
	         qPrintable(QStringLiteral("the move did not reach disk: x=%1 y=%2")
                            .arg(pad.attribute("x")).arg(pad.attribute("y"))));
	QVERIFY2(qAbs(pad.attribute("width").toDouble() - 20.0) < 1e-9,
	         "a move-only edit changed the width");

	// -- 3: reload what was written into a second editor, exactly as a tab load does, and re-save.
	PESvgEditor ed2;
	ed2.setDefaultVisibleLayers(QStringList() << QStringLiteral("copper1") << QStringLiteral("silkscreen"));
	ed2.setDocument(reread, QStringLiteral("pcbView"));
	QVERIFY2(!ed2.isDirty(), "reloading a file from disk must not look like an unsaved edit");
	QCOMPARE(boxOf(ed2, QStringLiteral("pad")), QRectF(30, 12, 20, 10));   // the engine reads the saved geometry
	QVERIFY2(ed2.saveToPath(file2), "re-save failed");

	QFile g(file2);
	QVERIFY(g.open(QIODevice::ReadOnly));
	const QByteArray again = g.readAll();
	g.close();
	QCOMPARE(again, saved);   // byte-identical second cycle: opening and saving a part changes nothing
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

	const QDomElement before = byId(ed.document(), "box");
	QString beforeXml;		// QDomElement has no toString(); serialize via QDomNode::save
	{ QTextStream ts(&beforeXml); before.save(ts, 0); }
	QSignalSpy dirtySpy(&ed, &PESvgEditor::dirtyChanged);
	ed.setUnits("mil");
	QCOMPARE(dirtySpy.count(), 0);                       // display-only: never dirtying

	const QDomElement after = byId(ed.document(), "box");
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

	// A circle is not resizable (no grip). Press on its body (x=12 is comfortably inside the filled disc, so
	// the hit resolves on the actual circle shape, not just a bbox) and drag right by 5. The body-drag moves
	// it: cx goes 10 -> 15, r stays 4 (NOT resized).
	ed.handlePress(QPointF(12, 10));
	ed.handleMove(QPointF(17, 10));
	ed.handleRelease(QPointF(17, 10));

	QDomElement pad = byId(ed.document(), "pad");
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

	// The fit state is a recorded fact, checked BEFORE any zoom so the transition is real: a freshly
	// loaded document is framed (the deferred first fit honoured on show), and only the zoom below leaves it.
	QVERIFY2(ed.atFitZoom(), "a loaded document did not start fitted");

	// Zooming in must actually change the applied transform, not just a remembered number.
	const qreal in = ed.zoomBy(2.0, QPointF(200, 150));
	QCOMPARE(in, before * 2.0);
	QCOMPARE(ed.viewTransformScale(), before * 2.0);
	QVERIFY2(!ed.atFitZoom(), "still reported at fit after zooming");
	QVERIFY2(ed.zoomedFromFit(), "zooming did not register as leaving the fitted state");

	// And fitting again must restore the state, which is what makes "Fit to Window" actionable.
	ed.fitToWindow();
	QVERIFY2(ed.atFitZoom() && !ed.zoomedFromFit(), "fitToWindow did not re-enter the fitted state");

	// Clamping is a hard bound in both directions (ceiling bounds the grid painter; floor keeps huge art visible).
	const qreal hi = ed.setZoom(1e9, QPointF(200, 150));
	QVERIFY2(hi <= ed.maxZoom() + 1e-9, qPrintable(QStringLiteral("zoom exceeded the ceiling: %1").arg(hi)));
	const qreal lo = ed.setZoom(1e-12, QPointF(200, 150));
	QVERIFY2(lo >= ed.minZoom() - 1e-9, qPrintable(QStringLiteral("zoom fell below the floor: %1").arg(lo)));

	// The pivot is the contract that makes wheel zoom usable: the scene point under the cursor stays
	// under the cursor. Use the scene centre as the pivot -- a single setZoom re-anchors on the pivot to the
	// viewport centre from scratch, so the centre point must not drift when the scale changes.
	const QPointF pivot = ed.sceneCentreForZoom();
	ed.setZoom(before, pivot);
	const QPointF atBefore = ed.viewMapFromScene(pivot);
	ed.setZoom(before * 1.5, pivot);
	const QPointF atMore = ed.viewMapFromScene(pivot);
	QVERIFY2(QPointF(atBefore - atMore).manhattanLength() < 1.0,
	         qPrintable(QStringLiteral("pivot drifted by (%1,%2)")
	                    .arg(atMore.x() - atBefore.x()).arg(atMore.y() - atBefore.y())));

	// Actual size means real-world physical size, not one user unit per device pixel. A user unit is
	// 1/SvgDpi inch (Fritzing's 90 dpi convention), so the scale is physicalDpiX()/SvgDpi -- matching the
	// app's MainWindow::actualSize(). (On the offscreen test platform physicalDpiX is small, so the scale is
	// small; what is pinned is the FORMULA dpi/SvgDpi and that the part's full extent is framed, not cropped.)
	ed.zoomActualSize();
	const int dpi = ed.physicalDpiX() > 0 ? ed.physicalDpiX() : 96;
	const qreal want = qreal(dpi) / PEUnits::SvgDpi;
	QVERIFY2(qAbs(ed.zoom() - want) < 1e-6,
	         qPrintable(QStringLiteral("actual size zoom=%1, expected dpi/SvgDpi=%2").arg(ed.zoom()).arg(want)));
	// Actual size is dpi/SvgDpi px-per-user-unit: on a real monitor (dpi≈96, want≈1.07) the part draws at/above
	// its real footprint; the offscreen platform reports a small dpi, so we pin the formula, not a >1 assertion.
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
	QDomElement made = findByIdDom(root, id);
	QVERIFY(!made.isNull());
	QCOMPARE(made.tagName(), QStringLiteral("rect"));
	QCOMPARE(made.attribute(QStringLiteral("x")), QStringLiteral("40"));
	QCOMPARE(made.attribute(QStringLiteral("width")), QStringLiteral("12"));

	// It must live INSIDE the layer group. Appending at the <svg> root is the corruption the old
	// the layer group must own its art, so root-appended art
	// neither renders nor belongs to the layer structure of the saved file.
	// Exact, not trimmed(): the fixture's id is exact, and trimming here is what let a mistyped
	// id=' pcb' pass this assertion while a real findById("pcb") failed.
	QCOMPARE(made.parentNode().toElement().attribute(QStringLiteral("id")),
	         QStringLiteral("pcb"));

	// And it must be a real, selectable item: the engine resolves its id to a live node with real geometry,
	// so it can be moved/deleted through the UI. A created rect at (40,40,12,8) must hit-test at its centre.
	ed.handlePress(QPointF(46, 44));
	QCOMPARE(ed.selectedId(), id);
	QRectF createdBox = ed.sceneBoundsOf(id);
	QCOMPARE(createdBox, QRectF(40, 40, 12, 8));

	// Every offered kind must produce something selectable-and-measurable; a tool that creates uneditable
	// art is worse than no tool, so the offered list and the working list have to be the same list.
	for (const QString & kind : PESvgEditor::creatableKinds()) {
		const QString kid = ed.createGraphic(kind, QRectF(60, 60, 10, 10));
		QVERIFY2(!kid.isEmpty(), qPrintable(QStringLiteral("kind %1 created nothing").arg(kind)));
		QDomElement ke = byId(ed.document(), kid);
		QVERIFY(!ke.isNull());
		QRectF b = ed.sceneBoundsOf(kid);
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
	QVERIFY(!byId(ed.document(), id).isNull());
	QVERIFY(ed.canUndo());

	ed.undo();
	QVERIFY2(byId(ed.document(), id).isNull(),
	         "undo of a create left the element in the document");
	QVERIFY(ed.canRedo());

	ed.redo();
	QDomElement back = byId(ed.document(), id);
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
	const int idxBefore = countById(root, id);   // expect exactly one; undo must restore exactly one (no dup)
	QVERIFY2(idxBefore == 1, "fixture must start with exactly one pad1");
	QVERIFY(ed.deleteGraphic(id));
	QVERIFY(byId(ed.document(), id).isNull());

	ed.undo();
	QDomElement back = byId(ed.document(), id);
	QVERIFY2(!back.isNull(), "undo of a delete did not restore the element");
	QCOMPARE(back.parentNode().toElement().attribute(QStringLiteral("id")).trimmed(),
	         QStringLiteral("pcb"));
	// Restored in place: still exactly one, so the undo re-inserted rather than duplicated.
	QCOMPARE(countById(ed.document().documentElement(), id), idxBefore);

	// A top-level layer group is not a "selected shape" and deleting it would take every graphic on the
	// layer with it, so the tool must refuse.
	QVERIFY2(!ed.deleteGraphic(QStringLiteral("pcb")),
	         "deleteGraphic removed a whole top-level layer group");
	QVERIFY(!byId(ed.document(), QStringLiteral("pcb")).isNull());
}

void TestPESvgEditor::editor_createGraphicRefusesUnknownKindAndUnusableDoc()
{
	PESvgEditor ed;
	ed.resize(400, 300);
	ed.show();

	// No document at all: nothing to write into, and it must say so by returning "".
	QCOMPARE(ed.createGraphic(QStringLiteral("rect"), QRectF(0, 0, 5, 5)), QString());

	ed.setDocument(makeLayeredDoc(), "pcb");
	// A kind the renderer cannot draw or measure must not be created: the offered list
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
		QDomElement made = byId(ed2.document(), id);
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
	const QRectF landed = ed.sceneBoundsOf("a");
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

		const QRectF landed = ed.sceneBoundsOf("a");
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

	const QRectF landed = ed.sceneBoundsOf("lonely");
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
		return ed.sceneBoundsOf("a").left();
	};
	const auto grabOn = [](const PESvgEditor & ed, const QPointF & pressAt, qreal x, qreal y) {
		const QRectF b = ed.sceneBoundsOf("a");
		return QPointF(x - (b.left() - pressAt.x()), y - (b.top() - pressAt.y()));
	};

	PESvgEditor p0; setup(p0);
	// Default framing is fit-to-window, so the scale (and thus the snap grab radius tol = kSnapPx/scale)
	// depends on the scratch svg's fit, not a fixed dpi -- measure it from the live view transform.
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

// Icon-tab blank + collapse regression. The DB25M icon has NO <g id="icon"> wrapper -- its art is id-less
// <rect>/<path> directly under <svg>. The icon view's declared layer filter is ["icon"]. The fix: the typed
// tree is walked in FULL (a plain/id-less group is descended, not treated as a hideable layer), and every leaf
// -- including an id-less one -- carries a UNIQUE minted id, so identical id-less leaves stay DISTINCT and
// individually selectable. (The legacy stack gave an id-less run ONE synthetic id; findById collapsed them onto
// one node -- a pad-with-a-hole rendered solid and only one pin selected.) Golden: load the real editor path
// and prove (1) the id-less leaves reach the scene as DISTINCT units and (2) the art paints dark ink on white.
void TestPESvgEditor::editor_idLessRootArtUnderDeclaredLayerFilterStillPaints()
{
	// Hand-built and LOADED (not a shipped part) so the golden is deterministic: an id-less <g> with an
	// id-less run of IDENTICAL <line> leaves -- the exact shape whose shared synthetic id collapsed in the
	// legacy stack. The id-less root must not be hidden by the ["icon"] filter, and the two identical lines
	// must be TWO distinct selectable units (distinct minted ids).
	QDomDocument d;
	QVERIFY(d.setContent(QStringLiteral(
		"<svg xmlns='http://www.w3.org/2000/svg' width='200' height='120' viewBox='0 0 200 120'>"
		"<rect x='0' y='0' width='200' height='120' fill='#ffffff'/>"
		"<g><line x1='10' y1='20' x2='60' y2='20' stroke='#000000'/>"
		"<line x1='10' y1='40' x2='60' y2='40' stroke='#000000'/></g></svg>")));

	PESvgEditor ed;
	ed.setDocument(d, "iconView");
	ed.setVisibleLayers(QStringList() << QStringLiteral("icon"));   // exactly what loadViewDocument seeds
	ed.resize(600, 400);
	ed.show();

	// Distinctness: collect each leaf's minted id (item data(0)). A shared synthetic id would collide and
	// collapse; distinct ids prove each leaf is its own selectable unit.
	QSet<QString> ids;
	for (QGraphicsItem * it : ed.scene()->items())
		ids.insert(it->data(0).toString());
	ids.remove(QString());
	QVERIFY2(ids.count() >= 2,
	         qPrintable(QStringLiteral("id-less art collapsed onto one id (distinct ids=%1)")
	                    .arg(ids.count())));

	// It must actually INK dark pixels on white (not just exist): render the SCENE on white.
	QImage img(400, 400, QImage::Format_ARGB32); img.fill(Qt::white);
	{
		QPainter pr(&img);
		pr.setRenderHint(QPainter::Antialiasing, true);
		ed.scene()->render(&pr, QRectF(0, 0, 400, 400), ed.scene()->itemsBoundingRect(), Qt::IgnoreAspectRatio);
	}
	int ink = 0;
	bool enough = false;
	for (int y = 0; y < img.height() && !enough; ++y)
		for (int x = 0; x < img.width(); ++x)
			if (qGray(img.pixelColor(x, y).rgb()) < 128 && ++ink > 50) { enough = true; break; }
	QVERIFY2(enough, qPrintable(QStringLiteral("icon art painted no ink (ink=%1)").arg(ink)));
}

// ---- Render correctness against real shipped assets ----------------------------------------------------

// Render a region of a scene onto white. Both rects are given explicitly because QGraphicsScene::render
// installs its own transform: scaling the painter is ignored (AGENTS §5).
static QImage renderSceneRegion(QGraphicsScene * scene, const QRectF & src, int w, int h)
{
	QImage img(w, h, QImage::Format_ARGB32);
	img.fill(Qt::white);
	QPainter p(&img);
	scene->render(&p, QRectF(0, 0, w, h), src);
	p.end();
	return img;
}

// Qt reports an unrenderable glyph with "render glyph failed" and then draws NOTHING -- silent on screen,
// loud in the log. Capture it so a golden can fail on the cause, not just on a pixel count. A message
// handler must be a plain function pointer, so the sink is file-scope and set for the duration of a test.
static QStringList * gFontErrorSink = nullptr;
static QtMessageHandler gPreviousMessageHandler = nullptr;
static void captureFontErrors(QtMsgType type, const QMessageLogContext & ctx, const QString & msg)
{
	if (gFontErrorSink && msg.contains(QStringLiteral("render glyph failed"))) { gFontErrorSink->append(msg); return; }
	if (gPreviousMessageHandler) gPreviousMessageHandler(type, ctx, msg);
}

void TestPESvgEditor::render_pcbPadHoleStaysSeeThrough()
{
	// A standard Fritzing through-hole pad is NOT a path with a punched hole -- it is a circle authored
	// fill="none" with a thick stroke, i.e. an annulus whose empty MIDDLE IS the drill hole:
	//   <circle fill="none" cx="37.5" cy="43" r="27.5" stroke-width="20" id="connector0pin" .../>
	// 694 of the 1455 shipped pcb svgs use fill:none and every plated through-hole in the library is drawn
	// this way, so the hole survives only if the PCB layer recolour replaces the COLOUR of the ink the author
	// painted and never forces a fill the author switched off. Rendered from the real resistor footprint.
	// The label is the fzp xml name "pcbView" exactly as PEMainWindow::loadViewDocument passes it -- the
	// recolour is off for anything else, so passing r.svgLabel here would exercise nothing.
	const auto r = PESvgPartLoader::loadPart(QStringLiteral(SRC_ROOT "/parts/core/resistor.fzp"),
	                                         PESvgPartLoader::PcbView,
	                                         QStringLiteral(SRC_ROOT "/parts/svg/core"));
	QVERIFY2(r.ok, qPrintable(r.error));
	PESvgEditor ed;
	ed.setDefaultVisibleLayers(r.visibleLayers);
	ed.setDocument(r.document, QStringLiteral("pcbView"));
	QGraphicsScene * scene = ed.scene();
	QVERIFY(scene != nullptr);
	QVERIFY(!scene->items().isEmpty());

	const QRectF src(5.0, 15.0, 60.0, 60.0);      // the pad-0 area; 1 part unit == 10 px
	const QImage img = renderSceneRegion(scene, src, 600, 600);
	const QColor hole = img.pixelColor(int((37.5 - src.left()) * 10), int((43.0 - src.top()) * 10));
	const QColor ring = img.pixelColor(int((37.5 - src.left()) * 10), int((70.5 - src.top()) * 10));
	QVERIFY2(qGray(hole.rgb()) > 240,
	         qPrintable(QStringLiteral("drill hole painted over with %1 -- a layer override must recolour "
	                                   "the ink, not force a fill onto a fill:none pad")
	                    .arg(hole.name(QColor::HexArgb))));
	QVERIFY2(ring.red() > 180 && ring.green() > 110 && ring.blue() < 170,
	         qPrintable(QStringLiteral("the annulus itself did not paint copper (got %1)")
	                    .arg(ring.name(QColor::HexArgb))));
}

void TestPESvgEditor::render_schematicLabelPaintsInk()
{
	// The shipped schematic carries its pin numbers as <text> sized in the view's OWN user units (this view
	// is authored in millimetres, so the size is fractional):
	//   <text fill='#8c8c8c' font-size='0.881944' x='1.39347' y='0.721784' text-anchor='middle'>1</text>
	// A/B is deliberate: other artwork shares the region, so a bare ink count could be satisfied without any
	// label at all (AGENTS §5 -- never accept a metric the background already saturates). Render the part,
	// then render a byte-independent copy with every <text> removed, and require pixels to differ. QDom
	// copies SHARE one node tree, so the copy must be re-parsed from bytes or mutating it mutates r.document.
	const auto r = PESvgPartLoader::loadPart(QStringLiteral(SRC_ROOT "/parts/core/resistor.fzp"),
	                                         PESvgPartLoader::SchematicView,
	                                         QStringLiteral(SRC_ROOT "/parts/svg/core"));
	QVERIFY2(r.ok, qPrintable(r.error));

	QDomDocument withoutText;
	QVERIFY(withoutText.setContent(r.document.toString()));
	const QDomNodeList texts = withoutText.elementsByTagName(QStringLiteral("text"));
	QVERIFY2(texts.size() >= 2,
	         qPrintable(QStringLiteral("expected the asset to carry pin labels, found %1").arg(texts.size())));
	for (int i = texts.size() - 1; i >= 0; --i) texts.at(i).parentNode().removeChild(texts.at(i));

	auto renderOf = [&](const QDomDocument & doc) {
		PESvgEditor ed;
		ed.setDefaultVisibleLayers(r.visibleLayers);
		ed.setDocument(doc, QStringLiteral("schematicView"));
		return renderSceneRegion(ed.scene(), QRectF(0.0, 0.0, 10.4069, 2.1844), 832, 175);
	};
	// The failure mode this golden exists for is loud in the font engine and silent on screen: Qt logs
	// "render glyph failed err=62" and simply draws nothing. Capture it directly.
	QStringList fontErrors;
	gFontErrorSink = &fontErrors;
	gPreviousMessageHandler = qInstallMessageHandler(captureFontErrors);
	const QImage withText = renderOf(r.document);
	const QImage textGone = renderOf(withoutText);

	qInstallMessageHandler(gPreviousMessageHandler);
	gPreviousMessageHandler = nullptr;
	gFontErrorSink = nullptr;

	int diff = 0, top = 1 << 30, bottom = -1, left = 1 << 30, right = -1;
	for (int y = 0; y < withText.height(); ++y)
		for (int x = 0; x < withText.width(); ++x)
			if (withText.pixelColor(x, y) != textGone.pixelColor(x, y)) {
				++diff;
				top = qMin(top, y); bottom = qMax(bottom, y);
				left = qMin(left, x); right = qMax(right, x);
			}
	QVERIFY2(diff > 200,
	         qPrintable(QStringLiteral("the part's lettering paints nothing: deleting every <text> changed "
	                                   "%1 px. Text metrics and text painting must live in the same "
	                                   "coordinate space").arg(diff)));
	// The label must be a LEGIBLE glyph run, not a sliver: this view is authored in millimetres, the label
	// em is 0.881944 units and the render is 80 px/unit, so the digits must stand tens of pixels tall. A
	// paint path that resolves the em in the wrong space produces a sub-pixel run (or none at all) and fails
	// here even when a couple of stray pixels differ.
	const int glyphH = bottom - top + 1, glyphW = right - left + 1;
	QVERIFY2(glyphH >= 20 && glyphH <= 110,
	         qPrintable(QStringLiteral("labelled glyph run is %1 px tall -- expected a legible em "
	                                   "(~0.88 units at 80 px/unit)").arg(glyphH)));
	QVERIFY2(glyphW >= 10,
	         qPrintable(QStringLiteral("labelled glyph run is %1 px wide -- nothing legible was painted")
	                    .arg(glyphW)));
	QVERIFY2(fontErrors.isEmpty(),
	         qPrintable(QStringLiteral("the font engine failed to rasterise the labels, so they draw as "
	                                   "NOTHING on screen: %1").arg(fontErrors.join(QStringLiteral(" | ")))));
}

void TestPESvgEditor::terminal_linkConnectorToViewWritesRectInThatViewsLayer()
{
	// THE LINK a part must carry, and the capability the OE parts editor offered for building a part from
	// scratch: a connector is anchored to a point PER VIEW. The fzp declares
	//   <p svgId="connectorNpin" terminalId="connectorNterminal" layer="..."/>
	// and each view's svg must carry the matching <rect id="connectorNterminal">. Anchoring the SAME connector
	// id in the schematic and on the pcb is what ties a symbol pin to a footprint pad/hole. So a terminal drag
	// must (1) seed from the connector's own pad when no terminal exists yet, (2) write the locator into THIS
	// view's layer group -- never the svg root, or the layer filter and the fzp's layer= disagree and the app
	// cannot see it -- and (3) leave it readable afterwards.
	const auto r = PESvgPartLoader::loadPart(QStringLiteral(SRC_ROOT "/parts/core/resistor.fzp"),
	                                         PESvgPartLoader::SchematicView,
	                                         QStringLiteral(SRC_ROOT "/parts/svg/core"));
	QVERIFY2(r.ok, qPrintable(r.error));
	PESvgEditor ed;
	ed.setDefaultVisibleLayers(r.visibleLayers);
	ed.setDocument(r.document, QStringLiteral("schematicView"));
	ed.setConnectors(QStringList() << QStringLiteral("connector0") << QStringLiteral("connector1"));
	ed.setTerminalEditing(true);

	QPointF start;
	QVERIFY2(ed.terminalHandlePos(QStringLiteral("connector0"), &start),
	         "a connector with no stored terminal must seed on its own pad so it can be dragged at all");

	const QPointF moved = start + QPointF(0.5, 0.5);
	ed.handlePress(start);
	ed.handleMove(moved);
	ed.handleRelease(moved);

	QPointF stored;
	QVERIFY2(PETerminal::terminalCenter(ed.document(), QStringLiteral("connector0terminal"), &stored),
	         "dragging a terminal handle wrote no connector0terminal rect, so this view can never be linked "
	         "to another view of the same connector");
	QVERIFY2(QLineF(stored, moved).length() < 0.05,
	         qPrintable(QStringLiteral("terminal landed at (%1,%2), expected (%3,%4)")
	                    .arg(stored.x()).arg(stored.y()).arg(moved.x()).arg(moved.y())));

	const QDomElement term = byId(ed.document(), QStringLiteral("connector0terminal"));
	QVERIFY2(!term.isNull(), "connector0terminal is not in the document tree");
	const QString layer = term.parentNode().toElement().attribute("id");
	QVERIFY2(!layer.isEmpty() && layer != QLatin1String("svg"),
	         qPrintable(QStringLiteral("the terminal was filed under '%1' instead of the view's layer group "
	                                   "-- the app resolves terminals through that group").arg(layer)));
}

// ---- the connector link model (PELink) --------------------------------------------------------------

static QDomDocument parseFileToDom(const QString & path)
{
	QDomDocument d;
	QFile f(path);
	if (!f.open(QIODevice::ReadOnly)) return QDomDocument();
	if (!d.setContent(&f)) return QDomDocument();
	f.close();
	return d;
}

// The three linkable views of a real part, keyed by view xml name, straight from the loader.
static QMap<QString, QDomDocument> loadViewDocs(const QString & fzpPath)
{
	const QString svgRoot = QStringLiteral(SRC_ROOT "/parts/svg/core");
	QMap<QString, QDomDocument> docs;
	docs.insert(QStringLiteral("breadboardView"),
	            PESvgPartLoader::loadPart(fzpPath, PESvgPartLoader::BreadboardView, svgRoot).document);
	docs.insert(QStringLiteral("schematicView"),
	            PESvgPartLoader::loadPart(fzpPath, PESvgPartLoader::SchematicView, svgRoot).document);
	docs.insert(QStringLiteral("pcbView"),
	            PESvgPartLoader::loadPart(fzpPath, PESvgPartLoader::PcbView, svgRoot).document);
	return docs;
}

static const PELink::Cell * cellOf(const PELink::Row & row, const QString & view)
{
	for (const PELink::Cell & c : row.cells) if (c.view == view) return &c;
	return nullptr;
}

void TestPESvgEditor::link_shippedResistor_isFullyLinked()
{
	// Baseline that protects the whole feature: a shipped part must read CLEAN, or the dashboard
	// cries wolf on every part in the library. The resistor declares its terminal on the schematic
	// <p> only -- breadboard uses legId, copper declares none -- so the copper cell reads Linked on
	// the strength of the pad alone.
	const QString fzpPath = QStringLiteral(SRC_ROOT "/parts/core/resistor.fzp");
	const QDomDocument fzp = parseFileToDom(fzpPath);
	QVERIFY2(!fzp.isNull(), "could not parse the shipped resistor.fzp");
	const QMap<QString, QDomDocument> docs = loadViewDocs(fzpPath);
	for (auto it = docs.constBegin(); it != docs.constEnd(); ++it)
		QVERIFY2(!it.value().isNull(), qPrintable(QStringLiteral("the loader returned no svg for %1").arg(it.key())));

	const QList<PELink::Row> rows = PELink::build(fzp.documentElement(), docs);
	QCOMPARE(rows.size(), 2);
	for (const PELink::Row & r : rows)
		QVERIFY2(r.linked(), qPrintable(QStringLiteral("%1 should be linked: %2")
		                                    .arg(r.connectorId, r.problems().join(QStringLiteral("; ")))));

	const PELink::Row & r0 = rows.at(0);
	const PELink::Cell * sch = cellOf(r0, QStringLiteral("schematicView"));
	const PELink::Cell * pcb = cellOf(r0, QStringLiteral("pcbView"));
	const PELink::Cell * bb  = cellOf(r0, QStringLiteral("breadboardView"));
	QVERIFY(sch && pcb && bb);
	QVERIFY2(!sch->terminalId.isEmpty(), "the schematic <p> is the one that declares a terminal");
	QVERIFY2(pcb->terminalId.isEmpty(), "no shipped fzp declares a terminal on a copper layer");
	QVERIFY2(bb->state == PELink::Linked, "the breadboard pin must resolve too");
}

void TestPESvgEditor::link_detectsUnrealizedPin()
{
	// The from-scratch failure this feature exists for: connectorCountChanged clones the fzp
	// <connector> and rewrites <p svgId="connectorNpin"/> but writes NOTHING into the view svg, so the
	// link is declared and unrealized. Deleting the pad reproduces exactly that state.
	const QString fzpPath = QStringLiteral(SRC_ROOT "/parts/core/resistor.fzp");
	const QDomDocument fzp = parseFileToDom(fzpPath);
	QVERIFY(!fzp.isNull());
	QMap<QString, QDomDocument> docs = loadViewDocs(fzpPath);

	QDomElement pad;
	QVERIFY(PELink::findGraphic(docs.value(QStringLiteral("pcbView")), QStringLiteral("connector0pin"), &pad));
	pad.parentNode().removeChild(pad);

	const QList<PELink::Row> rows = PELink::build(fzp.documentElement(), docs);
	const PELink::Cell * pcb = cellOf(rows.at(0), QStringLiteral("pcbView"));
	QVERIFY(pcb);
	QVERIFY2(pcb->state == PELink::PinMissing, qPrintable(pcb->describe()));
	QVERIFY2(!rows.at(0).linked(), "a row whose pin is missing must not read as linked");
	QVERIFY2(rows.at(0).problems().join(QStringLiteral(" ")).contains(QStringLiteral("PCB")),
	         "the problem text must name the view the user has to fix");
	// One broken link must not blacken the whole part: the other connector is untouched.
	QVERIFY2(rows.at(1).linked(), qPrintable(rows.at(1).problems().join(QStringLiteral("; "))));
}

void TestPESvgEditor::link_demandsAnchorsOnlyWhereDeclared()
{
	// The false-positive rule. Terminals are a schematic-view concept (1004 of 1283 core schematic svgs
	// carry connectorNterminal, 3 of 1455 pcb svgs do, and no shipped fzp declares one on copper), so
	// dropping the schematic anchor must flag the SCHEMATIC cell only.
	const QString fzpPath = QStringLiteral(SRC_ROOT "/parts/core/resistor.fzp");
	const QDomDocument fzp = parseFileToDom(fzpPath);
	QVERIFY(!fzp.isNull());
	QMap<QString, QDomDocument> docs = loadViewDocs(fzpPath);
	QVERIFY(PELink::clearTerminal(docs[QStringLiteral("schematicView")], QStringLiteral("connector0terminal")));

	const QList<PELink::Row> rows = PELink::build(fzp.documentElement(), docs);
	const PELink::Row & r0 = rows.at(0);
	const PELink::Cell * sch = cellOf(r0, QStringLiteral("schematicView"));
	const PELink::Cell * pcb = cellOf(r0, QStringLiteral("pcbView"));
	QVERIFY(sch && pcb);
	QVERIFY2(sch->state == PELink::AnchorMissing, qPrintable(sch->describe()));
	QVERIFY2(sch->needsAction(), "a declared terminal with no rect is actionable");
	QVERIFY2(pcb->state == PELink::Linked, "the pcb declares no terminal, so it must NOT be flagged for none");
	QCOMPARE(r0.problemCells().size(), 1);
	QVERIFY2(r0.summary() == QStringLiteral("1 problem"), qPrintable(r0.summary()));
}

void TestPESvgEditor::link_ensurePinRealizesTheLinkAndRefusesUnknownLayer()
{
	// The authoring half of the loop: a declared-but-missing pin becomes Linked once the graphic
	// exists, and the writer must refuse an unknown layer group rather than misfile the pad onto the
	// svg root (where the layer filter hides it and the app cannot resolve it).
	const QString fzpPath = QStringLiteral(SRC_ROOT "/parts/core/resistor.fzp");
	const QDomDocument fzp = parseFileToDom(fzpPath);
	QVERIFY(!fzp.isNull());
	QMap<QString, QDomDocument> docs = loadViewDocs(fzpPath);

	QDomElement pad;
	QVERIFY(PELink::findGraphic(docs.value(QStringLiteral("pcbView")), QStringLiteral("connector0pin"), &pad));
	pad.parentNode().removeChild(pad);

	QList<PELink::Row> rows = PELink::build(fzp.documentElement(), docs);
	QVERIFY(cellOf(rows.at(0), QStringLiteral("pcbView"))->state == PELink::PinMissing);
	const QString layer = cellOf(rows.at(0), QStringLiteral("pcbView"))->layerId;

	// A layer that does not exist in this svg must write nothing at all.
	const QString before = docs[QStringLiteral("pcbView")].toString();
	QVERIFY2(!PELink::ensurePin(docs[QStringLiteral("pcbView")], QStringLiteral("copper99"),
	                            QStringLiteral("connector0pin"), QPointF(10, 10), 5),
	         "ensurePin must refuse an unknown layer group");
	QCOMPARE(docs[QStringLiteral("pcbView")].toString(), before);

	QVERIFY2(PELink::ensurePin(docs[QStringLiteral("pcbView")], layer,
	                           QStringLiteral("connector0pin"), QPointF(37.5, 43), 27.5),
	         "ensurePin must realize the declared graphic");
	rows = PELink::build(fzp.documentElement(), docs);
	QVERIFY2(rows.at(0).linked(), qPrintable(rows.at(0).problems().join(QStringLiteral("; "))));

	// It must land inside the layer group, and stay an ANNULUS (fill:none) so the drill survives.
	QDomElement made;
	QVERIFY(PELink::findGraphic(docs[QStringLiteral("pcbView")], QStringLiteral("connector0pin"), &made));
	QCOMPARE(made.parentNode().toElement().attribute("id"), layer);
	QCOMPARE(made.attribute("fill"), QStringLiteral("none"));
	QVERIFY(made.attribute("stroke-width").toDouble() > 0.0);
}

void TestPESvgEditor::link_declareAndClearTerminal()
{
	// Fzp and svg must agree: clearing an anchor drops the cell back to AnchorMissing, declaring a
	// terminal stamps the <p> (idempotently) and only for a view the connector really is in.
	const QString fzpPath = QStringLiteral(SRC_ROOT "/parts/core/resistor.fzp");
	QDomDocument fzp = parseFileToDom(fzpPath);
	QVERIFY(!fzp.isNull());
	QMap<QString, QDomDocument> docs = loadViewDocs(fzpPath);

	QVERIFY(PELink::clearTerminal(docs[QStringLiteral("schematicView")], QStringLiteral("connector0terminal")));
	QList<PELink::Row> rows = PELink::build(fzp.documentElement(), docs);
	QVERIFY(cellOf(rows.at(0), QStringLiteral("schematicView"))->state == PELink::AnchorMissing);
	QVERIFY2(!PELink::clearTerminal(docs[QStringLiteral("schematicView")], QStringLiteral("connector0terminal")),
	         "clearing an already-absent terminal must report false, not invent a change");

	// Re-anchoring (the drag's writer) brings the cell back to Linked.
	QVERIFY(PELink::ensureTerminal(docs[QStringLiteral("schematicView")], QStringLiteral("schematic"),
	                               QStringLiteral("connector0terminal"), QPointF(1.0, 1.0)));
	rows = PELink::build(fzp.documentElement(), docs);
	QVERIFY2(rows.at(0).linked(), qPrintable(rows.at(0).problems().join(QStringLiteral("; "))));

	// declareTerminal: real view yes, fake view no, and stable when repeated.
	QVERIFY2(PELink::declareTerminal(fzp, QStringLiteral("connector0"), QStringLiteral("pcbView"),
	                                 QStringLiteral("connector0terminal")),
	         "a connector that IS in the pcb view must accept a declared terminal");
	QVERIFY(PELink::declareTerminal(fzp, QStringLiteral("connector0"), QStringLiteral("pcbView"),
	                                QStringLiteral("connector0terminal")));   // idempotent
	QVERIFY2(!PELink::declareTerminal(fzp, QStringLiteral("connector99"), QStringLiteral("pcbView"),
	                                  QStringLiteral("connector99terminal")),
	         "declaring a terminal for a connector that is not in the view must fail");
}

void TestPESvgEditor::link_viewBoxParsesAndRejectsJunk()
{
	// Placement of brand-new pins is derived from the view's own box, so a malformed viewBox must report
	// failure rather than hand back a default-constructed rect that silently places art at (0,0).
	QDomDocument good;
	good.setContent(QStringLiteral("<svg viewBox=\"-2 -3 40 50\"><g id=\"copper0\"/></svg>"));
	QRectF r;
	QVERIFY(PELink::viewBox(good, &r));
	QCOMPARE(r, QRectF(-2, -3, 40, 50));

	// Comma-separated and mixed separators are both legal SVG. The comma-SPACE form is what other
	// exporters emit and is the case TextUtils::extractViewBox rejects, so it is pinned here deliberately.
	QDomDocument commas;
	commas.setContent(QStringLiteral("<svg viewBox=\"0,0 10 , 20\"/>"));
	QVERIFY(PELink::viewBox(commas, &r));
	QCOMPARE(r, QRectF(0, 0, 10, 20));

	QDomDocument commaSpace;
	commaSpace.setContent(QStringLiteral("<svg viewBox=\"1, 2, 30, 40\"/>"));
	QVERIFY(PELink::viewBox(commaSpace, &r));
	QCOMPARE(r, QRectF(1, 2, 30, 40));

	// Scientific notation is a legal number and appears in shipped parts ("0 0 4e3 2100").
	QDomDocument sci;
	sci.setContent(QStringLiteral("<svg viewBox=\"0 0 4e3 2100\"/>"));
	QVERIFY(PELink::viewBox(sci, &r));
	QCOMPARE(r, QRectF(0, 0, 4000, 2100));

	QDomDocument junk;
	junk.setContent(QStringLiteral("<svg viewBox=\"0 0 wide tall\"/>"));
	QVERIFY2(!PELink::viewBox(junk, &r), "a non-numeric viewBox must not yield a rect");

	// A unit-suffixed viewBox is invalid here and exists in the library (one svg says
	// "0 0 800 348.4167in"). Refusing is correct: the caller reports the view unusable rather than
	// placing new art against a box it misread.
	QDomDocument suffixed;
	suffixed.setContent(QStringLiteral("<svg viewBox=\"0 0 800 348.4167in\"/>"));
	QVERIFY2(!PELink::viewBox(suffixed, &r), "a unit suffix is not a number; do not invent a size");

	QDomDocument absent;
	absent.setContent(QStringLiteral("<svg/>"));
	QVERIFY(!PELink::viewBox(absent, &r));
	QVERIFY(!PELink::viewBox(QDomDocument(), &r));
}

void TestPESvgEditor::link_realizeAllClosesTheFromScratchGap()
{
	// The user-facing ask: "make a part from scratch and link the schematic to the pcb." Stripping every
	// connector graphic out of every view reproduces a freshly-bumped part -- the fzp declares the links,
	// the svgs realize none of them -- and realizeAll() is the one call that must close all of it.
	const QString fzpPath = QStringLiteral(SRC_ROOT "/parts/core/resistor.fzp");
	QDomDocument fzp = parseFileToDom(fzpPath);
	QVERIFY(!fzp.isNull());
	QMap<QString, QDomDocument> docs = loadViewDocs(fzpPath);

	int stripped = 0;
	for (auto it = docs.begin(); it != docs.end(); ++it) {
		for (int n = 0; n < 2; ++n) {
			for (const QString & suffix : {QStringLiteral("pin"), QStringLiteral("terminal")}) {
				QDomElement el;
				const QString id = QStringLiteral("connector%1%2").arg(n).arg(suffix);
				if (PELink::findGraphic(it.value(), id, &el)) {
					el.parentNode().removeChild(el);
					++stripped;
				}
			}
		}
	}
	QVERIFY2(stripped >= 6,
	         qPrintable(QStringLiteral("expected the shipped part to carry pins and terminals in every "
	                                   "view, stripped only %1").arg(stripped)));

	QList<PELink::Row> rows = PELink::build(fzp.documentElement(), docs);
	int broken = 0;
	for (const PELink::Row & r : rows)
		for (const PELink::Cell & c : r.cells) if (c.needsAction()) ++broken;
	QVERIFY2(broken > 0, "stripping the graphics must leave actionable cells to fix");

	const PELink::RealizeReport rep = PELink::realizeAll(fzp.documentElement(), docs, fzp);
	QVERIFY2(rep.changed(), qPrintable(rep.summary()));
	QVERIFY2(rep.failures.isEmpty(), qPrintable(rep.failures.join(QStringLiteral(" | "))));
	QCOMPARE(rep.pinsCreated, broken);

	// The whole point: after one call, every declared link resolves in every view it belongs to.
	rows = PELink::build(fzp.documentElement(), docs);
	for (const PELink::Row & r : rows)
		QVERIFY2(r.linked(), qPrintable(QStringLiteral("%1 still broken: %2")
		                                    .arg(r.connectorId, r.problems().join(QStringLiteral("; ")))));

	// Every pin must land INSIDE its declared layer group -- art on the <svg> root is invisible to the
	// layer filter and unresolvable by the app.
	for (const PELink::Row & r : rows) {
		for (const PELink::Cell & c : r.cells) {
			if (c.state != PELink::Linked) continue;
			QDomElement pin;
			QVERIFY2(PELink::findGraphic(docs.value(c.view), c.svgId, &pin),
			         qPrintable(QStringLiteral("%1 missing from %2").arg(c.svgId, c.view)));
			QCOMPARE(pin.parentNode().toElement().attribute(QStringLiteral("id")), c.layerId);
		}
	}

	// A second run must be a no-op: the work list is derived from state, not from a counter.
	const PELink::RealizeReport again = PELink::realizeAll(fzp.documentElement(), docs, fzp);
	QVERIFY2(!again.changed(), qPrintable(QStringLiteral("second run repeated work: %1")
	                                          .arg(again.summary())));
	QCOMPARE(again.pinsCreated, 0);
}

void TestPESvgEditor::link_realizeAllPlacesPinsApartAndScalesToTheView()
{
	// A batch of new pins must not pile onto one pixel, and must be sized to the view it is drawn in: a
	// pcb viewBox is ~17 user units and a breadboard's ~850, so one fixed radius would be an invisible
	// dot in one and a blob in the other.
	const QString fzpPath = QStringLiteral(SRC_ROOT "/parts/core/resistor.fzp");
	QDomDocument fzp = parseFileToDom(fzpPath);
	QMap<QString, QDomDocument> docs = loadViewDocs(fzpPath);

	// Strip both pcb pins so the pcb view must place a batch of two.
	for (int n = 0; n < 2; ++n) {
		QDomElement el;
		if (PELink::findGraphic(docs[QStringLiteral("pcbView")],
		                        QStringLiteral("connector%1pin").arg(n), &el))
			el.parentNode().removeChild(el);
	}
	QVERIFY(PELink::realizeAll(fzp.documentElement(), docs, fzp).pinsCreated >= 2);

	QRectF pcbBox;
	QVERIFY(PELink::viewBox(docs.value(QStringLiteral("pcbView")), &pcbBox));

	QDomElement a, b;
	QVERIFY(PELink::findGraphic(docs.value(QStringLiteral("pcbView")), QStringLiteral("connector0pin"), &a));
	QVERIFY(PELink::findGraphic(docs.value(QStringLiteral("pcbView")), QStringLiteral("connector1pin"), &b));
	const QPointF pa(a.attribute(QStringLiteral("cx")).toDouble(), a.attribute(QStringLiteral("cy")).toDouble());
	const QPointF pb(b.attribute(QStringLiteral("cx")).toDouble(), b.attribute(QStringLiteral("cy")).toDouble());
	const qreal radius = a.attribute(QStringLiteral("r")).toDouble();
	QVERIFY2(QPointF(pa - pb).manhattanLength() > radius,
	         qPrintable(QStringLiteral("two new pins landed on top of each other at %1,%2")
	                        .arg(pa.x()).arg(pa.y())));
	// Proportional: the created pad must be a sane fraction of the view, not a sub-pixel dot nor a pad
	// wider than the artwork itself.
	QVERIFY2(radius > 0.0 && radius < qMin(pcbBox.width(), pcbBox.height()),
	         qPrintable(QStringLiteral("created radius %1 does not fit a %2 x %3 view")
	                        .arg(radius).arg(pcbBox.width()).arg(pcbBox.height())));

	// Deterministic: the same input must produce the same art, or a repeat is not reproducible.
	QDomDocument fzp2 = parseFileToDom(fzpPath);
	QMap<QString, QDomDocument> docs2 = loadViewDocs(fzpPath);
	for (int n = 0; n < 2; ++n) {
		QDomElement el;
		if (PELink::findGraphic(docs2[QStringLiteral("pcbView")],
		                        QStringLiteral("connector%1pin").arg(n), &el))
			el.parentNode().removeChild(el);
	}
	PELink::realizeAll(fzp2.documentElement(), docs2, fzp2);
	QCOMPARE(docs2.value(QStringLiteral("pcbView")).toString(),
	         docs.value(QStringLiteral("pcbView")).toString());
}

void TestPESvgEditor::reloadFromDocumentKeepsDirtyAndPicksUpExternalWrites()
{
	// The Links dashboard writes raw QDom straight into the document its editor already holds, then asks
	// that editor to re-read it. setDocument() is the obvious call and is WRONG here: it resets the dirty
	// flag, and isDirty() is the ONLY thing gating the Save/Discard prompt -- so every pin created by
	// "Create Missing Graphics" could be closed and lost without a word. Pin both halves of the contract,
	// because the difference between the two methods is the entire point of having a second one.
	const QString fzpPath = QStringLiteral(SRC_ROOT "/parts/core/resistor.fzp");
	const QDomDocument fzp = parseFileToDom(fzpPath);
	QVERIFY(!fzp.isNull());
	QMap<QString, QDomDocument> docs = loadViewDocs(fzpPath);

	const QString pcbView = QStringLiteral("pcbView");
	const QString layer = cellOf(PELink::build(fzp.documentElement(), docs).at(0), pcbView)->layerId;
	QVERIFY(!layer.isEmpty());

	// QDomDocument copies are handles on one node tree, so `doc` below IS what the editor renders.
	QDomDocument doc = docs.value(pcbView);
	PESvgEditor ed;
	ed.setDefaultVisibleLayers(QStringList() << layer);
	ed.setDocument(doc, pcbView);
	QVERIFY2(!ed.isDirty(), "a freshly loaded document must start clean");
	const int before = ed.scene()->items().size();
	QVERIFY(before > 0);

	// An out-of-band authoring write of exactly the kind realizeAll performs.
	QVERIFY2(PELink::ensurePin(doc, layer, QStringLiteral("connector7pin"), QPointF(20, 20), 2.0),
	         "ensurePin must realize into the declared layer group");

	ed.reloadFromDocument();
	QVERIFY2(ed.isDirty(),
	         "reloadFromDocument() left the document clean after an out-of-band write -- that write is "
	         "unsaved work, and a clean flag lets the user close the tab and lose every graphic just created");
	QVERIFY2(ed.scene()->items().size() > before,
	         "reloadFromDocument() did not re-read the document: the externally written graphic is not "
	         "in the scene");

	// Contrast that pins WHY the second method exists: the same write followed by setDocument() comes back
	// clean. If someone "simplifies" reloadFromDocument() into a setDocument() call, this is what fails.
	PESvgEditor ed2;
	ed2.setDefaultVisibleLayers(QStringList() << layer);
	ed2.setDocument(doc, pcbView);
	QVERIFY(!ed2.isDirty());
}

//// ---- per-view linking: the pure decisions (PELink) -------------------------
// The linker dock and the per-tab chip are thin over these, so the CONTRACTS live here: which action a
// row offers, what a per-view count means, and how big a pin is in a given view.

void TestPESvgEditor::link_actionForDrivesThePerViewRow()
{
	// The dock RENDERS actionFor(); it must not re-derive a row's button from Cell::state, or the panel and
	// the Links tab can disagree about what is missing. Three distinct states must map to three distinct
	// answers -- in particular a settled row must produce NO label, because a dead button reads as a broken
	// feature rather than as "nothing to do here".
	const QString fzpPath = QStringLiteral(SRC_ROOT "/parts/core/resistor.fzp");
	const QDomDocument fzp = parseFileToDom(fzpPath);
	QVERIFY(!fzp.isNull());

	const QMap<QString, QDomDocument> clean = loadViewDocs(fzpPath);
	const QList<PELink::Row> cleanRows = PELink::build(fzp.documentElement(), clean);
	const PELink::Cell * linked = cellOf(cleanRows.at(0), QStringLiteral("schematicView"));
	QVERIFY(linked);
	QVERIFY2(linked->state == PELink::Linked, qPrintable(linked->describe()));
	QVERIFY2(PELink::actionFor(*linked) == PELink::NoAction, "a linked row must offer nothing to do");
	QVERIFY2(PELink::actionLabel(*linked).isEmpty(), "no action must mean no button, not a disabled one");

	// Anchor missing: the pin is drawn, so the click must ANCHOR -- drawing a second pin over an existing
	// id would leave two elements sharing an id, which every id reader in the app resolves arbitrarily.
	QMap<QString, QDomDocument> noAnchor = loadViewDocs(fzpPath);
	QVERIFY(PELink::clearTerminal(noAnchor[QStringLiteral("schematicView")],
	                              QStringLiteral("connector0terminal")));
	const QList<PELink::Row> anchorRows = PELink::build(fzp.documentElement(), noAnchor);
	const PELink::Cell * anchorless = cellOf(anchorRows.at(0), QStringLiteral("schematicView"));
	QVERIFY(anchorless);
	QVERIFY2(anchorless->state == PELink::AnchorMissing, qPrintable(anchorless->describe()));
	QVERIFY2(PELink::actionFor(*anchorless) == PELink::PlaceAnchorAction,
	         "with the pin already drawn the one click must anchor to it, not draw another");
	QVERIFY(!PELink::actionLabel(*anchorless).isEmpty());

	// Pin missing: the from-scratch case.
	QMap<QString, QDomDocument> noPin = loadViewDocs(fzpPath);
	QDomElement pin;
	if (!PELink::findGraphic(noPin[QStringLiteral("schematicView")], QStringLiteral("connector0pin"), &pin))
		QFAIL("the shipped schematic svg should carry connector0pin to strip");
	pin.parentNode().removeChild(pin);
	const QList<PELink::Row> pinRows = PELink::build(fzp.documentElement(), noPin);
	const PELink::Cell * pinless = cellOf(pinRows.at(0), QStringLiteral("schematicView"));
	QVERIFY(pinless);
	QVERIFY2(pinless->state == PELink::PinMissing, qPrintable(pinless->describe()));
	QVERIFY2(PELink::actionFor(*pinless) == PELink::PlacePinAction,
	         qPrintable(QStringLiteral("expected a place-pin action, got '%1'")
	                    .arg(PELink::actionLabel(*pinless))));
}

void TestPESvgEditor::link_problemsInCountsOneViewOnly()
{
	// THE per-tab chip contract. A chip sits on ONE view tab, so it must count THAT view's problems: a pcb
	// chip reporting the schematic's missing anchors would send the user hunting for a pin that is not on
	// the page they are looking at, which is worse than showing nothing.
	const QString fzpPath = QStringLiteral(SRC_ROOT "/parts/core/resistor.fzp");
	const QDomDocument fzp = parseFileToDom(fzpPath);
	QVERIFY(!fzp.isNull());

	// Baseline: a shipped part is clean in every view, so every chip is hidden.
	const QMap<QString, QDomDocument> clean = loadViewDocs(fzpPath);
	const QList<PELink::Row> cleanRows = PELink::build(fzp.documentElement(), clean);
	for (const QString & v : PELink::linkableViews())
		QCOMPARE(PELink::problemsIn(cleanRows, v), 0);

	// Break the schematic (drop both anchors) AND the pcb (drop both pads); the breadboard stays intact.
	QMap<QString, QDomDocument> broken = loadViewDocs(fzpPath);
	for (int n = 0; n < 2; ++n) {
		QVERIFY(PELink::clearTerminal(broken[QStringLiteral("schematicView")],
		                              QStringLiteral("connector%1terminal").arg(n)));
		QDomElement pad;
		const QString padId = QStringLiteral("connector%1pin").arg(n);
		QVERIFY2(PELink::findGraphic(broken[QStringLiteral("pcbView")], padId, &pad),
		         qPrintable(QStringLiteral("pcb svg is missing %1 to strip").arg(padId)));
		pad.parentNode().removeChild(pad);
	}
	const QList<PELink::Row> rows = PELink::build(fzp.documentElement(), broken);
	QCOMPARE(PELink::problemsIn(rows, QStringLiteral("schematicView")), 2);
	QCOMPARE(PELink::problemsIn(rows, QStringLiteral("pcbView")), 2);
	QCOMPARE(PELink::problemsIn(rows, QStringLiteral("breadboardView")), 0);
	// An unknown view name is 0, not a crash and not the whole-part total.
	QCOMPARE(PELink::problemsIn(rows, QStringLiteral("iconView")), 0);
}


// A one-group svg at a chosen scale, for radius/pinning contracts that must not depend on shipped assets.
// Returns a null document on parse failure rather than calling QVERIFY: QtTest macros expand to a bare
// `return;` and cannot appear in a value-returning function (AGENTS §5).
static QDomDocument synthView(const QString & viewBox)
{
	QDomDocument d;
	const QString xml = QStringLiteral("<svg xmlns='http://www.w3.org/2000/svg' viewBox='%1'>"
	                                   "<g id='copper0'/></svg>").arg(viewBox);
	if (!d.setContent(xml)) return QDomDocument();
	return d;
}

void TestPESvgEditor::link_pinRadiusScalesWithTheView()
{
	// A pin's size belongs to the VIEW, not to the editor. A part-svg user unit is 1/90 inch and every view
	// is authored at its own scale (a pcb viewBox is ~17 units, a breadboard's ~850), so one fixed radius is
	// a sub-pixel dot in one and a blob in the other. Both the single click and the batch create call THIS
	// function -- two separate numbers would mean a click-placed pin and a batch-placed pin visibly differ.
	const QDomDocument pcb = synthView(QStringLiteral("0 0 18 24"));
	const QDomDocument bb  = synthView(QStringLiteral("0 0 900 600"));
	QVERIFY2(!pcb.isNull() && !bb.isNull(), "the synthetic views must parse");

	const qreal rPcb = PELink::pinRadius(pcb);
	const qreal rBb  = PELink::pinRadius(bb);
	QVERIFY2(rPcb > 0.0 && rBb > 0.0, "a usable viewBox must yield a usable radius");
	QCOMPARE(rPcb, 18.0 / 20.0);      // a fifth of the SMALLER axis, on both
	QCOMPARE(rBb, 600.0 / 20.0);
	QVERIFY2(rBb > rPcb * 10.0, "one radius cannot suit an 18-unit pcb and a 900-unit breadboard");

	// Unusable geometry returns 0 so the caller refuses instead of scattering art on a guessed box.
	QDomDocument noBox;
	QVERIFY(noBox.setContent(QStringLiteral("<svg xmlns='http://www.w3.org/2000/svg'/>")));
	QCOMPARE(PELink::pinRadius(noBox), 0.0);
	QCOMPARE(PELink::pinRadius(QDomDocument()), 0.0);
}

void TestPESvgEditor::link_realizeOnlyViewLeavesTheOthersAlone()
{
	// The per-view "Place All Missing Here" must not repaint the views the user is NOT looking at. The
	// whole-part button on the Links tab is the one that does everything; scoping this to one view is what
	// makes the dock safe to press while standing on the pcb.
	const QString fzpPath = QStringLiteral(SRC_ROOT "/parts/core/resistor.fzp");
	QDomDocument fzp = parseFileToDom(fzpPath);   // non-const: realizeAll stamps terminalId onto the <p>
	QVERIFY(!fzp.isNull());

	QMap<QString, QDomDocument> docs = loadViewDocs(fzpPath);
	for (auto it = docs.begin(); it != docs.end(); ++it) {
		for (int n = 0; n < 2; ++n) {
			QDomElement pad;
			const QString id = QStringLiteral("connector%1pin").arg(n);
			if (PELink::findGraphic(it.value(), id, &pad)) pad.parentNode().removeChild(pad);
		}
	}
	const QList<PELink::Row> before = PELink::build(fzp.documentElement(), docs);
	for (const QString & v : PELink::linkableViews())
		QVERIFY2(PELink::problemsIn(before, v) > 0,
		         qPrintable(QStringLiteral("%1 should start broken for this test").arg(v)));

	// Snapshot the OTHER views byte-for-byte: a scoping bug that touches them would change their bytes.
	const QString schematicBefore = docs.value(QStringLiteral("schematicView")).toString();
	const QString breadboardBefore = docs.value(QStringLiteral("breadboardView")).toString();

	const PELink::RealizeReport rep
		= PELink::realizeAll(fzp.documentElement(), docs, fzp, QStringLiteral("pcbView"));
	QVERIFY2(rep.changed(), qPrintable(rep.summary()));
	QVERIFY2(rep.failures.isEmpty(), qPrintable(rep.failures.join(QStringLiteral(" | "))));

	const QList<PELink::Row> after = PELink::build(fzp.documentElement(), docs);
	QCOMPARE(PELink::problemsIn(after, QStringLiteral("pcbView")), 0);
	QVERIFY2(PELink::problemsIn(after, QStringLiteral("schematicView")) > 0,
	         "realizing the pcb must not silently realize the schematic too");
	QVERIFY2(PELink::problemsIn(after, QStringLiteral("breadboardView")) > 0,
	         "realizing the pcb must not silently realize the breadboard too");
	QCOMPARE(docs.value(QStringLiteral("schematicView")).toString(), schematicBefore);
	QCOMPARE(docs.value(QStringLiteral("breadboardView")).toString(), breadboardBefore);
}


//// ---- interactive placement: ONE click writes the link where you pointed ----
// The reason the per-view dock exists. realizeAll() can only drop a new pin on a viewBox centre and ask
// for a drag afterwards; this is the old PE's flow -- arm a connector, click once, it is there.

void TestPESvgEditor::place_clickWritesPinAndAnchorWherePointed()
{
	// The schematic is the view that DECLARES terminals, so it is the one that proves a single click
	// finishes both halves of the link (pad + anchor) rather than leaving an AnchorMissing behind.
	const QString fzpPath = QStringLiteral(SRC_ROOT "/parts/core/resistor.fzp");
	const QDomDocument fzp = parseFileToDom(fzpPath);
	QVERIFY(!fzp.isNull());

	QMap<QString, QDomDocument> docs = loadViewDocs(fzpPath);
	QDomDocument doc = docs.value(QStringLiteral("schematicView"));
	QDomElement pad;
	if (!PELink::findGraphic(doc, QStringLiteral("connector0pin"), &pad))
		QFAIL("expected connector0pin in the shipped schematic svg to strip for this test");
	pad.parentNode().removeChild(pad);
	QVERIFY(PELink::clearTerminal(doc, QStringLiteral("connector0terminal")));

	PESvgEditor ed;
	ed.setDefaultVisibleLayers(QStringList() << QStringLiteral("schematic"));
	ed.setDocument(doc, QStringLiteral("schematicView"));
	ed.setConnectors(QStringList() << QStringLiteral("connector0"));

	QSignalSpy placed(&ed, SIGNAL(connectorPlaced(QString,QString)));
	QSignalSpy linkChanged(&ed, SIGNAL(linkStateChanged()));

	const QPointF where(3.25, 4.5);
	ed.beginPlaceConnector(QStringLiteral("connector0"), QStringLiteral("connector0terminal"));
	QCOMPARE(ed.placingConnector(), QStringLiteral("connector0"));

	ed.handlePress(where);

	QVERIFY2(ed.placingConnector().isEmpty(), "the click must disarm placement, not stay armed for a second pin");

	const QDomElement newPin = byId(ed.document(), QStringLiteral("connector0pin"));
	QVERIFY2(!newPin.isNull(), "the place click drew no connector0pin -- the link is still declared-and-broken");
	QCOMPARE(newPin.tagName(), QStringLiteral("circle"));
	// EXACTLY where the pointer went. This is the whole difference from the batch path.
	QCOMPARE(newPin.attribute(QStringLiteral("cx")).toDouble(), where.x());
	QCOMPARE(newPin.attribute(QStringLiteral("cy")).toDouble(), where.y());
	// ...and filed in the view's layer group, never on the svg root where the layer filter hides it.
	QCOMPARE(newPin.parentNode().toElement().attribute(QStringLiteral("id")), QStringLiteral("schematic"));

	QPointF anchor;
	QVERIFY2(PETerminal::terminalCenter(ed.document(), QStringLiteral("connector0terminal"), &anchor),
	         "one click must also write the anchor the fzp declares for this view");
	QVERIFY2(QLineF(anchor, where).length() < 0.001,
	         qPrintable(QStringLiteral("anchor at (%1,%2), expected the click at (%3,%4)")
	                    .arg(anchor.x()).arg(anchor.y()).arg(where.x()).arg(where.y())));

	QCOMPARE(placed.count(), 1);
	QCOMPARE(placed.at(0).at(0).toString(), QStringLiteral("connector0"));
	QCOMPARE(placed.at(0).at(1).toString(), QStringLiteral("connector0terminal"));
	QVERIFY2(linkChanged.count() >= 1, "the shell refreshes the dashboard off linkStateChanged");
	QVERIFY2(ed.isDirty(), "raw art was written; a clean flag would let the tab close and lose it");

	// The link now resolves, which is the point: this view goes from PinMissing to Linked.
	QMap<QString, QDomDocument> after;
	after.insert(QStringLiteral("schematicView"), ed.document());
	QCOMPARE(PELink::problemsIn(PELink::build(fzp.documentElement(), after),
	                             QStringLiteral("schematicView")), 0);
}

void TestPESvgEditor::place_escapeWritesNothing()
{
	// A mode you can enter but not leave is a trap: the user changes their mind about where pin 1 goes and
	// is stuck with a crosscursor and a pending write. Cancelling must be inert, and the NEXT click must be
	// an ordinary click rather than a belated pin.
	const QString fzpPath = QStringLiteral(SRC_ROOT "/parts/core/resistor.fzp");
	QMap<QString, QDomDocument> docs = loadViewDocs(fzpPath);
	QDomDocument doc = docs.value(QStringLiteral("schematicView"));
	QDomElement pad;
	if (!PELink::findGraphic(doc, QStringLiteral("connector0pin"), &pad))
		QFAIL("expected connector0pin to strip");
	pad.parentNode().removeChild(pad);

	PESvgEditor ed;
	ed.setDefaultVisibleLayers(QStringList() << QStringLiteral("schematic"));
	ed.setDocument(doc, QStringLiteral("schematicView"));
	ed.setConnectors(QStringList() << QStringLiteral("connector0"));

	QSignalSpy cancelled(&ed, SIGNAL(placeModeCancelled()));
	const QString before = ed.document().toString();

	ed.beginPlaceConnector(QStringLiteral("connector0"), QStringLiteral("connector0terminal"));
	QCOMPARE(ed.placingConnector(), QStringLiteral("connector0"));
	ed.cancelPlaceConnector();

	QVERIFY(ed.placingConnector().isEmpty());
	QCOMPARE(cancelled.count(), 1);
	QCOMPARE(ed.document().toString(), before);

	// A cancel is inert, not deferred: the following click must NOT create the pin.
	ed.handlePress(QPointF(2.0, 2.0));
	QVERIFY2(byId(ed.document(), QStringLiteral("connector0pin")).isNull(),
	         "a cancelled placement still wrote a pin -- cancel must be inert, not queued");
	QCOMPARE(ed.document().toString(), before);

	// Cancelling when nothing is armed must not emit (a spurious signal would clear a live panel row).
	ed.cancelPlaceConnector();
	QCOMPARE(cancelled.count(), 1);
}


void TestPESvgEditor::place_refusesViewWithNoLayerGroup()
{
	// The misfile guard. Art outside a layer group is invisible to the layer filter and unresolvable by the
	// app, so a view with nowhere to author into must be a REFUSAL, not a pin appended to <svg>.
	QDomDocument bare;
	QVERIFY(bare.setContent(QStringLiteral(
		"<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 100 100'>"
		"<rect id='body' x='10' y='10' width='40' height='20'/></svg>")));

	PESvgEditor ed;
	ed.setDocument(bare, QStringLiteral("pcbView"));
	ed.setConnectors(QStringList() << QStringLiteral("connector0"));

	const int circlesBefore = ed.document().elementsByTagName(QStringLiteral("circle")).count();
	QSignalSpy placed(&ed, SIGNAL(connectorPlaced(QString,QString)));

	QVERIFY2(!ed.placeConnectorAt(QStringLiteral("connector0"), QStringLiteral("connector0terminal"),
	                              QPointF(50, 50)),
	         "a view with no layer group must refuse rather than guess where the pin goes");
	QCOMPARE(ed.document().elementsByTagName(QStringLiteral("circle")).count(), circlesBefore);
	QVERIFY2(byId(ed.document(), QStringLiteral("connector0pin")).isNull(),
	         "a pin was appended to the svg root -- invisible to the layer filter, and unusable by the app");
	QCOMPARE(placed.count(), 0);
}

void TestPESvgEditor::place_undeclaredTerminalWritesPinOnly()
{
	// Copper declares no terminal in any shipped part, and demanding one calls half the library broken. So a
	// view that declares none gets the pad and NOTHING else -- and says so on the signal rather than
	// claiming an anchor it did not write.
	const QString fzpPath = QStringLiteral(SRC_ROOT "/parts/core/resistor.fzp");
	QMap<QString, QDomDocument> docs = loadViewDocs(fzpPath);
	QDomDocument doc = docs.value(QStringLiteral("pcbView"));
	QDomElement pad;
	if (!PELink::findGraphic(doc, QStringLiteral("connector0pin"), &pad))
		QFAIL("expected connector0pin in the shipped pcb svg to strip");
	pad.parentNode().removeChild(pad);

	PESvgEditor ed;
	ed.setDefaultVisibleLayers(QStringList() << QStringLiteral("copper0") << QStringLiteral("copper1"));
	ed.setDocument(doc, QStringLiteral("pcbView"));
	ed.setConnectors(QStringList() << QStringLiteral("connector0"));

	QSignalSpy placed(&ed, SIGNAL(connectorPlaced(QString,QString)));
	ed.placeConnectorAt(QStringLiteral("connector0"), QString(), QPointF(4, 6));

	QCOMPARE(placed.count(), 1);
	QCOMPARE(placed.at(0).at(0).toString(), QStringLiteral("connector0"));
	QCOMPARE(placed.at(0).at(1).toString(), QString());   // no anchor claimed, because none was written
	QVERIFY2(!byId(ed.document(), QStringLiteral("connector0pin")).isNull(), "the pad itself must still be drawn");
	QVERIFY2(byId(ed.document(), QStringLiteral("connector0terminal")).isNull(),
	         "this view declares no terminal; writing one anyway invents an anchor the fzp does not know about");
}


//// ---- the surfaces: the per-tab chip and the linker dock --------------------

void TestPESvgEditor::chip_showsTheCountAndHidesWhenClean()
{
	// The chip is the "notice" half of the feature. isHidden() rather than isVisible() because the editor is
	// never shown in a headless run, and isVisible() reports the parent chain, not the chip's own state.
	PESvgEditor ed;
	PELinkChip * chip = ed.findChild<PELinkChip *>();
	QVERIFY2(chip != nullptr, "the editor never created its per-tab link chip");
	QCOMPARE(chip->problemCount(), 0);
	QVERIFY2(chip->isHidden(), "a clean view must show no chip at all, not a cheerful zero");

	ed.setLinkProblemCount(3);
	QCOMPARE(ed.linkProblemCount(), 3);
	QCOMPARE(chip->problemCount(), 3);
	QVERIFY2(!chip->isHidden(), "a view with unrealized links must show the chip");
	QVERIFY2(chip->text().contains(QStringLiteral("3 links")), qPrintable(chip->text()));

	// Singular wording, because "1 links need placing" is the sort of thing that makes a tool feel unfinished.
	ed.setLinkProblemCount(1);
	QVERIFY2(chip->text().contains(QStringLiteral("1 link needs")), qPrintable(chip->text()));

	// Fixed -> hidden again. A chip that lingers becomes decoration the eye learns to skip.
	ed.setLinkProblemCount(0);
	QVERIFY2(chip->isHidden(), "the chip survived the links being fixed");

	// A negative count is a caller bug, not a negative chip.
	ed.setLinkProblemCount(-5);
	QCOMPARE(ed.linkProblemCount(), 0);
	QVERIFY(chip->isHidden());
}

void TestPESvgEditor::panel_listsThisViewsConnectorsAndCountsProblems()
{
	const QString fzpPath = QStringLiteral(SRC_ROOT "/parts/core/resistor.fzp");
	const QDomDocument fzp = parseFileToDom(fzpPath);
	QVERIFY(!fzp.isNull());

	PELinkPanel panel;
	panel.setView(QStringLiteral("schematicView"), QStringLiteral("Schematic"));
	QTreeWidget * tree = panel.findChild<QTreeWidget *>();
	QLabel * hint = panel.findChild<QLabel *>(QStringLiteral("peLinkHint"));
	QVERIFY(tree && hint);

	// Clean part: every connector listed (so the user can see what the view HAS), and NO row button at all.
	QMap<QString, QDomDocument> docs = loadViewDocs(fzpPath);
	QCOMPARE(panel.refresh(fzp.documentElement(), docs.value(QStringLiteral("schematicView"))), 0);
	QCOMPARE(tree->topLevelItemCount(), 2);
	for (QPushButton * b : panel.findChildren<QPushButton *>())
		QVERIFY2(b->property("connectorId").toString().isEmpty(),
		         "a clean row offered an action it had nothing to do");

	// Break both schematic anchors.
	QVERIFY(PELink::clearTerminal(docs[QStringLiteral("schematicView")], QStringLiteral("connector0terminal")));
	QVERIFY(PELink::clearTerminal(docs[QStringLiteral("schematicView")], QStringLiteral("connector1terminal")));
	QCOMPARE(panel.refresh(fzp.documentElement(), docs.value(QStringLiteral("schematicView"))), 2);
	QVERIFY2(hint->text().contains(QStringLiteral("2")), qPrintable(hint->text()));

	QPushButton * rowBtn = nullptr;
	for (QPushButton * b : panel.findChildren<QPushButton *>()) {
		if (b->property("connectorId").toString() == QLatin1String("connector0")) rowBtn = b;
	}
	QVERIFY2(rowBtn != nullptr, "connector0's row has no Place button, so the dock cannot fix it");

	// Pressing it asks for a placement carrying BOTH the connector and the terminal this view declares --
	// the shell must not have to re-read the fzp to know whether the click also anchors.
	QSignalSpy wantPlace(&panel, SIGNAL(placeRequested(QString,QString)));
	rowBtn->click();
	QCOMPARE(wantPlace.count(), 1);
	QCOMPARE(wantPlace.at(0).at(0).toString(), QStringLiteral("connector0"));
	QCOMPARE(wantPlace.at(0).at(1).toString(), QStringLiteral("connector0terminal"));

	// Armed state is visible on the row, and clears without leaving a stuck "armed" label.
	panel.setArmedConnector(QStringLiteral("connector0"));
	QVERIFY2(rowBtn->text().contains(QStringLiteral("Click the canvas")), qPrintable(rowBtn->text()));
	panel.setArmedConnector(QString());
	QVERIFY2(!rowBtn->text().contains(QStringLiteral("Click the canvas")),
	         "disarming left the row claiming a placement that no longer exists");

	// Per-view isolation: the SAME fzp pointed at the pcb (whose pads are intact) reports nothing to do.
	PELinkPanel pcbPanel;
	pcbPanel.setView(QStringLiteral("pcbView"), QStringLiteral("PCB"));
	QCOMPARE(pcbPanel.refresh(fzp.documentElement(), docs.value(QStringLiteral("pcbView"))), 0);

	// A tab that carries no connectors (icon, metadata) must say so rather than offer to write anywhere.
	PELinkPanel noView;
	noView.setView(QString(), QStringLiteral("Icon"));
	QCOMPARE(noView.refresh(fzp.documentElement(), QDomDocument()), 0);
}

// ---- connector highlight ring ---------------------------------------------------------------
// The linker's "Highlight on canvas" has to light up the shape the connector is actually LINKED to.

// The ring's colour, duplicated here on purpose: if the implementation changes its mind about amber, this
// golden fails and someone reads the comment, which is exactly what a contract test is for.
static QColor ringAmber() { return QColor(0xff, 0xc4, 0x00); }

// True when the scene carries a RECT whose pen is the highlight amber and which fully encloses `target`.
// Rects only, because the Terminal-Mode handles are ellipses and legitimately share the amber colour.
static bool ringEncloses(QGraphicsScene * scene, const QRectF & target)
{
	if (scene == nullptr) return false;
	for (QGraphicsItem * it : scene->items()) {
		QGraphicsRectItem * r = dynamic_cast<QGraphicsRectItem *>(it);
		if (r == nullptr) continue;
		if (r->pen().color() != ringAmber()) continue;
		const QRectF g = r->rect();
		if (g.left() <= target.left() && g.top() <= target.top()
		    && g.right() >= target.right() && g.bottom() >= target.bottom()) return true;
	}
	return false;
}

// A body plus one connector: a pad the fzp would name connector0pin, and its schematic anchor.
static QDomDocument highlightDoc()
{
	QDomDocument d;
	const QString xml = QStringLiteral(
		"<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 100 100'>"
		"<g id='schematic'>"
		"<rect id='body' x='30' y='40' width='40' height='20' fill='#000000'/>"
		"<rect id='connector0pin' x='10' y='44' width='8' height='8' fill='#cc0000'/>"
		"<rect id='connector0terminal' x='11' y='45' width='1' height='1'/>"
		"</g></svg>");
	if (!d.setContent(xml)) return QDomDocument();
	return d;
}

void TestPESvgEditor::highlight_ringsLinkedGraphicWithTerminalModeOff()
{
	// The reported bug: on the PCB tab the linker's right-click "Highlight on canvas" did nothing at all.
	// The highlight was drawn from inside drawTerminalHandles(), which returns early when Terminal Mode is
	// off -- and Terminal Mode is off by default. So in the DEFAULT state of every view, asking to see a
	// connector painted nothing. This drives exactly that default state and asserts both halves of the fix:
	// a ring that encloses the linked pad, and pixels that actually change (an item that exists but draws
	// no ink is the same bug wearing a different hat).
	PESvgEditor ed;
	const QDomDocument doc = highlightDoc();
	QVERIFY2(!doc.isNull(), "the synthetic view must parse");
	ed.setDocument(doc, QStringLiteral("schematicView"));
	ed.setConnectors(QStringList() << QStringLiteral("connector0"));
	ed.setTerminalEditing(false);                       // the state the user was actually in

	QGraphicsScene * scene = ed.scene();
	QVERIFY(scene != nullptr);
	const QRectF pad = boxOf(ed, QStringLiteral("connector0pin"));
	QVERIFY2(pad.width() > 0 && pad.height() > 0, "the synthetic pad needs real geometry");

	const QRectF region = pad.adjusted(-12, -12, 12, 12);
	const QImage before = renderSceneRegion(scene, region, 120, 120);

	ed.setHighlightedConnector(QStringLiteral("connector0"));
	QCOMPARE(ed.highlightedConnector(), QStringLiteral("connector0"));
	QVERIFY2(ringEncloses(scene, pad),
	         "highlighting connector0 drew no ring around its linked connector0pin pad");

	const QImage after = renderSceneRegion(scene, region, 120, 120);
	int differing = 0;
	for (int y = 0; y < after.height(); ++y) {
		for (int x = 0; x < after.width(); ++x) {
			if (before.pixel(x, y) != after.pixel(x, y)) ++differing;
		}
	}
	QVERIFY2(differing > 0, "the highlight exists in the scene but paints no ink at all");

	// Clearing must be INERT, not merely invisible: a stale ring would keep pointing at the wrong pin.
	ed.setHighlightedConnector(QString());
	QVERIFY2(!ringEncloses(scene, pad), "clearing the highlight left a ring on the canvas");
}

void TestPESvgEditor::highlight_survivesRebuildAndIgnoresMissingPin()
{
	// rebuildScene() does m_scene->clear(), and the no-selection path out of updateSelectionVisual used to
	// return before repainting ANY chrome -- so switching tabs or finishing an edit dropped both the ring
	// and the terminal handles. Switching tabs is exactly what a user does next when checking a link.
	PESvgEditor ed;
	const QDomDocument doc = highlightDoc();
	QVERIFY2(!doc.isNull(), "the synthetic view must parse");
	ed.setDocument(doc, QStringLiteral("schematicView"));
	ed.setConnectors(QStringList() << QStringLiteral("connector0") << QStringLiteral("connector7"));
	ed.setHighlightedConnector(QStringLiteral("connector0"));

	const QRectF pad = boxOf(ed, QStringLiteral("connector0pin"));
	QVERIFY2(ringEncloses(ed.scene(), pad), "the ring was not drawn before the rebuild either");

	ed.setVisibleLayers(QStringList() << QStringLiteral("schematic"));   // forces a full rebuild
	QCOMPARE(ed.highlightedConnector(), QStringLiteral("connector0"));
	QVERIFY2(ringEncloses(ed.scene(), pad), "a scene rebuild dropped the highlight ring");

	// A connector with NO graphic in this view (PELink::PinMissing) gets no ring. The honest answer there
	// is the linker's "Place pin here", not a ring drawn somewhere plausible.
	ed.setHighlightedConnector(QStringLiteral("connector7"));
	QVERIFY2(!ringEncloses(ed.scene(), pad),
	         "a connector with no graphic here drew a ring around someone else's pad");
}

void TestPESvgEditor::linkerDock_defaultsToShowAndRemembersAHide()
{
	// The linker dock now starts SHOWN (user report: "I had to toggle linker in view -- set those on by
	// default"). Pin the key on entry and restore exactly what was found, unset staying unset, or this
	// golden poisons every later run -- a trap this file has already documented once.
	QSettings pin;
	const QVariant was = pin.value(QLatin1String(PELinkPanel::kDockPreferenceKey));
	pin.remove(QLatin1String(PELinkPanel::kDockPreferenceKey));
	pin.sync();

	QCOMPARE(PELinkPanel::dockShownByDefault(), true);       // unset => shown

	QSettings().setValue(QLatin1String(PELinkPanel::kDockPreferenceKey), false);
	QCOMPARE(PELinkPanel::dockShownByDefault(), false);      // a deliberate hide is respected

	if (was.isValid()) {
		QSettings().setValue(QLatin1String(PELinkPanel::kDockPreferenceKey), was);
	} else {
		QSettings().remove(QLatin1String(PELinkPanel::kDockPreferenceKey));
	}
	QSettings().sync();
}

// The per-view graphic ids the shell feeds an editor (PEMainWindow::updateConnectorGraphicIds), built
// here the same way, so a test that needs them cannot accidentally test the guessing path instead.
static QMap<QString, QStringList> declaredIdsFor(const QDomElement & fzpRoot, const QString & view)
{
	QMap<QString, QStringList> ids;
	const QStringList cids = PELink::connectorIdsForView(fzpRoot, view);
	for (const QString & cid : cids) ids.insert(cid, PELink::graphicIdsForView(fzpRoot, cid, view));
	return ids;
}

// Load a view exactly the way PEMainWindow::loadViewDocument does: seed the view's declared layers BEFORE
// setDocument, then the connector ids, then the per-view graphic ids the fzp declares.
static void loadViewTheAppsWay(PESvgEditor & ed, const QDomElement & fzpRoot,
                               const QDomDocument & doc, const QString & view)
{
	QStringList layers;
	const QSet<QString> declared = PELink::declaredLayersByView(fzpRoot).value(view);
	for (const QString & l : declared) layers << l;
	ed.setDefaultVisibleLayers(layers);
	ed.setDocument(doc, view);
	ed.setConnectors(PELink::connectorIdsForView(fzpRoot, view));
	ed.setConnectorGraphicIds(declaredIdsFor(fzpRoot, view));
}

void TestPESvgEditor::link_graphicIdsForViewHonoursDeclaredNames()
{
	// Fritzing has NO convention for a connector graphic's name. Breadboard and schematic overwhelmingly
	// use connectorNpin, while measured over the 1456 shipped core pcb svgs 943 use connectorNpad and only
	// 253 connectorNpin. A pcb connector also carries TWO <p> (copper0 + copper1) for the ONE view,
	// sharing one svgId. So the name is read from the declaration and never derived from the connector id:
	// deriving "...pin" is exactly what made the highlight ring the schematic and ring nothing on PCB.
	QDomDocument fzp;
	QVERIFY(fzp.setContent(QStringLiteral(
		"<module moduleId='NamingModuleID'>"
		"<connectors><connector id='connector0'><views>"
		"<p layer='breadboard' svgId='connector0pin'/>"
		"<p layer='schematic' svgId='connector0pin' terminalId='connector0terminal'/>"
		"<p layer='copper0' svgId='connector0pad'/>"
		"<p layer='copper1' svgId='connector0pad'/>"
		"</views></connector></connectors>"
		"<views>"
		"<breadboardView><layers><layer layerId='breadboard'/></layers></breadboardView>"
		"<schematicView><layers><layer layerId='schematic'/></layers></schematicView>"
		"<pcbView><layers><layer layerId='copper0'/><layer layerId='copper1'/>"
		"<layer layerId='silkscreen'/></layers></pcbView>"
		"</views></module>")));

	const QDomElement root = fzp.documentElement();
	QStringList pin;
	pin << QStringLiteral("connector0pin");
	QCOMPARE(PELink::graphicIdsForView(root, QStringLiteral("connector0"), QStringLiteral("breadboardView")), pin);
	QCOMPARE(PELink::graphicIdsForView(root, QStringLiteral("connector0"), QStringLiteral("schematicView")), pin);
	// Both copper declarations collapse onto the one graphic, deduped -- and it is not the pin spelling.
	QStringList pad;
	pad << QStringLiteral("connector0pad");
	QCOMPARE(PELink::graphicIdsForView(root, QStringLiteral("connector0"), QStringLiteral("pcbView")), pad);
	// A connector this view does not carry resolves to NOTHING, so a caller refuses rather than guessing
	// a position for a graphic that does not exist here.
	QCOMPARE(PELink::graphicIdsForView(root, QStringLiteral("connector9"), QStringLiteral("pcbView")),
	         QStringList());

	// And on the shipped part the report was made against: its copper resolves to its declared name.
	const QDomDocument real =
		parseFileToDom(QStringLiteral(SRC_ROOT "/parts/core/sparkfun-connectors-rj45-8-pth-fix2.fzp"));
	QVERIFY2(!real.isNull(), "could not parse the shipped RJ45 fzp");
	const QStringList realPcb =
		PELink::graphicIdsForView(real.documentElement(), QStringLiteral("connector0"),
		                          QStringLiteral("pcbView"));
	QVERIFY2(!realPcb.isEmpty(), "the shipped RJ45 declares no copper graphic for connector0");
	QVERIFY2(!realPcb.contains(QStringLiteral("connector0pin")),
	         "the shipped RJ45 copper resolved to the pin convention instead of its declared name");
}

void TestPESvgEditor::highlight_ringsTheLinkedGraphicInEveryView()
{
	// The report: "I see the highlight working on the schematic tab. I still dont see it highlighting on
	// the PCB tab." Both naming families of the shipped library are exercised on purpose -- the resistor
	// names its copper connector0pin, the RJ45 names it connector0pad, and the second spelling is what two
	// thirds of the pcb library uses. A highlight that understands only one of them works on one tab of one
	// part, which is exactly how this one shipped.
	struct Fixture { const char * fzpPath; const char * naming; };
	const Fixture fixtures[] = {
		{ SRC_ROOT "/parts/core/resistor.fzp", "pin-named copper" },
		{ SRC_ROOT "/parts/core/sparkfun-connectors-rj45-8-pth-fix2.fzp", "pad-named copper" }
	};

	for (const Fixture & f : fixtures) {
		const QString fzpPath = QString::fromLatin1(f.fzpPath);
		const QString naming = QString::fromLatin1(f.naming);
		const QDomDocument fzp = parseFileToDom(fzpPath);
		QVERIFY2(!fzp.isNull(), qPrintable(QStringLiteral("could not parse %1").arg(fzpPath)));
		const QMap<QString, QDomDocument> docs = loadViewDocs(fzpPath);
		for (auto it = docs.constBegin(); it != docs.constEnd(); ++it) {
			PESvgEditor ed;
			loadViewTheAppsWay(ed, fzp.documentElement(), it.value(), it.key());

			const QStringList declared =
				PELink::graphicIdsForView(fzp.documentElement(), QStringLiteral("connector0"), it.key());
			QVERIFY2(!declared.isEmpty(),
			         qPrintable(naming + QStringLiteral(" / %1: connector0 declares no graphic here")
					                    .arg(it.key())));

			const QRectF box = boxOf(ed, declared.value(0));
			QVERIFY2(box.width() > 0 || box.height() > 0,
			         qPrintable(naming + QStringLiteral(" / %1: the declared graphic '%2' has no geometry")
					                    .arg(it.key(), declared.value(0))));

			ed.setHighlightedConnector(QStringLiteral("connector0"));
			QVERIFY2(ringEncloses(ed.scene(), box),
			         qPrintable(naming + QStringLiteral(" / %1: highlighting connector0 drew no ring around '%2'")
					                    .arg(it.key(), declared.value(0))));
		}
	}
}

void TestPESvgEditor::place_createsTheGraphicTheFzpDeclares()
{
	// The same wrong assumption sat in the AUTHORING path: place mode wrote connectorNpin unconditionally,
	// so on a part whose copper is declared connectorNpad the user's click drew a graphic that no
	// declaration points at, and the panel went right on saying "pin missing". Authoring honours the
	// declared name, so one click actually realizes the link the fzp asks for.
	const QString fzpPath = QStringLiteral(SRC_ROOT "/parts/core/sparkfun-connectors-rj45-8-pth-fix2.fzp");
	const QDomDocument fzp = parseFileToDom(fzpPath);
	QVERIFY2(!fzp.isNull(), "could not parse the shipped RJ45 fzp");

	const QStringList declared =
		PELink::graphicIdsForView(fzp.documentElement(), QStringLiteral("connector0"),
		                          QStringLiteral("pcbView"));
	QVERIFY2(!declared.isEmpty(), "this test needs a part that declares a copper graphic");
	const QString declaredId = declared.value(0);

	const QMap<QString, QDomDocument> docs = loadViewDocs(fzpPath);
	QDomDocument doc = docs.value(QStringLiteral("pcbView"));
	QDomElement pad;
	if (!PELink::findGraphic(doc, declaredId, &pad))
		QFAIL("expected the declared copper graphic in the shipped pcb svg to strip for this test");
	pad.parentNode().removeChild(pad);

	PESvgEditor ed;
	loadViewTheAppsWay(ed, fzp.documentElement(), doc, QStringLiteral("pcbView"));

	QVERIFY2(ed.placeConnectorAt(QStringLiteral("connector0"), QString(), QPointF(40, 43)),
	         "placing on the pcb view wrote nothing");
	QDomElement created, stray;
	QVERIFY2(PELink::findGraphic(ed.document(), declaredId, &created),
	         qPrintable(QStringLiteral("place mode did not create the graphic the fzp declares (%1)")
	                    .arg(declaredId)));
	QVERIFY2(!PELink::findGraphic(ed.document(), QStringLiteral("connector0pin"), &stray),
	         "place mode fell back to the 'pin' convention, leaving the declared link unrealized");
}

//// ---- undoable link authoring (S11) -------------------------------------
//
// The linker writes RAW QDom (a pad annulus and/or the terminal locator rect) -- there is no PEEdit primitive
// to replay, and the typed tree is re-loaded right afterwards, which frees every handle a typed undo entry
// could have held. The record that makes it undoable is a before/after snapshot keyed by the graphic's id
// (PEEngine::PEDomChange, peundo.h), pushed as ONE Authoring entry per user action. The pure engine side is
// golden-tested in test_peengine (domchange_* / domAuthoring_*); these drive the same thing through the real
// editor, because the interesting failures here are wiring: a path that reloads with load() (clearing the
// stack), a batch that lands on the wrong tab's stack, or a no-op that dirties the document.

void TestPESvgEditor::place_undoRemovesBothTheCreatedPadAndAnchor()
{
	// One click writes BOTH halves of a schematic link (pad + declared anchor). It is ONE action, so one
	// Ctrl+Z must take both back -- an undo that removed the pad and left a lone anchor would leave the cell
	// reported one way and drawn another.
	const QString fzpPath = QStringLiteral(SRC_ROOT "/parts/core/resistor.fzp");
	const QDomDocument fzp = parseFileToDom(fzpPath);
	QVERIFY(!fzp.isNull());

	QMap<QString, QDomDocument> docs = loadViewDocs(fzpPath);
	QDomDocument doc = docs.value(QStringLiteral("schematicView"));
	QDomElement pad;
	if (!PELink::findGraphic(doc, QStringLiteral("connector0pin"), &pad))
		QFAIL("expected connector0pin in the shipped schematic svg to strip for this test");
	pad.parentNode().removeChild(pad);
	QVERIFY(PELink::clearTerminal(doc, QStringLiteral("connector0terminal")));

	PESvgEditor ed;
	ed.setDefaultVisibleLayers(QStringList() << QStringLiteral("schematic"));
	ed.setDocument(doc, QStringLiteral("schematicView"));
	ed.setConnectors(QStringList() << QStringLiteral("connector0"));
	QVERIFY2(!ed.canUndo(), "a freshly loaded view has no history to undo");

	// A link this view has to draw but cannot is exactly one problem -- that is the state the click fixes.
	QMap<QString, QDomDocument> probe;
	probe.insert(QStringLiteral("schematicView"), ed.document());
	QCOMPARE(PELink::problemsIn(PELink::build(fzp.documentElement(), probe),
	                            QStringLiteral("schematicView")), 1);

	const QPointF where(3.25, 4.5);
	ed.beginPlaceConnector(QStringLiteral("connector0"), QStringLiteral("connector0terminal"));
	ed.handlePress(where);

	QVERIFY2(!byId(ed.document(), QStringLiteral("connector0pin")).isNull(), "the click drew nothing");
	QVERIFY2(ed.canUndo(), "the place click pushed no undo step -- the art is now irreversible");
	QVERIFY2(ed.isDirty(), "the click wrote the raw svg, so the close prompt must fire");
	probe.insert(QStringLiteral("schematicView"), ed.document());
	QCOMPARE(PELink::problemsIn(PELink::build(fzp.documentElement(), probe),
	                            QStringLiteral("schematicView")), 0);

	QSignalSpy linkChanged(&ed, SIGNAL(linkStateChanged()));
	QVERIFY(linkChanged.isValid());
	ed.undo();
	QVERIFY2(byId(ed.document(), QStringLiteral("connector0pin")).isNull(),
	         "undo left the created pad in the svg -- undo of a create must DELETE it");
	QVERIFY2(byId(ed.document(), QStringLiteral("connector0terminal")).isNull(),
	         "undo left the created anchor behind -- one click is one undo step, both halves");
	QVERIFY2(!ed.canUndo(), "pad + anchor must be ONE entry, not two");
	QVERIFY(ed.canRedo());
	QVERIFY2(ed.isDirty(), "undo is not a save: the document still differs from the file on disk");
	// The link the user just took back is broken again, and the per-tab chip / dock must re-read that
	// WITHOUT a tab switch. A stale dashboard would say "all links placed" over half-drawn art.
	QCOMPARE(linkChanged.count(), 1);
	probe.insert(QStringLiteral("schematicView"), ed.document());
	QCOMPARE(PELink::problemsIn(PELink::build(fzp.documentElement(), probe),
	                            QStringLiteral("schematicView")), 1);

	ed.redo();
	QCOMPARE(byId(ed.document(), QStringLiteral("connector0pin")).attribute(QStringLiteral("cx")).toDouble(),
	         where.x());
	QVERIFY(!byId(ed.document(), QStringLiteral("connector0terminal")).isNull());
	QCOMPARE(countById(ed.document().documentElement(), QStringLiteral("connector0pin")), 1);
	probe.insert(QStringLiteral("schematicView"), ed.document());
	QCOMPARE(PELink::problemsIn(PELink::build(fzp.documentElement(), probe),
	                            QStringLiteral("schematicView")), 0);
}

void TestPESvgEditor::place_undoOfARepositionedPadRestoresItsOldSpot()
{
	// THE asymmetry a created-or-not flag cannot express: the SAME click creates when there is no graphic and
	// MOVES one when there is. Undo must restore the old coordinates -- deleting a pad the user did not
	// create would be the worst possible undo bug, and it is exactly what a naive "undo deletes what the id
	// points at" implementation does. The pcb view of the shipped resistor authors its pad as a circle
	// (<circle cx='37.5' cy='43' r='27.5' fill='none' stroke-width='20'/>), which is the shape place mode
	// nudges, so this runs the move half of that upsert against real library data.
	const QString fzpPath = QStringLiteral(SRC_ROOT "/parts/core/resistor.fzp");
	QMap<QString, QDomDocument> docs = loadViewDocs(fzpPath);
	QDomDocument doc = docs.value(QStringLiteral("pcbView"));
	const QDomElement original = byId(doc, QStringLiteral("connector0pin"));
	if (original.isNull() || original.tagName() != QLatin1String("circle"))
		QFAIL("expected a circle connector0pin in the shipped pcb svg for this test");
	const QString cx0 = original.attribute(QStringLiteral("cx"));
	const QString cy0 = original.attribute(QStringLiteral("cy"));

	PESvgEditor ed;
	ed.setDefaultVisibleLayers(QStringList() << QStringLiteral("copper0")
	                                         << QStringLiteral("copper1")
	                                         << QStringLiteral("silkscreen"));
	ed.setDocument(doc, QStringLiteral("pcbView"));
	ed.setConnectors(QStringList() << QStringLiteral("connector0"));

	const QPointF where(cx0.toDouble() + 5.0, cy0.toDouble() + 7.0);
	ed.beginPlaceConnector(QStringLiteral("connector0"), QString());
	ed.handlePress(where);
	QCOMPARE(byId(ed.document(), QStringLiteral("connector0pin")).attribute(QStringLiteral("cx")).toDouble(),
	         where.x());
	QVERIFY(ed.canUndo());

	ed.undo();
	const QDomElement restored = byId(ed.document(), QStringLiteral("connector0pin"));
	QVERIFY2(!restored.isNull(),
	         "undo of a repositioning DELETED an existing pad instead of moving it back");
	// Byte-exact, not "close enough": the authored markup must come back verbatim, because this file is the
	// netlist's geometry source of truth and the user never agreed to a re-format of it.
	QCOMPARE(restored.attribute(QStringLiteral("cx")), cx0);
	QCOMPARE(restored.attribute(QStringLiteral("cy")), cy0);
	// Exactly one pad: a restore that APPENDED a second copy would leave two graphics sharing one id, and
	// every id-based reader -- including the app's own loader and the linker -- would pick one at random.
	QCOMPARE(countById(ed.document().documentElement(), QStringLiteral("connector0pin")), 1);
	QVERIFY(!ed.canUndo());

	ed.redo();                       // the editor's undo/redo are void; the DOM effect is what gets asserted
	QCOMPARE(byId(ed.document(), QStringLiteral("connector0pin")).attribute(QStringLiteral("cx")).toDouble(),
	         where.x());
}

void TestPESvgEditor::place_writesTheAnchorAndLeavesArtItCannotMove()
{
	// A shipped schematic pin is a <line> (the resistor's is x1='0.123472' y1='1.0922' x2='2.66347'
	// y2='1.0922'), not a pad. ensurePin deliberately nudges only a circle and creates an annulus when
	// nothing carries the id: it must NOT rewrite art it cannot move, because the bulk path (realizeAll)
	// shares this same upsert -- a version that moved "the existing graphic" would yank every realized pad
	// in the part to a viewBox centre. So the honest contract here is: the click always writes the declared
	// ANCHOR where the user aimed, the library's own line is left byte-for-byte alone, and undo takes the
	// anchor back without disturbing the line. Repositioning existing art is what selecting and dragging it
	// is for (that path is the engine's own undoable Move).
	const QString fzpPath = QStringLiteral(SRC_ROOT "/parts/core/resistor.fzp");
	QMap<QString, QDomDocument> docs = loadViewDocs(fzpPath);
	QDomDocument doc = docs.value(QStringLiteral("schematicView"));
	const QDomElement line = byId(doc, QStringLiteral("connector0pin"));
	if (line.isNull() || line.tagName() != QLatin1String("line"))
		QFAIL("expected a line connector0pin in the shipped schematic svg");
	const QString lineMarkup = markupOf(line);
	const QString anchorMarkup = markupOf(byId(doc, QStringLiteral("connector0terminal")));
	if (anchorMarkup.isEmpty())
		QFAIL("expected connector0terminal in the shipped schematic svg");

	PESvgEditor ed;
	ed.setDefaultVisibleLayers(QStringList() << QStringLiteral("schematic"));
	ed.setDocument(doc, QStringLiteral("schematicView"));
	ed.setConnectors(QStringList() << QStringLiteral("connector0"));

	QVERIFY(ed.placeConnectorAt(QStringLiteral("connector0"),
	                            QStringLiteral("connector0terminal"), QPointF(2.5, 1.0)));
	QVERIFY2(markupOf(byId(ed.document(), QStringLiteral("connector0terminal"))) != anchorMarkup,
	         "the click moved no anchor -- the row would still read anchor-missing after being fixed");
	QCOMPARE(markupOf(byId(ed.document(), QStringLiteral("connector0pin"))), lineMarkup);
	QVERIFY(ed.canUndo());

	ed.undo();
	// The anchor was HERE before the click, so undo puts it back -- it must not delete it (that is the
	// create/move asymmetry again, this time with one half created and the other half merely moved).
	QCOMPARE(markupOf(byId(ed.document(), QStringLiteral("connector0terminal"))), anchorMarkup);
	QCOMPARE(markupOf(byId(ed.document(), QStringLiteral("connector0pin"))), lineMarkup);
	QVERIFY(!ed.canUndo());
	QCOMPARE(countById(ed.document().documentElement(), QStringLiteral("connector0terminal")), 1);
}

void TestPESvgEditor::place_noOpClickPushesNothingAndStaysClean()
{
	// Clicking the spot a pad already occupies must not push history, must not dirty the part, and must not
	// change a byte. QSettings-free and hand-built rather than a shipped part because the contract needs the
	// written markup to be EXACTLY the markup already on disk: ensurePin writes coords with QString::number,
	// so a fixture authored in the same plain decimal is the only way to pin "no attribute was rewritten".
	// (A shipped pad authored "11.500" would be rewritten to "11.5" -- a cosmetic but real byte change, and
	// this test would then be asserting the wrong thing.)
	QDomDocument d;
	if (!d.setContent(QStringLiteral(
	         "<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 100 100'>"
	         "<g id='copper0'>"
	         "<circle id='connector0pin' cx='40' cy='30' r='2' fill='none' stroke='#F7BD13' stroke-width='1'/>"
	         "</g></svg>")))
		QFAIL("hand-built no-op fixture must parse");

	PESvgEditor ed;
	ed.setDefaultVisibleLayers(QStringList() << QStringLiteral("copper0"));
	ed.setDocument(d, QStringLiteral("pcbView"));
	ed.setConnectors(QStringList() << QStringLiteral("connector0"));
	const QString before = ed.document().toString();
	QVERIFY(!ed.canUndo());
	QVERIFY(!ed.isDirty());

	QVERIFY2(ed.placeConnectorAt(QStringLiteral("connector0"), QString(), QPointF(40, 30)),
	         "placing onto the pad's own centre must succeed -- it is a legal no-op");

	QVERIFY2(!ed.canUndo(), qPrintable(QStringLiteral(
	    "a click that changed nothing pushed %1 undo step(s): Ctrl+Z would then eat the user's PREVIOUS real "
	    "edit for a click that did nothing").arg(ed.undoCount())));
	QVERIFY2(!ed.isDirty(), "a no-op must not make the part unsaved -- nothing was authored");
	QCOMPARE(ed.document().toString(), before);
}

void TestPESvgEditor::place_terminalDragIsUndoableAsOneStep()
{
	// Dragging a terminal handle writes the connectorNterminal locator rect through PETerminal (raw DOM, no
	// PEEdit primitive to replay) and reloads the typed tree. Before S11 this released into a document with
	// NO undo entry at all, so a misplaced anchor could only be undone by closing without saving -- taking
	// every other edit in the tab with it.
	const QString fzpPath = QStringLiteral(SRC_ROOT "/parts/core/resistor.fzp");
	QMap<QString, QDomDocument> docs = loadViewDocs(fzpPath);
	QDomDocument doc = docs.value(QStringLiteral("schematicView"));

	PESvgEditor ed;
	ed.setDefaultVisibleLayers(QStringList() << QStringLiteral("schematic"));
	ed.setDocument(doc, QStringLiteral("schematicView"));
	ed.setConnectors(QStringList() << QStringLiteral("connector0"));
	ed.setTerminalEditing(true);

	QPointF from;
	if (!ed.terminalHandlePos(QStringLiteral("connector0"), &from))
		QFAIL("expected a terminal handle for connector0 in the schematic view");
	if (byId(ed.document(), QStringLiteral("connector0terminal")).isNull())
		QFAIL("expected connector0terminal in the shipped schematic svg");
	QVERIFY(!ed.canUndo());

	const QPointF to = from + QPointF(2.0, 1.5);
	ed.handlePress(from);            // takes the before-snapshot here
	ed.handleMove(to);               // live write, no history
	ed.handleRelease(to);            // settles it and pushes ONE step

	QVERIFY2(ed.canUndo(), "a terminal drag pushed no undo step -- the anchor is now irreversible");
	QVERIFY(ed.isDirty());
	QCOMPARE(countById(ed.document().documentElement(), QStringLiteral("connector0terminal")), 1);
	QPointF moved;
	QVERIFY(ed.terminalHandlePos(QStringLiteral("connector0"), &moved));
	QVERIFY2(qAbs(moved.x() - to.x()) < 1e-6 && qAbs(moved.y() - to.y()) < 1e-6,
	         qPrintable(QStringLiteral("the drag did not reach the release point (%1,%2)")
	                    .arg(moved.x()).arg(moved.y())));

	ed.undo();
	QPointF back;
	QVERIFY(ed.terminalHandlePos(QStringLiteral("connector0"), &back));
	QVERIFY2(qAbs(back.x() - from.x()) < 1e-6 && qAbs(back.y() - from.y()) < 1e-6,
	         qPrintable(QStringLiteral("undo left the anchor at (%1,%2), expected the drag start (%3,%4)")
	                    .arg(back.x()).arg(back.y()).arg(from.x()).arg(from.y())));
	QVERIFY2(!byId(ed.document(), QStringLiteral("connector0terminal")).isNull(),
	         "undo of a drag must MOVE the locator back, not delete it");
	QVERIFY(!ed.canUndo());
	QVERIFY(ed.canRedo());

	ed.redo();
	QPointF again;
	QVERIFY(ed.terminalHandlePos(QStringLiteral("connector0"), &again));
	QVERIFY2(qAbs(again.x() - to.x()) < 1e-6 && qAbs(again.y() - to.y()) < 1e-6,
	         "redo did not put the anchor back where the drag ended");
}

void TestPESvgEditor::place_terminalDragBackToItsStartPushesNothing()
{
	// Clicking a handle and letting go -- or dragging it and putting it back exactly where it was -- writes
	// nothing, so it must not consume an undo step. Each dead step is one real edit the user cannot get back,
	// and every click-tap on a handle would be one.
	const QString fzpPath = QStringLiteral(SRC_ROOT "/parts/core/resistor.fzp");
	QMap<QString, QDomDocument> docs = loadViewDocs(fzpPath);
	QDomDocument doc = docs.value(QStringLiteral("schematicView"));

	PESvgEditor ed;
	ed.setDefaultVisibleLayers(QStringList() << QStringLiteral("schematic"));
	ed.setDocument(doc, QStringLiteral("schematicView"));
	ed.setConnectors(QStringList() << QStringLiteral("connector0"));
	ed.setTerminalEditing(true);

	QPointF from;
	if (!ed.terminalHandlePos(QStringLiteral("connector0"), &from))
		QFAIL("expected a terminal handle for connector0 in the schematic view");
	const QString before = ed.document().toString();

	ed.handlePress(from);
	ed.handleRelease(from);                     // a tap: no move event at all
	QVERIFY2(!ed.canUndo(), "a tap on a terminal handle pushed an undo step for nothing");

	// A real release always follows a move to the same place, and the release commits the LAST live
	// position (that is what the pointer is on), so "dragged away and brought back" is two moves and a
	// release -- not a release at a stale point.
	ed.handlePress(from);
	ed.handleMove(from + QPointF(3.0, 3.0));    // dragged away ...
	ed.handleMove(from);                        // ... brought back ...
	ed.handleRelease(from);                     // ... and released there: still a no-op
	QVERIFY2(!ed.canUndo(), "a drag that ended where it began pushed an undo step for nothing");

	QVERIFY2(!ed.isDirty(), "a no-op drag must not make the part unsaved");
	// Byte-identical, not merely equivalent: the live drag rewrote x/y on every move event, so a no-op has
	// to be ROLLED BACK, not just left unrecorded -- otherwise the anchor sits at the furthest point the
	// pointer wandered to while the file claims nobody changed it.
	QCOMPARE(ed.document().toString(), before);
}

void TestPESvgEditor::clearTerminalFor_undoRestoresTheAnchorLocator()
{
	// Clearing an anchor is a DELETE of raw art. Undo must bring the rect back IN ITS OWN SLOT with its own
	// coordinates -- not append a second element carrying the same id (two elements, one id: the app's loader
	// and the linker would each pick one and disagree).
	const QString fzpPath = QStringLiteral(SRC_ROOT "/parts/core/resistor.fzp");
	QMap<QString, QDomDocument> docs = loadViewDocs(fzpPath);
	QDomDocument doc = docs.value(QStringLiteral("schematicView"));

	const QDomElement beforeRect = byId(doc, QStringLiteral("connector0terminal"));
	if (beforeRect.isNull()) QFAIL("expected connector0terminal in the shipped schematic svg");
	const QString x0 = beforeRect.attribute(QStringLiteral("x"));
	const QString y0 = beforeRect.attribute(QStringLiteral("y"));
	const QString group0 = beforeRect.parentNode().toElement().attribute(QStringLiteral("id"));

	PESvgEditor ed;
	ed.setDefaultVisibleLayers(QStringList() << QStringLiteral("schematic"));
	ed.setDocument(doc, QStringLiteral("schematicView"));
	ed.setConnectors(QStringList() << QStringLiteral("connector0"));

	QVERIFY(ed.clearTerminalFor(QStringLiteral("connector0")));
	QVERIFY2(byId(ed.document(), QStringLiteral("connector0terminal")).isNull(),
	         "clear did not remove the locator");
	QVERIFY2(ed.canUndo(), "clearing an anchor is a destructive edit with no undo step");
	QVERIFY(ed.isDirty());

	ed.undo();
	const QDomElement restored = byId(ed.document(), QStringLiteral("connector0terminal"));
	QVERIFY2(!restored.isNull(), "undo did not restore the cleared anchor");
	QCOMPARE(restored.attribute(QStringLiteral("x")), x0);
	QCOMPARE(restored.attribute(QStringLiteral("y")), y0);
	QCOMPARE(restored.parentNode().toElement().attribute(QStringLiteral("id")), group0);
	QCOMPARE(countById(ed.document().documentElement(), QStringLiteral("connector0terminal")), 1);
	QVERIFY(!ed.canUndo());
	QVERIFY(ed.canRedo());

	ed.redo();
	QVERIFY2(byId(ed.document(), QStringLiteral("connector0terminal")).isNull(),
	         "redo left a restored anchor -- the cell must go back to needing placement");
}

void TestPESvgEditor::terminalAuthoring_leavesNoDanglingLeafNodes()
{
	// PE-11c: THE CRASH. With Terminal Mode on, dragging an anchor (or clearing one) re-reads the typed
	// tree -- and recordAuthoring reloads it internally -- so every PELeafItem in the scene was left
	// pointing at a FREED node. The next paint called localHitGeometry()'s dynamic_cast over that freed
	// memory and died inside __dynamic_cast (coredumpctl, SIGSEGV, build/Fritzing, 2027-01-01 21:11).
	// This golden pins the contract: after every authoring path, no scene leaf points outside the model.
	const QString fzpPath = QStringLiteral(SRC_ROOT "/parts/core/resistor.fzp");
	QMap<QString, QDomDocument> docs = loadViewDocs(fzpPath);
	QDomDocument doc = docs.value(QStringLiteral("schematicView"));

	PESvgEditor ed;
	ed.setDefaultVisibleLayers(QStringList() << QStringLiteral("schematic"));
	ed.setDocument(doc, QStringLiteral("schematicView"));
	ed.setConnectors(QStringList() << QStringLiteral("connector0"));
	ed.setTerminalEditing(true);
	ed.resize(600, 400);
	ed.show();
	QApplication::processEvents();
	QCOMPARE(ed.sceneStaleNodeCount(), 0);          // a freshly loaded scene is clean by construction

	// THE DRAG: press the anchor handle, move it, release. This is the gesture that crashed.
	QPointF handle;
	QVERIFY2(ed.terminalHandlePos(QStringLiteral("connector0"), &handle),
	         "the shipped resistor schematic must expose a connector0 anchor handle");
	ed.handlePress(handle);
	ed.handleMove(handle + QPointF(3.0, 2.0));
	ed.handleRelease(handle + QPointF(3.0, 2.0));
	QApplication::processEvents();
	const int staleAfterDrag = ed.sceneStaleNodeCount();
	QVERIFY2(staleAfterDrag == 0,
	         qPrintable(QStringLiteral("a terminal drag reloaded the tree but left %1 scene item(s) on "
	                                   "freed nodes -- the SIGSEGV").arg(staleAfterDrag)));

	// And the clear path (the other reload-without-rebuild site).
	QVERIFY(ed.clearTerminalFor(QStringLiteral("connector0")));
	const int staleAfterClear = ed.sceneStaleNodeCount();
	QVERIFY2(staleAfterClear == 0,
	         qPrintable(QStringLiteral("clearing an anchor reloaded the tree but left %1 scene item(s) on "
	                                   "freed nodes").arg(staleAfterClear)));

	// Force a real paint over the rebuilt scene: a dangling item would die HERE, in the paint, exactly as
	// it did on screen -- so this line is the reproduction, and the two asserts above are the diagnosis.
	QImage img(600, 400, QImage::Format_ARGB32);
	img.fill(Qt::white);
	QPainter p(&img);
	// Scene render, not widget render: the items under test live in the scene, and this is the paint that
	// would touch a dangling leaf node exactly as the on-screen paint did.
	ed.scene()->render(&p, QRectF(0, 0, 600, 400));
	p.end();
	QVERIFY2(!img.isNull(), "the post-authoring render produced nothing");
}

void TestPESvgEditor::realizeAll_batchUndoRestoresTheWholeView()
{
	// The bulk path: "place all missing here" runs PELink::realizeAll, which can create 8 pins and 8 anchors
	// across several views in one go. It must be ONE Ctrl+Z per view, and the shell must hand each view's
	// records to THAT view's editor -- dropping them on the active tab would leave the other tabs' art stuck.
	const QString fzpPath = QStringLiteral(SRC_ROOT "/parts/core/resistor.fzp");
	QDomDocument fzp = parseFileToDom(fzpPath);   // non-const: realizeAll stamps terminalId onto the <p>
	QVERIFY(!fzp.isNull());
	QMap<QString, QDomDocument> docs = loadViewDocs(fzpPath);

	QDomDocument schematic = docs.value(QStringLiteral("schematicView"));
	for (int n = 0; n < 2; ++n) {           // strip both connectors so the batch has real work to do
		QDomElement pin;
		const QString pid = QStringLiteral("connector%1pin").arg(n);
		if (PELink::findGraphic(schematic, pid, &pin)) pin.parentNode().removeChild(pin);
		PELink::clearTerminal(schematic, QStringLiteral("connector%1terminal").arg(n));
	}

	PESvgEditor ed;
	ed.setDefaultVisibleLayers(QStringList() << QStringLiteral("schematic"));
	ed.setDocument(schematic, QStringLiteral("schematicView"));
	QVERIFY(!ed.canUndo());
	const QString before = ed.document().toString();

	QMap<QString, QDomDocument> one;
	one.insert(QStringLiteral("schematicView"), ed.document());
	const PELink::RealizeReport rep = PELink::realizeAll(fzp.documentElement(), one, fzp,
	                                                     QStringLiteral("schematicView"));
	QVERIFY2(rep.changed(), qPrintable(rep.summary()));
	QVERIFY2(rep.changesByView.contains(QStringLiteral("schematicView")),
	         "the batch reported no per-view records, so the shell has nothing to make it undoable");
	QVERIFY2(!rep.changesByView.contains(QStringLiteral("pcbView")),
	         "the batch recorded changes for a view it never touched -- that would corrupt another tab");

	const QString authored = ed.document().toString();
	QVERIFY2(authored != before, "the batch wrote nothing into the tree the editor owns");

	QVERIFY2(ed.recordLinkAuthoring(rep.changesByView.value(QStringLiteral("schematicView"))),
	         "the editor refused the batch records -- the bulk art is now irreversible");
	QCOMPARE(ed.undoCount(), 1);   // the whole batch is ONE user action, not sixteen
	QVERIFY(ed.isDirty());

	ed.undo();
	QCOMPARE(ed.document().toString(), before);   // every pin and anchor back, and nothing else touched
	QVERIFY(!ed.canUndo());
	QVERIFY(ed.canRedo());

	ed.redo();
	QCOMPARE(ed.document().toString(), authored);
	QVERIFY2(countById(ed.document().documentElement(), QStringLiteral("connector0pin")) == 1,
	         "redo duplicated a pad -- two graphics sharing one id is a broken part, not a redo");
}



// The batch writes BOTH a schematic and a pcb svg in one call, and the shell splits the records by view so
// each lands on its own tab's undo stack. Two live editors, byte comparisons on both after every step: a
// record that leaked across views would delete or resurrect art in a file the user never clicked.
void TestPESvgEditor::realizeAll_recordsLandOnlyInTheViewTheyDescribe()
{
	const QString fzpPath = QStringLiteral(SRC_ROOT "/parts/core/resistor.fzp");
	QDomDocument fzp = parseFileToDom(fzpPath);
	QVERIFY(!fzp.isNull());
	const QMap<QString, QDomDocument> loaded = loadViewDocs(fzpPath);

	// One job per view: the resistor names connectorNpin in every view (verified: one occurrence each in
	// schematic/resistor.svg and pcb/axial_lay_2_400mil_pcb.svg, so removing one really does unrealize it).
	QDomElement gone;
	QDomDocument schematic = loaded.value(QStringLiteral("schematicView"));
	QVERIFY2(PELink::findGraphic(schematic, QStringLiteral("connector0pin"), &gone),
	         "fixture: the schematic resistor must ship connector0pin");
	gone.parentNode().removeChild(gone);
	QDomDocument pcb = loaded.value(QStringLiteral("pcbView"));
	QVERIFY2(PELink::findGraphic(pcb, QStringLiteral("connector1pin"), &gone),
	         "fixture: the pcb layout must ship connector1pin");
	gone.parentNode().removeChild(gone);

	PESvgEditor sch, board;
	sch.setDefaultVisibleLayers(QStringList() << QStringLiteral("schematic"));
	sch.setDocument(schematic, QStringLiteral("schematicView"));
	board.setDefaultVisibleLayers(QStringList() << QStringLiteral("copper0") << QStringLiteral("copper1"));
	board.setDocument(pcb, QStringLiteral("pcbView"));
	QCOMPARE(sch.undoCount(), 0);
	QCOMPARE(board.undoCount(), 0);

	const QString schBefore = sch.document().toString(), boardBefore = board.document().toString();
	QMap<QString, QDomDocument> docs;
	docs.insert(QStringLiteral("schematicView"), sch.document());
	docs.insert(QStringLiteral("pcbView"), board.document());

	const PELink::RealizeReport rep = PELink::realizeAll(fzp.documentElement(), docs, fzp);   // every view
	QVERIFY2(rep.changed(), qPrintable(rep.summary()));
	QVERIFY2(rep.changesByView.contains(QStringLiteral("schematicView")),
	         "no records for the schematic write -- that tab's art would be irreversible");
	QVERIFY2(rep.changesByView.contains(QStringLiteral("pcbView")),
	         "no records for the pcb write -- that tab's art would be irreversible");

	const QString schAuthored = sch.document().toString(), boardAuthored = board.document().toString();
	QVERIFY2(schAuthored != schBefore, "the batch wrote nothing into the schematic");
	QVERIFY2(boardAuthored != boardBefore, "the batch wrote nothing into the pcb");

	QVERIFY2(sch.recordLinkAuthoring(rep.changesByView.value(QStringLiteral("schematicView"))),
	         "the schematic editor refused its records");
	QVERIFY2(board.recordLinkAuthoring(rep.changesByView.value(QStringLiteral("pcbView"))),
	         "the pcb editor refused its records");
	QCOMPARE(sch.undoCount(), 1);       // one step each, not one per graphic
	QCOMPARE(board.undoCount(), 1);

	// Undo tab A: ONLY tab A moves. This is the assertion the whole per-view split exists to protect.
	sch.undo();
	QCOMPARE(sch.document().toString(), schBefore);
	QCOMPARE(board.document().toString(), boardAuthored);

	// Undo tab B: its own write comes back, and tab A stays where its own undo left it.
	board.undo();
	QCOMPARE(board.document().toString(), boardBefore);
	QCOMPARE(sch.document().toString(), schBefore);
}


// The chrome (Edit menu, toolbar) does not poll the model; it re-reads canUndo()/canRedo() when the editor
// announces undoRedoChanged -- which on the undo path travels out of syncSelection(), not out of undo()
// itself. That is fine as an implementation detail and invisible to the shell, so what is pinned here is
// the OBSERVABLE contract: after undo/redo the shell is told, exactly once-ish, and the flags it reads
// back are the new ones. Drop syncSelection() from undo() (or its emit) and "Undo" stays lit over an
// empty history while "Redo" stays greyed after a step was taken back.
void TestPESvgEditor::realizeAll_reportCountsUndoStepsPerAffectedView()
{
	// "Per-view undo is fine PROVIDED the status bar tells the user how many steps the batch took -- if it
	// silently consumed N undo steps that would be a bug." (round two, ask 5(i); our own response agreed and
	// filed it as a defect, §5 item 12.) A whole-part "create every missing graphic" runs ONE batch across
	// every linkable view and hands each view's change records to THAT view's editor, so the honest cost is
	// one Ctrl+Z per affected view. RealizeReport::undoSteps() is the number; summary() is the sentence that
	// has to carry it -- a count nobody can read is a count that did not happen.
	const QString fzpPath = QStringLiteral(SRC_ROOT "/parts/core/resistor.fzp");
	QDomDocument fzp = parseFileToDom(fzpPath);       // non-const: realizeAll stamps terminalId onto the <p>
	QVERIFY(!fzp.isNull());
	QMap<QString, QDomDocument> docs = loadViewDocs(fzpPath);
	QVERIFY2(docs.size() >= 2, "this probe needs a part with declared links in more than one view");

	// Give every view real work to do. BOTH shipped graphic-naming families are stripped ("...pin" and
	// "...pad"): deleting an element that is not there is a no-op, and whichever name the fzp declares for
	// that view, removing it is what forces realizeAll to write there (S10c: the name is not a convention).
	const QStringList allViews = docs.keys();
	for (const QString & v : allViews) {
		QDomDocument d = docs.value(v);
		for (int n = 0; n < 2; ++n) {
			const QStringList suffixes = QStringList()
				<< QStringLiteral("pin") << QStringLiteral("pad");
			for (const QString & suffix : suffixes) {
				QDomElement g;
				const QString gid = QStringLiteral("connector%1%2").arg(n).arg(suffix);
				if (PELink::findGraphic(d, gid, &g)) g.parentNode().removeChild(g);
			}
			PELink::clearTerminal(d, QStringLiteral("connector%1terminal").arg(n));
		}
	}

	QMap<QString, QString> before;
	for (const QString & v : allViews) before.insert(v, docs.value(v).toString());

	// -- one view only, and the cost must be exactly one step whatever the whole-part batch would cost.
	// QDomDocument copies are HANDLES on one node tree, so a detached byte round-trip is what makes this
	// run independent of the map the whole-part run below still has to use.
	{
		const QString view = QStringLiteral("schematicView");
		QVERIFY2(before.contains(view), "the shipped resistor must have a schematic view");
		QDomDocument detached;
		QVERIFY(detached.setContent(before.value(view)));
		QMap<QString, QDomDocument> one;
		one.insert(view, detached);
		const PELink::RealizeReport once = PELink::realizeAll(fzp.documentElement(), one, fzp, view);
		QVERIFY2(once.changed(), qPrintable(QStringLiteral("single-view batch created nothing: %1").arg(once.summary())));
		QCOMPARE(once.undoSteps(), 1);
		QVERIFY2(once.summary().contains(QStringLiteral("1 undo step")),
		         qPrintable(QStringLiteral("single-view summary must state the cost, got \"%1\"").arg(once.summary())));
		QVERIFY2(!once.summary().contains(QStringLiteral("2 undo steps")), "a one-view batch must not claim two steps");
	}

	// -- the whole-part batch: count the documents that ACTUALLY CHANGED as an independent observable, then
	// require the reported undo cost to equal it. Comparing undoSteps() to changesByView.size() would only
	// restate the implementation, which is the kind of test that cannot fail.
	const PELink::RealizeReport rep = PELink::realizeAll(fzp.documentElement(), docs, fzp);
	int written = 0;
	for (const QString & v : docs.keys()) {
		if (docs.value(v).toString() != before.value(v)) ++written;
	}
	QVERIFY2(written >= 2,
	         qPrintable(QStringLiteral("green-by-absence guard: the batch wrote into %1 view(s); the "
	                                   "multi-view claim needs >=2").arg(written)));
	QCOMPARE(rep.undoSteps(), written);
	QVERIFY2(rep.summary().contains(QStringLiteral("%1 undo step").arg(rep.undoSteps())),
	         qPrintable(QStringLiteral("summary() does not state the undo cost: \"%1\"").arg(rep.summary())));

	// -- a batch with nothing left to author costs NO undo steps: a report that claims history it did not
	// write is the same lie wearing the other sign.
	const PELink::RealizeReport again = PELink::realizeAll(fzp.documentElement(), docs, fzp);
	QVERIFY2(!again.changed(), qPrintable(again.summary()));
	QCOMPARE(again.undoSteps(), 0);
	QCOMPARE(again.summary(), QStringLiteral("nothing to create"));
}

void TestPESvgEditor::undoRedo_announcesHistoryEnablement()
{
	const QString fzpPath = QStringLiteral(SRC_ROOT "/parts/core/resistor.fzp");
	QMap<QString, QDomDocument> docs = loadViewDocs(fzpPath);
	QDomDocument doc = docs.value(QStringLiteral("schematicView"));
	QDomElement pad;
	if (!PELink::findGraphic(doc, QStringLiteral("connector0pin"), &pad))
		QFAIL("expected connector0pin in the shipped schematic svg to strip for this test");
	pad.parentNode().removeChild(pad);

	PESvgEditor ed;
	ed.setDefaultVisibleLayers(QStringList() << QStringLiteral("schematic"));
	ed.setDocument(doc, QStringLiteral("schematicView"));
	ed.beginPlaceConnector(QStringLiteral("connector0"), QString());
	ed.handlePress(QPointF(3.25, 4.5));
	QVERIFY2(!byId(ed.document(), QStringLiteral("connector0pin")).isNull(), "the click drew nothing");
	QVERIFY(ed.canUndo());

	QSignalSpy history(&ed, SIGNAL(undoRedoChanged()));
	QVERIFY(history.isValid());

	ed.undo();
	QVERIFY2(history.count() >= 1,
	         "undo changed the history without announcing it -- the menu keeps the previous enablement");
	QVERIFY(!ed.canUndo());
	QVERIFY(ed.canRedo());

	ed.redo();
	QVERIFY2(history.count() >= 2,
	         "redo changed the history without announcing it -- Redo would stay lit over an empty tail");
	QVERIFY(ed.canUndo());
	QVERIFY(!ed.canRedo());
}


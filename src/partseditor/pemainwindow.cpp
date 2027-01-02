/*******************************************************************

Part of the Fritzing project - http://fritzing.org
Copyright (c) 2007-2019 Fritzing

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

#include "pemainwindow.h"
#include <QMenuBar>
#include <QMenu>
#include <QFileDialog>
#include <QKeySequence>
#include <QSettings>
#include <QSignalBlocker>

#include "pemetadataview.h"
#include "peconnectorsview.h"
#include "pecommands.h"
#include "pehistoryentrydialog.h"
#include "pesvgpartloader.h"
#include "peunits.h"
#include "pealign.h"
#include "peviewwriter.h"
#include "pefzputil.h"
#include "pelinkstatus.h"
#include "pelinkwidget.h"
#include "pelinkpanel.h"

#include "../debugdialog.h"
#include "../referencemodel/referencemodel.h"
#include "../utils/textutils.h"
#include "../utils/folderutils.h"
#include "../items/paletteitem.h"
#include "../model/modelpart.h"
#include "../svg/kicadmodule2svg.h"
#include "../svg/kicadschematic2svg.h"
#include "../svg/gedaelement2svg.h"

#include <QtDebug>
#include <QInputDialog>
#include <QApplication>
#include <QTabWidget>
#include <QMessageBox>
#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QDate>
#include <QRegularExpression>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QLineEdit>
#include <QFontComboBox>
#include <QPushButton>
#include <QColorDialog>
#include <QHBoxLayout>
#include <QCloseEvent>
#include <QDockWidget>
#include <QTimer>
#include <QElapsedTimer>
#include <QDateTime>
#include <QToolButton>

#include <algorithm>
#include <limits>

static const QString ReferenceFileString("referenceFile");

// Change-metadata edits are coalesced onto the undo stack after this many ms (was SketchWidget::PropChangeDelay).
static constexpr int PropChangeDelay = 100;

// Sort connector <connector> elements by the integer embedded in their id/name (ascending).
bool byID(QDomElement & c1, QDomElement & c2)
{
	int c1id = -1;
	int c2id = -1;
	QRegularExpressionMatch match;
	int ix = c1.attribute("id").indexOf(IntegerFinder, 0, &match);
	if (ix >= 0) c1id = match.captured(0).toInt();
	match = QRegularExpressionMatch();
	ix = c2.attribute("id").indexOf(IntegerFinder, 0, &match);
	if (ix >= 0) c2id = match.captured(0).toInt();
	match = QRegularExpressionMatch();
	ix = c2.attribute("name").indexOf(IntegerFinder, 0, &match);
	if (ix >= 0) c2id = qMax(c2id, match.captured(0).toInt());

	return c1id < c2id;
}

// Next version for the save-gate "bump" checkbox: integer "4" -> "5"; dotted "1.1" -> "1.2" (bump the
// last numeric run); empty -> "1"; otherwise unchanged.
static QString bumpedVersion(const QString & current) {
	QString v = current.trimmed();
	if (v.isEmpty()) return QStringLiteral("1");
	bool ok = false;
	int n = v.toInt(&ok);
	if (ok) return QString::number(n + 1);
	int i = v.length() - 1;
	while (i >= 0 && v.at(i).isDigit()) --i;
	bool tailOk = false;
	int tn = v.mid(i + 1).toInt(&tailOk);
	if (tailOk) return v.left(i + 1) + QString::number(tn + 1);
	return v;
}

////////////////////////////////////////////////////
// Construction / central tab host

// The moduleId a Parts Editor launched with no palette item opens instead of refusing to open. Kept as a
// named constant so the golden test can assert the very same id the window uses -- a default that drifts out
// of the parts library is invisible at compile time and silently reproduces the blank-window bug (see the
// comment at its use site).
static const char kBlankLaunchDefaultModuleID[] = "ResistorModuleID";

PEMainWindow::PEMainWindow(ReferenceModel * referenceModel, QWidget * parent)
	: MainWindow(referenceModel, parent),
	m_guid(TextUtils::getRandText()),
	m_prefix("prefix0000"),
	m_fileIndex(0),
	m_currentViewId(ViewLayer::BreadboardView),
	m_canSave(false),
	m_gaveSaveWarning(false)
{
	m_viewOrder << ViewLayer::BreadboardView << ViewLayer::SchematicView
	            << ViewLayer::PCBView << ViewLayer::IconView;

	m_userPartsFolderPath = FolderUtils::getLocalPartsPath() + "/user/";
	m_userPartsFolderSvgPath = m_userPartsFolderPath;

	// R2: the readout unit is a real preference; seed it before any editor exists so the first tab
	// already shows the user's chosen unit rather than px.
	m_readoutUnits = PEUnits::readPreference();
}

PEMainWindow::~PEMainWindow()
{
	Q_FOREACH (QString string, m_filesToDelete) {
		QFile::remove(string);
	}
	QDir dir = QDir::temp();
	dir.rmdir(makeDirName());
}

// PE window setup. The base MainWindow::init wires the legacy SketchWidget/graphics-view/welcome/
// programming/layer-palette/bin-manager spine (all null here, hence the crash on PE open). PE overrides it:
// it only needs the central tab host (filled by initSketchWidgets) and an active undo group wired to this
// window's stack. setInitialItem (the load entry) populates the tabs and shows the current view.
void PEMainWindow::init(ReferenceModel * referenceModel, bool)
{
	m_referenceModel = referenceModel;

	initSketchWidgets(false);

	// PEMainWindow::init() overrides MainWindow::init() and skips the base window chrome, so m_statusBar
	// (assigned only by the base init) is null here. QMainWindow::statusBar() creates the bar on first call
	// (per Qt docs). Assigning it now is what lets every status-bar control below -- the units readout, the
	// snap/grid controls, the text controls, and the M1 X/Y/W/H position fields -- actually get built.
	// Without this they all hit their "m_statusBar == nullptr" guard and silently no-op, so the PE shows no
	// measurement system at all even though the code is present and unit-tested.
	if (m_statusBar == nullptr) {
		m_statusBar = statusBar();
	}

	// R2: build the shared readout + unit selector once the central tab host exists, then wire it into
	// the editors that initSketchWidgets just created.
	initUnitsReadout();
	initSnapControls();
	initTextControls();
	initPositionControls();
	initPeMenu();
	Q_FOREACH (ViewLayer::ViewID viewID, m_viewOrder) {
		wireEditorUnits(editorFor(viewID));
		wireEditorPosition(editorFor(viewID));
	}

	m_undoView = new QUndoView();
	m_undoGroup = new QUndoGroup(this);
	m_undoView->setGroup(m_undoGroup);
	m_undoGroup->setActiveStack(m_undoStack);

	setInitialView();
}

// R3: expose the alignment engine's two settings. Kept in the status bar next to the R2 units readout
// rather than in a menu: PE's init() override deliberately skips the base menu builder, so a menu action
// here would mean reaching into the inherited menu plumbing (and the crash-on-close we just fixed is the
// cautionary tale for assuming inherited members exist). A status-bar pair is self-contained.
//
// The grid list is in MILS, matching the preference key's unit and the fork's PCB convention; the value
// shown to the user is what PEAlign stores, so what the label says and what snaps are the same number.
// Build the PE window's own File/Edit menu. Everything here is created and owned locally -- no
// createFileMenuActions()/createFileMenu() -- because those base builders assign members (m_undoShortcut
// and friends) that this init() path otherwise never touches, and MainWindow::~MainWindow() deletes them
// unconditionally. Owning the actions here keeps the window's lifetime self-contained.
void PEMainWindow::initPeMenu()
{
	QMenu * fileMenu = menuBar()->addMenu(tr("&File"));

	// New part: opens the always-shipped resistor template as a fresh, unsaved part (new moduleID/family/
	// variant). The first Save becomes a complete standalone-part Save-As. Ctrl+N.
	QAction * newAct = fileMenu->addAction(tr("&New Part..."), this, [this] { newPart(); });
	newAct->setShortcut(QKeySequence::New);
	newAct->setStatusTip(tr("Start a new part from a template (all view tabs render and have real layers)"));

	QAction * saveAct = fileMenu->addAction(tr("&Save"), this, [this] { saveCurrentView(); });
	saveAct->setShortcut(QKeySequence::Save);
	saveAct->setStatusTip(tr("Write the edited graphics back to the file they were loaded from"));

	QAction * saveAsAct = fileMenu->addAction(tr("Save &As..."), this, [this] { saveCurrentViewAs(); });
	saveAsAct->setShortcut(QKeySequence::SaveAs);

	// Save as new part: writes a fresh copy under a new moduleID rather than overwriting the file the part
	// was opened from (the non-destructive variant flow -- M6). For a bundled/read-only part Save already
	// routes here; this makes it explicit and available even when the current file IS writable.
	QAction * saveAsNewAct = fileMenu->addAction(tr("Save as &New Part..."), this, [this] { saveAllViewsAsNew(); });
	saveAsNewAct->setStatusTip(tr("Save a copy of this part under a new id, leaving the original untouched"));

	fileMenu->addSeparator();
	QAction * importAct = fileMenu->addAction(tr("&Import SVG into View..."), this,
	                                          [this] { importSvgIntoCurrentView(); });
	importAct->setStatusTip(tr("Clone an external .svg into the current view's layer (undoable)"));

	// CAD-converter import: convert a native KiCad footprint / KiCad symbol / GEDA element to SVG and clone it
	// into the active view. Same insert path (undoable, id-de-collided) as "Import SVG"; only the converter in
	// front differs. Kept in a submenu so the three formats don't clutter the top level.
	QMenu * cadMenu = fileMenu->addMenu(tr("Import &CAD into View"));
	cadMenu->addAction(tr("KiCad &Footprint (.kicad_mod)..."), this,
	                   [this] { importCadIntoCurrentView(CadKicadFootprint); });
	cadMenu->addAction(tr("KiCad &Symbol (.lib)..."), this,
	                   [this] { importCadIntoCurrentView(CadKicadSchematic); });
	cadMenu->addAction(tr("&GEDA Element (.e)..."), this,
	                   [this] { importCadIntoCurrentView(CadGeda); });

	fileMenu->addSeparator();
	QAction * closeAct = fileMenu->addAction(tr("&Close"), this, &QWidget::close);
	closeAct->setShortcut(QKeySequence::Close);

	QMenu * toolsMenu = menuBar()->addMenu(tr("&Tools"));
	// One submenu per kind the renderer can actually draw AND measure (see PESvgEditor::creatableKinds):
	// every item creates art that is immediately selectable, movable, resizable, undoable and saved. Each
	// submenu offers the default layer plus every layer group the CURRENT view exposes (copper0, copper1,
	// silkscreen, ...), so a shape can be authored on a chosen layer -- this is what "make this shape a
	// via / hole on copper" needs. Layers are view-dependent, so they are repopulated on aboutToShow.
	for (const QString & kind : PESvgEditor::creatableKinds()) {
		QMenu * kindMenu = toolsMenu->addMenu(tr("New %1").arg(kind));
		kindMenu->addAction(tr("(default layer)"), this, [this, kind] { createInCurrentView(kind, QString()); });
		kindMenu->addSeparator();
		connect(kindMenu, &QMenu::aboutToShow, this, [this, kind, kindMenu] {
			// Rebuild the layer rows for the active view; drop the default row (index 0) + separator (1).
			while (kindMenu->actions().size() > 2) delete kindMenu->actions().at(kindMenu->actions().size() - 1);
			PESvgEditor * editor = editorFor(m_currentViewId);
			if (editor == nullptr) return;
			for (const QString & layer : editor->availableLayers()) {
				kindMenu->addAction(layer, this, [this, kind, layer] { createInCurrentView(kind, layer); });
			}
		});
	}
	toolsMenu->addSeparator();
	QAction * delAct = toolsMenu->addAction(tr("&Delete selected"), this, [this] { deleteInCurrentView(); });
	delAct->setShortcut(QKeySequence::Delete);
	delAct->setEnabled(false);          // nothing is selected at launch
	m_deleteAct = delAct;               // kept so a selection change can enable it (see wireEditorUnits)

	// R5c: move the SELECTED graphic to a different layer of the current view -- the edit counterpart of
	// the layer-targeted create. Layers are view-dependent, so the rows are repopulated on aboutToShow from
	// the active editor, and the whole submenu is greyed unless a graphic is selected (a layer group or
	// id-less art can't be moved, and moveSelectedToLayer also refuses those -- see its guards).
	QMenu * moveMenu = toolsMenu->addMenu(tr("Move selected to layer"));
	m_moveToLayerMenu = moveMenu;
	moveMenu->setEnabled(false);        // nothing selected at launch
	connect(moveMenu, &QMenu::aboutToShow, this, [this, moveMenu] {
		while (!moveMenu->actions().isEmpty()) delete moveMenu->actions().last();
		PESvgEditor * editor = editorFor(m_currentViewId);
		if (editor == nullptr) return;
		const QStringList layers = editor->availableLayers();
		if (layers.isEmpty()) moveMenu->addAction(tr("(no layers in this view)"))->setEnabled(false);
		for (const QString & layer : layers)
			moveMenu->addAction(layer, this, [this, layer] { moveSelectedToLayer(layer); });
	});

	QMenu * viewMenu = menuBar()->addMenu(tr("&View"));

	QAction * zoomInAct = viewMenu->addAction(tr("Zoom &In"), this, [this] { zoomCurrentView(1.25); });
	zoomInAct->setShortcut(QKeySequence::ZoomIn);
	QAction * zoomOutAct = viewMenu->addAction(tr("Zoom &Out"), this, [this] { zoomCurrentView(1.0 / 1.25); });
	zoomOutAct->setShortcut(QKeySequence::ZoomOut);

	viewMenu->addAction(tr("Actual Size (100%)"), this, [this] {
		if (PESvgEditor * e = editorFor(m_currentViewId)) e->zoomActualSize();
		updateZoomLabel();
	});
	QAction * fitAct = viewMenu->addAction(tr("&Fit to Window"), this, [this] {
		if (PESvgEditor * e = editorFor(m_currentViewId)) e->fitToWindow();
		updateZoomLabel();
	});
	fitAct->setShortcut(QKeySequence(tr("Ctrl+0")));

	viewMenu->addSeparator();
	QAction * rulerAct = viewMenu->addAction(tr("Show &Rulers"));
	rulerAct->setCheckable(true);
	rulerAct->setStatusTip(tr("On-canvas rulers, origin marker and live dimension labels (px/in/mm/mil)"));
	// Seed the checked state from the SAME persisted preference the editors read (default on). Without this
	// the action always started unchecked while the rulers themselves defaulted to visible, so the first
	// click appeared to do nothing (it checked the box but rulers were already on) and the item read as
	// "not selected" despite the rulers showing -- the reported toggle desync. blockSignals so seeding does
	// not fire the handler before every editor exists.
	m_rulersAction = rulerAct;
	{
		const bool rulersOn = QSettings().value(QLatin1String(PESvgEditor::kRulersPreferenceKey), true).toBool();
		const QSignalBlocker blocker(rulerAct);
		rulerAct->setChecked(rulersOn);
	}
	connect(rulerAct, &QAction::toggled, this, [this](bool on) {
		for (ViewLayer::ViewID vid : m_viewOrder)
			if (PESvgEditor * e = editorFor(vid)) e->setRulersVisible(on);
	});
	viewMenu->addSeparator();
	QAction * termAct = viewMenu->addAction(tr("Show Terminal Handles"));
	termAct->setCheckable(true);
	termAct->setStatusTip(tr("Drag the red handles to anchor where each connector connects to this part"));
	connect(termAct, &QAction::toggled, this, [this](bool on) {
		for (ViewLayer::ViewID vid : m_viewOrder)
			if (PESvgEditor * e = editorFor(vid)) e->setTerminalEditing(on);
		// Re-seed the linker's checkbox from the editors (it is a per-view box; this is the whole-part
		// switch), so the two controls cannot end up disagreeing about what is on screen.
		retargetLinkPanel();
	});
	m_terminalModeAct = termAct;

	// The per-view linker dock. Reachable from the menu as well as the canvas chip, because a dock the
	// user can only open by clicking a strip that only appears when something is broken cannot be opened
	// to LOOK before anything is wrong.
	QAction * linkerAct = viewMenu->addAction(tr("Connector Linker"));
	linkerAct->setCheckable(true);
	linkerAct->setStatusTip(tr("Show the connector linking panel for the view you are on"));
	connect(linkerAct, &QAction::toggled, this, [this](bool on) {
		if (m_linkDock == nullptr) return;
		m_linkDock->setVisible(on);
		if (on) retargetLinkPanel();
	});
	m_linkerAct = linkerAct;

	viewMenu->addSeparator();
	m_zoomLabel = new QLabel(tr("zoom: --"), this);
	m_zoomLabel->setObjectName(QStringLiteral("PEZoomLabel"));
	menuBar()->setCornerWidget(m_zoomLabel, Qt::TopRightCorner);

	QMenu * editMenu = menuBar()->addMenu(tr("&Edit"));

	QAction * undoAct = editMenu->addAction(tr("&Undo"), this, [this] {
		if (PESvgEditor * e = editorFor(m_currentViewId)) e->undo();
	});
	undoAct->setShortcut(QKeySequence::Undo);

	QAction * redoAct = editMenu->addAction(tr("&Redo"), this, [this] {
		if (PESvgEditor * e = editorFor(m_currentViewId)) e->redo();
	});
	redoAct->setShortcut(QKeySequence::Redo);

	// G: duplicate the selected graphic in place (de-collided copy on its own layer, nudged). Ctrl+D.
	QAction * dupAct = editMenu->addAction(tr("&Duplicate"), this, [this] { duplicateInCurrentView(); });
	dupAct->setShortcut(QKeySequence(tr("Ctrl+D")));
	dupAct->setEnabled(false);            // nothing selected at launch (enabled with the selection, see below)
	m_duplicateAct = dupAct;              // kept so a selection change can enable it (see wireEditorUnits)

	// Kept so a change in the ACTIVE editor's history can re-enable them. Enablement is driven by the
	// editor's own canUndo()/canRedo() (see updateEditActions), NOT the inherited MainWindow m_undoStack,
	// which the sole-renderer editors never touch -- binding to it was the reason Undo never enabled.
	m_undoAct = undoAct;
	m_redoAct = redoAct;
	m_undoAct->setEnabled(false);
	m_redoAct->setEnabled(false);
}

void PEMainWindow::updateEditActions()
{
	PESvgEditor * e = editorFor(m_currentViewId);
	if (m_undoAct) m_undoAct->setEnabled(e != nullptr && e->canUndo());
	if (m_redoAct) m_redoAct->setEnabled(e != nullptr && e->canRedo());
}

// Save the active view's svg back to the file it came from. The editor owns the raw on-disk bytes, so
// this is a lossless geometry round-trip; a part loaded from a resource or read-only library simply has
// no path and falls through to Save As.
void PEMainWindow::saveCurrentView()
{
	PESvgEditor * editor = editorFor(m_currentViewId);
	if (editor == nullptr) return;
	if (!editor->saveToPath()) saveCurrentViewAs();
}

// Default Save-As filename derived from the current file: see PESvgEditor::uniquePartFile (name-01.svg,
// bumped past any that already exist). Shared so the shell and the engine agree on the de-collision rule.
void PEMainWindow::saveCurrentViewAs()
{
	PESvgEditor * editor = editorFor(m_currentViewId);
	if (editor == nullptr) return;

	const QString cur = editor->currentFilepath();
	const QString start = cur.isEmpty()
	                      ? (m_originalFzpPath.isEmpty() ? QDir::homePath() : QFileInfo(m_originalFzpPath).absolutePath())
	                      : PESvgEditor::uniquePartFile(cur);   // name-01.svg, de-collided
	const QString path = QFileDialog::getSaveFileName(this, tr("Save As"), start,
	                                                  tr("SVG images (*.svg);;All files (*)"));
	if (path.isEmpty()) return;
	editor->saveToPath(path);
}

// Import a raw .svg into the active view by cloning its whole root into the current layer -- reusing the
// proven insertGraphic path (recursive id de-collision + layer routing + one undoable Create), so the
// imported art renders through the self-paint surface and needs no new importer. Non-destructive and
// undoable, exactly like inserting a library graphic.
void PEMainWindow::importSvgIntoCurrentView()
{
	PESvgEditor * editor = editorFor(m_currentViewId);
	if (editor == nullptr) return;
	const QString start = m_originalFzpPath.isEmpty() ? QDir::homePath() : QFileInfo(m_originalFzpPath).absolutePath();
	const QString path = QFileDialog::getOpenFileName(this, tr("Import SVG"), start, tr("SVG images (*.svg)"));
	if (path.isEmpty()) return;

	QFile f(path);
	if (!f.open(QIODevice::ReadOnly)) {
		statusBar()->showMessage(tr("Cannot open %1").arg(path), 5000);
		return;
	}
	QDomDocument foreign;
	if (!foreign.setContent(&f)) {
		statusBar()->showMessage(tr("%1 is not a valid SVG").arg(QFileInfo(path).fileName()), 5000);
		return;
	}
	f.close();
	const QDomElement src = foreign.documentElement();
	if (src.isNull() || src.tagName().compare(QLatin1String("svg"), Qt::CaseInsensitive) != 0) {
		statusBar()->showMessage(tr("%1 is not an SVG document").arg(QFileInfo(path).fileName()), 5000);
		return;
	}
	const QString id = editor->insertGraphic(src, QString(), QStringLiteral("import_"));
	if (id.isEmpty())
		statusBar()->showMessage(tr("Nothing imported -- this view has no layer group to add the SVG into"), 5000);
	else
		statusBar()->showMessage(tr("Imported %1 as %2").arg(QFileInfo(path).fileName(), id), 4000);
}

// Parse a converter's SVG output into a document and hand back its <svg> root (null if it isn't an SVG
// document). Kept static + side-effect-free so the "converter output is a real, insertable svg" property is
// golden-testable without a window -- the import slot just wraps this with convert()/insertGraphic().
QDomElement PEMainWindow::parseCadSvg(const QString & svg, QDomDocument * docOut)
{
	QDomDocument doc;
	if (!doc.setContent(svg)) return QDomElement();
	QDomElement root = doc.documentElement();
	if (root.isNull() || root.tagName().compare(QLatin1String("svg"), Qt::CaseInsensitive) != 0)
		return QDomElement();
	if (docOut) *docOut = doc;
	return root;
}

// Convert a KiCad footprint (.kicad_mod) or schematic symbol (.lib) or a GEDA element (.e) to SVG and clone
// the result into the active view -- reusing the same proven insertGraphic path as "Import SVG" (recursive id
// de-collision + layer routing + one undoable create), so imported CAD art renders through the self-paint
// surface, is selectable/movable, and is undone in one step. The converter (KicadModule2Svg /
// KicadSchematic2Svg / GedaElement2Svg) is pure file->svg-string; this slot is only the choose-convert-insert
// glue. When a footprint/symbol file holds several items, the first is offered; a richer picker is a later
// refinement (the converter also exposes listModules/listDefs).
void PEMainWindow::importCadIntoCurrentView(CadFormat format)
{
	PESvgEditor * editor = editorFor(m_currentViewId);
	if (editor == nullptr) return;

	const QString filter = (format == CadGeda) ? tr("GEDA element (*.e)")
	                   : (format == CadKicadSchematic) ? tr("KiCad symbol library (*.lib)")
	                                                   : tr("KiCad footprint (*.kicad_mod)");
	const QString start = m_originalFzpPath.isEmpty() ? QDir::homePath() : QFileInfo(m_originalFzpPath).absolutePath();
	const QString path = QFileDialog::getOpenFileName(this, tr("Import CAD graphic"), start, filter);
	if (path.isEmpty()) return;

	QString svg;
	if (format == CadGeda) {
		GedaElement2Svg conv;
		svg = conv.convert(path, true);            // allowPadsAndPins: an imported footprint's pads are geometry
	} else if (format == CadKicadSchematic) {
		const QStringList defs = KicadSchematic2Svg::listDefs(path);
		if (defs.isEmpty()) { statusBar()->showMessage(tr("No symbols found in %1").arg(QFileInfo(path).fileName()), 5000); return; }
		KicadSchematic2Svg conv;
		svg = conv.convert(path, defs.first());
	} else {
		const QStringList mods = KicadModule2Svg::listModules(path);
		if (mods.isEmpty()) { statusBar()->showMessage(tr("No footprints found in %1").arg(QFileInfo(path).fileName()), 5000); return; }
		KicadModule2Svg conv;
		svg = conv.convert(path, mods.first(), true);
	}

	QDomDocument foreign;
	const QDomElement src = parseCadSvg(svg, &foreign);
	if (src.isNull()) {
		statusBar()->showMessage(tr("Nothing imported -- %1 did not convert to an SVG graphic").arg(QFileInfo(path).fileName()), 6000);
		return;
	}
	const QString id = editor->insertGraphic(src, QString(), QStringLiteral("cad_"));
	if (id.isEmpty())
		statusBar()->showMessage(tr("Nothing imported -- this view has no layer group to add the graphic into"), 5000);
	else
		statusBar()->showMessage(tr("Imported %1 as %2").arg(QFileInfo(path).fileName(), id), 4000);
}

void PEMainWindow::initSnapControls()
{
	if (m_snapEnabledBtn != nullptr) return;      // idempotent -- called once from init()
	if (m_statusBar == nullptr) return;

	m_snapEnabledBtn = new QToolButton(this);
	m_snapEnabledBtn->setText(tr("Snap"));
	m_snapEnabledBtn->setCheckable(true);
	m_snapEnabledBtn->setToolTip(tr("Snap dragged graphics to edges and centres of the others"));
	const bool snapOn = PEAlign::readSnapPreference();
	m_snapEnabledBtn->setChecked(snapOn);
	connect(m_snapEnabledBtn, &QToolButton::toggled, this, [this](bool on) {
		Q_FOREACH (ViewLayer::ViewID viewID, m_viewOrder)
			if (PESvgEditor * e = editorFor(viewID)) e->setSnapEnabled(on);
	});
	m_statusBar->addWidget(m_snapEnabledBtn);

	m_gridBox = new QComboBox(this);
	m_gridBox->setToolTip(tr("Also snap the dragged point to a grid, in mils (0 = off)"));
	// 0 first, and read back from the preference so a restart does not silently change the pitch.
	const double curMils = PEAlign::pxToMils(PEAlign::readGridPreference());
	for (const double mils : { 0.0, 1.0, 5.0, 10.0, 25.4, 50.8 }) {
		m_gridBox->addItem(mils <= 0.0 ? tr("grid: off")
		                               : QStringLiteral("grid: %1 mil").arg(mils, 0, 'g', 3), mils);
	}
	int idx = 0;
	for (int i = 0; i < m_gridBox->count(); ++i)
		if (qAbs(m_gridBox->itemData(i).toDouble() - curMils) < 0.01) { idx = i; break; }
	m_gridBox->setCurrentIndex(idx);
	connect(m_gridBox, &QComboBox::currentIndexChanged, this, [this](int) {
		const double mils = m_gridBox->itemData(m_gridBox->currentIndex()).toDouble();
		// The setter is what persists the preference, so pushing the value to every view editor is also
		// what makes the choice survive a restart -- do not add a separate write here.
		Q_FOREACH (ViewLayer::ViewID viewID, m_viewOrder)
			if (PESvgEditor * e = editorFor(viewID)) e->setGridPx(PEAlign::milsToPx(mils));
	});
	m_statusBar->addWidget(m_gridBox);

	// Push the seeded preference into the editors too: they read the settings at construction, but if a
	// second PE window is opened the preference is already the user's, and leaving one window out of sync
	// with the shared setting is how "I turned it off in this window and it is on in that one" happens.
	Q_FOREACH (ViewLayer::ViewID viewID, m_viewOrder) {
		if (PESvgEditor * e = editorFor(viewID)) {
			e->setSnapEnabled(snapOn);
			e->setGridPx(PEAlign::readGridPreference());
		}
	}
}

// Text/label editing chrome: a content field, a font-size spin and a font-family picker, hosted in the
// status bar next to the thickness spin. A created <text> that you could only ever read back as "text"
// would be the exact deal-breaker the product owner called out, so every text property the renderer honours
// (content, size, face) is exposed and writes back through the same undoable DOM path as everything else.
// The whole group is hidden unless a <text> is selected -- there is no way to type into "nothing".
void PEMainWindow::initTextControls()
{
	if (m_textGroup != nullptr) return;          // idempotent
	if (m_statusBar == nullptr) return;

	m_textGroup = new QWidget(this);
	QHBoxLayout * lay = new QHBoxLayout(m_textGroup);
	lay->setContentsMargins(0, 0, 0, 0);
	lay->setSpacing(4);

	m_textContent = new QLineEdit(m_textGroup);
	m_textContent->setObjectName("PETextContent");
	m_textContent->setPlaceholderText(tr("label text"));
	m_textContent->setToolTip(tr("Content of the selected label"));
	m_textContent->setFixedWidth(140);
	lay->addWidget(new QLabel(tr("text:"), m_textGroup));
	lay->addWidget(m_textContent);

	m_fontSizeSpin = new QDoubleSpinBox(m_textGroup);
	m_fontSizeSpin->setObjectName("PEFontSizeSpin");
	m_fontSizeSpin->setRange(0.1, 10000.0);
	m_fontSizeSpin->setDecimals(2);
	m_fontSizeSpin->setSingleStep(0.5);
	m_fontSizeSpin->setPrefix(tr("size: "));
	m_fontSizeSpin->setToolTip(tr("Font size of the selected label (svg user units)"));
	lay->addWidget(m_fontSizeSpin);

	m_fontFamily = new QFontComboBox(m_textGroup);
	m_fontFamily->setObjectName("PEFontFamily");
	m_fontFamily->setEditable(true);
	m_fontFamily->setToolTip(tr("Font family of the selected label"));
	m_fontFamily->setFixedWidth(140);
	lay->addWidget(m_fontFamily);

	m_textColorBtn = new QPushButton(tr("colour"), m_textGroup);
	m_textColorBtn->setObjectName("PETextColorBtn");
	m_textColorBtn->setToolTip(tr("Fill colour of the selected label"));
	lay->addWidget(m_textColorBtn);

	m_textGroup->setVisible(false);              // revealed only when a <text> is selected
	m_statusBar->addPermanentWidget(m_textGroup);

	connect(m_textContent, &QLineEdit::editingFinished, this, [this] {
		if (PESvgEditor * e = editorFor(m_currentViewId)) e->setSelectedText(m_textContent->text());
	});
	connect(m_fontSizeSpin, &QDoubleSpinBox::editingFinished, this, [this] {
		if (PESvgEditor * e = editorFor(m_currentViewId)) e->setSelectedFontSize(m_fontSizeSpin->value());
	});
	connect(m_fontFamily, QOverload<int>::of(&QComboBox::activated), this, [this](int) {
		// activated fires only on genuine user interaction, never on the programmatic setCurrentFont() we
		// do while seeding -- so selecting a label can't itself push a font change. The chosen face applies
		// to every view tab: a part's labels should not silently switch face as you move between views.
		applyTextFontToAll();
	});
	connect(m_textColorBtn, &QPushButton::clicked, this, [this] {
		PESvgEditor * e = editorFor(m_currentViewId);
		if (e == nullptr) return;
		const QColor init(e->selectedTextColor().isEmpty() ? QColor(Qt::black) : QColor(e->selectedTextColor()));
		const QColor c = QColorDialog::getColor(init, this, tr("Label colour"));
		if (c.isValid()) e->setTextColor(c.name());
	});
}

// Seed + reveal the text controls from the just-selected element. Called from each editor's
// elementSelected, so the fields always reflect what is actually selected.
void PEMainWindow::updateTextControls(const QString & selId)
{
	if (m_textGroup == nullptr) return;
	PESvgEditor * e = editorFor(m_currentViewId);
	const bool isText = e != nullptr && !selId.isEmpty() && e->selectedKind() == QLatin1String("text");
	m_textGroup->setVisible(isText);
	if (!isText) return;

	const QSignalBlocker bc(m_textContent), bs(m_fontSizeSpin), bf(m_fontFamily);  // seed without firing
	m_textContent->setText(e->selectedText());
	const double fs = e->selectedFontSize();
	m_fontSizeSpin->setValue(fs > 0.0 ? fs : 8.0);
	if (!e->selectedFontFamily().isEmpty()) m_fontFamily->setCurrentFont(QFont(e->selectedFontFamily()));
	// Reflect the label's current fill on the colour button (defaults to black, the svg initial value) so the
	// control shows what it will edit, not a stale swatch from the previously-selected label.
	if (m_textColorBtn) {
		const QColor c(e->selectedTextColor().isEmpty() ? QColor(Qt::black) : QColor(e->selectedTextColor()));
		const bool dark = c.lightnessF() < 0.5;
		m_textColorBtn->setText(QStringLiteral("  "));
		m_textColorBtn->setStyleSheet(QStringLiteral(
			"QPushButton{background:%1;color:%2;border:1px solid #888;border-radius:3px;padding:1px 10px;}")
			.arg(c.name()).arg(dark ? QStringLiteral("#fff") : QStringLiteral("#000")));
	}
}

// ---- Measurement M1: numeric X / Y / W / H entry ---------------------------------
//
// The roadmap's "shapes and text need an editable x/y, some way" -- until now the ONLY numeric view of a
// selection was a read-only status string, so positioning was drag-only ("mostly blind"). This adds four
// unit-aware spin fields that both SHOW the current selection and WRITE it: type a value and the shape
// moves/resizes precisely on the canvas, in px/in/mm/mil, undoably. W/H grey out for a move-only kind
// (circle/text/path) because the canvas has no honest per-axis box resize for them -- so the panel never
// offers a width it would silently distort.
void PEMainWindow::initPositionControls()
{
	if (m_posGroup != nullptr) return;          // idempotent
	if (m_statusBar == nullptr) return;

	m_posGroup = new QWidget(this);
	QHBoxLayout * lay = new QHBoxLayout(m_posGroup);
	lay->setContentsMargins(0, 0, 0, 0);
	lay->setSpacing(3);

	// 0=X 1=Y 2=W 3=H. Negative is legal for X/Y (geometry lives left/above the svg origin); size fields are
	// clamped >= 0 by their range. Wide enough to not scroll on a mm value with 3 decimals.
	static const char * const kLabels[4] = { "X", "Y", "W", "H" };
	for (int i = 0; i < 4; ++i) {
		QDoubleSpinBox * sp = new QDoubleSpinBox(m_posGroup);
		sp->setObjectName(QString::fromLatin1("PEPosField%1").arg(QLatin1String(kLabels[i])));
		sp->setRange(i < 2 ? -100000.0 : 0.0, 100000.0);
		sp->setDecimals(3);
		sp->setButtonSymbols(QAbstractSpinBox::NoButtons);
		sp->setFixedWidth(78);
		sp->setPrefix(QString::fromLatin1("%1:").arg(QLatin1String(kLabels[i])));
		sp->setToolTip(tr("%1 of the selection, in the current unit").arg(QLatin1String(kLabels[i])));
		lay->addWidget(sp);
		m_posSpin[i] = sp;

		QDoubleSpinBox * captured = sp;
		const int axis = i;
		connect(sp, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [this, captured, axis](double v) {
			PESvgEditor * e = editorFor(m_currentViewId);
			if (e == nullptr || e->selectedId().isEmpty()) return;
			// Convert the shown value from the readout unit into svg user units, and fold it into the
			// selection's current box so only THIS field's component changes (a Y edit must not disturb X).
			const double px = PEUnits::unitsToPx(v, m_readoutUnits);
			QRectF cur = e->selectedBox();
			if (cur.isNull()) return;
			switch (axis) {
				case 0: cur.moveTopLeft(QPointF(px, cur.top())); break;
				case 1: cur.moveTopLeft(QPointF(cur.left(), px)); break;
				case 2: cur.setWidth(px); break;
				case 3: cur.setHeight(px); break;
			}
			e->setSelectedBox(cur, axis >= 2);
		});
	}

	m_posGroup->setVisible(false);              // revealed only when a graphic is selected
	m_statusBar->addPermanentWidget(m_posGroup);
}

void PEMainWindow::updatePositionControls()
{
	if (m_posGroup == nullptr) return;
	PESvgEditor * e = editorFor(m_currentViewId);
	const bool has = e != nullptr && !e->selectedId().isEmpty();
	m_posGroup->setVisible(has);
	if (!has) return;

	const QRectF b = e->selectedBox();
	if (b.isNull()) { m_posGroup->setVisible(false); return; }
	const bool resizable = e->selectionResizable();

	// Seed without firing valueChanged (which would push a redundant undo step for a value we just wrote).
	const QSignalBlocker bl(m_posSpin[0]), bl2(m_posSpin[1]), bl3(m_posSpin[2]), bl4(m_posSpin[3]);
	m_posSpin[0]->setValue(PEUnits::pxToUnits(b.x(), m_readoutUnits));
	m_posSpin[1]->setValue(PEUnits::pxToUnits(b.y(), m_readoutUnits));
	m_posSpin[2]->setValue(PEUnits::pxToUnits(b.width(), m_readoutUnits));
	m_posSpin[3]->setValue(PEUnits::pxToUnits(b.height(), m_readoutUnits));
	// Position is always editable; size only for a kind the canvas can box-resize.
	m_posSpin[0]->setEnabled(true);
	m_posSpin[1]->setEnabled(true);
	m_posSpin[2]->setEnabled(resizable);
	m_posSpin[3]->setEnabled(resizable);
}

// Live re-seed after the selection's box changes (drag commit / grip resize / a numeric write from the
// editor side) and a unit change, so the fields never go stale mid-edit and re-format with the unit.
void PEMainWindow::wireEditorPosition(PESvgEditor * editor)
{
	if (editor == nullptr) return;
	connect(editor, &PESvgEditor::selectionResized, this, [this] { updatePositionControls(); });
	connect(editor, &PESvgEditor::unitsChanged, this, [this](const QString &) { updatePositionControls(); });
}

void PEMainWindow::applyTextFontToAll()
{
	if (m_fontFamily == nullptr) return;
	const QString fam = m_fontFamily->currentFont().family();
	Q_FOREACH (ViewLayer::ViewID viewID, m_viewOrder) {
		if (PESvgEditor * e = editorFor(viewID)) e->setSelectedFontFamily(fam);
	}
}

void PEMainWindow::closeEvent(QCloseEvent * event)
{
	// An unsaved-changes prompt is a deal-breaker feature, and each view tab is a SEPARATE PESvgEditor
	// with its own dirty flag -- so "close" must consult every one. Saving only the active tab would
	// silently discard edits sitting in another tab when the user clicks the window's X. confirmClose
	// returns false on Cancel (or a failed save), so we ignore the close and keep the window open; the
	// first dirty tab prompts and, once saved/discarded, is no longer dirty, so exactly one dialog shows.
	Q_FOREACH (ViewLayer::ViewID viewID, m_viewOrder) {
		PESvgEditor * e = editorFor(viewID);
		if (e != nullptr && !e->confirmClose(this)) { event->ignore(); return; }
	}
	QMainWindow::closeEvent(event);
}

QWidget * PEMainWindow::createTabWidget() {
	auto * tabWidget = new QTabWidget(this);
	tabWidget->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
	tabWidget->setObjectName("pe_tabs");
	connect(tabWidget, SIGNAL(currentChanged(int)), this, SLOT(tabWidget_currentChanged(int)));
	return tabWidget;
}

void PEMainWindow::addTab(QWidget * widget, const QString & label) {
	qobject_cast<QTabWidget *>(m_tabWidget)->addTab(widget, label);
	setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
}

int PEMainWindow::currentTabIndex() {
	return qobject_cast<QTabWidget *>(m_tabWidget)->currentIndex();
}

void PEMainWindow::setCurrentTabIndex(int index) {
	qobject_cast<QTabWidget *>(m_tabWidget)->setCurrentIndex(index);
}

QWidget * PEMainWindow::currentTabWidget() {
	return qobject_cast<QTabWidget *>(m_tabWidget)->currentWidget();
}

void PEMainWindow::initSketchWidgets(bool) {
	m_tabWidget = createTabWidget();
	setCentralWidget(m_tabWidget);

	// One PESvgEditor per view (Breadboard / Schematic / PCB / Icon), each its own tab in m_viewOrder
	// order. Each editor owns its view QDomDocument (the sole model of that graphic); loadViewDocument
	// feeds them below and setCurrentViewId switches tabs. No shared editor / no hidden document swap.
	Q_FOREACH (ViewLayer::ViewID viewID, m_viewOrder) {
		PESvgEditor * editor = new PESvgEditor(this);
		editor->setProperty("peViewId", static_cast<int>(viewID));
		m_editors.insert(viewID, editor);
		addTab(editor, viewName(viewID));
	}

	m_metadataView = new PEMetadataView(m_referenceModel, this);
	addTab(m_metadataView, tr("Metadata"));
	connect(m_metadataView, SIGNAL(metadataChanged(const QString &, const QString &)), this, SLOT(metadataChanged(const QString &, const QString &)), Qt::DirectConnection);
	connect(m_metadataView, SIGNAL(tagsChanged(const QStringList &)), this, SLOT(tagsChanged(const QStringList &)), Qt::DirectConnection);
	connect(m_metadataView, SIGNAL(propertiesChanged(const QHash<QString, QString> &)), this, SLOT(propertiesChanged(const QHash<QString, QString> &)), Qt::DirectConnection);
	connect(m_metadataView, SIGNAL(historyChanged(const QList<HistoryEntry> &)), this, SLOT(historyChanged(const QList<HistoryEntry> &)), Qt::DirectConnection);

	m_connectorsView = new PEConnectorsView(this);
	addTab(m_connectorsView, tr("Connectors"));
	connect(m_connectorsView, SIGNAL(connectorMetadataChanged(ConnectorMetadata *)), this, SLOT(connectorMetadataChanged(ConnectorMetadata *)), Qt::DirectConnection);
	connect(m_connectorsView, SIGNAL(connectorsTypeChanged(Connector::ConnectorType)), this, SLOT(connectorsTypeChanged(Connector::ConnectorType)), Qt::DirectConnection);
	connect(m_connectorsView, SIGNAL(removedConnectors(QList<ConnectorMetadata *> &)), this, SLOT(removedConnectors(QList<ConnectorMetadata *> &)), Qt::DirectConnection);
	connect(m_connectorsView, SIGNAL(connectorCountChanged(int)), this, SLOT(connectorCountChanged(int)), Qt::DirectConnection);

	// The Links tab: the whole-part VERIFICATION table -- read the part, see every declared-vs-drawn
	// mismatch at once, fix them in bulk. Every view's editor reports linkStateChanged when its
	// terminal/pin authoring changes, which re-reads the whole table (cheap: a scan of a few small DOMs,
	// and it must be whole because a link spans views).
	m_linkWidget = new PELinkWidget(this);
	addTab(m_linkWidget, tr("Links"));
	connect(m_linkWidget, SIGNAL(realizeRequested()), this, SLOT(realizeMissingLinks()));
	// Selecting a row highlights that connector on the canvas. This sat unwired for a session on the
	// grounds that PESvgEditor had no "show me connector 5" entry point -- setHighlightedConnector is
	// exactly that, so the gap is closed here rather than left documented.
	connect(m_linkWidget, SIGNAL(connectorSelected(QString)), this, SLOT(highlightConnector(QString)));

	// The per-view linker: a dock, not a tab. Linking is done WHILE looking at the view whose pins you are
	// placing, so putting it in a tab would hide the very canvas you are clicking on. One panel serves all
	// three connector views by retargeting to whichever tab is current (retargetLinkPanel).
	m_linkPanel = new PELinkPanel(this);
	m_linkDock = new QDockWidget(tr("Connector Linker"), this);
	m_linkDock->setObjectName(QStringLiteral("PELinkDock"));
	m_linkDock->setAllowedAreas(Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea);
	m_linkDock->setFeatures(QDockWidget::DockWidgetClosable | QDockWidget::DockWidgetFloatable
	                        | QDockWidget::DockWidgetMovable);
	m_linkDock->setWidget(m_linkPanel);
	addDockWidget(Qt::RightDockWidgetArea, m_linkDock);

	connect(m_linkPanel, SIGNAL(placeRequested(QString,QString)), this, SLOT(placeLink(QString,QString)));
	connect(m_linkPanel, SIGNAL(placeAllRequested()), this, SLOT(placeAllInCurrentView()));
	connect(m_linkPanel, SIGNAL(clearAnchorRequested(QString)), this, SLOT(clearAnchorInCurrentView(QString)));
	connect(m_linkPanel, SIGNAL(terminalModeToggled(bool)), this, SLOT(setTerminalModeForCurrentView(bool)));
	connect(m_linkPanel, SIGNAL(connectorHighlighted(QString)), this, SLOT(highlightConnector(QString)));
	connect(m_linkDock, SIGNAL(visibilityChanged(bool)), this, SLOT(linkDockVisibility(bool)));

	for (ViewLayer::ViewID vid : m_viewOrder) {
		PESvgEditor * e = editorFor(vid);
		if (e == nullptr) continue;
		connect(e, SIGNAL(linkStateChanged()), this, SLOT(refreshLinkDashboard()));
		// Two-way sync, both directions now live: grabbing a handle on the canvas selects the panel row,
		// and clicking the panel row rings the handle.
		connect(e, SIGNAL(connectorActivated(QString)), this, SLOT(canvasPickedConnector(QString)));
		// The editor wrote the svg; the fzp stamp is the shell's job (it owns m_fzpDocument).
		connect(e, SIGNAL(connectorPlaced(QString,QString)), this, SLOT(stampPlacedTerminal(QString,QString)));
		connect(e, SIGNAL(placeModeCancelled()), this, SLOT(clearArmedLinkRow()));
		connect(e, SIGNAL(linkChipClicked()), this, SLOT(showLinkDock()));
	}
	// Shown by default -- see PELinkPanel::dockShownByDefault. The linker acts on the view that is already
	// on screen, so starting it hidden made the first thing a user do be hunt for it in the View menu.
	m_linkDock->setVisible(PELinkPanel::dockShownByDefault());
	if (m_linkerAct) {
		const QSignalBlocker block(m_linkerAct);   // seeding the tick is not a user toggle
		m_linkerAct->setChecked(m_linkDock->isVisible());
	}
}

void PEMainWindow::setInitialView() {
	setCurrentTabIndex(0);
}

bool PEMainWindow::canSave() {
	return m_canSave;
}

////////////////////////////////////////////////////
// Sole-renderer load path

QDomDocument & PEMainWindow::viewDocument(ViewLayer::ViewID viewID) {
	switch (viewID) {
	case ViewLayer::BreadboardView: return m_breadboardDocument;
	case ViewLayer::SchematicView:  return m_schematicDocument;
	case ViewLayer::PCBView:        return m_pcbDocument;
	case ViewLayer::IconView:       return m_iconDocument;
	default:                        return m_breadboardDocument;
	}
}

PESvgEditor * PEMainWindow::editorFor(ViewLayer::ViewID viewID) {
	return m_editors.value(viewID, nullptr);
}

ViewLayer::ViewID PEMainWindow::editorViewId(const QWidget * tab) {
	bool ok = false;
	int v = tab->property("peViewId").toInt(&ok);
	return ok ? static_cast<ViewLayer::ViewID>(v) : ViewLayer::UnknownView;
}

QString PEMainWindow::viewName(ViewLayer::ViewID viewID) {
	switch (viewID) {
	case ViewLayer::BreadboardView: return tr("Breadboard");
	case ViewLayer::SchematicView:  return tr("Schematic");
	case ViewLayer::PCBView:        return tr("PCB");
	case ViewLayer::IconView:       return tr("Icon");
	default:                        return tr("Graphic");
	}
}

////////////////////////////////////////////////////
// R2: measurement / units readout

// Build (once) the status-bar coordinate readout and the px/in/mm/mil selector. The selector is a real
// preference control: choosing a unit persists it (PEUnits::writePreference) and re-seeds every editor.
void PEMainWindow::initUnitsReadout() {
	if (m_readoutLabel != nullptr) return;      // idempotent -- called once from init()

	if (m_statusBar == nullptr) return;         // no status bar to host the readout (base never built one)

	m_readoutLabel = new QLabel(this);
	m_readoutLabel->setObjectName("PEReadoutLabel");
	m_readoutLabel->setText(tr("no selection"));
	m_statusBar->addPermanentWidget(m_readoutLabel);

	m_unitsCombo = new QComboBox(this);
	m_unitsCombo->setObjectName("PEUnitsCombo");
	m_unitsCombo->setToolTip(tr("Units for the position / size readout"));
	const QStringList units = PEUnits::availableUnits();
	for (const QString & u : units) m_unitsCombo->addItem(u, u);
	const int idx = units.indexOf(m_readoutUnits);
	if (idx >= 0) m_unitsCombo->setCurrentIndex(idx);
	connect(m_unitsCombo, &QComboBox::activated, this, [this](int) {
		applyUnitsToAll(m_unitsCombo->currentData().toString());
	});
	m_statusBar->addPermanentWidget(m_unitsCombo);

	// Stroke-width (line / pad thickness) control. Appears in the status bar next to the readout; it edits
	// the CURRENTLY SELECTED element's stroke-width live and undoably. Kept disabled with no selection so
	// there is no way to set a thickness on "nothing".
	m_strokeLabel = new QLabel(tr("thickness:"), this);
	m_statusBar->addPermanentWidget(m_strokeLabel);
	m_strokeSpin = new QDoubleSpinBox(this);
	m_strokeSpin->setObjectName("PEStrokeWidthSpin");
	m_strokeSpin->setRange(0.0, 10000.0);
	m_strokeSpin->setDecimals(3);
	m_strokeSpin->setSingleStep(0.1);
	m_strokeSpin->setToolTip(tr("Stroke width of the selected shape (svg user units)"));
	m_strokeSpin->setEnabled(false);
	connect(m_strokeSpin, &QDoubleSpinBox::editingFinished, this, [this] {
		if (PESvgEditor * e = editorFor(m_currentViewId)) e->setSelectedStrokeWidth(m_strokeSpin->value());
	});
	m_statusBar->addPermanentWidget(m_strokeSpin);
}

QString PEMainWindow::readoutUnits() const {
	return m_readoutUnits;
}

// Connect one editor's readout signals to the shared status bar and seed it with the current unit.
// The editor already carries its own (preference-seeded) unit; setUnits here is what keeps every tab in
// lock-step once the user changes the selector.
void PEMainWindow::wireEditorUnits(PESvgEditor * editor) {
	if (editor == nullptr) return;

	connect(editor, &PESvgEditor::selectionInfo, this, [this](const QString & text) {
		if (m_readoutLabel) m_readoutLabel->setText(text.isEmpty() ? tr("no selection") : text);
	});
	connect(editor, &PESvgEditor::cursorMoved, this, [this](const QPointF &, const QString & formatted) {
		if (m_readoutLabel) m_readoutLabel->setText(formatted);
	});
	// "Delete selected" means something only while something is selected, so drive it from the editor's
	// own selection rather than guessing. It is the same signal the marquee is drawn from, so the menu can
	// not disagree with what is on the canvas.
	connect(editor, &PESvgEditor::elementSelected, this, [this](const QString & id) {
		if (m_deleteAct) m_deleteAct->setEnabled(!id.isEmpty());
		if (m_moveToLayerMenu) m_moveToLayerMenu->setEnabled(!id.isEmpty());   // R5c
		if (m_duplicateAct) m_duplicateAct->setEnabled(!id.isEmpty());         // G
		// Seed + enable the thickness control off the just-selected element's real stroke-width.
		if (m_strokeSpin) {
			PESvgEditor * e = editorFor(m_currentViewId);
			const bool has = !id.isEmpty() && e != nullptr;
			m_strokeSpin->setEnabled(has);
			if (m_strokeLabel) m_strokeLabel->setEnabled(has);
			if (has) {
				const QSignalBlocker block(m_strokeSpin);   // don't fire editingFinished while seeding
				m_strokeSpin->setValue(e->selectedStrokeWidth());
			}
		}
		// Reveal/seed the text-label controls iff the selection is a <text> (content/size/face editable).
		updateTextControls(id);
		// Reveal + seed the numeric X/Y/W/H fields for the new selection (M1).
		updatePositionControls();
	});
	// The editor keeps its own undo history; every push/undo/redo re-emits this, so the Edit-menu items
	// track the active editor's real state instead of the (unused) MainWindow undo stack.
	connect(editor, &PESvgEditor::undoRedoChanged, this, [this] { updateEditActions(); });

	editor->setUnits(m_readoutUnits);
}

// ---- R4/R5 shell helpers -------------------------------------------------------

void PEMainWindow::zoomCurrentView(qreal factor)
{
	PESvgEditor * editor = editorFor(m_currentViewId);
	if (editor == nullptr) return;
	// Zoom about the scene centre: the menu item has no cursor to anchor on, and the alternative
	// (viewport centre) is what the user is already looking at. Wheel zoom still anchors at the pointer.
	editor->zoomBy(factor, editor->sceneCentreForZoom());
	updateZoomLabel();
}

void PEMainWindow::updateZoomLabel()
{
	if (m_zoomLabel == nullptr) return;
	const PESvgEditor * editor = editorFor(m_currentViewId);
	if (editor == nullptr) { m_zoomLabel->setText(tr("zoom: --")); return; }
	m_zoomLabel->setText(tr("zoom: %1%").arg(qRound(editor->zoom() * 100.0)));
}

void PEMainWindow::createInCurrentView(const QString & kind, const QString & targetLayer)
{
	PESvgEditor * editor = editorFor(m_currentViewId);
	if (editor == nullptr) return;
	const QString id = editor->createGraphic(kind, QRectF(), targetLayer);
	if (id.isEmpty()) {
		// Say so. A create that silently does nothing is the failure mode this whole surface was built to
		// remove -- the old parts editor's "Add graphic" was exactly a silent no-op.
		statusBar()->showMessage(tr("Cannot add a %1: this view has no matching layer group to add it to").arg(kind), 5000);
		return;
	}
	statusBar()->showMessage(targetLayer.isEmpty()
	                             ? tr("Added %1").arg(kind)
	                             : tr("Added %1 on layer %2").arg(kind, targetLayer), 3000);
}

void PEMainWindow::deleteInCurrentView()
{
	PESvgEditor * editor = editorFor(m_currentViewId);
	if (editor == nullptr) return;
	const QString id = editor->selectedId();
	if (id.isEmpty()) return;
	if (!editor->deleteGraphic(id)) {
		statusBar()->showMessage(tr("Cannot delete %1: a whole layer group cannot be removed here").arg(id), 5000);
		return;
	}
	if (m_readoutLabel) m_readoutLabel->setText(tr("no selection"));
	if (m_deleteAct) m_deleteAct->setEnabled(false);
}

void PEMainWindow::moveSelectedToLayer(const QString & targetLayer)
{
	PESvgEditor * editor = editorFor(m_currentViewId);
	if (editor == nullptr) return;
	const QString id = editor->selectedId();
	if (id.isEmpty()) return;
	const QString moved = editor->moveSelectedToLayer(targetLayer);
	if (moved.isEmpty()) {
		// Honest: either it was already on that layer, or the target isn't a layer of this view, or the
		// selection isn't a movable graphic. A silent no-op is the failure mode this surface exists to kill.
		statusBar()->showMessage(tr("Cannot move %1 to %2: already there, or not a layer of this view")
		                             .arg(id, targetLayer), 5000);
		return;
	}
	statusBar()->showMessage(tr("Moved %1 to layer %2").arg(moved, targetLayer), 3000);
}

void PEMainWindow::duplicateInCurrentView()
{
	PESvgEditor * editor = editorFor(m_currentViewId);
	if (editor == nullptr) return;
	if (editor->selectedId().isEmpty()) return;               // nothing selected: honest no-op
	const QString dup = editor->duplicateSelected();
	if (dup.isEmpty()) {
		statusBar()->showMessage(tr("Cannot duplicate: the selection is not a copyable graphic"), 5000);
		return;
	}
	statusBar()->showMessage(tr("Duplicated as %1").arg(dup), 3000);
}

// Apply a unit choice app-wide: keep the selector in sync, push it into every editor (which persists the
// preference and re-formats any live selection), and record it as the source of truth here.
void PEMainWindow::applyUnitsToAll(const QString & unit) {
	if (!PEUnits::isKnownUnit(unit)) return;    // honest no-op; the combo can only offer known units
	m_readoutUnits = unit;
	if (m_unitsCombo) {
		const int idx = PEUnits::availableUnits().indexOf(unit);
		if (idx >= 0 && m_unitsCombo->currentIndex() != idx) m_unitsCombo->setCurrentIndex(idx);
	}
	Q_FOREACH (ViewLayer::ViewID viewID, m_viewOrder) {
		if (PESvgEditor * editor = editorFor(viewID)) editor->setUnits(unit);
	}
	// M1: the numeric fields are shown in the readout unit, so a unit switch must re-format them.
	updatePositionControls();
}


bool PEMainWindow::loadViewDocument(ViewLayer::ViewID viewID) {
	// One diagnostic line per outcome. Every failure branch here has been the silent explanation for a
	// blank view tab, and none of them logged anything -- a "schematic/icon is blank" report was
	// undiagnosable without a rebuild per hypothesis. DebugDialog is the route that actually survives
	// headlessly (qWarning goes nowhere in a sandbox), and -debug <file> / the default AppData debug.txt
	// both capture it.
	const char * viewName = ViewLayer::viewIDXmlName(viewID).toLatin1().constData();
	QDomElement root = m_fzpDocument.documentElement();
	QDomElement views = root.firstChildElement("views");
	QDomElement view = views.firstChildElement(ViewLayer::viewIDXmlName(viewID));
	if (view.isNull()) {
		DebugDialog::debug(QString("PE loadViewDocument: %1 -- no <%2> element in the fzp").arg(viewName).arg(viewName));
		return false;
	}
	QDomElement layers = view.firstChildElement("layers");
	QString shortPath = layers.attribute("image");
	if (shortPath.isEmpty()) {
		DebugDialog::debug(QString("PE loadViewDocument: %1 -- <layers> has no image attribute").arg(viewName));
		return false;
	}

	QFileInfo fzpInfo(m_originalFzpPath);
	QDir fzpDir = fzpInfo.absoluteDir();          // e.g. <partsroot>/core  (or .../user)
	// The <layers image> path (e.g. "pcb/xxx.svg", "icon/xxx.svg") is relative to the parts library's
	// svg tree for that family: <partsroot>/svg/<family>, where <family> is the fzp's containing folder
	// name (core / contrib / user ...). The fzp itself lives at <partsroot>/<family>/xxx.fzp.
	QDir svgRoot(fzpDir.absolutePath() + "/../svg/" + fzpDir.dirName());
	QString canonicalViewPath = svgRoot.absoluteFilePath(shortPath);

	QFile file(canonicalViewPath);
	DebugDialog::debug(QString("PE loadViewDocument: %1 resolving '%2'").arg(viewName, canonicalViewPath));
	if (!file.open(QIODevice::ReadOnly)) {
		DebugDialog::debug(QString("PE loadViewDocument: %1 FAILED to open %2").arg(viewName, canonicalViewPath));
		return false;
	}
	QDomDocument::ParseResult result = viewDocument(viewID).setContent(&file);
	file.close();
	if (!result) {
		DebugDialog::debug(QString("PE loadViewDocument: %1 FAILED to parse %2").arg(viewName, canonicalViewPath));
		return false;
	}

	PESvgEditor * editor = editorFor(viewID);
	if (!editor) {
		DebugDialog::debug(QString("PE loadViewDocument: %1 parsed but has NO EDITOR TAB").arg(viewName));
		return false;
	}
	// Seed the view's declared layers BEFORE setDocument so the tab renders exactly its own layers -- the
	// same per-view selection the standalone tool gets from the loader. This is what makes each tab a real
	// workspace rather than a shared show-all canvas: on a pcb doc whose copper0/copper1 share one file, the
	// pcb tab must show {silkscreen,copper0,copper1} and never bleed into another view. Read straight from the
	// fzp <layers> the image was resolved from (the source of truth for which group ids this view owns).
	QStringList declaredLayers;
	for (QDomElement ly = layers.firstChildElement("layer"); !ly.isNull(); ly = ly.nextSiblingElement("layer")) {
		const QString lid = ly.attribute("layerId");
		if (!lid.isEmpty()) declaredLayers << lid;
	}
	editor->setDefaultVisibleLayers(declaredLayers);
	editor->setDocument(viewDocument(viewID), ViewLayer::viewIDXmlName(viewID));
	// Terminal authoring (C): hand the editor the connector ids whose terminals this view anchors, read from
	// each connector's <p layer="..."/> (so the breadboard editor gets breadboard-layer connectors, the pcb
	// editor copper ones, etc). The handles only appear in Terminal Mode (View menu); seeding here means
	// toggling it on needs no fzp re-read.
	editor->setConnectors(connectorIdsForView(viewID));
	// ...and which graphic each of those connectors is declared as IN THIS VIEW (connectorNpad on most
	// shipped copper, connectorNpin elsewhere). Without this the editor could only guess, and guessing
	// wrong means the canvas highlight and the terminal handles land on nothing exactly on the views
	// where the name differs -- i.e. PCB.
	updateConnectorGraphicIds();
	DebugDialog::debug(QString("PE loadViewDocument: %1 loaded ok (layers=%2)").arg(viewName, declaredLayers.join(",")));
	return true;
}

QStringList PEMainWindow::connectorIdsForView(ViewLayer::ViewID viewID)
{
	// A connector belongs to a view if any of its <p> elements names a layer this view declares (matching
	// the same fzp <layers> the image was resolved from). Returns the connector's id, in fzp order.
	QStringList ids;
	QDomElement root = m_fzpDocument.documentElement();
	QDomElement views = root.firstChildElement("views");
	QDomElement view = views.firstChildElement(ViewLayer::viewIDXmlName(viewID));
	if (view.isNull()) return ids;
	QDomElement layers = view.firstChildElement("layers");
	QSet<QString> declared;
	for (QDomElement ly = layers.firstChildElement("layer"); !ly.isNull(); ly = ly.nextSiblingElement("layer"))
		declared.insert(ly.attribute("layerId"));

	QDomElement connectors = root.firstChildElement("connectors");
	for (QDomElement c = connectors.firstChildElement("connector"); !c.isNull(); c = c.nextSiblingElement("connector")) {
		QDomElement cviews = c.firstChildElement("views");
		bool inThisView = false;
		QDomNodeList ps = cviews.elementsByTagName("p");
		for (int n = 0; n < ps.count(); ++n) {
			if (declared.contains(ps.at(n).toElement().attribute("layer"))) { inThisView = true; break; }
		}
		if (inThisView) {
			const QString cid = c.attribute("id");
			if (!cid.isEmpty()) ids << cid;
		}
	}
	return ids;
}

void PEMainWindow::updateConnectorGraphicIds()
{
	// The one place the fzp's declaration is translated into per-view graphic ids. Nothing downstream may
	// derive a connector's graphic name from the connector id: Fritzing has no such convention (943 of the
	// 1456 shipped core pcb svgs declare connectorNpad, 253 connectorNpin), and every place that assumed
	// "...pin" silently found the schematic and missed the copper -- the reported "highlight works on the
	// schematic tab, not on PCB".
	if (m_fzpDocument.isNull()) return;
	const QDomElement root = m_fzpDocument.documentElement();
	Q_FOREACH (ViewLayer::ViewID vid, m_viewOrder) {
		PESvgEditor * editor = editorFor(vid);
		if (editor == nullptr) continue;
		const QString xmlName = ViewLayer::viewIDXmlName(vid);
		QMap<QString, QStringList> ids;
		Q_FOREACH (const QString & cid, PELink::connectorIdsForView(root, xmlName))
			ids.insert(cid, PELink::graphicIdsForView(root, cid, xmlName));
		editor->setConnectorGraphicIds(ids);
	}
}

QMap<QString, QDomDocument> PEMainWindow::linkViewDocs()
{
	// Only the three views that can carry a connector (PELink::linkableViews); the icon view never does.
	QMap<QString, QDomDocument> docs;
	Q_FOREACH (ViewLayer::ViewID viewID, m_viewOrder) {
		const QString name = ViewLayer::viewIDXmlName(viewID);
		if (name != "breadboardView" && name != "schematicView" && name != "pcbView") continue;
		PESvgEditor * editor = editorFor(viewID);
		docs.insert(name, editor ? editor->document() : viewDocument(viewID));
	}
	return docs;
}

int PEMainWindow::refreshLinkDashboard()
{
	const QMap<QString, QDomDocument> docs = linkViewDocs();
	const int problems = m_linkWidget
							 ? m_linkWidget->refresh(m_fzpDocument.documentElement(), docs)
							 : 0;

	// Per-tab chips. Each view gets its OWN count: a chip on the PCB tab reporting the schematic's
	// problems would send the user hunting for a pin that is not on that page, which is worse than no chip.
	const QList<PELink::Row> rows = PELink::build(m_fzpDocument.documentElement(), docs);
	// An fzp-side edit changes the declared ids too (connectorCountChanged stamps a fresh
	// <p svgId="..."/>), so re-feed every editor alongside the dashboard.
	updateConnectorGraphicIds();
	for (ViewLayer::ViewID vid : m_viewOrder) {
		PESvgEditor * e = editorFor(vid);
		if (e == nullptr) continue;
		e->setLinkProblemCount(PELink::problemsIn(rows, ViewLayer::viewIDXmlName(vid)));
	}

	// One line per refresh: this is the only way to see, from a headless/unattended run, whether the table
	// the user is looking at actually reflects the fzp-vs-svg comparison (qWarning does not reach a
	// terminal here -- see AGENTS §5 -- so it goes to the debug log).
	DebugDialog::debug(QString("PE link dashboard: %1 unrealized link(s) across views %2")
	                       .arg(problems)
	                       .arg(docs.keys().join(",")));
	if (m_linkPanel) retargetLinkPanel();
	return problems;
}

void PEMainWindow::realizeMissingLinks()
{
	// QDomDocument handles share one node tree, so the copies linkViewDocs() returns ARE the editors'
	// documents: realizeAll's writes land in what the canvas renders and what save() serialises, and the
	// fzp write (stamping terminalId) lands in m_fzpDocument, which save() writes too.
	QMap<QString, QDomDocument> docs = linkViewDocs();
	const PELink::RealizeReport report = PELink::realizeAll(m_fzpDocument.documentElement(), docs, m_fzpDocument);

	if (m_linkWidget) m_linkWidget->showRealizeReport(report);

	if (report.changed()) {
		// Re-read ONLY the views the batch actually wrote, and hand each its own records so the batch lands
		// on that tab's undo stack as ONE step. A plain reloadFromDocument() refreshes the canvas but leaves
		// the writes irreversible -- which is exactly what this path used to be, and why "create every
		// missing graphic" could not be taken back.
		Q_FOREACH (ViewLayer::ViewID viewID, m_viewOrder) {
			const QString name = ViewLayer::viewIDXmlName(viewID);
			if (!report.changesByView.contains(name)) continue;
			PESvgEditor * editor = editorFor(viewID);
			if (editor == nullptr) {
				// Loud on purpose: linkViewDocs() falls back to the loaded view svg when a tab has no
				// editor, so a write to that view lands in a document nothing renders -- the batch is lost
				// and an invisible loss is the one outcome worse than a refusal.
				DebugDialog::debug(QString("PE realizeMissingLinks: '%1' reported writes but has no editor "
				                           "tab -- those graphics cannot reach the canvas").arg(name));
				continue;
			}
			if (!editor->recordLinkAuthoring(report.changesByView.value(name))) {
				// The batch reported writes for this view but produced no restorable records. The DOM write
				// still stands, so the canvas must at least be re-read; and the gap is logged, because a
				// silent step in history is what this function used to be unconditionally.
				DebugDialog::debug(QString("PE realizeMissingLinks: '%1' reported writes with no undo "
				                           "records -- refreshing the view without history").arg(name));
				editor->reloadFromDocument();
			}
		}
	}
	refreshLinkDashboard();
	// The whole-part batch is the one that can cost more than one Ctrl+Z, so this is the surface that owes
	// the user the count (review §5 item 12). RealizeReport::summary() carries it; printing only "created
	// 8 pins" here would leave a person three undo steps deep with no clue why the first Ctrl+Z moved one
	// tab and not the other two.
	if (statusBar()) statusBar()->showMessage(report.summary());
	DebugDialog::debug(QString("PE realizeMissingLinks: %1").arg(report.summary()));
}

//// the per-view linker (dock panel + per-tab chip)

PESvgEditor * PEMainWindow::currentLinkEditor()
{
	// The dock acts on whichever tab is showing. On Metadata / Connectors / Links the current widget is not
	// an editor, so there is no view to place into and the panel must say so rather than keep offering to
	// write into the view you left.
	QTabWidget * tw = qobject_cast<QTabWidget *>(m_tabWidget);
	return tw ? qobject_cast<PESvgEditor *>(tw->currentWidget()) : nullptr;
}

void PEMainWindow::retargetLinkPanel()
{
	if (m_linkPanel == nullptr) return;
	PESvgEditor * editor = currentLinkEditor();
	if (editor == nullptr) {
		m_linkPanel->setView(QString(), tr("This tab"));
		m_linkPanel->refresh(m_fzpDocument.documentElement(), QDomDocument());
		return;
	}
	const ViewLayer::ViewID vid = static_cast<ViewLayer::ViewID>(editor->viewID());
	m_linkPanel->setView(ViewLayer::viewIDXmlName(vid), viewName(vid));
	m_linkPanel->refresh(m_fzpDocument.documentElement(), editor->document());
	// Seed the mode checkbox from the EDITOR, never from a cached bool: View ▸ Show Terminal Handles flips
	// every editor at once, and a panel holding its own copy would silently disagree after that.
	const bool termOn = editor->isTerminalEditing();
	const QSignalBlocker block(m_linkPanel);
	m_linkPanel->setTerminalModeChecked(termOn);
	m_linkPanel->setArmedConnector(editor->placingConnector());
}

void PEMainWindow::placeLink(const QString & connectorId, const QString & terminalId)
{
	PESvgEditor * editor = currentLinkEditor();
	if (editor == nullptr) return;
	editor->beginPlaceConnector(connectorId, terminalId);
	if (m_linkPanel) m_linkPanel->setArmedConnector(connectorId);
	if (statusBar()) {
		statusBar()->showMessage(tr("Click in the %1 canvas where %2's pin belongs -- Escape cancels")
									 .arg(viewName(static_cast<ViewLayer::ViewID>(editor->viewID())), connectorId));
	}
}

void PEMainWindow::placeAllInCurrentView()
{
	PESvgEditor * editor = currentLinkEditor();
	if (editor == nullptr || m_linkPanel == nullptr) return;
	const QString view = m_linkPanel->viewXmlName();
	if (view.isEmpty()) return;

	// QDomDocument copies are handles on one node tree, so this doc IS the editor's: realizeAll's writes
	// land in what the canvas renders and what save() serialises. onlyView keeps it to this tab -- the user
	// asked to fix the view they are looking at, not to have the pcb redrawn under them.
	QMap<QString, QDomDocument> docs;
	docs.insert(view, editor->document());
	const PELink::RealizeReport report
		= PELink::realizeAll(m_fzpDocument.documentElement(), docs, m_fzpDocument, view);

	// Fold the batch into THIS tab's undo history as ONE step and re-read the tree. This also marks the
	// editor DIRTY: a raw-DOM write never touches the model's own flag, and a clean flag here would let the
	// tab close and silently lose the pins just drawn. If the batch reported writes but handed back no
	// records (it should not), still fall back to the plain refresh so the canvas is never left stale.
	const QVector<PEEngine::PEDomChange> changes = report.changesByView.value(view);
	if (!editor->recordLinkAuthoring(changes) && report.changed()) editor->reloadFromDocument();
	refreshLinkDashboard();
	if (statusBar()) statusBar()->showMessage(report.summary());
	DebugDialog::debug(QString("PE placeAllInCurrentView(%1): %2").arg(view, report.summary()));
}

void PEMainWindow::clearAnchorInCurrentView(const QString & connectorId)
{
	PESvgEditor * editor = currentLinkEditor();
	if (editor == nullptr) return;
	editor->clearTerminalFor(connectorId);     // emits linkStateChanged, which refreshes everything
}

void PEMainWindow::setTerminalModeForCurrentView(bool on)
{
	// This view only -- that is the point of a per-view panel. (View ▸ Show Terminal Handles is the
	// whole-part switch and re-targets the panel afterwards so the two stay honest about what is on.)
	if (PESvgEditor * e = currentLinkEditor()) e->setTerminalEditing(on);
}

void PEMainWindow::highlightConnector(const QString & connectorId)
{
	// Ring it in EVERY view, not just the current one. "Show me connector 5" is almost always asked to see
	// where that pin sits across views -- which is the whole thing the user is trying to verify.
	for (ViewLayer::ViewID vid : m_viewOrder) {
		if (PESvgEditor * e = editorFor(vid)) e->setHighlightedConnector(connectorId);
	}
	if (m_linkPanel) m_linkPanel->selectConnector(connectorId);
}

void PEMainWindow::canvasPickedConnector(const QString & connectorId)
{
	// Same path as the panel->canvas direction, so the two can never drift apart.
	highlightConnector(connectorId);
}

void PEMainWindow::stampPlacedTerminal(const QString & connectorId, const QString & terminalId)
{
	// The editor wrote the svg; this writes the matching <p terminalId="..."/> so fzp and svg agree. An
	// anchor that exists in the svg but is not declared is invisible to the app at load, which is a worse
	// bug than the one being fixed.
	if (terminalId.isEmpty()) return;
	QTabWidget * tw = qobject_cast<QTabWidget *>(m_tabWidget);
	PESvgEditor * editor = tw ? qobject_cast<PESvgEditor *>(tw->currentWidget()) : nullptr;
	if (editor == nullptr) return;
	const QString view = ViewLayer::viewIDXmlName(static_cast<ViewLayer::ViewID>(editor->viewID()));
	PELink::declareTerminal(m_fzpDocument, connectorId, view, terminalId);
	// The fzp itself has no dirty flag of its own -- close-prompting is driven by the editors. That holds
	// here only because the anchor is written by the same click that drew the pin, which marked the editor
	// dirty; a future fzp-only edit needs its own flag (noted, not silently assumed).
}

void PEMainWindow::showLinkDock()
{
	if (m_linkDock == nullptr) return;
	m_linkDock->setVisible(true);
	if (m_linkerAct) m_linkerAct->setChecked(true);
	retargetLinkPanel();
	m_linkDock->raise();
}

void PEMainWindow::linkDockVisibility(bool visible)
{
	if (m_linkerAct && m_linkerAct->isChecked() != visible) m_linkerAct->setChecked(visible);
	// Only remember a choice made while the window was actually up. Hiding or closing the WINDOW also hides
	// its docks and fires this signal, and persisting that would silently defeat "shown by default" on the
	// next launch -- the exact bug class this preference is meant to fix, so it gets the guard.
	if (isVisible()) QSettings().setValue(QLatin1String(PELinkPanel::kDockPreferenceKey), visible);
}

void PEMainWindow::clearArmedLinkRow()
{
	if (m_linkPanel) m_linkPanel->setArmedConnector(QString());
}


void PEMainWindow::setCurrentViewId(ViewLayer::ViewID viewID) {
	m_currentViewId = viewID;
	// The tab *is* the view switcher: find the tab hosting this view's editor and make it current.
	QTabWidget * tabs = qobject_cast<QTabWidget *>(m_tabWidget);
	if (!tabs) return;
	for (int i = 0; i < tabs->count(); ++i) {
		QWidget * w = tabs->widget(i);
		if (qobject_cast<PESvgEditor *>(w) && editorViewId(w) == viewID) {
			tabs->setCurrentIndex(i);
			if (PESvgEditor * editor = editorFor(viewID)) editor->fitToWindow();
			// Each view has its own editor and therefore its own zoom and undo history, so the readout and
			// the Edit-menu enablement have to follow the tab or they show the state of the view you left.
			updateZoomLabel();
			updateEditActions();
			if (m_deleteAct) m_deleteAct->setEnabled(editorFor(viewID) && !editorFor(viewID)->selectedId().isEmpty());
			// Move-to-layer / duplicate and the text-label controls are all selection-scoped to the
			// active tab, so a tab switch must refresh them or they show the state of the tab you left.
			{
				PESvgEditor * e = editorFor(viewID);
				const bool has = e && !e->selectedId().isEmpty();
				if (m_moveToLayerMenu) m_moveToLayerMenu->setEnabled(has);
				if (m_duplicateAct) m_duplicateAct->setEnabled(has);
				updateTextControls(has ? e->selectedId() : QString());
				updatePositionControls();
			}
			return;
		}
	}
}

void PEMainWindow::setTitle() {
	setWindowTitle(getPartTitle());
}

// The dirty/undo state lives in each PESvgEditor, NOT the (unused for PE) MainWindow QUndoStack that
// MainWindow::save()/saveAs() gate their revision-history dialog on -- so the PE can't reuse those. This is
// the PE's own non-destructive "Save as New Part": take every view editor's current svg, save each svg to a
// fresh, collision-free sibling filename (PESvgEditor::uniquePartFile), and update the editor's filepath so
// a later Save targets the new copy -- the original file is never touched. A single undoable-equivalent
// batch at the file level; the user names it via the default suggested in each dialog.
void PEMainWindow::saveAllViewsAsNew()
{
	const QString src = editorFor(m_currentViewId) ? editorFor(m_currentViewId)->currentFilepath() : QString();
	int saved = 0;
	Q_FOREACH (ViewLayer::ViewID viewID, m_viewOrder) {
		PESvgEditor * e = editorFor(viewID);
		if (e == nullptr) continue;                       // a view with no loaded document is skipped
		const QString cur = e->currentFilepath();
		if (cur.isEmpty()) continue;                      // no file to base a name on -- nothing to save
		const QString dest = PESvgEditor::uniquePartFile(cur);
		if (e->saveToPath(dest)) ++saved;
		else statusBar()->showMessage(tr("Could not save %1").arg(dest), 5000);
	}
	if (saved > 0) {
		statusBar()->showMessage(tr("Saved %1 view(s) as new part files").arg(saved), 4000);
		setTitle();
	} else if (!src.isEmpty()) {
		statusBar()->showMessage(tr("Nothing saved -- no view had a file to copy"), 5000);
	}
}


bool PEMainWindow::setInitialItem(PaletteItem * paletteItem) {
	ModelPart * originalModelPart = nullptr;
	if (paletteItem == nullptr) {
		// The part a blank launch (no palette item) falls back to. It used to be "generic_ic_dip_8_300mil",
		// which is NOT a moduleId in the bundled tree -- verified against every .fzp under parts/, none of them
		// DECLARE it; the handful of files that contain the string only reference it from another part's
		// properties. retrieveModelPart is a plain moduleID hash lookup, so it returned null, setInitialItem
		// returned false, and MainWindow deleted the window without a word. A "blank Metadata tab / empty Icon
		// tab" launch therefore never was a rendering bug: the part never loaded, in any view.
		//
		// ResistorModuleID (parts/core/resistor.fzp) is the replacement: a canonical, always-shipped core part
		// whose all four <layers image> svgs exist on disk with real content (icon/breadboard/schematic/pcb).
		// Note that "is a real part" is NOT sufficient -- the earlier candidate generic_sip_2_300mil has a
		// valid fzp and would have passed a moduleId-exists check, yet three of its four svgs are absent from
		// the tree, so it would have reproduced the exact symptom this fix exists to kill, just in three tabs
		// instead of four. The property that matters is "every view's svg resolves", which is what the golden
		// test now asserts rather than trusting the id.
		originalModelPart = m_referenceModel->retrieveModelPart(kBlankLaunchDefaultModuleID);
	} else {
		originalModelPart = paletteItem->modelPart();
	}
	if (originalModelPart == nullptr) return false;

	// Populate the "where did this come from / can I write it back" context, then hand off to the shared
	// adopt path. Kept separate from adoptLoadedPart because "New Part" adopts a TEMPLATE model part while
	// deliberately NOT adopting its save context (the new part starts unsaved and must not overwrite the
	// template), so it sets its own context and calls adoptLoadedPart directly.
	m_originalFzpPath = originalModelPart->path();
	m_originalModuleID = originalModelPart->moduleID();

	QString sanitizedModuleID = FolderUtils::sanitizeForFolder(m_originalModuleID);
	if (!sanitizedModuleID.isEmpty()) {
		m_userPartsFolderSvgPath = m_userPartsFolderPath + sanitizedModuleID + "/";
	}

	QFileInfo info(originalModelPart->path());
	m_canSave = info.absoluteFilePath().contains(m_userPartsFolderPath);

	if (!loadFzp(originalModelPart->path())) return false;

	return adoptLoadedPart(originalModelPart);
}

// Adopt an already-loaded m_fzpDocument (m_originalFzpPath / m_originalModuleID / m_canSave set by the
// caller): stamp provenance + author/date, fold @p originalModelPart's properties and connector local-names
// into the fzp, ensure family/variant, then render every view tab, the Metadata tab and the Connectors tab.
// Shared by setInitialItem (open a part from the library) and newPart() (start from a template), so the two
// load paths cannot drift -- the tail here is exactly what used to live inline in setInitialItem.
bool PEMainWindow::adoptLoadedPart(ModelPart * originalModelPart)
{
	QDomElement fzpRoot = m_fzpDocument.documentElement();
	QFileInfo info(originalModelPart->path());
	if (fzpRoot.attribute(ReferenceFileString).isEmpty()) {
		fzpRoot.setAttribute(ReferenceFileString, info.fileName());
	}

	QDomElement author = fzpRoot.firstChildElement("author");
	if (author.isNull()) {
		author = m_fzpDocument.createElement("author");
		fzpRoot.appendChild(author);
	}
	if (author.text().isEmpty()) {
		TextUtils::replaceChildText(author, QString(getenvUser()));
	}
	QDomElement date = fzpRoot.firstChildElement("date");
	if (date.isNull()) {
		date = m_fzpDocument.createElement("date");
		fzpRoot.appendChild(date);
	}
	TextUtils::replaceChildText(date, QDate::currentDate().toString(Qt::ISODate));

	QDomElement properties = fzpRoot.firstChildElement("properties");
	if (properties.isNull()) {
		properties = m_fzpDocument.createElement("properties");
		fzpRoot.appendChild(properties);
	}
	QHash<QString, QString> props = originalModelPart->properties();
	Q_FOREACH (QString key, props.keys()) {
		replaceProperty(key, props.value(key), properties);
	}

	QDomElement connectors = fzpRoot.firstChildElement("connectors");
	QDomElement connector = connectors.firstChildElement("connector");
	while (!connector.isNull()) {
		QString localName = originalModelPart->connectorLocalName(connector.attribute("id"));
		if (!localName.isEmpty()) {
			connector.setAttribute("name", localName);
		}
		connector = connector.nextSiblingElement("connector");
	}

	QDomElement epl = TextUtils::findElementWithAttribute(properties, "name", "editable pin labels");
	if (!epl.isNull()) {
		TextUtils::replaceChildText(epl, "false");
	}
	QDomElement family = TextUtils::findElementWithAttribute(properties, "name", "family");
	if (family.isNull()) {
		replaceProperty("family", m_guid, properties);
	}
	QDomElement variant = TextUtils::findElementWithAttribute(properties, "name", "variant");
	if (variant.isNull()) {
		replaceProperty("variant", makeNewVariant(family.text()), properties);
	}

	// Populate the Metadata tab from the fzp that loadFzp just parsed. The view editors are each handed
	// their document by loadViewDocument above, but the Metadata tab is a separate widget fed only by
	// initMetadata() -- and before this, nothing on the LOAD path called it. Every call site lived in a
	// change handler (changeMetadata / changeTags / changeHistory / changeProperties) or in restoreFzp, so
	// a freshly opened part showed a blank Metadata tab and only acquired its fields once you happened to
	// edit one -- which is the entire reason the tab reads as broken rather than merely empty. restoreFzp,
	// which is just a reload of the same document, already did exactly this; the initial load was simply
	// never given the call.
	if (m_metadataView) m_metadataView->initMetadata(m_fzpDocument);

	reloadAllTabs();
	setTitle();
	return true;
}

// Re-render every surface from the current m_fzpDocument: each view tab's graphic, the Metadata tab and the
// Connectors tab, then frame the breadboard. Shared by the library-open path (adoptLoadedPart), File ▸ New
// Part, and the diagnostic bare-path load (openPartPath) so a part cannot render differently depending on
// which of the three loaded it.
void PEMainWindow::reloadAllTabs()
{
	Q_FOREACH (ViewLayer::ViewID viewID, m_viewOrder) {
		loadViewDocument(viewID);
	}
	setCurrentViewId(ViewLayer::BreadboardView);
	initConnectors(true);
	// Last, once every view document exists: the link table compares the fzp against the loaded svgs, so
	// refreshing before the loads would report every connector as PinMissing.
	refreshLinkDashboard();
}

// File ▸ New Part. Start a fresh part from the always-shipped resistor template (the same proven default the
// blank launch falls back to -- see kBlankLaunchDefaultModuleID): it guarantees all four view tabs render and
// every tab has a real layer group to author into. The document is rewritten to a new moduleID/family/variant
// BEFORE the tabs are (re)built, so no editor ever shows the template's own id, and the editors are rebuilt
// against the same <layers image> paths which still resolve to the template svgs.
//
// The new part starts UNSAVED (m_canSave=false, no original path), so File ▸ Save routes to saveAs(false) --
// the existing complete standalone-part writer that stamps a fresh moduleID, writes each edited view svg and
// the part.fzp into the folder the user chooses. The template file is never touched.
void PEMainWindow::newPart()
{
	// Don't silently discard edits sitting in the current part (each tab is its own dirty editor).
	Q_FOREACH (ViewLayer::ViewID viewID, m_viewOrder) {
		PESvgEditor * e = editorFor(viewID);
		if (e != nullptr && !e->confirmClose(this)) return;   // Cancel / failed save: keep the current part
	}

	ModelPart * templatePart = m_referenceModel ? m_referenceModel->retrieveModelPart(kBlankLaunchDefaultModuleID)
	                                            : nullptr;
	if (templatePart == nullptr) {
		statusBar()->showMessage(tr("Cannot start a new part: the template part is not available"), 6000);
		return;
	}
	if (!loadFzp(templatePart->path())) return;

	QDomDocument fresh = PEFzpUtil::buildNewPartFzp(m_fzpDocument, m_guid, getPartTitle(), QString(getenvUser()));
	m_fzpDocument = fresh;

	// Deliberately a NEW part: no original file, and not writable-in-place, so the first Save becomes a
	// complete Save-As (folder + name) via the existing standalone-part writer rather than overwriting core.
	m_originalFzpPath.clear();
	m_originalModuleID.clear();
	m_userPartsFolderSvgPath = m_userPartsFolderPath;
	m_canSave = false;

	// Rebuild every view tab against the new (same-image) fzp, then the Metadata + Connectors tabs. The
	// editors already exist (init()), so this repopulates them rather than creating tabs.
	if (m_metadataView) m_metadataView->initMetadata(m_fzpDocument);
	reloadAllTabs();
	setTitle();
	statusBar()->showMessage(tr("New part started from a template -- use File > Save to choose where to store it"), 6000);
}

////////////////////////////////////////////////////
// Metadata DOM handlers

void PEMainWindow::changeSpecialProperty(const QString & name, const QString & value)
{
	QHash<QString, QString> oldProperties = getOldProperties();

	if (value.isEmpty()) {
		QMessageBox::warning(nullptr, tr("Blank not allowed", "dialog title"), tr("The value of '%1' can not be blank.").arg(name));
		m_metadataView->resetProperty(name, value);
		return;
	}

	if (oldProperties.value(name) == value) {
		return;
	}

	QHash<QString, QString> newProperties(oldProperties);
	newProperties.insert(name, value);

	auto * cpc = new ChangePropertiesCommand(this, oldProperties, newProperties, nullptr);
	cpc->setText(tr("Change %1 to %2").arg(name).arg(value));
	cpc->setSkipFirstRedo();
	changeProperties(newProperties, false);
	m_undoStack->waitPush(cpc, PropChangeDelay);
}

void PEMainWindow::metadataChanged(const QString & name, const QString & value)
{
	if (name.compare("family") == 0) {
		changeSpecialProperty(name, value);
		return;
	}

	if (name.compare("variant") == 0) {
		QString family = m_metadataView->family();
		QMultiHash<QString, QString> variants = m_referenceModel->allPropValues(family, "variant");
		QStringList values = variants.values(value);
		if (m_canSave) {
			QString moduleID = m_fzpDocument.documentElement().attribute("moduleId");
			values.removeOne(moduleID);
		}
		if (values.count() > 0) {
			QMessageBox::warning(nullptr, tr("Must be unique", "dialog title"), tr("Variant '%1' is in use. The variant name must be unique.").arg(value));
			return;
		}

		changeSpecialProperty(name, value);
		return;
	}

	QString menuText = (name.compare("description") == 0) ? tr("Change description") : tr("Change %1 to '%2'").arg(name).arg(value);

	QDomElement root = m_fzpDocument.documentElement();
	QDomElement element = root.firstChildElement(name);
	QString oldValue = element.text();
	if (oldValue == value) return;

	auto * cmc = new ChangeMetadataCommand(this, name, oldValue, value, nullptr);
	cmc->setText(menuText);
	cmc->setSkipFirstRedo();
	changeMetadata(name, value, false);
	m_undoStack->waitPush(cmc, PropChangeDelay);
}

void PEMainWindow::tagsChanged(const QStringList & newTags)
{
	QDomElement tags = m_fzpDocument.documentElement().firstChildElement("tags");
	QDomElement tag = tags.isNull() ? QDomElement() : tags.firstChildElement("tag");
	QStringList oldTags;
	while (!tag.isNull()) {
		oldTags << tag.text();
		tag = tag.nextSiblingElement("tag");
	}

	auto * ctc = new ChangeTagsCommand(this, oldTags, newTags, nullptr);
	ctc->setText(tr("Change tags"));
	ctc->setSkipFirstRedo();
	changeTags(newTags, false);
	m_undoStack->waitPush(ctc, PropChangeDelay);
}

void PEMainWindow::changeTags(const QStringList & newTags, bool updateDisplay)
{
	QDomElement root = m_fzpDocument.documentElement();
	QDomElement tags = root.firstChildElement("tags");
	if (tags.isNull()) {
		tags = m_fzpDocument.createElement("tags");
		root.appendChild(tags);
	}
	QDomElement tag = tags.firstChildElement("tag");
	while (!tag.isNull()) {
		QDomElement next = tag.nextSiblingElement("tag");
		tags.removeChild(tag);
		tag = next;
	}

	Q_FOREACH (QString newTag, newTags) {
		QDomElement t = m_fzpDocument.createElement("tag");
		tags.appendChild(t);
		TextUtils::replaceChildText(t, newTag);
	}

	if (updateDisplay) {
		m_metadataView->initMetadata(m_fzpDocument);
	}
}

void PEMainWindow::historyChanged(const QList<HistoryEntry> & newHistory)
{
	QDomElement root = m_fzpDocument.documentElement();
	QList<HistoryEntry> oldHistory = readHistory(root);

	auto * chc = new ChangeHistoryCommand(this, oldHistory, newHistory, nullptr);
	chc->setText(tr("Change revision history"));
	chc->setSkipFirstRedo();
	changeHistory(newHistory, true);
	m_undoStack->waitPush(chc, PropChangeDelay);
}

void PEMainWindow::changeHistory(const QList<HistoryEntry> & history, bool updateDisplay)
{
	QDomElement root = m_fzpDocument.documentElement();
	writeHistory(root, history);
	if (updateDisplay) {
		m_metadataView->initMetadata(m_fzpDocument);
	}
}

QList<HistoryEntry> PEMainWindow::readHistory(const QDomElement & root)
{
	QList<HistoryEntry> history;
	for (QDomElement h = root.firstChildElement("history"); !h.isNull(); h = h.nextSiblingElement("history")) {
		HistoryEntry entry;
		entry.date = h.attribute("date");
		entry.author = h.attribute("author");
		entry.mode = h.attribute("mode", "optional");
		entry.description = h.text().trimmed();
		history.append(entry);
	}

	if (history.isEmpty()) {
		QString d = root.firstChildElement("date").text().trimmed();
		QString a = root.firstChildElement("author").text().trimmed();
		if (!d.isEmpty() || !a.isEmpty()) {
			HistoryEntry entry;
			entry.date = d;
			entry.author = a;
			entry.mode = "optional";
			history.append(entry);
		}
	}

	std::stable_sort(history.begin(), history.end(), [](const HistoryEntry & a, const HistoryEntry & b) {
		return a.parsedDate() < b.parsedDate();
	});
	return history;
}

void PEMainWindow::writeHistory(QDomElement & root, const QList<HistoryEntry> & history)
{
	QDomDocument doc = root.ownerDocument();

	QDomElement h = root.firstChildElement("history");
	while (!h.isNull()) {
		QDomElement next = h.nextSiblingElement("history");
		root.removeChild(h);
		h = next;
	}

	QList<HistoryEntry> sorted = history;
	std::stable_sort(sorted.begin(), sorted.end(), [](const HistoryEntry & a, const HistoryEntry & b) {
		return a.parsedDate() < b.parsedDate();
	});

	QDomElement anchor = root.firstChildElement("date");
	if (anchor.isNull()) anchor = root.firstChildElement("author");
	if (anchor.isNull()) anchor = root.firstChildElement("title");
	if (anchor.isNull()) anchor = root.firstChildElement("version");
	QDomNode after = anchor;
	for (const HistoryEntry & entry : sorted) {
		QDomElement he = doc.createElement("history");
		he.setAttribute("date", entry.date);
		he.setAttribute("author", entry.author);
		he.setAttribute("mode", entry.mode.isEmpty() ? QString("optional") : entry.mode);
		if (!entry.description.isEmpty()) {
			he.appendChild(doc.createTextNode(entry.description));
		}
		if (after.isNull()) root.insertBefore(he, root.firstChild());
		else root.insertAfter(he, after);
		after = he;
	}

	if (!sorted.isEmpty()) {
		const HistoryEntry & newest = sorted.last();
		TextUtils::replaceElementChildText(root, "author", newest.author);
		TextUtils::replaceElementChildText(root, "date", newest.date);
	}
}

void PEMainWindow::propertiesChanged(const QHash<QString, QString> & newProperties)
{
	QHash<QString, QString> oldProperties = getOldProperties();
	auto * cpc = new ChangePropertiesCommand(this, oldProperties, newProperties, nullptr);
	cpc->setText(tr("Change properties"));
	cpc->setSkipFirstRedo();
	changeProperties(newProperties, false);
	m_undoStack->waitPush(cpc, PropChangeDelay);
}

void PEMainWindow::changeProperties(const QHash<QString, QString> & newProperties, bool updateDisplay)
{
	bool incomingFamily = newProperties.keys().contains("family");
	bool incomingVariant = newProperties.keys().contains("variant");

	QDomElement root = m_fzpDocument.documentElement();
	QDomElement properties = root.firstChildElement("properties");
	QDomElement prop = properties.firstChildElement("property");
	while (!prop.isNull()) {
		QDomElement next = prop.nextSiblingElement("property");
		bool doRemove = true;
		if (prop.attribute("name") == "family" && !incomingFamily) doRemove = false;
		if (prop.attribute("name") == "variant" && !incomingVariant) doRemove = false;
		if (doRemove) {
			properties.removeChild(prop);
		}
		prop = next;
	}

	Q_FOREACH (QString name, newProperties.keys()) {
		QDomElement p = m_fzpDocument.createElement("property");
		properties.appendChild(p);
		p.setAttribute("name", name);
		TextUtils::replaceChildText(p, newProperties.value(name));
	}

	if (updateDisplay) {
		m_metadataView->initMetadata(m_fzpDocument);
	}
}

QHash<QString, QString> PEMainWindow::getOldProperties()
{
	QDomElement root = m_fzpDocument.documentElement();
	QDomElement properties = root.firstChildElement("properties");
	QDomElement prop = properties.firstChildElement("property");
	QHash<QString, QString> oldProperties;
	while (!prop.isNull()) {
		oldProperties.insert(prop.attribute("name"), prop.text());
		prop = prop.nextSiblingElement("property");
	}

	return oldProperties;
}

void PEMainWindow::replaceProperty(const QString & key, const QString & value, QDomElement & properties)
{
	QDomElement prop = properties.firstChildElement("property");
	while (!prop.isNull()) {
		if (prop.attribute("name").compare(key, Qt::CaseInsensitive) == 0) {
			TextUtils::replaceChildText(prop, value);
			return;
		}
		prop = prop.nextSiblingElement("property");
	}

	QDomElement newProp = m_fzpDocument.createElement("property");
	properties.appendChild(newProp);
	newProp.setAttribute("name", key);
	TextUtils::replaceChildText(newProp, value);
}

bool PEMainWindow::writeXml(const QString & path, const QString & xml, bool temp)
{
	bool result = TextUtils::writeUtf8(path, TextUtils::svgNSOnly(xml));
	if (result) {
		if (temp) m_filesToDelete.append(path);
		else m_filesToDelete.removeAll(path);
	}

	return result;
}

////////////////////////////////////////////////////
// Diagnostic: bare-path load + view-tab switch bench
//
// "Clicking another view tab takes seconds" is a real-GUI symptom: the offscreen harness paints the very same
// scene in single-digit milliseconds, so no unit test can see it and arguing about the cause is a waste of the
// user's patience. This drives the REAL tab widget through the REAL event loop and writes one line per switch
// so the cost is attributable to a tab and to a kind of work instead of being guessed at. Purely env-gated --
// a normal launch is untouched:
//   PE_BENCH_FZP=<part.fzp>   open the parts editor on that part at startup (no palette needed)
//   PE_BENCH_TABS=<logfile>   run the bench, appending timings, then exit
//   PE_BENCH_ROUNDS=<n>       rounds of the tab walk (default 3, so cold-vs-warm is visible)
// Each line carries TWO numbers per switch: `sync` is whatever setCurrentIndex does synchronously before
// returning (usually ~0 -- a page change is queued), and `repaint` is a forced synchronous paint of the page
// alone. `repaint` being large means the cost is in the paint path. Because a real freeze is a stall of the
// GUI thread rather than of one call, the log ALSO carries `GAP <n>ms gui-thread starved` lines from a 10 ms
// heartbeat: a gap attributed to a timestamp lands between the switch lines that bracket it, which is what
// names the offending work. (Timing with processEvents() instead of the real loop is a trap -- see
// startTabBench.)

bool PEMainWindow::openPartPath(const QString & fzpPath)
{
	QFileInfo info(fzpPath);
	if (!info.exists() || !loadFzp(info.absoluteFilePath())) return false;

	// The canonical id is the moduleId ATTRIBUTE on <module> (every shipped fzp and every reader uses it), so
	// provenance is taken from the parsed document rather than a palette item. Deliberately NOT savable: a
	// diagnostic load must never be able to write back over the library.
	m_originalFzpPath = info.absoluteFilePath();
	m_originalModuleID = m_fzpDocument.documentElement().attribute("moduleId");
	m_canSave = false;

	if (m_metadataView) m_metadataView->initMetadata(m_fzpDocument);
	reloadAllTabs();
	setTitle();
	return true;
}


// Nothing should be modal during a timed walk: a dialog holds the run inside exec(), and the wait lands in the
// NEXT measured step as a huge, completely misleading cost (this is exactly what made startup look like a
// 10-minute hang before ModelBase learned about unattended runs). If one shows up anyway, say so loudly and
// dismiss it instead of waiting for a person who may not be at the keyboard.
static void dismissStrayModals(const QString & outFile)
{
	QWidget * modal = QApplication::activeModalWidget();
	if (modal == nullptr) return;

	QString text = modal->property("text").toString();   // QMessageBox keeps its message here
	text.replace(QLatin1Char('\n'), QLatin1Char(' '));
	DebugDialog::debug(QStringLiteral("PE tab bench: dismissing stray modal (%1): %2")
	                   .arg(modal->metaObject()->className(), text.left(200)));
	QFile f(outFile);
	if (f.open(QIODevice::WriteOnly | QIODevice::Append)) {
		f.write(QStringLiteral("MODAL %1 auto-dismissed: %2\n")
		            .arg(modal->metaObject()->className(), text.left(200)).toUtf8());
		f.close();
	}
	modal->close();
}

void PEMainWindow::startTabBench(const QString & outFile, int rounds)
{
	m_benchLog = outFile;
	m_benchRounds = qMax(1, rounds);
	m_benchRound = 0;
	m_benchIndex = -1;

	// Heartbeat: the honest "is the GUI thread actually frozen" metric. A 10 ms timer can only be late when
	// the thread that owns it is busy or blocked, so a large delta here IS user-visible stutter, whatever the
	// cause. An earlier draft measured a switch with processEvents() and reported a bogus 50 s: pumping that
	// way parks inside g_main_context_iteration waiting on a pending network socket (the startup version
	// check) while the UI is in fact responsive. Measure the real loop; do not drive it.
	{
		auto * hb = new QTimer(this);
		hb->setTimerType(Qt::PreciseTimer);
		hb->setInterval(10);
		m_benchLastTick = QDateTime::currentMSecsSinceEpoch();
		connect(hb, &QTimer::timeout, this, [this]() {
			const qint64 now = QDateTime::currentMSecsSinceEpoch();
			const qint64 gap = now - m_benchLastTick;
			m_benchLastTick = now;
			if (gap > 300) {
				QFile f(m_benchLog);
				if (f.open(QIODevice::WriteOnly | QIODevice::Append)) {
					f.write(QStringLiteral("GAP %1ms gui-thread starved at %2\n")
					            .arg(gap)
					            .arg(QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss"))).toUtf8());
					f.close();
				}
			}
		});
		hb->start();
	}

	auto * tabs = qobject_cast<QTabWidget *>(m_tabWidget);
	QFile f(m_benchLog);
	if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
		f.write(QString("bench part=%1 tabs=%2 rounds=%3 dpi=%4\n")
		            .arg(m_originalFzpPath)
		            .arg(tabs ? tabs->count() : -1)
		            .arg(m_benchRounds)
		            .arg(physicalDpiX()).toUtf8());
		f.close();
	}
	// Let the window map and its first paint settle, then start walking.
	QTimer::singleShot(1200, this, [this]() { benchStep(); });
}

//
// PE_BENCH_DIRTY=<logfile> -- the live half of the isDirty() fix (external-review-2026-12-18-response.md §9.3).
// A golden can prove the flag; it cannot prove that the RUNNING application asks before throwing an edit away,
// which is the actual user harm that shipped. So this drives only production paths -- the canvas hit test
// (handlePress, what a mouse press calls) and the ONE numeric write path the status-bar X/Y fields call
// (setSelectedBox) -- on a real part in a real window, and logs what the editor reports about itself:
//
//   dirty0=0 ... dirty1=1 closeprompt=1     fixed binary
//   dirty0=0 ... dirty1=0 closeprompt=0     pre-fix binary (isDirty() read m_dirty only)
//
// It deliberately does NOT close the window and does not call confirmClose(): the caller sends a genuine WM
// close request (wmctrl -c), so the Save/Discard prompt arrives through the real closeEvent path, and a probe
// that prompted itself would prove nothing.
void PEMainWindow::startDirtyProbe(const QString & outFile)
{
	auto log = [outFile](const QString & line) {
		DebugDialog::debug(QStringLiteral("PE dirty probe: %1").arg(line));
		QFile f(outFile);
		if (f.open(QIODevice::WriteOnly | QIODevice::Append)) {
			f.write((line + QLatin1Char('\n')).toUtf8());
			f.close();
		}
	};

	// Let the window map and the view finish its first load, exactly as startTabBench does.
	QTimer::singleShot(1200, this, [this, log]() {
		auto * tabs = qobject_cast<QTabWidget *>(m_tabWidget);
		auto * ed = (tabs != nullptr) ? qobject_cast<PESvgEditor *>(tabs->currentWidget()) : nullptr;
		if (ed == nullptr || ed->scene() == nullptr) {
			log(QStringLiteral("probe abort: no active view editor"));
			return;
		}

		const bool dirty0 = ed->isDirty();

		// Find something to edit using the production hit test instead of guessing which scene items are
		// editable leaves: sample a coarse grid over the art and stop at the first press that selects.
		const QRectF ext = ed->scene()->itemsBoundingRect();
		QPointF hit;
		int tries = 0;
		bool armed = false;
		for (int iy = 1; !armed && iy < 8; ++iy) {
			for (int ix = 1; ix < 8; ++ix) {
				++tries;
				const QPointF p(ext.left() + ext.width() * ix / 8.0,
								ext.top() + ext.height() * iy / 8.0);
				ed->handlePress(p);
				if (ed->selectedId().isEmpty()) continue;
				// Stop pressing: a later press in the same row would land on empty canvas and DESELECT,
				// which is exactly how the first draft of this probe logged a hit with no selection.
				hit = p;
				armed = true;
				break;
			}
		}
		if (hit.isNull()) {
			log(QStringLiteral("probe abort: no selectable leaf in %1 tries over %2x%3")
					.arg(tries).arg(ext.width(), 0, 'f', 1).arg(ext.height(), 0, 'f', 1));
			return;
		}

		const QRectF before = ed->selectedBox();
		if (before.isNull()) {
			log(QStringLiteral("probe abort: selected '%1' reports a null box").arg(ed->selectedId()));
			return;
		}
		const QString sel = ed->selectedId();
		const bool moved = ed->setSelectedBox(before.translated(2.5, 0.0), false);
		const QRectF after = ed->selectedBox();
		const bool dirty1 = ed->isDirty();

		log(QStringLiteral("probe part=%1 view=%2 dirty0=%3 hit=%4,%5 tries=%6 sel=%7 moved=%8")
				.arg(m_originalFzpPath, tabs->tabText(tabs->currentIndex()))
				.arg(dirty0)
				.arg(hit.x(), 0, 'f', 2).arg(hit.y(), 0, 'f', 2)
				.arg(tries).arg(sel).arg(moved));
		log(QStringLiteral("probe x %1 -> %2 dirty1=%3 stillselected=%4")
				.arg(before.x(), 0, 'f', 3).arg(after.x(), 0, 'f', 3)
				.arg(dirty1).arg(ed->selectedId() == sel ? 1 : 0));
	});
}

void PEMainWindow::benchStep()
{
	auto * tabs = qobject_cast<QTabWidget *>(m_tabWidget);
	if (tabs == nullptr || m_benchLog.isEmpty()) { qApp->quit(); return; }

	dismissStrayModals(m_benchLog);

	if (++m_benchIndex >= tabs->count()) {
		m_benchIndex = 0;
		if (++m_benchRound >= m_benchRounds) {
			DebugDialog::debug(QStringLiteral("PE tab bench complete -> %1").arg(m_benchLog));
			m_benchLog.clear();
			qApp->quit();
			return;
		}
	}

	QWidget * page = tabs->widget(m_benchIndex);
	auto * ed = qobject_cast<PESvgEditor *>(page);

	// Request the page change, then leave the event loop alone. What the switch actually costs the GUI thread
	// shows up as a heartbeat GAP in the log; `sync` here is only the part done inline before returning.
	const qint64 requested = QDateTime::currentMSecsSinceEpoch();
	tabs->setCurrentIndex(m_benchIndex);
	const qint64 syncMs = QDateTime::currentMSecsSinceEpoch() - requested;

	// A forced synchronous paint of the page, isolated from show/hide and layout: if painting is the slow
	// part, this is the big number, and it is directly comparable tab to tab.
	QElapsedTimer t;
	t.start();
	if (page) page->repaint();
	const qint64 repaintMs = t.elapsed();

	QString extra;
	if (ed != nullptr && ed->scene() != nullptr) {
		const QRectF ib = ed->scene()->itemsBoundingRect();
		extra = QString(" items=%1 ext=%2x%3 zoom=%4")
		            .arg(ed->scene()->items().size())
		            .arg(ib.width(), 0, 'f', 1).arg(ib.height(), 0, 'f', 1)
		            .arg(ed->zoom(), 0, 'f', 4);
	}
	const QString line = QString("bench %1 r%2 idx=%3 name=%4 sync=%5ms repaint=%6ms%7\n")
	                             .arg(QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss")))
	                             .arg(m_benchRound).arg(m_benchIndex)
	                             .arg(tabs->tabText(m_benchIndex))
	                             .arg(syncMs).arg(repaintMs).arg(extra);
	QFile f(m_benchLog);
	if (f.open(QIODevice::WriteOnly | QIODevice::Append)) { f.write(line.toUtf8()); f.close(); }

	// Optional highlight probe (PE_BENCH_HIGHLIGHT=1, PE_BENCH_SHOTS=<dir>): the VISUAL half of the
	// "highlight does not show on the PCB tab" report. The goldens prove the ring resolves and paints when a
	// test feeds the editor the ids itself; they cannot prove the running SHELL feeds them. Grabbing the
	// editor widget (not the root window) keeps the WM and the 9840px virtual desktop out of the way.
	// Shot as an OFF/ON PAIR rather than by hunting amber pixels: pcb copper is recoloured to #fdde68 /
	// #f9a435 and authored #f7bd13, all within a few units of the ring's #ffc400, so a colour match on a pcb
	// tab would be a coin toss. An A/B diff can only be the ring (AGENTS Sec.5: "an A/B diff is strictly better").
	if (ed != nullptr && !qEnvironmentVariable("PE_BENCH_HIGHLIGHT").isEmpty()) {
		const QString stem = QDir(qEnvironmentVariable("PE_BENCH_SHOTS", QDir::tempPath()))
									 .absoluteFilePath(QStringLiteral("highlight_r%1_%2")
												   .arg(m_benchRound)
												   .arg(tabs->tabText(m_benchIndex).toLower()));
		ed->setHighlightedConnector(QString());     // baseline: nothing is ringing
		page->repaint();
		const bool offSaved = page->grab().save(stem + QStringLiteral("_off.png"));

		const QString cid = connectorIdsForView(editorViewId(page)).value(0);
		highlightConnector(cid);
		page->repaint();
		const bool onSaved = page->grab().save(stem + QStringLiteral("_on.png"));

		QFile hf(m_benchLog);
		if (hf.open(QIODevice::WriteOnly | QIODevice::Append)) {
			hf.write(QString("highlight idx=%1 name=%2 cid=%3 ring=%4 off=%5 on=%6 saved=%7\n")
						 .arg(m_benchIndex)
						 .arg(tabs->tabText(m_benchIndex))
						 .arg(cid)
						 .arg(ed->highlightedConnector())
						 .arg(stem + QStringLiteral("_off.png"))
						 .arg(stem + QStringLiteral("_on.png"))
						 .arg(offSaved && onSaved).toUtf8());
			hf.close();
		}
	}

	// Leave the loop alone long enough for this switch's own show/layout/paint work to land, so the
	// heartbeat attributes it to this step.
	QTimer::singleShot(700, this, [this]() { benchStep(); });
}

void PEMainWindow::tabWidget_currentChanged(int index) {
	MainWindow::tabWidget_currentChanged(index);
	QWidget * w = qobject_cast<QTabWidget *>(m_tabWidget)->widget(index);
	if (PESvgEditor * editor = qobject_cast<PESvgEditor *>(w)) {
		m_currentViewId = editorViewId(w);
		editor->fitToWindow();
		// PE-11a: the incoming tab's device-pinned chrome (ruler bands, link chip) is re-pinned on
		// resize only; a tab switch shows without resizing, so force it here or the strip keeps the
		// previous page's pixels until the window is resized.
		editor->refreshChrome();
	}
	// The linker follows the tab. Leaving it pointed at the view you just left is the classic stale-panel
	// bug: you press "Place pin here" and write a pin into the schematic while staring at the pcb.
	retargetLinkPanel();
}

////////////////////////////////////////////////////
// Connector DOM handlers

void PEMainWindow::initConnectors(bool updateConnectorsView) {
	QDomElement root = m_fzpDocument.documentElement();
	QDomElement connectors = root.firstChildElement("connectors");
	QDomElement connector = connectors.firstChildElement("connector");
	m_connectorList.clear();
	while (!connector.isNull()) {
		m_connectorList.append(connector);
		connector = connector.nextSiblingElement("connector");
	}

	std::sort(m_connectorList.begin(), m_connectorList.end(), byID);

	if (updateConnectorsView && m_connectorsView) {
		m_connectorsView->initConnectors(&m_connectorList);
	}
	updateAssignedConnectors();
}

void PEMainWindow::updateAssignedConnectors() {
	// Assigned-connector layer highlighting on the sole renderer returns in a later graphic-edit slice.
}

void PEMainWindow::switchedConnector(int ix) {
	Q_UNUSED(ix);
}

void PEMainWindow::removedConnector(const QDomElement & element)
{
	QList<QDomElement> connectors;
	connectors.append(element);
	removedConnectorsAux(connectors);
}

void PEMainWindow::removedConnectors(QList<ConnectorMetadata *> & cmdList)
{
	QList<QDomElement> connectors;
	Q_FOREACH (ConnectorMetadata * cmd, cmdList) {
		int index;
		QDomElement connector = findConnector(cmd->connectorID, index);
		if (!connector.isNull()) connectors.append(connector);
	}
	removedConnectorsAux(connectors);
}

void PEMainWindow::removedConnectorsAux(QList<QDomElement> & connectors)
{
	if (connectors.isEmpty()) return;

	QString originalPath = saveFzp();
	QString message;
	Q_FOREACH (QDomElement connector, connectors) {
		m_removedConnector = connector.ownerDocument().toString();
		connector.parentNode().removeChild(connector);
		if (message.isEmpty()) {
			message = tr("Remove connector");
		}
	}
	QString newPath = saveFzp();

	auto * cfc = new ChangeFzpCommand(this, originalPath, newPath, nullptr);
	cfc->setText(message);
	m_undoStack->waitPush(cfc, PropChangeDelay);
	initConnectors(true);
}

void PEMainWindow::connectorMetadataChanged(ConnectorMetadata * cmd)
{
	int index;
	QDomElement connector = findConnector(cmd->connectorID, index);
	if (connector.isNull()) return;

	ConnectorMetadata oldcmd;
	fillInMetadata(connector, oldcmd);

	auto * ccmc = new ChangeConnectorMetadataCommand(this, &oldcmd, cmd, nullptr);
	ccmc->setText(tr("Change connector %1").arg(cmd->connectorName));
	bool skipFirstRedo = (sender() == m_connectorsView);
	if (skipFirstRedo) {
		ccmc->setSkipFirstRedo();
		changeConnectorElement(connector, cmd);
		initConnectors(false);
	}
	m_undoStack->waitPush(ccmc, PropChangeDelay);
}

QDomElement PEMainWindow::findConnector(const QString & id, int & index)
{
	QDomElement root = m_fzpDocument.documentElement();
	QDomElement connectors = root.firstChildElement("connectors");
	QDomElement connector = connectors.firstChildElement("connector");
	index = 0;
	while (!connector.isNull()) {
		if (id.compare(connector.attribute("id")) == 0) {
			return connector;
		}
		connector = connector.nextSiblingElement("connector");
		index++;
	}

	return QDomElement();
}

void PEMainWindow::changeConnectorMetadata(ConnectorMetadata * cmd, bool updateDisplay) {
	int index;
	QDomElement connector = findConnector(cmd->connectorID, index);
	if (connector.isNull()) return;

	changeConnectorElement(connector, cmd);
	if (updateDisplay) {
		initConnectors(true);
	}
}

void PEMainWindow::changeConnectorElement(QDomElement & connector, ConnectorMetadata * cmd)
{
	connector.setAttribute("name", cmd->connectorName);
	connector.setAttribute("id", cmd->connectorID);
	connector.setAttribute("type", Connector::connectorNameFromType(cmd->connectorType));
	TextUtils::replaceElementChildText(connector, "description", cmd->connectorDescription);
}

void PEMainWindow::fillInMetadata(const QDomElement & connector, ConnectorMetadata & cmd) {
	cmd.connectorID = connector.attribute("id");
	cmd.connectorType = Connector::connectorTypeFromName(connector.attribute("type"));
	cmd.connectorName = connector.attribute("name");
	QDomElement description = connector.firstChildElement("description");
	cmd.connectorDescription = description.text();
}

void PEMainWindow::setConnectorSMD(bool toSMD, QDomElement & connector) {
	QDomElement views = connector.firstChildElement("views");
	QDomElement pcbView = views.firstChildElement("pcbView");
	QDomElement copper0 = TextUtils::findElementWithAttribute(pcbView, "layer", "copper0");
	QDomElement copper1 = TextUtils::findElementWithAttribute(pcbView, "layer", "copper1");
	if (copper0.isNull() && copper1.isNull()) return;

	if (toSMD) {
		if (copper0.isNull() && !copper1.isNull()) return;   // already correct
		if (copper1.isNull()) { copper0.setAttribute("layer", "copper1"); return; }
		copper0.parentNode().removeChild(copper0);            // remove the extra layer
		return;
	}

	if (!copper0.isNull() && !copper1.isNull()) return;       // already correct

	if (copper1.isNull()) {
		copper1 = copper0.cloneNode(true).toElement();
		copper0.parentNode().appendChild(copper1);
		copper1.setAttribute("layer", "copper1");
		return;
	}

	copper0 = copper1.cloneNode(true).toElement();
	copper1.parentNode().appendChild(copper0);
	copper0.setAttribute("layer", "copper0");
}

void PEMainWindow::connectorCountChanged(int newCount) {
	QList<QDomElement> connectorList;
	QDomElement root = m_fzpDocument.documentElement();
	QDomElement connectors = root.firstChildElement("connectors");
	QDomElement connector = connectors.firstChildElement("connector");
	while (!connector.isNull()) {
		connectorList.append(connector);
		connector = connector.nextSiblingElement("connector");
	}

	if (newCount == connectorList.count()) return;

	if (newCount < connectorList.count()) {
		std::sort(connectorList.begin(), connectorList.end(), byID);
		QList<QDomElement> toDelete;
		for (int i = newCount; i < connectorList.count(); i++) {
			toDelete.append(connectorList.at(i));
		}
		removedConnectorsAux(toDelete);
		return;
	}

	int id = 0;
	Q_FOREACH (QDomElement existing, connectorList) {
		QRegularExpressionMatch match;
		int ix = existing.attribute("id").indexOf(IntegerFinder, 0, &match);
		if (ix >= 0) id = qMax(id, match.captured(0).toInt());
		match = QRegularExpressionMatch();
		ix = existing.attribute("name").indexOf(IntegerFinder, 0, &match);
		if (ix >= 0) id = qMax(id, match.captured(0).toInt());
	}

	QString originalPath = saveFzp();

	QDomElement connectorModel;
	QDomDocument tempDoc;
	if (connectorList.count() > 0) connectorModel = connectorList.at(0);
	else {
		tempDoc.setContent(m_removedConnector);
		connectorModel = tempDoc.documentElement();
		if (connectorModel.isNull()) {
			QMessageBox::critical(nullptr, tr("Parts Editor", "dialog title"), tr("Unable to create new connector--you may have to start over."));
			return;
		}
	}
	for (int i = connectorList.count(); i < newCount; i++) {
		id++;
		QDomElement element = connectorModel.cloneNode(true).toElement();
		connectors.appendChild(element);
		QString newName = QString("pin %1").arg(id);
		element.setAttribute("name", newName);
		QString cid = QString("connector%1").arg(id);
		element.setAttribute("id", cid);
		QString svgid = cid + "pin";
		QDomNodeList nodeList = element.elementsByTagName("p");
		for (int n = 0; n < nodeList.count(); n++) {
			QDomElement p = nodeList.at(n).toElement();
			p.removeAttribute("terminalId");
			p.removeAttribute("legId");
			p.setAttribute("svgId", svgid);
		}
		QDomElement description = element.firstChildElement("description");
		if (description.isNull()) {
			description = m_fzpDocument.createElement("description");
			element.appendChild(description);
		}
		TextUtils::replaceChildText(description, newName);
	}

	QString newPath = saveFzp();

	auto * cfc = new ChangeFzpCommand(this, originalPath, newPath, nullptr);
	QString message = (newCount - connectorList.count() == 1)
	                  ? tr("Add connector")
	                  : tr("Add %1 connectors").arg(newCount - connectorList.count());
	cfc->setText(message);
	m_undoStack->waitPush(cfc, PropChangeDelay);

	initConnectors(true);
	// This is the exact moment the from-scratch gap opens: the loop above cloned <connector> elements and
	// stamped <p svgId="connectorNpin"/> into the fzp but wrote NOTHING into any view svg, so every new
	// connector is a declared, unrealized link. Re-read the table so the Links tab shows it and offers to
	// draw them; telling the user here is what turns a silent no-op into a next step.
	const int unrealized = refreshLinkDashboard();
	if (unrealized > 0) {
		statusBar()->showMessage(tr("%1 new link(s) are declared but not yet drawn -- see the Links tab "
		                            "to create them").arg(unrealized), 15000);
	}
}

void PEMainWindow::connectorsTypeChanged(Connector::ConnectorType ct)
{
	QUndoCommand * parentCommand = nullptr;

	QDomElement root = m_fzpDocument.documentElement();
	QDomElement connectors = root.firstChildElement("connectors");
	QDomElement connector = connectors.firstChildElement("connector");
	while (!connector.isNull()) {
		ConnectorMetadata oldCmd;
		fillInMetadata(connector, oldCmd);
		if (oldCmd.connectorType != ct) {
			if (parentCommand == nullptr) {
				parentCommand = new QUndoCommand(tr("Change all connectors to %1").arg(Connector::connectorNameFromType(ct)));
			}
			ConnectorMetadata cmd = oldCmd;
			cmd.connectorType = ct;
			new ChangeConnectorMetadataCommand(this, &oldCmd, &cmd, parentCommand);
		}

		connector = connector.nextSiblingElement("connector");
	}

	if (parentCommand != nullptr) {
		initConnectors(true);
		m_undoStack->waitPush(parentCommand, PropChangeDelay);
	}
}



////////////////////////////////////////////////////
// Save path

QString PEMainWindow::makeDirName() {
	return "fritzing_pe_" + m_guid;
}

QString PEMainWindow::saveFzp() {
	QDir dir = QDir::temp();
	QString dirName = makeDirName();
	dir.mkdir(dirName);
	dir.cd(dirName);

	QString fname = QString("temp%1.fzp").arg(m_fileIndex);
	QFile file(dir.filePath(fname));
	if (!file.open(QFile::WriteOnly | QFile::Truncate)) return QString();

	QTextStream stream(&file);
	m_fzpDocument.save(stream, 2);

	file.close();

	return file.fileName();
}

QString PEMainWindow::getSvgReferenceFile() {
	QString referenceFile = m_fzpDocument.documentElement().attribute(ReferenceFileString);
	if (!referenceFile.isEmpty()) referenceFile += "_";
	return referenceFile;
}

QString PEMainWindow::makeSvgFileName(const QString & moduleID) {
	return getSvgReferenceFile() + moduleID + ".svg";
}

QString PEMainWindow::makeNewVariant(const QString & family)
{
	QStringList variants = m_referenceModel->propValues(family, "variant", true);
	int theMax = std::numeric_limits<int>::max();
	QString candidate;
	for (int i = 1; i < theMax; i++) {
		candidate = QString("variant %1").arg(i);
		if (!variants.contains(candidate, Qt::CaseInsensitive)) break;
	}

	return candidate;
}

QString PEMainWindow::getPartTitle() {
	QDomElement root = m_fzpDocument.documentElement();
	QString candidate = root.firstChildElement("title").text();
	if (!candidate.isEmpty()) return candidate;
	return tr("untitled part");
}

void PEMainWindow::setImageAttribute(QDomElement & fzpRoot, const QString & svgPath, ViewLayer::ViewID viewID)
{
	QDomElement views = fzpRoot.firstChildElement("views");
	QDomElement view = views.firstChildElement(ViewLayer::viewIDXmlName(viewID));
	QDomElement layers = view.firstChildElement("layers");
	QFileInfo info(svgPath);
	QDir dir = info.absoluteDir();
	setImageAttribute(layers, dir.dirName() + "/" + info.fileName());
}

void PEMainWindow::setImageAttribute(QDomElement & layers, const QString & svgPath)
{
	layers.setAttribute("image", svgPath);
	QDomElement layer = layers.firstChildElement("layer");
	if (!layer.isNull()) return;

	layer = m_fzpDocument.createElement("layer");
	layers.appendChild(layer);
	layer.setAttribute("layerId", ViewLayer::viewLayerXmlNameFromID(ViewLayer::UnknownLayer));
}

bool PEMainWindow::loadFzp(const QString & path) {
	QFile file(path);
	if (!file.open(QIODevice::ReadOnly)) {
		DebugDialog::debug(QString("Unable to open :%1").arg(path));
		return false;
	}
	QDomDocument::ParseResult parseResult = m_fzpDocument.setContent(&file);
	file.close();
	if (!parseResult) {
		QMessageBox::critical(nullptr, tr("Parts Editor", "dialog title"), tr("Unable to load fzp from %1").arg(path));
		return false;
	}

	return true;
}

void PEMainWindow::restoreFzp(const QString & fzpPath)
{
	if (!loadFzp(fzpPath)) return;

	if (m_metadataView) m_metadataView->initMetadata(m_fzpDocument);
	initConnectors(true);
}

bool PEMainWindow::save() {
	if (!canSave()) {
		return saveAs(false);
	}
	return saveAs(true);
}

bool PEMainWindow::saveAs() {
	return saveAs(false);
}

bool PEMainWindow::saveAs(bool overWrite)
{
	// Save gate: when the part has unsaved changes, offer to record what changed in this revision
	// (and optionally bump the version) before the file is written. Cancel aborts the save.
	{
		QDomElement gateRoot = m_fzpDocument.documentElement();
		if (!m_undoStack->isClean()) {
			QString nextVersion = bumpedVersion(gateRoot.firstChildElement("version").text().trimmed());

			QList<HistoryEntry> history = readHistory(gateRoot);
			QString today = QDate::currentDate().toString(Qt::ISODate);
			int todayRow = -1;
			for (int i = history.count() - 1; i >= 0; --i) {
				if (history.at(i).date == today) { todayRow = i; break; }
			}
			HistoryEntry seed;
			if (todayRow >= 0) {
				seed = history.at(todayRow);
			} else {
				seed.date = today;
				seed.author = gateRoot.firstChildElement("author").text().trimmed();
				seed.mode = "optional";
			}

			PEHistoryEntryDialog gate(seed, false, nextVersion, this);
			gate.setWindowTitle(tr("Save part"));
			gate.setHeaderText(tr("You haven't recorded what changed in this revision."));
			gate.setSaveGateButtons();
			if (gate.exec() != QDialog::Accepted) return false;

			bool domChanged = false;
			if (!gate.skipped() && gate.hasText()) {
				QList<HistoryEntry> newHistory = history;
				if (todayRow >= 0) newHistory[todayRow] = gate.entry();
				else newHistory.append(gate.entry());
				writeHistory(gateRoot, newHistory);
				domChanged = true;
			}
			if (gate.bumpVersion()) {
				QDomElement v = gateRoot.firstChildElement("version");
				if (v.isNull()) { v = m_fzpDocument.createElement("version"); gateRoot.appendChild(v); }
				TextUtils::replaceChildText(v, nextVersion);
				domChanged = true;
			}
			if (domChanged) m_metadataView->initMetadata(m_fzpDocument);
		}
	}

	if (!overWrite) {
		bool ok = false;
		QString prefix = QInputDialog::getText(
		                     this,
		                     tr("Filename prefix"),
		                     tr("<p>Please enter a prefix to help you identify the part files.<br/>"
	                        "The file names will have the form 'PREFIX_%1'.<br/>"
	                        "(It is not necessary to change the proposed prefix, since a unique suffix is always added.)</p>").arg(m_guid),
		                     QLineEdit::Normal,
		                     m_prefix,
		                     &ok
		                 );
		if (!ok || prefix.isEmpty()) return false;
		m_prefix = prefix;
	}

	QDomElement fzpRoot = m_fzpDocument.documentElement();
	QDomElement views = fzpRoot.firstChildElement("views");

	QString targetModuleID;
	if (overWrite) {
		targetModuleID = m_originalModuleID;
	} else {
		targetModuleID = QString("%1_%2_%3").arg(m_prefix).arg(m_guid).arg(m_fileIndex);
	}
	targetModuleID = FolderUtils::sanitizeForFolder(targetModuleID);

	QString svgBasePath = m_userPartsFolderPath + targetModuleID + "/";

	if (!QDir(svgBasePath).exists()) {
		QDir().mkdir(svgBasePath);
	}

	QString svgModuleID = fzpRoot.attribute("moduleId");
	if (svgModuleID.isEmpty()) svgModuleID = fzpRoot.firstChildElement("moduleID").text();   // legacy fallback
	Q_FOREACH (ViewLayer::ViewID viewID, m_viewOrder) {
		if (viewDocument(viewID).isNull()) continue;
		// The authoritative graphic is what the view's editor currently holds (it edits its own copy);
		// fall back to the master doc only if somehow no editor exists for that view.
		PESvgEditor * editor = editorFor(viewID);
		const QDomDocument & liveDoc = editor ? editor->document() : viewDocument(viewID);
		QString svgFileName = makeSvgFileName(svgModuleID);
		if (!PEViewWriter::writeViewSvg(liveDoc, svgBasePath + svgFileName)) {
			QMessageBox::critical(this, tr("Unable to write file", "dialog title"),
			                      tr("Unable to write the part's SVG view to %1.").arg(svgBasePath + svgFileName));
			return false;
		}
		QDomElement view = views.firstChildElement(ViewLayer::viewIDXmlName(viewID));
		QDomElement layers = view.isNull() ? QDomElement() : view.firstChildElement("layers");
		if (!layers.isNull()) {
			layers.setAttribute("image", targetModuleID + "/" + svgFileName);
		}
	}

	// The canonical part identity is the moduleId ATTRIBUTE on <module> (every shipped part, textutils.cpp,
	// fzpinfo.cpp and palettemodel.cpp read it). The old writer read/wrote a child <moduleID> element that no
	// shipped part actually carries -- so svgFileName and the stamped id silently disagreed. Write the
	// attribute (keeping a child element in sync if this part happens to carry one, for legacy consumers).
	QString oldModuleID = fzpRoot.attribute("moduleId");
	if (oldModuleID.isEmpty()) oldModuleID = fzpRoot.firstChildElement("moduleID").text();
	fzpRoot.setAttribute("moduleId", targetModuleID);
	QDomElement midChild = fzpRoot.firstChildElement("moduleID");
	if (!midChild.isNull() && midChild.firstChild().isText()) midChild.firstChild().toText().setData(targetModuleID);
	QString saveToPath = m_userPartsFolderPath + targetModuleID + "/";
	if (!writeXml(saveToPath + "part.fzp", m_fzpDocument.toString(), false)) {
		QMessageBox::critical(this, tr("Unable to write file", "dialog title"),
		                      tr("Unable to write the part to %1.").arg(saveToPath + "part.fzp"));
		fzpRoot.setAttribute("moduleId", oldModuleID);
		if (!midChild.isNull() && midChild.firstChild().isText()) midChild.firstChild().toText().setData(oldModuleID);
		return false;
	}
	fzpRoot.setAttribute("moduleId", oldModuleID);
	if (!midChild.isNull() && midChild.firstChild().isText()) midChild.firstChild().toText().setData(oldModuleID);

	m_canSave = true;
	m_undoStack->setClean();
	m_prefix = "";
	setTitle();

	return true;
}

void PEMainWindow::changeMetadata(const QString & name, const QString & value, bool updateDisplay)
{
	// called from command object
	QDomElement root = m_fzpDocument.documentElement();
	TextUtils::replaceElementChildText(root, name, value);
	if (updateDisplay) {
		m_metadataView->initMetadata(m_fzpDocument);
	}
}

void PEMainWindow::updateWindowMenu() {
}

void PEMainWindow::updateEditMenu() {
}

bool PEMainWindow::editsModuleID(const QString & moduleID) {
	return (m_originalModuleID.compare(moduleID) == 0);
}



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

#ifndef PEMAINWINDOW_H_
#define PEMAINWINDOW_H_

#include <QList>
#include <QDomDocument>
class QLabel;
class QAction;
class QComboBox;
class QDoubleSpinBox;
class QToolButton;
class QLineEdit;
class QFontComboBox;
class QPushButton;
class QWidget;

#include "../mainwindow/mainwindow.h"
#include "../model/modelpartshared.h"
#include "../utils/misc.h"
#include "peconnectorsview.h"
#include "pesvgeditor.h"

class PEMetadataView;
class PELinkWidget;
class PELinkPanel;
class PaletteItem;

// The Parts Editor, rebuilt around the sole-renderer (docs/design/pe-integration-plan.md). The central view
// area is a QTabWidget: one PESvgEditor tab per view (Breadboard / Schematic / PCB / Icon), each painting its
// own QDomDocument directly, plus Metadata and Connectors tabs. There is NO SketchWidget/ItemBase/ViewThing
// spine: each per-view QDomDocument (m_breadboardDocument / m_schematicDocument / m_pcbDocument / m_iconDocument)
// is the sole model of that graphic; PEViewWriter serializes it on save. The Metadata and Connectors docks
// are DOM-in/DOM-out and are reused as-is, driven straight from m_fzpDocument.
class PEMainWindow : public MainWindow
{
	Q_OBJECT

public:
	PEMainWindow(ReferenceModel * referenceModel, QWidget * parent);
	~PEMainWindow() override;

	// Sole-renderer entry point. Loads the part's fzp into m_fzpDocument and each view's graphic into the
	// corresponding view QDomDocument (resolving the <layers image> svg), feeding each into its own PESvgEditor
	// tab, then shows the current view. Returns false if nothing could be loaded.
	bool setInitialItem(PaletteItem *);

	// Diagnostic load path: open the editor on an arbitrary .fzp on disk, with no palette item and no
	// reference-model lookup. Exists so one specific shipped part can be reproduced from the command line
	// (see the tab-switch bench below) instead of being hunted for in the palette UI.
	bool openPartPath(const QString & fzpPath);

	// Tab-switch bench. Drives the REAL tab widget through the REAL event loop for @p rounds, appending one
	// timing line per switch to @p outFile, then quits the application. Env-gated (FApplication::startup)
	// because a "switching view tabs takes seconds" report is a real-GUI symptom: the offscreen harness
	// paints the same scene in single-digit milliseconds and cannot see it. Numbers, not guesses, decide
	// which tab and which cost (event/relayout vs. pure repaint) is the slow one.
	void startTabBench(const QString & outFile, int rounds = 3);
	// Env-gated live proof that a numeric edit reaches isDirty() -- see the definition for why a golden
	// cannot answer the question the user actually asks ("will it ask me before throwing my edit away?").
	void startDirtyProbe(const QString & outFile);

	// Clean metadata DOM mutations (operate on m_fzpDocument, re-feed PEMetadataView).
	void changeTags(const QStringList &, bool updateDisplay);
	void changeHistory(const QList<HistoryEntry> &, bool updateDisplay);
	void changeProperties(const QHash<QString, QString> &, bool updateDisplay);
	void changeMetadata(const QString & name, const QString & value, bool updateDisplay);
	// Clean connector DOM mutation (operate on m_fzpDocument, re-feed the connector editors).
	void changeConnectorMetadata(ConnectorMetadata *, bool updateDisplay);

	// Restore m_fzpDocument from a saved temp fzp (used by ChangeFzpCommand undo/redo), refreshing the display.
	void restoreFzp(const QString & fzpPath);

	bool editsModuleID(const QString &);

	// PE-specific window setup. The base MainWindow::init wires the legacy SketchWidget/graphics-view/welcome/
	// programming/layer-palette/bin-manager spine (all null here, hence the crash on PE open). PE overrides it:
	// it only needs the central tab host (built by initSketchWidgets) and an active undo group wired to this
	// window's stack. The graphic area is one PESvgEditor tab per view plus the DOM-driven Metadata and Connectors tabs.
	void init(ReferenceModel * referenceModel, bool lockFiles) override;

public Q_SLOTS:
	void metadataChanged(const QString & name, const QString & value);
	void propertiesChanged(const QHash<QString, QString> &);
	void tagsChanged(const QStringList &);
	void historyChanged(const QList<HistoryEntry> &);
	void connectorMetadataChanged(struct ConnectorMetadata *);
	void removedConnectors(QList<ConnectorMetadata *> &);
	void switchedConnector(int);
	void removedConnector(const QDomElement &);
	void connectorCountChanged(int);
	void connectorsTypeChanged(Connector::ConnectorType);

	// Links tab: re-read PELink state (what the fzp declares vs what each view svg really contains) into
	// the dashboard. Called after any load, any connector-count change, and any editor linkStateChanged.
	// Returns the number of cells needing action, so a caller can tell the user about it.
	int refreshLinkDashboard();
	// Links tab: realize every declared-but-unrealized link (draw connectorNpin in its declared layer
	// group, drop the terminal locator, stamp terminalId on the <p>) and rebuild the affected views.
	void realizeMissingLinks();

	// ---- the per-view linker (dock panel + per-tab chip) -----------------------
	// The dock is the interactive half: it acts on whichever view tab is current, so linking happens
	// while you are looking at the view that needs it, not on a separate page. The Links tab stays as the
	// whole-part verification table. Both read the same PELink model, so they cannot disagree.
	// The editor whose view the dock is currently acting on (null on Metadata/Connectors/Links/Icon).
	PESvgEditor * currentLinkEditor();
	// Point the dock at a view (tab switch) and re-read its rows.
	void retargetLinkPanel();

private slots:
	// Panel -> editor: arm a one-click placement of this connector in the current view.
	void placeLink(const QString & connectorId, const QString & terminalId);
	// Panel: realize everything missing in the CURRENT view only (not the whole part).
	void placeAllInCurrentView();
	void clearAnchorInCurrentView(const QString & connectorId);
	void setTerminalModeForCurrentView(bool on);
	// Panel row -> canvas highlight.
	void highlightConnector(const QString & connectorId);
	// Canvas handle -> panel row (the other direction of the same two-way sync).
	void canvasPickedConnector(const QString & connectorId);
	// A place-mode click landed in an editor: the svg is written, so stamp terminalId onto the fzp <p>.
	// The editor owns the view svg and the shell owns m_fzpDocument; neither reaches into the other.
	void stampPlacedTerminal(const QString & connectorId, const QString & terminalId);
	// The per-tab chip was clicked: bring up the linker for that view.
	void showLinkDock();
	// The dock's own close button unticks View ▸ Connector Linker instead of leaving it ticked with no
	// panel visible -- a menu item that lies about the state of the window is worse than no menu item.
	void linkDockVisibility(bool visible);
	// An editor left place mode (Escape / a view switch), so no panel row may still read "armed".
	void clearArmedLinkRow();

protected:
	// Sole-renderer central area: a QTabWidget hosting the single PESvgEditor graphic page.
	void initSketchWidgets(bool withIcons) override;
	void setInitialView() override;

	void closeEvent(QCloseEvent *) override;

protected:
	bool save();
	bool saveAs();
	bool saveAs(bool overWrite);
	void tabWidget_currentChanged(int index) override;
	void updateWindowMenu() override;
	void updateEditMenu() override;

protected:
	void setTitle();
	QHash<QString, QString> getOldProperties();
	// Read/write the flat <history> children of an FZP module root. readHistory synthesizes a single oldest
	// entry from <date>/<author> for legacy parts that have no <history> yet; writeHistory rewrites the
	// <history> children sorted oldest->newest and mirrors the newest into the top-level <author>/<date>.
	static QList<HistoryEntry> readHistory(const QDomElement & root);
	static void writeHistory(QDomElement & root, const QList<HistoryEntry> & history);
	// Load a part's fzp into m_fzpDocument.
	bool loadFzp(const QString & path);
	QDomElement findConnector(const QString & id, int & index);
	void removedConnectorsAux(QList<QDomElement> & connectors);
	void changeConnectorElement(QDomElement & connector, ConnectorMetadata *);

	// Return a reference to the view QDomDocument for @p viewID (the sole model of that graphic).
	QDomDocument & viewDocument(ViewLayer::ViewID viewID);
	// The PESvgEditor tab hosting @p viewID, or nullptr if none.
	PESvgEditor * editorFor(ViewLayer::ViewID viewID);
	// The ViewID a graphic tab's PESvgEditor was created for (set via setViewId), else InvalidView.
	static ViewLayer::ViewID editorViewId(const QWidget * tab);
	// Human-readable tab/label name for a view id (Breadboard / Schematic / PCB / Icon).
	QString viewName(ViewLayer::ViewID viewID);
	// Resolve the <layers image> target for @p viewID relative to the loaded fzp and load it into both the
	// view QDomDocument and that view's PESvgEditor.
	bool loadViewDocument(ViewLayer::ViewID viewID);
	// The connector ids whose terminals this view anchors (from each connector's <p layer=.../>), used to
	// seed a view editor's terminal handles (roadmap C).
	QStringList connectorIdsForView(ViewLayer::ViewID viewID);
	// Hand every view editor the graphic id each connector is DECLARED as in that view (the fzp's
	// <p svgId="..."/>). The editor cannot resolve this itself -- it owns one view's svg, not the fzp --
	// and the name is not a convention: measured over the 1456 shipped core pcb svgs, 943 call the
	// graphic connectorNpad and only 253 connectorNpin. Fed on every load and every dashboard refresh so
	// the highlight ring, the terminal handles and place-mode authoring all aim at the declared graphic.
	void updateConnectorGraphicIds();
	// The live view documents keyed by fzp view xml name, for the link model. Each editor's own document
	// wins (it is what the canvas renders and what save writes); the master doc is the fallback.
	QMap<QString, QDomDocument> linkViewDocs();
	void setCurrentViewId(ViewLayer::ViewID viewID);

	QString makeSvgFileName(const QString & moduleID);
	QString saveFzp();
	void initConnectors(bool updateConnectorsView);
	void fillInMetadata(const QDomElement & connector, ConnectorMetadata & cmd);
	void setConnectorSMD(bool toSMD, QDomElement & connector);
	void updateAssignedConnectors();
	void setImageAttribute(QDomElement & layers, const QString & image);
	void setImageAttribute(QDomElement & fzpRoot, const QString & svgPath, ViewLayer::ViewID viewID);
	QString makeNewVariant(const QString & family);
	QString makeDirName();
	QString getPartTitle();
	QString getSvgReferenceFile();
	bool writeXml(const QString & path, const QString & text, bool temp);
	void replaceProperty(const QString & key, const QString & value, QDomElement & properties);
	QWidget * createTabWidget();
	void addTab(QWidget * widget, const QString & label);
	int currentTabIndex();
	void setCurrentTabIndex(int);
	QWidget * currentTabWidget();
	void changeSpecialProperty(const QString & name, const QString & value);
	bool canSave();

	// ---- R2: measurement / units readout -----------------------------------------
	// A status-bar readout for the CURRENT tab's editor: the selection's position+size, and the cursor
	// position -- both in the chosen unit. Built once (idempotent) and shared by all view editors.
	void initUnitsReadout();
	// R3: the snap/grid controls. The engine reads both from QSettings at editor construction, but until
	// this existed nothing outside PESvgEditor itself and the tests could reach setSnapEnabled()/
	// setGridPx(), so a user had no way to turn snapping off or pick a grid -- the feature was present but
	// undiscoverable. Lives here rather than in the base menu because the base menu builder is exactly what
	// the PE's init() override skips.
	void initSnapControls();
	// A minimal File/Edit menu for the parts-editor window. PEMainWindow::init() deliberately does NOT call
	// the base menu builders, so before this the window had no menu bar at all: Save, Undo and Redo existed
	// as editor slots but had no keyboard shortcut and no clickable entry point, and there was no context
	// menu either. Built from widgets this window owns (see the cpp comment) rather than the inherited
	// menu plumbing, which is exactly the path that produced the crash-on-close we fixed.
	void initPeMenu();
	void saveCurrentView();
	void saveCurrentViewAs();
	void saveAllViewsAsNew();                      // File ▸ Save as New Part (non-destructive copy of every view)
	void importSvgIntoCurrentView();               // File ▸ Import SVG (clone a raw svg into the active view)
	void newPart();                                // File ▸ New Part (start from the resistor template, unsaved)
	// The CAD converter formats the Import CAD submenu offers. One slot dispatches on this so the three
	// menu entries share the choose-file / convert / parse / insert glue.
	enum CadFormat { CadKicadFootprint, CadKicadSchematic, CadGeda };
	void importCadIntoCurrentView(CadFormat format);  // File ▸ Import CAD (convert KiCad/GEDA then clone)
	// Parse a converter's SVG output, returning its <svg> root (null if not an SVG document). Pure/static so
	// the "converter output is an insertable svg" property is golden-testable without a window.
	static QDomElement parseCadSvg(const QString & svg, QDomDocument * docOut);
	// Shared load tail: stamp provenance/author/date, fold in the model part's properties + connector names,
	// ensure family/variant, render every view tab + Metadata + Connectors. setInitialItem and newPart both
	// run through this so the two load paths cannot drift. Caller sets m_fzpDocument / m_originalFzpPath /
	// m_originalModuleID / m_canSave first.
	bool adoptLoadedPart(ModelPart * originalModelPart);
	// Re-render every surface (four view tabs + Metadata + Connectors) from m_fzpDocument and frame the
	// breadboard. Shared tail of the three load paths so they cannot drift.
	void reloadAllTabs();
	// One step of the tab-switch bench: switch to the next tab, pump the event loop (so the switch's show /
	// layout / paint work all lands inside the timed window), take a synchronous repaint sample to separate
	// "paint is slow" from "something else on the switch is slow", log it, and schedule the next step.
	void benchStep();
	QString m_benchLog;
	int m_benchRound = 0, m_benchRounds = 0, m_benchIndex = -1;
	qint64 m_benchLastTick = 0;   // heartbeat bookkeeping (see startTabBench)

	void zoomCurrentView(qreal factor);
	void updateZoomLabel();
	// Re-read the active editor's canUndo()/canRedo() and grey the Edit-menu items accordingly. The PE
	// editors keep their OWN undo history (PESvgEditor::m_undo), NOT the inherited MainWindow QUndoStack,
	// so enablement MUST come from the active editor -- binding it to m_undoStack left Undo permanently
	// disabled ("undo doesn't work").
	void updateEditActions();
	void createInCurrentView(const QString & kind, const QString & targetLayer = QString());
	void deleteInCurrentView();
	void moveSelectedToLayer(const QString & targetLayer);   // R5c: Tools ▸ Move selected to layer
	void duplicateInCurrentView();                           // G: Edit ▸ Duplicate (Ctrl+D)
	// Text/label editing controls (content, font size, font family), hosted in the status bar next to the
	// thickness spin. Built once; shown and seeded only when the selection is a <text> (a <text> that you
	// cannot retype or resize would be the "add text but can't change it" deal-breaker).
	void initTextControls();
	void updateTextControls(const QString & selId);
	void applyTextFontToAll();
	// Measurement M1: numeric geometry entry. A status-bar group of four unit-aware X/Y/W/H fields that show
	// the CURRENT tab's selection and, on edit, move/resize it precisely through PESvgEditor::setSelectedBox.
	// Built once (idempotent); seeded + enabled from the selection (X/Y always when something is selected;
	// W/H only for a box-resizable kind), and re-seeded live as a drag or another field commits.
	void initPositionControls();
	void updatePositionControls();
	// Re-seed every editor's numeric position fields (live re-read of selectedBox) after a commit, and
	// re-format them for the current unit -- called from each editor's selectionResized()/unitsChanged().
	void wireEditorPosition(PESvgEditor * editor);
	QAction * m_deleteAct = nullptr;
	QMenu * m_moveToLayerMenu = nullptr;    // R5c: repopulated per active view on aboutToShow; greyed when nothing selected
	QAction * m_duplicateAct = nullptr;     // G: Edit ▸ Duplicate, enabled iff a graphic is selected
	QAction * m_undoAct = nullptr;
	QAction * m_redoAct = nullptr;
	QLabel * m_strokeLabel = nullptr;
	QDoubleSpinBox * m_strokeSpin = nullptr;
	// Measurement M1: the numeric geometry group (X / Y / W / H). Shown when something is selected; W/H
	// enabled only for a box-resizable kind. Values are shown in the current readout unit.
	QWidget * m_posGroup = nullptr;
	QDoubleSpinBox * m_posSpin[4] = { nullptr, nullptr, nullptr, nullptr };  // 0=X 1=Y 2=W 3=H
	// Text/label editing chrome (shown only for a <text> selection). Content, size, and face -- so a
	// placed label is fully editable, not a fixed "text" placeholder.
	QWidget * m_textGroup = nullptr;
	QLineEdit * m_textContent = nullptr;
	QDoubleSpinBox * m_fontSizeSpin = nullptr;
	QFontComboBox * m_fontFamily = nullptr;
	QPushButton * m_textColorBtn = nullptr;
	QLabel * m_zoomLabel = nullptr;
	QAction * m_terminalModeAct = nullptr;   // View ▸ Show Terminal Handles (roadmap C)
	QAction * m_linkerAct = nullptr;         // View ▸ Connector Linker (the per-view linker dock)
	// Connect a freshly created editor's selection/cursor readout to the shared status-bar readout, and
	// seed it with the current unit.
	void wireEditorUnits(PESvgEditor * editor);
	// The unit the readout shows (the stored preference until the user picks another).
	QString readoutUnits() const;
	// Apply a unit choice to the readout, every editor, and the preference (persisted for next launch).
	void applyUnitsToAll(const QString & unit);


protected:
	// m_fzpDocument is the authoritative module metadata. Each view QDomDocument is the authoritative
	// graphic for that view, edited in place by the PESvgEditor and serialized by PEViewWriter on save.
	QDomDocument m_fzpDocument;
	QDomDocument m_iconDocument;
	QDomDocument m_breadboardDocument;
	QDomDocument m_schematicDocument;
	QDomDocument m_pcbDocument;

	PEMetadataView * m_metadataView = nullptr;
	PEConnectorsView * m_connectorsView = nullptr;
	// The connector LINK dashboard (Links tab): per-connector x per-view declared-vs-realized state, and
	// the one action that realizes what a from-scratch part declares but never drew.
	PELinkWidget * m_linkWidget = nullptr;
	// The per-view linker: a dock panel that acts on whichever view tab is current (so breadboard,
	// schematic and PCB each get linking on their own page without three copies of the state), opened by
	// the per-tab chip or View ▸ Connector Linker. Kept as a dock rather than a tab because linking happens
	// WHILE looking at the view: a tab would hide the very canvas you are placing pins into.
	PELinkPanel * m_linkPanel = nullptr;
	class QDockWidget * m_linkDock = nullptr;

	// One sole-renderer surface per view (Breadboard / Schematic / PCB / Icon), each a tab, each editing
	// its own view QDomDocument. Keyed by ViewID; tab order follows m_viewOrder.
	QHash<ViewLayer::ViewID, PESvgEditor *> m_editors;

	QString m_guid;
	QString m_prefix;
	int m_fileIndex;
	// View ids in tab order (Breadboard, Schematic, PCB, Icon) -- iterated consistently across the class.
	QList<ViewLayer::ViewID> m_viewOrder;
	// The View > Show Rulers action, kept so its checked state can be seeded from the persisted
	// partsEditorShowRulers preference (default on) instead of always starting unchecked.
	QAction * m_rulersAction = nullptr;
	ViewLayer::ViewID m_currentViewId;
	QString m_userPartsFolderPath;
	QString m_userPartsFolderSvgPath;
	bool m_canSave;
	QString m_originalFzpPath;
	QString m_originalModuleID;
	bool m_gaveSaveWarning;
	QStringList m_filesToDelete;
	QList<QDomElement> m_connectorList;
	QString m_removedConnector;

	// R2: the shared status-bar readout ("(x, y) (w, h) mm") and the unit selector (px / in / mm / mil).
	// m_readoutUnits is the single source of truth here; each editor is seeded from it and re-seeded on
	// change, so every view tab shows the same unit.
	QLabel * m_readoutLabel = nullptr;
	QToolButton * m_snapEnabledBtn = nullptr;
	QComboBox * m_gridBox = nullptr;
	QComboBox * m_unitsCombo = nullptr;
	QString m_readoutUnits;
};


#endif /* PEMAINWINDOW_H_ */


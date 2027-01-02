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

#ifndef PESVGEDITOR_H
#define PESVGEDITOR_H

#include <QWidget>
#include <QDomDocument>
#include <QString>
#include <QStringList>
#include <QPointF>
#include <QVector>
#include <QMap>
#include <QRectF>
#include <QSettings>

#include "pealign.h"
#include "peengine/pemodel.h"

class QGraphicsScene;
class QGraphicsView;
class QGraphicsRectItem;
class QGraphicsLineItem;
class QGraphicsEllipseItem;
class QLabel;
class QVBoxLayout;
class PESvgEditorView;   // the QGraphicsView subclass in the .cpp; typed member below needs the name

// The clean-parts-editor surface, now driven by the engine (docs/design/pe-engine-rewrite.md).
//
// The raw QDomDocument is the single source of truth. `PEModel` (peengine/pemodel) loads it into a typed
// tree (PEDocument::load: cascade + transform resolved ONCE per node, per-leaf ids minted by tree order),
// turns each editable leaf into a SELECTABLE unit (PEScene::hitTest -> the live node HANDLE), applies every
// edit as a PEEdit primitive on that handle, and replays undo/redo on the SAME handle. Because each typed
// node is bound to the QDomElement it was loaded from (the S7 DOM-back-pointer keystone), a PEEdit write
// lands on the raw file too -- so a save round-trips the file faithfully. No transform is ever baked into
// coordinates; the leaf's local geometry is mapped by composedTransform at BOTH paint and hit-test, so what
// you select is exactly what you see regardless of authoring.
//
// Rendering: rebuildScene() walks the typed tree and creates one PELeafItem per editable leaf, painting its
// local localPath()/text box mapped through composedTransform (and recoloured to the canonical PCB layer
// colour it lives in). Editing is attribute-level on the engine primitive (moveBy/resizeTo/editPathAnchor/
// stroke/property). A body-drag PREVIEWS by offsetting the leaf item and commits the move on release; a
// grip-drag live-writes the resized box; a <path> is edited node by node via its decoded anchors. Undo is
// handle-keyed on the engine (PEUndo) -- the legacy findById collision trap is structurally impossible.
//
// AUTHORING (create/delete/duplicate/insert/terminal re-anchor) is a DOM structural change. Because it can
// reorder/re-mint the typed tree, it re-loads the typed tree from the edited DOM and re-resolves selection
// by id; authoring is the legacy replay-by-id pattern ported onto PEModel (see the .cpp createGraphic/...).
class PESvgEditor : public QWidget
{
	Q_OBJECT
	friend class PESvgEditorView;   // the view paints the ruler overlay + keeps the M2 dim overlay aligned


public:
	explicit PESvgEditor(QWidget * parent = nullptr);
	~PESvgEditor() override;

	void setDocument(const QDomDocument & doc, const QString & svgLabel);
	// Re-read the typed tree from the document this editor already holds, after an OUT-OF-BAND write to it
	// (the Links dashboard realizing missing pins writes raw QDom through a handle on the same node tree).
	// Unlike setDocument this marks the document DIRTY (and never clears a flag already set): the write it
	// is picking up is itself an unsaved edit, and a clean flag here would let the user close the tab and
	// silently lose the art just drawn -- isDirty() is what gates the Save/Discard prompt. Note the raw
	// DOM write does NOT touch the model's own dirty flag, so preserving wasDirty is not enough; the
	// caller is declaring "something changed", which is what markDirty means. Pass false only for a pure
	// refresh that genuinely wrote nothing.
	//
	// History SURVIVES this: it re-reads the tree (PEModel::reload), it does not re-LOAD the part. It used
	// to call load(), which clears the undo stack -- so every bulk link authoring batch that came through
	// here was irreversible the moment it hit the canvas. When the caller has the write's change records,
	// call recordLinkAuthoring() instead so the batch can actually be undone.
	void reloadFromDocument(bool markDirty = true);
	// Fold a batch of link authoring that PELink already applied to THIS editor's document into the undo
	// history as ONE step, then re-read the tree. The shell calls it with the per-view records from
	// PELink::realizeAll; the editor's own place/clear/drag paths take the same route internally. False when
	// the records describe no actual change (nothing pushed, nothing marked dirty) -- a no-op must not look
	// like an edit.
	bool recordLinkAuthoring(const QVector<PEEngine::PEDomChange> & changes);
	void setConnectors(const QStringList & connectorIds);   // the view's connector ids, for terminal-handle authoring (C)
	// The graphic id(s) the fzp declares for each connector IN THE VIEW THIS EDITOR SHOWS, keyed by
	// connector id -- resolved by the shell through PELink::graphicIdsForView, because this editor owns
	// one view's svg and deliberately knows nothing about the fzp. The highlight ring and the authoring
	// that realizes a declared link try these FIRST: the graphic's name is not a convention (943 of the
	// 1456 shipped core pcb svgs call it connectorNpad, only 253 connectorNpin), so deriving
	// "cid + pin" found the schematic and found nothing on PCB for two thirds of the library. Not cleared
	// by setDocument/reloadFromDocument: the shell re-feeds it on every load, and reloadFromDocument is
	// the same document, so a stale entry cannot outlive the part it belongs to.
	void setConnectorGraphicIds(const QMap<QString, QStringList> & idsByConnector);
	QMap<QString, QStringList> connectorGraphicIds() const { return m_connectorGraphicIds; }
	// Display labels for the handles (connector id -> short text, e.g. "1", "GND"). A canvas of anonymous red
	// dots is not an affordance on an 8-pin part: the user has to see WHICH handle is which. Unset ids fall
	// back to their numeric suffix.
	void setConnectorLabels(const QMap<QString, QString> & labels);
	void setTerminalEditing(bool on);                       // show the draggable terminal handles (Terminal Mode)
	// Read back the mode the shell just asked for. A shell that owns a checkbox for this must sync it from
	// the editor, not keep its own copy -- two truths is how a checkbox ends up ticked with no handles.
	bool isTerminalEditing() const { return m_terminalEditing; }
	// The visible handle position for connector @p cid: its stored terminal centre if one exists, else the
	// centre of its svg pad (the id the FZP references as svgId="connectorNpin"), else false (nothing to show).
	bool terminalHandlePos(const QString & cid, QPointF * pos) const;
	// True when this connector has a real terminal rect in THIS view (an anchored link) rather than a handle
	// merely seeded on its pad. Drives filled-vs-hollow handle styling.
	bool isTerminalAnchored(const QString & cid) const;
	// Ring one connector's handle without selecting anything -- the dashboard's "show me connector 5".
	void setHighlightedConnector(const QString & cid);
	QString highlightedConnector() const { return m_highlightedConnector; }
	// Realize a link the fzp declares but this view has not drawn yet (the from-scratch case): create the
	// connector's pad graphic in this view's layer group at @p scenePoint. False, having written nothing, if

	// the layer group is missing. Emits linkStateChanged() so the shell re-reads PELink::build.
	bool createPinFor(const QString & cid, QPointF scenePoint, qreal radius);
	// Drop this connector's terminal locator in this view (the old PE's removeTerminalPoint), returning the
	// link to AnchorMissing so it can be placed again.
	bool clearTerminalFor(const QString & cid);
	// PE-11c golden seam: how many scene leaf items point at a node the model no longer owns. Zero is the
	// contract after every authoring path; a non-zero count is a dangling pointer waiting for a paint.
	int sceneStaleNodeCount() const;

	// ---- interactive link placement (the per-view linker's "click for click") ----------
	// Arm placement for one connector in THIS view: the next canvas click realizes the link EXACTLY
	// where the pointer is. This is what the batch realizeAll() could never do -- it drops new pins on a
	// viewBox centre and asks the user to drag them in afterwards, which is two jobs where the old PE
	// asked for one. When the fzp declares a terminalId for this view, the same click writes the anchor
	// too, so one click finishes the link instead of leaving an AnchorMissing behind.
	void beginPlaceConnector(const QString & cid, const QString & terminalId);
	void cancelPlaceConnector();
	QString placingConnector() const { return m_placeCid; }
	// The armed connector's terminal id, so a shell can re-arm the same row without re-reading the fzp.
	QString placingTerminalId() const { return m_placeTerminalId; }
	// Realize the link right now at a scene point (what place mode calls on click, and what a test can
	// drive directly). False, having written nothing, when this view has no layer group to author into:
	// art outside a layer group is invisible to the layer filter, so it is refused, never misplaced.
	bool placeConnectorAt(const QString & cid, const QString & terminalId, QPointF scenePoint);

	// ---- the per-tab status chip ------------------------------------------------
	// Show (or hide) the "N links need placing" strip over this view's canvas. The count is the shell's
	// PELink::problemsIn result for THIS view -- the editor has no business deciding what a broken link is.
	// 0 hides the chip, so a finished part shows nothing rather than decoration to be ignored.
	void setLinkProblemCount(int n);
	int linkProblemCount() const { return m_linkProblems; }
	// The svgLabel setDocument was given is ViewLayer::viewIDXmlName() of the view this editor shows, so
	// the editor can name its own view without the shell having to say so twice (it is UnknownView for a
	// bare openSvg() load, which has no part-view semantics at all).
	int viewID() const;   // a ViewLayer::ViewID, kept as int to avoid pulling viewlayer.h into this header
	void setVisibleLayers(const QStringList & layerGroupIds);
	// Seed the layer set to use for the NEXT setDocument() call, WITHOUT triggering a rebuild. A shell that
	// loads a view's own svg (the app's PEMainWindow) must hand the editor the layer ids its fzp declares for
	// that view BEFORE setDocument, exactly as the standalone tool does via the loader's visibleLayers. Set it
	// first; setDocument() then adopts it and renders only that view's layers. Without this the editor keeps
	// whatever it last showed -- or an empty show-all filter, which on a shared pcb doc draws copper0 over
	// copper1 and makes the tabs "not their own workspace".
	void setDefaultVisibleLayers(const QStringList & layerGroupIds) { m_visibleLayers = layerGroupIds; }
	void fitToWindow();
	// PE-11a: force the measurement chrome to re-pin and the viewport to repaint. The ruler bands and the
	// link chip are DEVICE-PINNED children: they are re-positioned from resizeEvent only, so a tab switch
	// (which SHOWS without resizing) leaves them holding the previous page's geometry/pixels in the top
	// strip until something else forces a resize. Called from showEvent and from the tab-change path.
	void refreshChrome();
	// PE-11a golden seam: the overlay's live geometry, so a test can assert the chrome is re-pinned to
	// the view rather than holding the rectangle it was constructed with.
	QRect dimOverlayGeometry() const;
	// Fit only if a first-fit is still pending (the doc was set before the view had a real size). Called by
	// the view's showEvent/resizeEvent so a part is framed the first time the window is actually laid out.
	// A no-op once fitted, so it never throws away the user's manual zoom. (Defined in the .cpp near fitToWindow.)
	void fitToWindowIfPending();

	// The scene point a shell should zoom about when it has no cursor to use (a menu item, a slider).
	QPointF sceneCentreForZoom() const;
	// The id currently selected ("" when nothing is), so a shell can enable "Delete"/"Rename" honestly.
	QString selectedId() const { return m_selectedId; }
	// The currently selected node (nullptr if none) -- the handle by which the editor edits, no id needed.
	PEEngine::PEGraphicsElement * selected() const { return m_model.selected(); }
	QRectF selectionRect() const;
	// The engine (typed-tree) scene box of the leaf whose id == id (empty if none) -- what the editor selects/renders.
	QRectF sceneBoundsOf(const QString & id) const;
	// Scene-space anchors of the currently-selected <path> (empty if not a path) -- node-edit handle.
	QVector<QPointF> anchorGrips() const;

	// ---- R4: zoom ----------------------------------------------------------------
	// There used to be no zoom at all: fitToWindow() was the only transform, and it fits the ART. Part
	// svgs differ enormously in user-unit size (a resistor's breadboard view is 43 units wide, its
	// schematic 10.4, its pcb 475), so one fitted view was ~45x larger than another. That made a real
	// metric grid either invisible (a 10-mil lattice is 4 screen px on the schematic, 9.7 on the
	// breadboard, 0.2 on nothing-at-all) and made small views read as "the svg did not load" when they
	// had loaded and were simply a few pixels across.
	//
	// Zoom is therefore the prerequisite for the grid being usable, not a convenience.
	//
	// The scale is kept as an explicit member rather than read back off the view transform, so it is
	// well defined before the widget is ever shown (a not-yet-shown view has an identity transform, and
	// "what zoom am I at" must not depend on whether a paint has happened yet).
	qreal zoom() const { return m_zoom; }
	// The editor's graphics scene. Exposed so a headless golden test can raster the ARTWORK ALONE (no
	// widget chrome / grid / background), giving a non-saturated ink count -- counting non-white pixels of
	// the whole widget instead saturates on the dark editor background and reports "ink present" even for a
	// near-empty scene, which is exactly how a visibly-blank view once passed its own test.
	QGraphicsScene * scene() const { return m_scene; }
	// Scale about `pivot` (a scene point that stays put, i.e. the cursor for wheel zoom, the viewport
	// centre for the slider). Clamped to [kZoomMin, kZoomMax]; returns the scale actually applied, which
	// the caller can use to drive a slider that must not drift past the clamp.
	qreal setZoom(qreal scale, const QPointF & pivotScenePt);
	// Multiply the current scale, about a scene pivot (wheel-step semantics).
	qreal zoomBy(qreal factor, const QPointF & pivotScenePt);
	// Reset the view to 1 user unit == 1 device pixel, centred on the scene.
	void zoomActualSize();
	// True only once the view has actually fitted AND has since been zoomed away from that fit, so a
	// shell knows "Fit to Window" would change something. False before any fit has ever happened.
	bool zoomedFromFit() const { return m_fitState < 0; }
	// True while the view still shows the scale fitToWindow() chose.
	bool atFitZoom() const { return m_fitState == 1; }
	// The applied limits and the view's real transform scale, exposed so a shell's zoom slider can be
	// clamped identically and so the readout can show what the view is ACTUALLY at (which is the only
	// version of the truth worth displaying once fitInView has chosen a scale of its own).
	static qreal minZoom();
	static qreal maxZoom();
	qreal viewTransformScale() const;
	// Where a scene point currently lands in viewport pixels -- what the user sees, and therefore what a
	// "the pivot stayed put" guarantee has to be measured in.
	QPointF viewMapFromScene(const QPointF & scenePt) const;
	// Diagnostics for the fit path: whether the viewport is real yet is the whole difference between
	// "fitted" and "silently skipped", so a failure has to be reportable rather than inferred.
	int viewportW() const;
	int viewportH() const;
	qreal sceneW() const;
	qreal sceneH() const;


	// ---- R2: measurement / units -------------------------------------------------
	// The unit the readout (selection bounds + cursor position) is expressed in. Every editor starts
	// in PEUnits::readPreference() (the stored preference, or its mm default); setUnits() switches it
	// live, persists it via PEUnits::writePreference() so the whole app agrees on the next launch, and
	// re-formats the current selection's readout. The unit is DISPLAY ONLY -- geometry in the DOM stays
	// in svg user units (px at 90 dpi); changing it never rewrites an attribute.
	QString units() const { return m_units; }
	void setUnits(const QString & unit);
	// The unit a newly created editor starts in (the stored preference / mm default). The shells read
	// this once so they can seed every editor identically.
	static QString defaultUnits();

	// ---- Measurement M2/M3: on-canvas rulers + dimension chrome -------------------
	// Whether the editor paints the top/left rulers, the origin marker, the live cursor marker and the
	// selection's W/H labels (a viewport overlay, so it never enters the DOM or the saved SVG). This is a
	// real, persisted preference (kRulersPreferenceKey, on by default) so both shells and a headless
	// capture agree. Turning it off leaves the bare art canvas.
	static constexpr const char * kRulersPreferenceKey = "partsEditorShowRulers";
	bool rulersVisible() const { return m_showRulers; }
	void setRulersVisible(bool on);
	// The live cursor tick on the rulers is painted in DEVICE space as a thin cosmetic line of this width,
	// so it stays a hairline at any zoom. (It was previously a non-cosmetic SCENE-space pen that grew to a
	// ~10-20px blue "block" at fit-zoom -- the contract this constant + its golden pin.)
	static constexpr qreal kCursorTickPenPx = 1.0;
	// The point size a ruler label is drawn at, in DEVICE space. It is deliberately INDEPENDENT of zoom:
	// the labels are painted with the painter transform reset (see PESvgEditorView::rulerStrip), so the size
	// the user reads never changes and -- crucially -- can never degenerate. The old code painted labels in
	// SCENE space with size 7.5/zoom, which at PCB zoom (fit ~21x on a 15-unit viewBox) became 0.36 pt: a
	// zero-pixel glyph run that Qt rasterises at roughly three seconds PER LABEL. Measured: 47 s inside one
	// ruler strip with the GUI thread frozen solid, which is what the user saw as "clicking another view tab
	// hangs for ages". A zoom-independent size makes that class of freeze structurally impossible.
	static qreal rulerLabelPointSize(qreal zoomScale);
	// The cached hover point in svg user units, and whether the pointer has hovered at all -- read by the
	// view's overlay to draw the live cursor coordinate on the rulers.
	bool hasHover() const { return m_hasHover; }
	QPointF hoverPoint() const { return m_hoverPx; }

	// ---- R3: drag-in alignment guides / snapping ---------------------------------
	// Whether a drag may snap the element to a neighbouring graphic's edges/centers (and to the optional
	// grid). This is the real preference (PEAlign::kSnapPreferenceKey, on by default); setSnapEnabled()
	// persists it for the whole app. A disabled editor drags exactly where the pointer goes -- no
	// correction, no guide lines, and (importantly) no snap chrome left on screen.
	bool snapEnabled() const { return m_snapEnabled; }
	void setSnapEnabled(bool enabled);
	// The grid pitch in px (SVG user units) a drag may also snap to; 0 == grid snap off. Set from the
	// mils-based preference. PEAlign consults it only when no graphic matched on that axis.
	qreal gridPx() const { return m_gridPx; }
	void setGridPx(qreal px);
	// The guide lines the CURRENT drag produced (empty when nothing snapped / not dragging). Public so the
	// snap decision is testable straight off the controller, and so a shell can report "snapped to <id>".
	QVector<PEAlign::Guide> snapGuides() const { return m_snapGuides; }

	// Interaction entry points -- called by PESvgEditorView with scene-space points. Public so the
	// selection/move/resize/anchor behavior is directly testable as a controller (the view is a thin forwarder).
	void handlePress(const QPointF & scenePos);
	void handleMove(const QPointF & scenePos);
	void handleRelease(const QPointF & scenePos);
	// R2: a hover (no button held) point. Emits cursorMoved() with the scene point so the shell can show
	// it in the current unit; never mutates the DOM or the selection.
	void handleHover(const QPointF & scenePos);

	// True when there is an undoable move committed.
	bool canUndo() const;
	bool canRedo() const;
	// How many entries the history holds (NOT how many are still undoable). A no-op contract -- "this click
	// changed nothing, so it must not have cost a step" -- cannot be pinned with canUndo()/canRedo(), which
	// say nothing once anything else was ever committed: this is the number that must not grow.
	int undoCount() const;

	// ---- R5: create tools --------------------------------------------------------
	// Append a new primitive of `kind` ("rect", "circle", "ellipse", "line", "polyline", "polygon") to the
	// view's svg, sized and placed in svg user units, and return the id given to it ("" when the kind is
	// not one of those or the document has no root to write into). The element is created inside the part's
	// own layer group -- never as a bare sibling of it -- so it lands within the part's layer structure.
	//
	// `targetLayer` chooses WHICH layer group the shape goes into, resolved by PEViewLayerMap against the
	// groups that actually exist in this view: pass a copper/layer id ("copper0", "copper1", "silkscreen",
	// ...) to route the shape there, or an empty string to use the view's sensible default (silkscreen for
	// PCB, the single layer group elsewhere). This is the hook for "make this shape a via/hole" -- a via is
	// a pad authored on a copper layer, so the create must be able to target a named copper layer instead of
	// always defaulting to silkscreen. An unknown/absent target is refused (empty id returned), never
	// silently appended at the root where it would corrupt a layered part.
	//
	// Like every other edit here this is a DOM write, so the document stays the single source of truth,
	// the create is undoable, and a save persists it.
	QString createGraphic(const QString & kind, const QRectF & boxPx, const QString & targetLayer = QString());
	// The default box a new graphic gets when the shell has no better idea: centred on the current view
	// (or the scene), a size that stays a sane fraction of the part, and snapped to the grid when one is
	// on so a new shape lands on the lattice like everything else.
	QRectF defaultCreateBox() const;
	// Delete the element with `id` from the DOM (undoable, and the scene is rebuilt so it disappears).
	// Refuses to delete a top-level layer group, which would silently take the whole layer with it.
	bool deleteGraphic(const QString & id);
	// The kinds the create menu offers, in display order.
	static QStringList creatableKinds();

	// ---- Measurement M1: numeric geometry entry (X / Y / W / H) ---------------------
	// Read the selection's absolute box (svg user units) for the numeric-entry fields. Equivalent to
	// selectionRect(); named to make the *write* pair read as a get/set. Empty rect when nothing is
	// selected, so the shell shows disabled/blank fields rather than a fabricated position.
	QRectF selectedBox() const { return selectionRect(); }
	// Whether the selected kind can be box-resized (rect/ellipse/line/polyline/polygon). The shell greys
	// the W/H fields for a move-only kind (a <circle> keeps its radius; a <text> its font), so the panel
	// never offers a box width you cannot honour.
	bool selectionResizable() const;
	// Move -- and, when `resize == true` and the kind is resizable -- resize the selected element so its
	// absolute box becomes exactly `box` (svg user units). This is the ONE entry point the numeric X/Y/W/H
	// fields commit through, and it works for every editable kind INCLUDING <text>: the move is a plain
	// translate (PEPrimGeom::moveBy), and text has an honest box (localBounds = its font-metric box), so a
	// typed X/Y repositions a label precisely -- exactly the "shapes and text need an editable x/y" the
	// roadmap asks for. A move-only kind (circle/text/path) moves but ignores a size change (it keeps its
	// authored size), never silently distorting geometry. No-op (returns false) with no selection or a
	// degenerate box. Fully undoable: a position change pushes a Move entry and a size change a Resize
	// entry, both replayed by the existing undo machinery, so Ctrl+Z steps a typed value exactly like a
	// drag. When both changed it pushes Move then Resize (Ctrl+Z undoes the size, then the position).
	bool setSelectedBox(const QRectF & box, bool resize);

	// ---- R5b: stroke width (line/pad thickness) ------------------------------------
	// Set the selected element's stroke-width (svg user units), live and undoable (one undo entry per
	// committed change). Returns false with no selection / a non-stroked element. `width` is clamped >= 0.
	bool setSelectedStrokeWidth(double width);
	// The selected element's current stroke-width, or 0 when nothing is selected / none is set. Used to
	// seed the thickness spinbox so it shows the real value on selection.
	double selectedStrokeWidth() const;
	// The layer group ids a new graphic can be routed to in this view (for the create menu). Empty if the
	// structure is unrecognised. See createGraphic's `targetLayer`.
	QStringList availableLayers() const;

	// ---- R5c: move a selected graphic to another layer --------------------------
	// Re-parent the SELECTED id'd graphic into the layer group `targetLayer` (resolved by PEViewLayerMap
	// against the groups that actually exist in this view; see createGraphic's `targetLayer`). Returns the
	// id actually moved, or "" when there is no selection / the element is not an editable graphic (a
	// top-level layer group or id-less art is refused) / the target is not a layer of this view / the
	// element is already directly in the target group. Geometry is untouched (flattened/absolute, so it
	// looks identical after the move) -- only the containing <g> changes, which is what changes its
	// electrical/silkscreen role and its display colour. Fully undoable (PEUndo::Entry::Kind::MoveToLayer
	// restores the exact original parent group + child index).
	QString moveSelectedToLayer(const QString & targetLayer);

	// ---- G: insert a foreign graphic into this view -----------------------------
	// Clone `source` (an element subtree from ANOTHER document -- e.g. a library part's <g id="pcb"> or a
	// single graphic) and append it into the current view's layer group `targetLayer` (empty = the view's
	// default layer, resolved exactly like createGraphic so an unknown name is refused, never misfiled).
	// Ids are de-collided: any id already present in this document gets `idPrefix` prepended, recursively,
	// so an inserted part can never collide with (and silently shadow) an existing id -- ids are the
	// selection key and the undo identity, so a collision is data corruption, not cosmetics. Non-id'd art
	// is copied verbatim. The whole inserted subtree is one undoable Create. Returns the id of the inserted
	// root (or the first de-collided child id when the root itself is id-less), or "" when the source is
	// null / there is nowhere valid to put it / the copy would add nothing.
	QString insertGraphic(const QDomElement & source, const QString & targetLayer = QString(),
	                      const QString & idPrefix = QStringLiteral("ins_"));

	// Duplicate the SELECTED graphic in place: clone it (de-collided ids), re-insert it into its own layer,
	// and nudge it by `offset` (svg user units) so the copy is visibly distinct and both are selectable.
	// Reuses insertGraphic (one undoable Create) then translates the copy via moveBy. This is the everyday
	// "clone this pad/glyph and tweak it" authoring primitive, and the in-document case of library insert
	// (G) -- the same de-collision + layer-routing guarantee, no cross-file dependency. Returns the new
	// element's id ("" if nothing is selected or the selection isn't a copyable graphic).
	QString duplicateSelected(const QPointF & offset = QPointF(1, 1));

	// ---- text / label editing ---------------------------------------------------
	// A created <text> is NOT a "text you can't change". These edit the selected element in place, the
	// same raw-DOM / undoable way every other edit works, so a label's CONTENT, SIZE and FACE are all
	// editable -- and the renderer (PESelfPaintItem::paintText / PEPrimGeom::localBounds) reads exactly
	// these attributes, so the change shows on screen and resizes the selection box.
	// The lowercase tag of the selected element ("text", "rect", ...) or "" with no selection. Lets a
	// shell show the text-only controls only when a <text> is actually selected.
	QString selectedKind() const;
	// The selected <text>'s content (its text node). Returns "" when nothing / a non-text is selected.
	QString selectedText() const;
	// Replace the selected <text>'s content (one undoable edit; no-op when unchanged). Returns false when
	// nothing is selected (content is not restricted to <text> -- retyping an id'd graphic is harmless).
	bool setSelectedText(const QString & text);
	// The selected element's font-size / font-family, resolved the way the renderer does (attribute, else
	// style=, walking ancestors) so the field shows the painted value. 0 / "" when unset.
	double    selectedFontSize() const;
	QString   selectedFontFamily() const;
	bool setSelectedFontSize(double pt);        // writes font-size; false with no selection
	bool setSelectedFontFamily(const QString & family);   // writes font-family; false with no selection
	// The selected element's fill colour as authored (the SVG cascade: attribute, else style=, walking
	// ancestors), or "" when unset. setTextFillColor writes the fill attribute (and is undoable) -- a label
	// you cannot recolour is only half-editable.
	QString selectedTextColor() const;
	bool setTextColor(const QString & color);   // any svg colour string ("#rrggbb" / name); false with no selection

	// ---- dirty / close ----------------------------------------------------------
	// True when there are unsaved edits. Public so a shell can gate a close.
	//
	// Two flags exist because there are two write paths, and BOTH have to count:
	//   * a typed edit (move / resize / node / stroke / text / property / create / delete) goes through
	//     PEModel, which pushes an undo entry -- PEUndo::push is what raises the model's dirty flag;
	//   * a raw-DOM write from outside the model (link authoring) never touches the undo stack at all,
	//     so reloadFromDocument / recordLinkAuthoring raise m_dirty by hand.
	// Reading only m_dirty was a silent data-loss bug: a numeric X/Y edit (or a drag, a thickness change,
	// a text edit) pushed history and rewrote the DOM while isDirty() kept reporting clean, so
	// confirmClose() closed the tab with no prompt and the edit was gone. The golden that now pins this is
	// save_roundTripsThroughDisk; before it, nothing in the suite asserted that a typed edit dirties.
	bool isDirty() const { return m_dirty || m_model.dirty(); }
	// If the document is clean, returns true (safe to close). If dirty, pops Save / Discard / Cancel on
	// `parent` (the window owning this editor -- the PE must not reach into the shell's own save logic)
	// and returns true only when the user chose to close: Discard, or a Save that actually wrote (falling
	// back to a Save-As prompt when there is no current filepath). Returns false on Cancel or a failed /
	// cancelled save, so the shell IGNORES its closeEvent and the window stays open.
	bool confirmClose(QWidget * parent);

	// Default Save-As filename derived from a current file, bumping the numeric suffix until the result is
	// free: "name.svg" -> "name-01.svg" -> "name-02.svg" ... The suffix is scanned (and reset) so a file
	// already named name-01.svg yields name-02.svg rather than name-01-01.svg. Public + static so the
	// de-collision rule is unit-testable without a GUI, and shared by the shell's Save As and Save-as-new.
	static QString uniquePartFile(const QString & currentPath);

	const QDomDocument & document() const { return m_model.document(); }
	QString currentFilepath() const { return m_filepath; }
	void setFilepath(const QString & path) { m_filepath = path; }

	// Serialise the CURRENT DOM and write it to `path` (UTF-8). When `path` is empty the editor's current
	// filepath is used (so Save targets the file the part was opened from). On success m_filepath is set to
	// the written path, the dirty flag clears, and dirtyChanged(false)/undoRedoChanged() re-emit. On failure
	// (empty/unset path, or the file can't be written) it returns false and leaves dirty state untouched.
	// Raw-source-of-truth: the editor ALWAYS holds the svg in its raw on-disk bytes (library svgs already
	// author each layer's colour per layer-group, so no load-time recolouring is applied; view selection is
	// via setVisibleLayers). So a save round-trips the file faithfully: geometry edits persist in full, and
	// no view colours are ever written into the file.
	bool saveToPath(const QString & path = QString());

public Q_SLOTS:
	void undo();
	void redo();

Q_SIGNALS:
	void elementSelected(const QString & elementId);
	void selectionInfo(const QString & text);   // "id · kind · <bounds in the current unit>" for the status bar
	// M1: the selection's box changed position or size -- fired after a committed move/resize (a drag's
	// commit, a grip resize, or a numeric-entry write) so a shell that hosts numeric X/Y/W/H fields re-seeds
	// them live rather than going stale mid-edit. No payload: the shell re-reads selectedBox().
	void selectionResized();
	void dirtyChanged(bool dirty);
	void undoRedoChanged();
	// Terminal Mode: the connector-to-view LINK changed (a terminal was dragged, cleared, or a missing pin was
	// created). The shell re-reads PELink::build and refreshes the Connectors dashboard / status line.
	void linkStateChanged();
	// Two-way sync with the Connectors dashboard: the user grabbed a connector's handle here, so the shell
	// selects that connector's row (the reverse direction is setHighlightedConnector).
	void connectorActivated(const QString & connectorId);
	// A place-mode click landed: the svg is written, and the shell must stamp terminalId onto the fzp <p>
	// (the editor owns the view svg, the shell owns the fzp). terminalId is empty when this view declares
	// no anchor, or when writing one failed -- in either case nothing is claimed that did not happen.
	void connectorPlaced(const QString & connectorId, const QString & terminalId);
	// Place mode disarmed WITHOUT placing (Escape, a re-arm, or a view switch) so the panel can clear the
	// armed row instead of leaving a button looking live.
	void placeModeCancelled();
	// The per-tab link chip was clicked -- the shell opens the linker dock for this view.
	void linkChipClicked();
	void saved(const QString & path);            // emitted after a successful saveToPath
	// R2: the pointer's scene position in svg user units, alongside the same position pre-formatted for
	// the current unit. Kept as raw px too so a shell that wants the numbers (a future field editor)
	// does not have to re-parse the string.
	void cursorMoved(const QPointF & pxPoint, const QString & formatted);
	// R2: the readout unit changed (the shells re-seed any dependent chrome).
	void unitsChanged(const QString & unit);
	// M2/M3: the ruler / on-canvas-measurement toggle changed -- a shell syncs its toolbar/menu item.
	void rulersChanged(bool visible);
	// R3: the drag's snap state changed -- the guides it produced, or an empty list when the drag left the
	// tolerance (or snapping was switched off). A shell can surface "aligned to <id>" from Guide::targetId.
	void snapGuidesChanged(const QVector<PEAlign::Guide> & guides);

protected:
	// R4: the first-fit deferral (see the .cpp) -- a document is usually loaded before the widget is
	// shown, so the fit has to be honoured on the first resize OR show that finds a real viewport.
	void showEvent(QShowEvent * event) override;
	void rebuildScene();
	// PE-11c: reload the typed tree AND rebuild the scene over it, in that order. Every authoring path
	// that re-reads the tree must go through this: reload() frees the old nodes, and a PELeafItem left
	// holding one paints a dynamic_cast over freed memory (the SIGSEGV hit while dragging an anchor).
	void reloadTree();
	void resizeEvent(QResizeEvent * event) override;

private:
	// The view (PESvgEditorView) calls the public handle* with scene-space points; no DOM/id is consulted.

	// M2: refresh the on-canvas W/H + origin overlay for the current selection (empty when nothing selected).
	void updateDimOverlay();

	// ---- R3 internals -------------------------------------------------------------
	// The boxes to snap AGAINST: every editable, visible typed leaf's absolute (scene) bounds except the
	// selected element's own. Built off the typed tree so the candidate set is exactly "the graphics the
	// user can see and select" -- an unselectable group is not a thing you align to, and the moving element
	// must never snap to itself.
	QVector<PEAlign::SnapTarget> snapTargets() const;
	// (Re)draw the guide lines for m_snapGuides, clearing them when the list is empty. Cosmetic pen, so a
	// guide stays one screen pixel wide at any zoom, and it sits above the art and the marquee.
	void updateSnapGuides();
	// The snap grab distance for the current view scale, in scene (svg user) units.
	qreal snapTolerance() const;
	// Offset the selected element's preview item (the mid-drag position), and re-glue the guide lines to it.
	void movePreviewTo(const QPointF & offset);
	// Clear the snap state + chrome at the end of a drag (called from handleRelease / setDocument).
	void clearSnapState();

	// Selection chrome: the 8 marquee grips (4 corners + 4 edge midpoints) around the selected element's
	// scene bounds, and (for a <path>) its decoded segment anchors as node grips (also in scene coords --
	// the engine maps each local anchor through composedTransform). handlePress routes a grabbed grip to
	// resizeSelectedTo, a grabbed node to editSelectedAnchor, and a body press to the smallest-area select.
	enum Grip {
		GripNone        = -1,
		GripLeft        = 1 << 0,
		GripRight       = 1 << 1,
		GripTop         = 1 << 2,
		GripBottom      = 1 << 3,
		// M2: non-draggable dimension handles (a selection's W / H labels + origin crosshair).
		// hitResizeGrip never returns these (only a real edge mask counts), so they are pure chrome.
		DimWidth        = 1 << 4,
		DimHeight       = 1 << 5,
		DimOrigin       = 1 << 6
	};
	// The scene-space handles: a grip is (mask, small square rect); a node grip is (index>=0, point).
	// Resize grips are drawn only for kinds PEEdit::isResizable accepts (rect/ellipse/line/polyline/
	// polygon). A <circle> is round (single r) so it has no honest per-axis box resize and shows no grips --
	// it is move-only; a <path> is edited node by node via anchorGrips().
	struct GripHandle { int mask; QRectF rect; };
	QVector<GripHandle> resizeGrips() const;      // 8 handles over the selected leaf's scene box
	// Which resize-grip mask covers the scene point (GripNone if none).
	int hitResizeGrip(const QPointF & scenePoint) const;
	// Which anchor node index is at the scene point within tolerance (user units), -1 if none.
	int hitAnchorGrip(const QPointF & scenePoint, qreal tolerance) const;

	// The marquee rect (selected element's scene bounds) in scene coords, or empty if none.

	// (Re)draw the selection marquee + grip/node handles over the current selection (empty when none).
	void updateSelectionVisual();
	// Mirror the model's selection id into m_selectedId and notify undo/redo enablement.
	void syncSelection();


	// ---- Terminal authoring (roadmap C) -----------------------------------------
	// (terminalHandlePos is public -- see above; the shell and tests read the handle position through it.)
	// Which connector's terminal handle is under @p scenePoint (within grip tolerance), or "" if none.
	QString hitTerminalHandle(const QPointF & scenePoint) const;
	// The <g> a terminal rect for this view must live in (its layer group); null when there is no valid one.
	QDomElement terminalLayerGroup() const;
	// (Re)draw the terminal-handle dots from the current connector set + stored terminals. No-op when off.
	void drawTerminalHandles();
	// (Re)draw the "highlight on canvas" ring for the connector the linker picked. This is deliberately NOT
	// part of drawTerminalHandles(): that function returns early when Terminal Mode is off, so routing the
	// highlight through it drew literally nothing in the default state (reported as "highlight on canvas
	// does not highlight anything"). The ring goes round the graphic the connector is LINKED to in this
	// view, so what lights up is the thing the link points at, not a marker of the editor's own invention.
	void drawConnectorHighlight();
	// The ids to try, in order, to find the graphic this connector is linked to in THIS view: what the
	// fzp declares (<p svgId=...>, fed in by the shell), then Fritzing's most common convention
	// (cid + "pin"), then the declared terminal locator rect. Duplicates removed.
	QStringList connectorGraphicCandidates(const QString & cid) const;
	// The id to author a NEW graphic under: the one the fzp already declares for this view (so realizing
	// the link makes the cell read Linked), else cid + "pin" for a from-scratch connector that has no
	// declaration to honour yet.
	QString authoredGraphicIdFor(const QString & cid) const;
	// Scene box of the graphic @p cid is linked to in THIS view (see connectorGraphicCandidates for how
	// that graphic is named). False when this view has no graphic for it yet (PELink::PinMissing).
	bool connectorGraphicBox(const QString & cid, QRectF * box) const;
	QString handleLabelFor(const QString & cid) const;    // label text for a handle (name, else numeric suffix)

	// Find the typed leaf in the model's current tree whose id == id (null if none).
	PEEngine::PEGraphicsElement * selectedNode() const;

	bool m_needInitialFit = false;

	// R4: the explicit view scale and whether it still is the fitted one. m_zoom is authoritative; the
	// QGraphicsView transform is derived from it.
	qreal m_zoom = 1.0;
	// Whether the view is showing the fitted scale. Starts FALSE: "at fit" is a fact that only
	// fitToWindow() can establish, and a fresh editor has not fitted anything.
	int m_fitState = 0;
            // 0 = never fitted, 1 = at fit, -1 = zoomed away from fit

	// The engine model (typed tree + selection + handle-keyed undo). m_selectedId mirrors its selected leaf
	// id (so signals/readouts read it), and m_dirty mirrors its dirty flag.
	PEEngine::PEModel m_model;
	bool m_dirty = false;
	QString m_selectedId;   // == m_model.selectedId(); "" when nothing is selected.

	// The view's own view id (cached from setDocument's label; ViewLayer::viewIDXmlName reverse).
	int m_viewId = 0;   // a ViewLayer::ViewID, kept as int to avoid pulling viewlayer.h into this header

	QGraphicsScene * m_scene = nullptr;
	class PESvgEditorView * m_view = nullptr;   // declared before use; see the class at the top of the .cpp
	QGraphicsRectItem * m_selection = nullptr;   // dashed marquee
	QVector<QGraphicsRectItem *> m_handles;        // the visible grip/node squares (zoom-independent)
	// M2: on-canvas dimension overlay (W/H labels + origin crosshair). Owned by the editor, not the scene,
	// so rebuildScene()'s m_scene->clear() can never free them out from under the overlay paint.
	class PEDimOverlay * m_dimOverlay = nullptr;
	// The per-tab link status strip. A child of the VIEW (not the scene) so rebuildScene()'s
	// m_scene->clear() can never delete it -- the same reason m_dimOverlay is not a scene item.
	class PELinkChip * m_linkChip = nullptr;
	int m_linkProblems = 0;
	void relayoutLinkChip();
	QLabel * m_svgLabel = nullptr;
	QVBoxLayout * m_layout = nullptr;
	QString m_label;
	QString m_filepath;
	QStringList m_visibleLayers;
	// R2: the readout unit for this editor (never affects stored geometry).
	QString m_units = defaultUnits();
	// M2/M3: the on-canvas measurement chrome (rulers + origin + cursor + dimension labels) and the
	// cached hover point that drives the ruler cursor marker.
	bool m_showRulers = QSettings().value(QLatin1String(kRulersPreferenceKey), true).toBool();
	bool m_hasHover = false;
	QPointF m_hoverPx;

	// R3: the alignment state. m_snapEnabled/m_gridPx are the preference-backed toggles; m_snapGuides is
	// the live drag's outcome (also the source of the drawn chrome); m_snapTargets is cached at press so a
	// drag is measured against where the neighbours were when it started.
	bool m_snapEnabled = PEAlign::readSnapPreference();
	qreal m_gridPx = PEAlign::readGridPreference();
	QVector<PEAlign::Guide> m_snapGuides;
	QVector<PEAlign::SnapTarget> m_snapTargets;
	QVector<QGraphicsLineItem *> m_guideItems;    // the visible guide lines (scene chrome)

	// Selection / drag state.
	bool m_dragging = false;
	bool m_dragMoved = false;        // R3: did any move event arrive this drag?
	QPointF m_dragSceneStart;      // scene pos at press
	QPointF m_dragDeltaScene;      // scene-space delta accumulated during drag

	// Which chrome affordance (if any) is being dragged, and the origin needed to commit it.
	int   m_dragGrip = GripNone;   // resize mask held, or GripNone
	bool  m_draggingResize = false;
	int   m_dragAnchor = -1;       // anchor segment index held, or -1
	QRectF m_resizeOrigin;         // element bounds (scene) at resize-drag start
	QRectF m_dragResizeLive;       // the live (snapped) resize box previewed mid-drag; committed on release
	// R3: the un-snapped box a resize-drag started from. L/T/R/B are tracked unsnapped through the drag and
	// only the FINAL box is snapped, so mid-drag snapping can never feed back into the geometry.
	qreal m_resizeOriginL = 0, m_resizeOriginT = 0, m_resizeOriginR = 0, m_resizeOriginB = 0;

	// Terminal authoring (roadmap C): the connectors this view exposes handles for (supplied by the shell
	// from the FZP), whether the handles are shown, and the connector whose handle is currently being dragged.
	QStringList m_connectorIds;
	QMap<QString, QStringList> m_connectorGraphicIds;   // cid -> the svgIds the fzp declares for it in THIS view
	bool m_terminalEditing = false;
	QMap<QString, QString> m_connectorLabels;   // connector id -> handle label text (from the fzp <name>)
	QString m_highlightedConnector;             // dashboard-driven highlight; "" when none
	QString m_dragTerminalId;      // connector id whose terminal handle is mid-drag, "" otherwise
	// Interactive placement (the per-view linker): the connector armed to receive the next canvas click,
	// and the terminal id its fzp <p> declares for THIS view ("" when this view declares no anchor).
	QString m_placeCid;
	QString m_placeTerminalId;
	// The in-flight terminal-drag endpoints (termFrom set at press, termTo at release).
	QPointF m_termFrom, m_termTo;
	// The anchor graphic as it was when the handle was grabbed. A drag writes the rect on every mouse move,
	// so the pre-drag DOM has to be captured ONCE at press -- by release there is nothing left to read it
	// from, and that is exactly the record undo needs (pe-engine-rewrite.md 6.0 item 1).
	PEEngine::PEDomChange m_termChange;
	QVector<QGraphicsEllipseItem *> m_terminalItems;   // the visible handles (scene chrome), rebuilt on demand
	QVector<QGraphicsRectItem *> m_highlightItems;     // the connector highlight ring (scene chrome)
};

#endif // PESVGEDITOR_H

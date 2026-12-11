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
#include <QRectF>
#include <QSettings>

#include "pealign.h"

class QGraphicsScene;
class QGraphicsView;
class QGraphicsRectItem;
class QGraphicsLineItem;
class QGraphicsEllipseItem;
class QLabel;
class QVBoxLayout;

// The clean-parts-editor surface (docs/design/pe-selfpaint-renderer.md, endpoint of pe-sole-renderer.md).
//
// Sole self-paint renderer + editing surface. The DOM is decomposed by PEItemPlan::plan: a group containing
// editable id'd primitives is descended so each (pad, hole, track, ...) becomes its own PESelfPaintItem
// (id under data(0)) that can be hit-tested and moved, while a group of opaque id-less art (breadboard body,
// deferred path/text) becomes one non-selectable PESelfPaintItem that paints its whole subtree -- never both
// for the same subtree, so no element is painted twice. Before binding, each planned element's inherited
// transform is flattened into absolute geometry (PETransform::flatten, idempotent), so each item paints its
// decoded QPainterPath at the identity transform and its boundingRect agrees with the painted geometry.
// Editing mutates the element's geometry attributes in the owned QDomDocument (by id) and rebuilds -- so the
// picture is always exactly what the document says. Selection shows a dashed outline (from
// PEPrimGeom::localBounds). A body-drag PREVIEWS by offsetting the item's position and on release commits the
// move to the DOM. A grip-drag PREVIEWS by live-writing the resized box into the DOM (resizeTo) so the shape
// grows from the grabbed edge rather than sliding, and commits on release. A <path> is edited via its decoded
// anchors. Undo/redo replays move deltas and resize from/to boxes exactly.
class PESvgEditorView;   // the QGraphicsView subclass in the .cpp; typed member below needs the name
class PESvgEditor : public QWidget
{
	Q_OBJECT
	friend class PESvgEditorView;   // the view paints the ruler overlay + keeps the M2 dim overlay aligned

public:
	explicit PESvgEditor(QWidget * parent = nullptr);
	~PESvgEditor() override;

	void setDocument(const QDomDocument & doc, const QString & svgLabel);
	void setConnectors(const QStringList & connectorIds);   // the view's connector ids, for terminal-handle authoring (C)
	void setTerminalEditing(bool on);                       // show the draggable terminal handles (File > Terminal Mode)
	// The visible handle position for connector @p cid: its stored terminal centre if one exists, else the
	// centre of its svg pad (the id the FZP references as svgId="connectorNpin"), else false (nothing to show).
	bool terminalHandlePos(const QString & cid, QPointF * pos) const;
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
	// Fit only if a first-fit is still pending (the doc was set before the view had a real size). Called by
	// the view's showEvent/resizeEvent so a part is framed the first time the window is actually laid out.
	// A no-op once fitted, so it never throws away the user's manual zoom. (Defined in the .cpp near fitToWindow.)
	void fitToWindowIfPending();

	// The scene point a shell should zoom about when it has no cursor to use (a menu item, a slider).
	QPointF sceneCentreForZoom() const;
	// The id currently selected ("" when nothing is), so a shell can enable "Delete"/"Rename" honestly.
	QString selectedId() const { return m_selectedId; }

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
	// electrical/silkscreen role and its display colour. Fully undoable (UndoEntry::Kind::MoveToLayer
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
	// True when there are unsaved edits (every mutation sets it; saveToPath clears it). Public so a shell
	// can gate a close.
	bool isDirty() const { return m_dirty; }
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

	const QDomDocument & document() const { return m_doc; }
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
	void resizeEvent(QResizeEvent * event) override;

private:
	// The view (PESvgEditorView) calls the public handle* with scene-space points.

	// Mint a unique id onto every editable id-less leaf primitive in m_doc (called from setDocument before
	// the first rebuild). Turns legacy id-less art into individually-selectable shapes; see the definition
	// for the full rationale. Idempotent: an element that already has an id is never touched.
	void normalizeIds();

	QDomElement selectedElement() const;         // element for m_selectedId (null if none)
	void updateSelectionVisual();                // (re)draw the dashed outline over the selection
	void updateDimOverlay();                     // M2: refresh the on-canvas W/H + origin overlay for the selection

	// ---- R3 internals -------------------------------------------------------------
	// The boxes to snap AGAINST: every planned, editable, visible unit's absolute bounds except the
	// selected element's own. Built off PEItemPlan so the candidate set is exactly "the graphics the user
	// can see and select" -- an opaque art group is not a thing you align to (it has no honest id'd box),
	// and the moving element must never snap to itself.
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

	// Slice D selection chrome: the 8 marquee grips (4 corners + 4 edge midpoints) around the selected
	// element's bounds, and (for a <path>) its decoded segment anchors as node grips. All in scene coords
	// (elements are flattened to absolute, so these are directly scene points). handlePress routes a grabbed
	// grip to resizeTo, a grabbed node to editPathAnchor, and a body press to the smallest-area body select.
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
	// Resize grips are drawn only for kinds PEPrimGeom::isResizable accepts (rect/ellipse/line/polyline/
	// polygon). A <circle> is round (single r) so it has no honest per-axis box resize and shows no grips --
	// it is move-only; a <path> is edited node by node via anchorGrips().
	struct GripHandle { int mask; QRectF rect; };
	QVector<GripHandle> resizeGrips() const;      // 8 handles over localBounds(selectedElement())
	QVector<QPointF> anchorGrips() const;         // path anchors of the selection (empty if not a path)
	// Which resize-grip mask covers the scene point (GripNone if none).
	int hitResizeGrip(const QPointF & scenePoint) const;
	// Which anchor node index is at the scene point within tolerance (user units), -1 if none.
	int hitAnchorGrip(const QPointF & scenePoint, qreal tolerance) const;

	// The marquee rect (selected element's absolute bounds) in scene coords, or empty if none.
	QRectF selectionRect() const;

	// ---- Terminal authoring (roadmap C) -----------------------------------------
	// (terminalHandlePos is public -- see above; the shell and tests read the handle position through it.)
	// Which connector's terminal handle is under @p scenePoint (within grip tolerance), or "" if none.
	QString hitTerminalHandle(const QPointF & scenePoint) const;
	// The <g> a terminal rect for this view must live in (its layer group); null when there is no valid one.
	QDomElement terminalLayerGroup() const;
	// (Re)draw the terminal-handle dots from the current connector set + stored terminals. No-op when off.
	void drawTerminalHandles();

	// One undoable edit. The tag picks which fields apply: Move stores a translation delta (undo = -delta);
	// Resize stores the box before (undo) and after (redo); Anchor stores which segment moved and its anchor
	// before (undo) and after (redo); Create and Delete store the element itself (see below).
	// Replay/undo just apply the stored before/after.
	struct UndoEntry {
		// Create and Delete are NOT replayable by id lookup, because after a delete the element is not in
		// the document to find, and after a create an undo has to REMOVE it. So they carry the element
		// (a shallow clone plus its recorded parent index) and reverse themselves by re-inserting or
		// removing that clone. Id-based kinds leave `element` null and are unaffected.
		enum class Kind { Move, Resize, Anchor, Create, Delete, Stroke, MoveToLayer, Property, Terminal };
		Kind kind = Kind::Move;
		QString id;
		QPointF delta;              // Move (applied forward on redo, negated on undo)
		QPointF termFrom, termTo;   // Terminal: the connector terminal point before (undo) / after (redo)
		QRectF  from, to;           // Resize (restore `from` on undo, apply `to` on redo)
		double  strokeFrom = 0.0;   // Stroke (restore on undo)
		double  strokeTo = 0.0;     // Stroke (apply on redo)
		// Property: a generic named presentation attribute (font-size, font-family, text content via the
		// sentinel). Stores the raw before/after strings so undo/redo set the attribute (or text node)
		// directly and exactly, with no type-specific replay logic.
		QString attrName;
		QString attrFrom;
		QString attrTo;
		int     segmentIndex = -1;  // Anchor
		QPointF anchorFrom;         // Anchor (restore on undo)
		QPointF anchorTo;           // Anchor (apply on redo)
		QDomElement element;        // Create / Delete: the element being added or taken away
		int     parentIndex = -1;   // Create / Delete: its position among the parent's element children
		// The parent the element lived in, tracked weakly. It MUST be the live node: the DOM shares one
		// node tree across m_doc and the rebuild copy, so a node reached through either handle still
		// identifies the right group -- whereas re-deriving "the layer group" from the layer map during
		// undo can only guess, and would happily restore a deleted graphic into a DIFFERENT group,
		// silently reordering the part.
		QDomElement parent;
		// MoveToLayer: the layer group the element moved INTO and its slot there. `parent`/`parentIndex`
		// already record the FROM group + slot; these add the TO group + slot so both directions replay
		// exactly (redo = toGroup/toInt, undo = parent/parentIndex). Tracked as live nodes like `parent`.
		QDomElement toGroup;
		int         toIndex = -1;
	};

	// Push an edit onto the undo stack (dropping any redo tail) and signal dirty/undo-redo changed.
	void pushUndo(const UndoEntry & e);

	bool m_needInitialFit = false;

	// R4: the explicit view scale and whether it still is the fitted one. m_zoom is authoritative; the
	// QGraphicsView transform is derived from it.
	qreal m_zoom = 1.0;
	// Whether the view is showing the fitted scale. Starts FALSE: "at fit" is a fact that only
	// fitToWindow() can establish, and a fresh editor has not fitted anything. Defaulting it to true
	// would let zoomedFromFit() report "you are at fit" for a view that never fitted, and would make the
	// fit->zoomed transition unassertable (the flag would already be true before the first zoom).
	int m_fitState = 0;
            // 0 = never fitted, 1 = at fit, -1 = zoomed away from fit

	QGraphicsScene * m_scene = nullptr;
	class PESvgEditorView * m_view = nullptr;   // declared before use; see the class at the top of the .cpp
	QGraphicsRectItem * m_selection = nullptr;   // dashed marquee
	QVector<QGraphicsRectItem *> m_handles;        // the visible grip/node squares (zoom-independent)
	// M2: on-canvas dimension overlay (W/H labels + origin crosshair). Drawn zoom-independent from scene
	// coords (see PESvgEditorView::paintEvent), so they need no per-zoom rebuild -- they're refreshed on a
	// selection/commit change. Owned by the editor, not the scene, so rebuildScene()'s m_scene->clear() can
	// never free them out from under the overlay paint.
	class PEDimOverlay * m_dimOverlay = nullptr;
	QLabel * m_svgLabel = nullptr;
	QVBoxLayout * m_layout = nullptr;
	QDomDocument m_doc;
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
	// drag is measured against where the neighbours were when it started (they cannot move mid-drag, so
	// this is both cheaper -- no DOM walk per mouse-move -- and steadier than recomputing every event).
	bool m_snapEnabled = PEAlign::readSnapPreference();
	qreal m_gridPx = PEAlign::readGridPreference();
	QVector<PEAlign::Guide> m_snapGuides;
	QVector<PEAlign::SnapTarget> m_snapTargets;
	QVector<QGraphicsLineItem *> m_guideItems;    // the visible guide lines (scene chrome)

	// Selection / drag state.
	QString m_selectedId;
	bool m_dragging = false;
	bool m_dragMoved = false;        // R3: did any move event arrive this drag?
	QPointF m_dragSceneStart;      // scene pos at press
	QPointF m_dragDeltaScene;      // scene-space delta accumulated during drag

	// Which chrome affordance (if any) is being dragged, and the origin needed to commit it.
	int   m_dragGrip = GripNone;   // resize mask held, or GripNone
	bool  m_draggingResize = false;
	int   m_dragAnchor = -1;       // anchor segment index held, or -1
	QRectF m_resizeOrigin;         // element bounds (absolute) at resize-drag start
	// R3: the un-snapped box a resize-drag started from. L/T/R/B are tracked unsnapped through the drag and
	// only the FINAL box is snapped, so mid-drag snapping can never feed back into the geometry (which
	// would make the shape sticky/jittery) -- the DOM always receives a single coherent snapped write.
	qreal m_resizeOriginL = 0, m_resizeOriginT = 0, m_resizeOriginR = 0, m_resizeOriginB = 0;
	QVector<UndoEntry> m_undo;     // tagged move/resize/anchor history
	int m_undoPos = 0;             // number of committed edits that can be undone
	bool m_dirty = false;

	// Terminal authoring (roadmap C): the connectors this view exposes handles for (supplied by the shell
	// from the FZP), whether the handles are shown, and the connector whose handle is currently being dragged.
	QStringList m_connectorIds;
	bool m_terminalEditing = false;
	QString m_dragTerminalId;      // connector id whose terminal handle is mid-drag, "" otherwise
	UndoEntry m_pendingTerminal;   // the in-flight terminal-drag entry (termFrom set at press, termTo at release)
	QVector<QGraphicsEllipseItem *> m_terminalItems;   // the visible handles (scene chrome), rebuilt on demand
};

#endif // PESVGEDITOR_H


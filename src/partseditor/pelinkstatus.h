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

#ifndef PELINKSTATUS_H
#define PELINKSTATUS_H

#include "peengine/peundo.h"   // PEEngine::PEDomChange -- the record of what an authoring write did, so it can be undone

#include <QDomDocument>
#include <QDomElement>
#include <QMap>
#include <QRectF>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QList>
#include <QPointF>

// ============================================================================
// The connector LINK model, and the authoring that realizes it.
// docs/design/pe-engine-rewrite.md 6b(3).
//
// In Fritzing the schematic is tied to the pcb by ONE connector id, not by a wire object
// between views: the fzp declares, per connector,
//   <views>
//     <p layer="breadboard" svgId="connector0pin" legId="connector0leg"/>
//     <p layer="schematic"  svgId="connector0pin" terminalId="connector0terminal"/>
//     <p layer="copper0"    svgId="connector0pin"/>
//   </views>
// and every view's svg must carry the graphic named by svgId -- plus, where a terminalId
// is declared, the tiny locator rect (0.0001 user units square is the shipped convention).
// Terminals are a SCHEMATIC-view concept: 1004 of 1283 shipped core schematic svgs carry
// connectorNterminal but only 3 of 1455 pcb svgs do, and no shipped fzp declares a
// terminalId on a copper layer. A dashboard that demanded an anchor in every view would
// call every part in the library broken, so state here is driven strictly by what the fzp
// DECLARES versus what the svg CONTAINS.
//
// Why this exists: PEMainWindow::connectorCountChanged clones the fzp <connector> and
// rewrites <p svgId="connectorNpin"/> but creates NOTHING in the view svgs. Bump a
// from-scratch part to 8 pins and you get eight declared-but-unrealized links. This unit is
// the state that gap needs (what is declared / what exists / what a click must make) plus
// the writers that realize it. Pure QDom, no widgets, so it golden-tests headlessly.
// ============================================================================
namespace PELink {

// The views that can carry a connector, in dashboard order (the icon view never does).
QStringList linkableViews();

enum State {
    NotInView,      // this connector declares no <p> in this view: nothing to do, not a problem
    Linked,         // the graphic exists, and any declared terminal exists too
    AnchorMissing,  // the graphic exists but the declared terminalId rect does not
    PinMissing,     // the <p svgId> graphic is absent: the link is declared and BROKEN
    NoDocument      // the view has no loaded svg, so nothing can be checked
};

// One connector's state in one view.
struct Cell {
    QString view;          // view xml name ("pcbView")
    QString layerId;       // the <p layer> that put this connector in this view
    QString svgId;         // the graphic the fzp expects ("connector3pin")
    QString terminalId;    // declared terminal, empty when this view needs none
    State   state;

    Cell() : state(NotInView) {}
    QString describe() const;                  // "linked" / "pin missing" / "anchor missing"
    bool needsAction() const { return state == PinMissing || state == AnchorMissing; }
    QString actionHint() const;                // what the user should do, for the dashboard
};

// One connector across every linkable view.
struct Row {
    QString connectorId;   // "connector3"
    QString name;          // fzp <name>, else the id
    QList<Cell> cells;     // one per linkableViews(), in that order

    bool linked() const;                       // every cell is NotInView or Linked
    QList<Cell> problemCells() const;
    QStringList problems() const;              // "PCB view: connector3pin is missing"
    QString summary() const;                   // "linked" | "1 problem" | "2 problems"
};

// Layers each view declares, from <views><X><layers><layer layerId="..."/>.
QMap<QString, QSet<QString> > declaredLayersByView(const QDomElement & fzpRoot);

// Connector ids participating in a view (any <p> whose layer that view declares), fzp order.
QStringList connectorIdsForView(const QDomElement & fzpRoot, const QString & viewXmlName);

// The graphic id(s) a connector is DECLARED under in one view, best candidate first (a <p> carrying
// a terminalId leads, then document order; duplicates removed). Empty when the connector is not in
// that view.
//
// This exists because THE NAME IS NOT A CONVENTION. Fritzing has no rule that a connector's graphic
// is called connectorNpin: measured over the 1456 shipped core pcb svgs, 943 author connector0pad
// and only 253 author connector0pin, while breadboard and schematic overwhelmingly use ...pin. So
// code that derives cid + "pin" finds the graphic on the schematic tab and finds NOTHING on the pcb
// tab for two thirds of the library -- which is exactly how the canvas highlight came to ring the
// schematic and stay invisible on PCB. Anything that must land on the linked graphic (the highlight
// ring, and the authoring that realizes a declared link) has to read the declared svgId from the fzp
// through here; the "pin" spelling may only ever be a fallback for a part with no declaration.
QStringList graphicIdsForView(const QDomElement & fzpRoot, const QString & connectorId,
                              const QString & viewXmlName);

// Find an element by its id attribute anywhere in the tree. QDom::getElementById needs a
// registered DTD or a setTagNames call, which part svgs do not have.
bool findGraphic(const QDomDocument & svgDoc, const QString & id, QDomElement * out = nullptr);

// Per-connector x per-view state. viewDocs is keyed by view xml name; a missing or empty entry
// yields NoDocument for that view.
QList<Row> build(const QDomElement & fzpRoot, const QMap<QString, QDomDocument> & viewDocs);

// ---- what a per-view row offers the user ------------------------------------
//
// The per-view linker (the dock panel) and the batch Links tab must never disagree about what is
// missing, so the decision lives here rather than in either widget: a widget renders actionFor(), it
// does not re-derive state from a Cell.
enum Action {
    NoAction,          // linked already, or this connector simply is not in this view
    PlacePinAction,    // no graphic yet: one canvas click must draw the pin (and its anchor if declared)
    PlaceAnchorAction  // pin drawn but the declared anchor is not: one click anchors it to the pin
};

Action actionFor(const Cell & cell);
// The button label for a cell; empty when actionFor() is NoAction, so a row with nothing to do
// renders no button at all rather than a dead one.
QString actionLabel(const Cell & cell);

// How many cells in ONE view need action -- what the per-tab status chip counts ("3 links need
// placing"). Per-view rather than whole-part, because the chip sits on a view tab and must describe
// that tab, not the fzp.
int problemsIn(const QList<Row> & rows, const QString & viewXmlName);

// ---- authoring: realize a declared link ------------------------------------
//
// Every writer here takes an optional PEDomChange OUT-PARAM, and it is the whole reason they can be
// undone. These are UPSERTS: the same call can create a graphic or reposition one that already exists,
// and those two need OPPOSITE undo records -- delete what was created, but put the OLD coordinates back
// for a reposition. A `bool` return cannot tell them apart, which is exactly why link authoring shipped
// outside the undo stack. The record must be filled HERE, at the moment of the write: the attribute
// values an undo needs are gone as soon as setAttribute runs.

// The layer group element with this id, or a null element.
QDomElement layerGroup(const QDomDocument & svgDoc, const QString & layerId);

// Create the connector's graphic inside the layer group named layerId: an annulus, the library's
// own through-hole idiom (fill:none plus a thick stroke, so the middle stays a hole -- see
// pe-engine-rewrite.md 6b(1)). Returns false having written nothing when no such layer group
// exists: a pin misfiled on the svg root is invisible to the layer filter and unusable by the app.
bool ensurePin(QDomDocument & svgDoc, const QString & layerId, const QString & svgId,
               QPointF center, qreal radius, PEEngine::PEDomChange * change = nullptr);

// Create or reposition the tiny terminal locator rect inside layerId.
bool ensureTerminal(QDomDocument & svgDoc, const QString & layerId, const QString & terminalId,
                    QPointF center, PEEngine::PEDomChange * change = nullptr);

// Stamp terminalId onto the <p> of connectorId whose layer belongs to viewXmlName, so the fzp and
// the svg agree once an anchor exists. Idempotent; false when that <p> does not exist.
bool declareTerminal(QDomDocument & fzpDoc, const QString & connectorId,
                     const QString & viewXmlName, const QString & terminalId);

// Drop a view's terminal locator (the old PE's removeTerminalPoint). The connector stays declared;
// only this view's anchor goes away, so the cell returns to AnchorMissing.
bool clearTerminal(QDomDocument & svgDoc, const QString & terminalId,
                   PEEngine::PEDomChange * change = nullptr);

// ---- realizing a whole batch of declared links ------------------------------

// The svg's own coordinate box. Needed to place a pin the editor has to create from nothing: a part-svg
// user unit is 1/90 inch and every view is authored at its own scale (a pcb viewBox is ~17 units, a
// breadboard's ~850), so a fixed radius would be a sub-pixel dot in one view and a blob in another.
bool viewBox(const QDomDocument & svgDoc, QRectF * out = nullptr);

// The pin radius that belongs to THIS view: proportional to its viewBox, because a part-svg user unit
// is 1/90 inch and every view is authored at its own scale (a pcb viewBox is ~17 units, a breadboard's
// ~850) -- one fixed radius is a sub-pixel dot in one view and a blob in the other. Lives here so a
// pin placed by a single click and a pin created by a batch realizeAll() are the same size in the same
// view. Returns 0 when the svg has no usable viewBox, so a caller refuses rather than guessing.
qreal pinRadius(const QDomDocument & svgDoc);

struct RealizeReport {
    int pinsCreated;
    int anchorsCreated;
    QStringList failures;               // "connector3 pcbView: no layer group 'copper1'"
    // Per view, in write order, what this batch actually did to that view's svg. A batch is authored
    // through the same upserts a single click uses, so it must be undoable the same way -- and the shell
    // needs it SPLIT BY VIEW because each view is a different editor with a different undo stack. A
    // report that says "created 8 pins" while the user has nothing to undo is just a log line.
    QMap<QString, QVector<PEEngine::PEDomChange> > changesByView;

    RealizeReport() : pinsCreated(0), anchorsCreated(0) {}
    bool changed() const { return pinsCreated > 0 || anchorsCreated > 0; }
    // How many UNDO STEPS this batch costs the user. One per view that was actually written, because each
    // view is a separate editor with its own undo stack -- so a whole-part batch across three views is
    // three Ctrl+Z, not one. The shell must not let that be silent (external review
    // 2026-12-18-response.md §5 item 12: "if it silently consumed N undo steps, that would be a bug"), and
    // summary() carries the number so every surface that prints the report states it.
    int undoSteps() const;
    QString summary() const;            // "created 8 pins, 8 anchors (2 undo steps)" / "nothing to create"
};

// Realize EVERY declared-but-unrealized link: create each missing connectorNpin graphic in its declared
// layer group, and each missing connectorNterminal locator at that pin's centre, stamping terminalId onto
// the <p> so fzp and svg agree. This is what closes the from-scratch gap -- connectorCountChanged declares
// pins in the fzp and writes nothing into the svgs, so an 8-pin part is 8 broken links until this runs.
//
// New art is placed at the view's viewBox centre with a deterministic stagger (a batch of pins must not
// pile onto one pixel) and a radius proportional to that viewBox; the user then drags each one into place
// in Terminal Mode, which is exactly the old PE's workflow. Nothing is ever appended at the <svg> root:
// a graphic outside its layer group is invisible to the layer filter and unusable by the app, so an
// unknown layer group is recorded as a failure rather than guessed at.
//
// QDomDocument copies are handles on ONE node tree (AGENTS §5 note 6), so the fzpRoot the caller already
// holds and fzpDoc here address the same nodes; fzpDoc is what gets mutated by declareTerminal.
//
// Pass onlyView to restrict the work to a single view (the per-view linker's "place all missing here");
// the default empty string is every view, which is what the whole-part Links tab does.
RealizeReport realizeAll(const QDomElement & fzpRoot,
                         QMap<QString, QDomDocument> & viewDocs,
                         QDomDocument & fzpDoc,
                         const QString & onlyView = QString());

} // namespace PELink

#endif // PELINKSTATUS_H


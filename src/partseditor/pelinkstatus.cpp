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

#include "pelinkstatus.h"
#include "peterminal.h"

#include <QRegularExpression>

namespace PELink {

// View xml names -- the same strings ViewLayer::viewIDXmlName returns and the key
// PESvgEditor::setDocument maps into a ViewID.
QStringList linkableViews() {
    return QStringList() << QStringLiteral("breadboardView")
                         << QStringLiteral("schematicView")
                         << QStringLiteral("pcbView");
}

static QString viewDisplayName(const QString & viewXmlName) {
    if (viewXmlName == QLatin1String("breadboardView")) return QStringLiteral("Breadboard");
    if (viewXmlName == QLatin1String("schematicView"))  return QStringLiteral("Schematic");
    if (viewXmlName == QLatin1String("pcbView"))        return QStringLiteral("PCB");
    return viewXmlName;
}

QString Cell::describe() const {
    switch (state) {
        case Linked:        return QStringLiteral("linked");
        case AnchorMissing: return QStringLiteral("anchor missing");
        case PinMissing:    return QStringLiteral("pin missing");
        case NoDocument:    return QStringLiteral("no image loaded");
        case NotInView:     break;
    }
    return QStringLiteral("not in this view");
}

QString Cell::actionHint() const {
    const QString v = viewDisplayName(view);
    switch (state) {
        case PinMissing:
            return QStringLiteral("%1 view: %2 is not drawn -- create this connector's graphic there")
                       .arg(v, svgId);
        case AnchorMissing:
            return QStringLiteral("%1 view: drag the terminal handle to anchor %2").arg(v, terminalId);
        default: break;
    }
    return QString();
}

bool Row::linked() const {
    for (const Cell & c : cells) if (c.needsAction()) return false;
    return true;
}

QList<Cell> Row::problemCells() const {
    QList<Cell> out;
    for (const Cell & c : cells) if (c.needsAction()) out.append(c);
    return out;
}

QStringList Row::problems() const {
    QStringList out;
    for (const Cell & c : problemCells()) out << c.actionHint();
    return out;
}

QString Row::summary() const {
    const int n = problemCells().size();
    if (n == 0) return QStringLiteral("linked");
    return n == 1 ? QStringLiteral("1 problem") : QStringLiteral("%1 problems").arg(n);
}

// ---- reading the fzp -------------------------------------------------------

QMap<QString, QSet<QString> > declaredLayersByView(const QDomElement & fzpRoot) {
    QMap<QString, QSet<QString> > out;
    for (const QString & v : linkableViews()) out.insert(v, QSet<QString>());
    if (fzpRoot.isNull()) return out;
    const QDomElement views = fzpRoot.firstChildElement(QStringLiteral("views"));
    if (views.isNull()) return out;
    for (const QString & v : linkableViews()) {
        const QDomElement view = views.firstChildElement(v);
        if (view.isNull()) continue;
        QSet<QString> layers;
        const QDomElement layersEl = view.firstChildElement(QStringLiteral("layers"));
        for (QDomElement ly = layersEl.firstChildElement(QStringLiteral("layer")); !ly.isNull();
             ly = ly.nextSiblingElement(QStringLiteral("layer")))
            layers.insert(ly.attribute(QStringLiteral("layerId")));
        out.insert(v, layers);
    }
    return out;
}

static QList<QDomElement> psOf(const QDomElement & connector) {
    QList<QDomElement> out;
    const QDomElement views = connector.firstChildElement(QStringLiteral("views"));
    if (views.isNull()) return out;
    // DESCENDANTS, not children: shipped fzp nest each <p> inside a per-view element --
    // <views><pcbView><p layer="copper0"/></pcbView></views> -- so a firstChildElement("p") walk
    // finds nothing and every connector reads "not in this view".
    const QDomNodeList ps = views.elementsByTagName(QStringLiteral("p"));
    for (int i = 0; i < ps.count(); ++i) out.append(ps.at(i).toElement());
    return out;
}

// Every <p> of this connector that belongs to a view, best candidate first: a <p> carrying a
// terminalId leads (a pcb connector commonly has BOTH copper0 and copper1 <p> for the one view,
// sharing svgId and document, while only the schematic <p> carries a terminal -- picking the wrong
// one hides the declaration), then the rest in document order. Scope by the connector's per-view
// element when the fzp has one, falling back to matching <p layer> against the layers that view
// declares (the flat-fzp route PEMainWindow::connectorIdsForView uses).
static QList<QDomElement> psForView(const QDomElement & connector, const QString & viewXmlName,
                                    const QSet<QString> & declared) {
    const QDomElement views = connector.firstChildElement(QStringLiteral("views"));
    const QDomElement viewEl = views.isNull() ? QDomElement() : views.firstChildElement(viewXmlName);
    QList<QDomElement> terminals, others;
    const QList<QDomElement> ps = psOf(connector);
    for (QDomElement p : ps) {
        bool inViewEl = false;
        if (!viewEl.isNull()) {
            for (QDomElement q = p.parentNode().toElement(); !q.isNull(); q = q.parentNode().toElement()) {
                if (q == viewEl) { inViewEl = true; break; }
            }
        }
        if (!inViewEl && !declared.contains(p.attribute(QStringLiteral("layer")))) continue;
        if (!p.attribute(QStringLiteral("terminalId")).isEmpty()) terminals << p;
        else others << p;
    }
    return terminals + others;
}

// The <p> that places a connector in a view (null when it is not in that view).
static QDomElement pForView(const QDomElement & connector, const QString & viewXmlName,
                            const QSet<QString> & declared) {
    const QList<QDomElement> ps = psForView(connector, viewXmlName, declared);
    return ps.isEmpty() ? QDomElement() : ps.first();
}

QStringList connectorIdsForView(const QDomElement & fzpRoot, const QString & viewXmlName) {
    QStringList ids;
    if (fzpRoot.isNull()) return ids;
    const QDomElement connectors = fzpRoot.firstChildElement(QStringLiteral("connectors"));
    if (connectors.isNull()) return ids;
    const QSet<QString> declared = declaredLayersByView(fzpRoot).value(viewXmlName);
    for (QDomElement c = connectors.firstChildElement(QStringLiteral("connector")); !c.isNull();
         c = c.nextSiblingElement(QStringLiteral("connector"))) {
        if (!pForView(c, viewXmlName, declared).isNull()) ids << c.attribute(QStringLiteral("id"));
    }
    return ids;
}

QStringList graphicIdsForView(const QDomElement & fzpRoot, const QString & connectorId,
                              const QString & viewXmlName)
{
    QStringList ids;
    if (fzpRoot.isNull() || connectorId.isEmpty()) return ids;
    const QDomElement connectors = fzpRoot.firstChildElement(QStringLiteral("connectors"));
    if (connectors.isNull()) return ids;
    const QSet<QString> declared = declaredLayersByView(fzpRoot).value(viewXmlName);
    for (QDomElement c = connectors.firstChildElement(QStringLiteral("connector")); !c.isNull();
         c = c.nextSiblingElement(QStringLiteral("connector"))) {
        if (c.attribute(QStringLiteral("id")) != connectorId) continue;
        for (const QDomElement & p : psForView(c, viewXmlName, declared)) {
            const QString svgId = p.attribute(QStringLiteral("svgId"));
            if (!svgId.isEmpty() && !ids.contains(svgId)) ids << svgId;
        }
    }
    return ids;
}

// ---- reading a view svg ----------------------------------------------------

static bool findGraphicIn(const QDomElement & el, const QString & id, QDomElement * out) {
    for (QDomElement c = el.firstChildElement(); !c.isNull(); c = c.nextSiblingElement()) {
        if (c.attribute(QStringLiteral("id")) == id) { if (out) *out = c; return true; }
        if (findGraphicIn(c, id, out)) return true;
    }
    return false;
}

bool findGraphic(const QDomDocument & svgDoc, const QString & id, QDomElement * out) {
    if (svgDoc.isNull() || id.isEmpty()) return false;
    return findGraphicIn(svgDoc.documentElement(), id, out);
}

QDomElement layerGroup(const QDomDocument & svgDoc, const QString & layerId) {
    QDomElement el;
    if (layerId.isEmpty() || !findGraphic(svgDoc, layerId, &el)) return QDomElement();
    return el;
}

QList<Row> build(const QDomElement & fzpRoot, const QMap<QString, QDomDocument> & viewDocs) {
    QList<Row> rows;
    if (fzpRoot.isNull()) return rows;
    const QDomElement connectors = fzpRoot.firstChildElement(QStringLiteral("connectors"));
    if (connectors.isNull()) return rows;
    const QMap<QString, QSet<QString> > declared = declaredLayersByView(fzpRoot);

    for (QDomElement c = connectors.firstChildElement(QStringLiteral("connector")); !c.isNull();
         c = c.nextSiblingElement(QStringLiteral("connector"))) {
        Row row;
        row.connectorId = c.attribute(QStringLiteral("id"));
        row.name = c.attribute(QStringLiteral("name"));
        if (row.name.isEmpty()) row.name = row.connectorId;
        for (const QString & v : linkableViews()) {
            Cell cell;
            cell.view = v;
            QDomElement p = pForView(c, v, declared.value(v));   // non-const: QDom handles mutate
            if (p.isNull()) {                                 // not this connector's view
                row.cells.append(cell);
                continue;
            }
            cell.layerId    = p.attribute(QStringLiteral("layer"));
            cell.svgId      = p.attribute(QStringLiteral("svgId"));
            cell.terminalId = p.attribute(QStringLiteral("terminalId"));

            const QDomDocument doc = viewDocs.value(v);
            if (doc.isNull()) { cell.state = NoDocument; row.cells.append(cell); continue; }
            if (cell.svgId.isEmpty() || !findGraphic(doc, cell.svgId)) {
                cell.state = PinMissing; row.cells.append(cell); continue;    // declared, unrealized
            }
            if (!cell.terminalId.isEmpty() && !findGraphic(doc, cell.terminalId)) {
                cell.state = AnchorMissing; row.cells.append(cell); continue; // draggable
            }
            cell.state = Linked;
            row.cells.append(cell);
        }
        rows.append(row);
    }
    return rows;
}

// ---- authoring: realize a declared link ------------------------------------

bool ensurePin(QDomDocument & svgDoc, const QString & layerId, const QString & svgId,
               QPointF center, qreal radius, PEEngine::PEDomChange * change)
{
    if (svgDoc.isNull() || svgId.isEmpty()) return false;
    // QDom::appendChild is non-const, so the group cannot be a const QDomElement (AGENTS 5).
    QDomElement group = layerGroup(svgDoc, layerId);
    if (group.isNull()) return false;      // never misfile a pin onto the svg root

    // Snapshot BEFORE writing: whether a graphic already carried this id, and with what attributes, is
    // exactly the information the write destroys.
    PEEngine::PEDomChange rec = PEEngine::snapshotDom(svgDoc, svgId);

    QDomElement existing;
    if (findGraphic(svgDoc, svgId, &existing)) {
        // The link already resolves. Nudge a circle into place rather than write a second graphic
        // with the same id -- two elements sharing an id make every id-based reader in the app pick
        // one arbitrarily.
        if (existing.tagName() == QLatin1String("circle")) {
            existing.setAttribute(QStringLiteral("cx"), QString::number(center.x()));
            existing.setAttribute(QStringLiteral("cy"), QString::number(center.y()));
        }
        if (change) { PEEngine::settleDom(&rec, svgDoc); *change = rec; }
        return true;
    }

    // An annulus, the library's own through-hole idiom: fill:none plus a thick stroke keeps the
    // middle a hole (pe-engine-rewrite.md 6b(1)). A solid disc has no drill.
    QDomElement pad = svgDoc.createElement(QStringLiteral("circle"));
    pad.setAttribute(QStringLiteral("id"), svgId);
    pad.setAttribute(QStringLiteral("cx"), QString::number(center.x()));
    pad.setAttribute(QStringLiteral("cy"), QString::number(center.y()));
    pad.setAttribute(QStringLiteral("r"), QString::number(radius));
    pad.setAttribute(QStringLiteral("fill"), QStringLiteral("none"));
    pad.setAttribute(QStringLiteral("stroke"),
                     layerId.startsWith(QLatin1String("silkscreen")) ? QStringLiteral("#000000")
                                                                     : QStringLiteral("#F7BD13"));
    pad.setAttribute(QStringLiteral("stroke-width"), QString::number(qMax(radius * 0.5, 0.0001)));
    group.appendChild(pad);
    if (change) { PEEngine::settleDom(&rec, svgDoc); *change = rec; }   // before was null => a create
    return true;
}

bool ensureTerminal(QDomDocument & svgDoc, const QString & layerId, const QString & terminalId,
                    QPointF center, PEEngine::PEDomChange * change)
{
    // The rect writer lives in PETerminal (it is shared with the terminal-handle drag), so the snapshot
    // wraps the call rather than reaching into it: same before/after record whatever shape the write takes.
    PEEngine::PEDomChange rec = PEEngine::snapshotDom(svgDoc, terminalId);
    const bool ok = PETerminal::setTerminalRect(svgDoc, layerId, terminalId, center);
    if (change) { PEEngine::settleDom(&rec, svgDoc); *change = rec; }
    return ok;
}

bool declareTerminal(QDomDocument & fzpDoc, const QString & connectorId,
                     const QString & viewXmlName, const QString & terminalId)
{
    if (fzpDoc.isNull() || connectorId.isEmpty() || terminalId.isEmpty()) return false;
    const QDomElement root = fzpDoc.documentElement();
    if (root.isNull()) return false;
    const QDomElement connectors = root.firstChildElement(QStringLiteral("connectors"));
    if (connectors.isNull()) return false;
    const QSet<QString> declared = declaredLayersByView(root).value(viewXmlName);
    for (QDomElement c = connectors.firstChildElement(QStringLiteral("connector")); !c.isNull();
         c = c.nextSiblingElement(QStringLiteral("connector"))) {
        if (c.attribute(QStringLiteral("id")) != connectorId) continue;
        QDomElement p = pForView(c, viewXmlName, declared);   // non-const: the write below needs it
        if (p.isNull()) return false;                     // this connector is not in that view
        if (p.attribute(QStringLiteral("terminalId")) == terminalId) return true;   // idempotent
        p.setAttribute(QStringLiteral("terminalId"), terminalId);
        return true;
    }
    return false;
}

bool clearTerminal(QDomDocument & svgDoc, const QString & terminalId, PEEngine::PEDomChange * change) {
    QDomElement el;
    if (!findGraphic(svgDoc, terminalId, &el)) return false;
    QDomNode parent = el.parentNode();
    if (parent.isNull()) return false;
    PEEngine::PEDomChange rec = PEEngine::snapshotDom(svgDoc, terminalId);
    parent.removeChild(el);
    // `after` stays null -- that IS the record of a removal, so undo puts the rect back in its slot.
    if (change) { PEEngine::settleDom(&rec, svgDoc); *change = rec; }
    return true;
}

// ---- realizing a whole batch of declared links ------------------------------

Action actionFor(const Cell & cell)
{
    // One switch, shared by the per-view dock and the whole-part tab. Deliberately not re-derived in
    // either widget: two places reading Cell::state two ways is how a row ends up offering "place pin"
    // for a cell whose pin is already drawn.
    switch (cell.state) {
        case PinMissing:    return PlacePinAction;
        case AnchorMissing: return PlaceAnchorAction;
        case Linked:
        case NoDocument:
        case NotInView:     break;
    }
    return NoAction;
}

QString actionLabel(const Cell & cell)
{
    switch (actionFor(cell)) {
        case PlacePinAction:    return QStringLiteral("Place pin here");
        case PlaceAnchorAction: return QStringLiteral("Anchor to pin");
        case NoAction:          break;
    }
    return QString();
}

int problemsIn(const QList<Row> & rows, const QString & viewXmlName)
{
    int n = 0;
    for (const Row & row : rows) {
        for (const Cell & c : row.cells) {
            if (c.view == viewXmlName && c.needsAction()) ++n;
        }
    }
    return n;
}

qreal pinRadius(const QDomDocument & svgDoc)
{
    QRectF vb;
    if (!viewBox(svgDoc, &vb) || vb.isEmpty()) return 0.0;
    // A fifth of the smaller axis, the same figure realizeAll() has always used -- factored out, not
    // re-guessed, so a click-placed pin matches a batch-placed one.
    return qMax(qMin(vb.width(), vb.height()) / 20.0, 0.0001);
}

bool viewBox(const QDomDocument & svgDoc, QRectF * out) {
    if (svgDoc.isNull()) return false;
    const QString vb = svgDoc.documentElement().attribute(QStringLiteral("viewBox"));
    if (vb.isEmpty()) return false;
    // SVG grammar: four numbers separated by whitespace and/or ONE comma. TextUtils::extractViewBox splits
    // on ",| " WITHOUT skipping empties, so it rejects the common "0, 0, 10, 20" (comma-space) that other
    // exporters emit -- it happens that all 8,957 shipped part svgs are plain space-separated, so the
    // difference is invisible on shipped content but not on an imported or hand-authored part. Being
    // strictly MORE permissive here is safe: this value only chooses where a brand-new pin is placed, and
    // anything that fails to parse is reported as a failure rather than guessed at.
    static const QRegularExpression sep(QStringLiteral("[,\\s]+"));
    const QStringList parts = vb.trimmed().split(sep, Qt::SkipEmptyParts);
    if (parts.size() != 4) return false;
    double v[4];
    for (int i = 0; i < 4; ++i) {
        bool ok = false;
        v[i] = parts.at(i).toDouble(&ok);
        // A unit suffix ("348.4167in") is not valid in a viewBox and the app rejects it too; refusing
        // here means realizeAll reports the view as unusable instead of scattering art on a wrong box.
        if (!ok) return false;
    }
    if (out) *out = QRectF(v[0], v[1], v[2], v[3]);
    return true;
}

// The centre of an already-drawn connector graphic, so an anchor lands on its pin rather than at some
// invented point. Circles and ellipses carry cx/cy; a rect's centre is its x/y plus half its size.
static bool graphicCenter(const QDomDocument & svgDoc, const QString & id, QPointF * out) {
    QDomElement el;
    if (!findGraphic(svgDoc, id, &el) || out == nullptr) return false;
    bool okX = false, okY = false;
    if (el.tagName() == QLatin1String("circle") || el.tagName() == QLatin1String("ellipse")) {
        const qreal cx = el.attribute(QStringLiteral("cx")).toDouble(&okX);
        const qreal cy = el.attribute(QStringLiteral("cy")).toDouble(&okY);
        if (okX && okY) { *out = QPointF(cx, cy); return true; }
        return false;
    }
    const qreal x = el.attribute(QStringLiteral("x")).toDouble(&okX);
    const qreal y = el.attribute(QStringLiteral("y")).toDouble(&okY);
    if (!okX || !okY) return false;
    *out = QPointF(x + el.attribute(QStringLiteral("width")).toDouble() / 2.0,
                   y + el.attribute(QStringLiteral("height")).toDouble() / 2.0);
    return true;
}

int RealizeReport::undoSteps() const {
    // One Ctrl+Z per view that was actually written: each view is a different editor with a different
    // undo stack, and a view that recorded nothing cannot be undone. Counted from the change RECORDS
    // rather than from pinsCreated so the number describes history, not art.
    int n = 0;
    for (auto it = changesByView.constBegin(); it != changesByView.constEnd(); ++it) {
        if (!it.value().isEmpty()) ++n;
    }
    return n;
}

QString RealizeReport::summary() const {
    QStringList bits;
    if (pinsCreated > 0)
        bits << QStringLiteral("%1 pin%2").arg(pinsCreated)
                    .arg(pinsCreated == 1 ? QString() : QStringLiteral("s"));
    if (anchorsCreated > 0)
        bits << QStringLiteral("%1 anchor%2").arg(anchorsCreated)
                    .arg(anchorsCreated == 1 ? QString() : QStringLiteral("s"));
    if (bits.isEmpty()) {
        if (failures.isEmpty()) return QStringLiteral("nothing to create");
        return QStringLiteral("nothing created (%1 failed)").arg(failures.size());
    }
    // Say what the batch cost to take back. A whole-part batch spans views, and each view consumes its
    // own editor's undo step -- a report that brags about 8 created pins while the user is silently N
    // steps deeper is the defect this clause closes (review §5 item 12).
    QString out = QStringLiteral("created ") + bits.join(QStringLiteral(", "));
    const int steps = undoSteps();
    if (steps > 0) {
        out += QStringLiteral(" (%1 undo step%2)")
                   .arg(steps).arg(steps == 1 ? QString() : QStringLiteral("s"));
    }
    return out;
}

RealizeReport realizeAll(const QDomElement & fzpRoot,
                         QMap<QString, QDomDocument> & viewDocs,
                         QDomDocument & fzpDoc,
                         const QString & onlyView)
{
    RealizeReport rep;
    // Read the whole state first: build() is a pure read, and mutating while walking the QDom list that
    // produced the work item invalidates the iteration.
    const QList<Row> rows = build(fzpRoot, viewDocs);

    // Placement is per view and deterministic: a batch of new pins must not pile onto one pixel, and must
    // not depend on container order, or two runs on the same part produce different art.
    QMap<QString, int> placedInView;
    const int kPerRowHint = 8;

    for (const Row & row : rows) {
        for (const Cell & cell : row.cells) {
            if (!cell.needsAction()) continue;
            // The per-view linker acts on the tab the user is looking at, not the whole part.
            if (!onlyView.isEmpty() && cell.view != onlyView) continue;

            QDomDocument doc = viewDocs.value(cell.view);
            const QString what = QStringLiteral("%1 %2").arg(row.connectorId, viewDisplayName(cell.view));
            if (doc.isNull()) {
                rep.failures << QStringLiteral("%1: no image loaded for this view").arg(what);
                continue;
            }
            QRectF vb;
            if (!viewBox(doc, &vb) || vb.isEmpty()) {
                rep.failures << QStringLiteral("%1: this view has no usable viewBox").arg(what);
                continue;
            }

            const int n = placedInView.value(cell.view);
            placedInView[cell.view] = n + 1;

            if (cell.state == PinMissing) {
                // Radius scales with the view (a pcb viewBox is ~17 units, a breadboard's ~850) and the
                // stagger walks a row across the centre so a batch stays visible and separately grabbable.
                const qreal radius = pinRadius(doc);
                const qreal step = radius * 3.0;
                const int perRow = qMax(1, qMin(kPerRowHint, int(vb.width() / step)));
                const QPointF center(vb.center().x() - (perRow * step) / 2.0 + (n % perRow) * step + step / 2.0,
                                     vb.center().y() + (n / perRow) * step);
                PEEngine::PEDomChange pinChange;
                if (!ensurePin(doc, cell.layerId, cell.svgId, center, radius, &pinChange)) {
                    rep.failures << QStringLiteral("%1: no layer group '%2' to draw %3 into")
                                        .arg(what, cell.layerId, cell.svgId);
                    continue;
                }
                ++rep.pinsCreated;
                if (pinChange.changed()) rep.changesByView[cell.view].append(pinChange);
                // One cell can need BOTH: build() reports PinMissing first, so an anchor declared on a pin
                // that did not exist yet is still missing once the pin appears.
                if (!cell.terminalId.isEmpty()) {
                    PEEngine::PEDomChange anchorChange;
                    const bool anchored = ensureTerminal(doc, cell.layerId, cell.terminalId, center, &anchorChange);
                    if (anchorChange.changed()) rep.changesByView[cell.view].append(anchorChange);
                    if (anchored && declareTerminal(fzpDoc, row.connectorId, cell.view, cell.terminalId)) {
                        ++rep.anchorsCreated;
                    }
                }
                viewDocs[cell.view] = doc;
                continue;
            }

            // AnchorMissing: the pin is drawn, so anchor to its real centre.
            QPointF center = vb.center();
            graphicCenter(doc, cell.svgId, &center);
            PEEngine::PEDomChange anchorChange;
            if (!ensureTerminal(doc, cell.layerId, cell.terminalId, center, &anchorChange)) {
                rep.failures << QStringLiteral("%1: no layer group '%2' to anchor %3 into")
                                    .arg(what, cell.layerId, cell.terminalId);
                continue;
            }
            if (anchorChange.changed()) rep.changesByView[cell.view].append(anchorChange);
            declareTerminal(fzpDoc, row.connectorId, cell.view, cell.terminalId);
            ++rep.anchorsCreated;
            viewDocs[cell.view] = doc;
        }
    }
    return rep;
}

} // namespace PELink

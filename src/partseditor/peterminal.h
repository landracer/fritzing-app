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

#ifndef PETERMINAL_H
#define PETERMINAL_H

#include <QDomDocument>
#include <QString>
#include <QPointF>

// Pure-DOM authoring of a connector's terminal point (roadmap B, docs/design/pe-feature-gap-audit.md). A part
// is netlist-correct when the FZP declares, per view, a <p svgId="connectorNpin" terminalId="connectorNterminal"
// layer="..."/> and the view svg carries the matching geometry: a visible pad/graphic with id "connectorNpin"
// and a tiny locator <rect id="connectorNterminal">. The FZP <connector>/<p> side is already handled live by
// PEMainWindow (connectorCountChanged) and tested via PEFzpUtil; this unit covers the SVG terminal-rect side --
// the writer a draggable terminal handle (roadmap C) drives. Everything here is a side-effect-free QDom
// transform so it golden-tests in test_pesvgeditor, which links only pure units.
namespace PETerminal {

// Upsert a <rect id=terminalId> into the layer group whose id == layerId, positioned at center (a tiny locator
// box, exactly as the old PartsEditorView wrote: 0.002 user units square). Appended inside the layer group so
// the self-paint planner sees it and PEViewLayerMap/availableLayers resolve it; returns false (writing nothing)
// when no such layer group exists -- the caller must not silently misfile a terminal onto the svg root.
bool setTerminalRect(QDomDocument & doc, const QString & layerId,
                     const QString & terminalId, QPointF center);

// A terminal's current centre as stored in @p svgDoc (the centre of its locator rect), or false when there is
// no such rect. Used to seed a drag's starting position and to read back what a write produced.
bool terminalCenter(const QDomDocument & svgDoc, const QString & terminalId, QPointF * out);

// The canonical terminal svg-id for a connector id, matching the shipped convention (connectorNterminal).
QString terminalIdForConnector(const QString & connectorId);

}

#endif // PETERMINAL_H

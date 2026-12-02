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

#include "peterminal.h"

#include <QDomElement>
#include <QRectF>

namespace {

// A tiny locator box, in svg user units -- the same size the old PartsEditorView::addNewTerminalPoints used,
// so a terminal written now matches what the main app was authored against. It is not meant to be seen, only
// to give the connector a 2-D anchor in the view's coordinate space.
const double kTerminalHalf = 0.001;

// Depth-first search for the first element whose id == id. The svg tree is small and this runs once per edit,
// so a recursive walk beats threading the layer map through. The layer group is located by id, exactly as
// PartsEditorView::addRectToSvgAux did, because PEViewLayerMap keys off the same group id.
QDomElement findById(const QDomElement & parent, const QString & id)
{
	for (QDomElement e = parent.firstChildElement(); !e.isNull(); e = e.nextSiblingElement()) {
		if (e.attribute("id") == id) return e;
		if (e.hasChildNodes()) {
			const QDomElement found = findById(e, id);
			if (!found.isNull()) return found;
		}
	}
	return QDomElement();
}

}

namespace PETerminal {

QString terminalIdForConnector(const QString & connectorId)
{
	return connectorId + QStringLiteral("terminal");
}

bool terminalCenter(const QDomDocument & svgDoc, const QString & terminalId, QPointF * out)
{
	const QDomElement rect = findById(svgDoc.documentElement(), terminalId);
	if (rect.isNull() || rect.tagName().compare(QLatin1String("rect"), Qt::CaseInsensitive) != 0)
		return false;
	if (out) {
		const double x = rect.attribute("x").toDouble();
		const double y = rect.attribute("y").toDouble();
		const double w = rect.attribute("width").toDouble();
		const double h = rect.attribute("height").toDouble();
		*out = QPointF(x + w / 2.0, y + h / 2.0);
	}
	return true;
}

bool setTerminalRect(QDomDocument & doc, const QString & layerId,
                     const QString & terminalId, QPointF center)
{
	if (doc.isNull() || terminalId.isEmpty()) return false;

	QDomElement layer = layerId.isEmpty()
	                    ? doc.documentElement()
	                    : findById(doc.documentElement(), layerId);
	if (layer.isNull()) return false;      // refuse to misfile onto the root when a named layer was asked for

	QRectF box(center.x() - kTerminalHalf, center.y() - kTerminalHalf,
	           kTerminalHalf * 2, kTerminalHalf * 2);

	// Reuse an existing terminal rect (a reposition) rather than stacking duplicates -- a connector has
	// exactly one terminal per view, so re-writing it must not accumulate rects.
	QDomElement rect = findById(doc.documentElement(), terminalId);
	if (!rect.isNull() && rect.tagName().compare(QLatin1String("rect"), Qt::CaseInsensitive) == 0) {
		// If it lives in a different layer group now, re-parent it so the id stays unique and the geometry
		// lands on the layer that declares the terminal.
		if (rect.parentNode().toElement() != layer) layer.appendChild(rect);
	} else {
		if (!rect.isNull()) rect.parentNode().removeChild(rect);   // stale non-rect with the id: replace it
		rect = doc.createElement("rect");
		rect.setAttribute("id", terminalId);
		rect.setAttribute("fill", QStringLiteral("none"));
		layer.appendChild(rect);
	}
	rect.setAttribute("x", box.x());
	rect.setAttribute("y", box.y());
	rect.setAttribute("width", box.width());
	rect.setAttribute("height", box.height());
	return true;
}

}

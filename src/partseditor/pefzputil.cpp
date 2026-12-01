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

#include "pefzputil.h"

#include <QDomElement>
#include <QDate>

#include "../utils/textutils.h"

namespace PEFzpUtil {

QString referenceFileKey() { return QStringLiteral("referenceFile"); }

void setProperty(QDomDocument & doc, QDomElement & properties, const QString & key, const QString & value)
{
	QDomElement prop = properties.firstChildElement("property");
	while (!prop.isNull()) {
		if (prop.attribute("name").compare(key, Qt::CaseInsensitive) == 0) {
			TextUtils::replaceChildText(prop, value);
			return;
		}
		prop = prop.nextSiblingElement("property");
	}
	QDomElement newProp = doc.createElement("property");
	properties.appendChild(newProp);
	newProp.setAttribute("name", key);
	TextUtils::replaceChildText(newProp, value);
}

QDomDocument buildNewPartFzp(const QDomDocument & templateDoc, const QString & guid,
                             const QString & title, const QString & author)
{
	// QDomDocument copies SHARE one node tree (Qt QDom is not copy-on-write), so mutating a plain copy would
	// rewrite the caller's template -- a new part must never mutate the part it was started from. Round-trip
	// through bytes to get an independent tree to edit.
	QDomDocument doc;
	if (!doc.setContent(templateDoc.toString())) return QDomDocument();
	QDomElement root = doc.documentElement();
	if (root.isNull()) return doc;

	const QString moduleId = QStringLiteral("newPart_") + guid;
	// The canonical moduleId is the ATTRIBUTE on <module> (all shipped parts and palettemodel.cpp read it
	// from there). Renew it here so the new part is a distinct id. Note: PEMainWindow::saveAs() still reads a
	// *child* <moduleID> element for the svg filename (a pre-existing gap -- child vs attribute); newPart()
	// routes the first Save through Save-As where the user names the destination, so that path is not hit by
	// the new-part flow. Aligning saveAs() to the attribute is a separate follow-up, flagged here not hidden.
	root.setAttribute(QStringLiteral("moduleId"), moduleId);
	QDomElement mid = root.firstChildElement("moduleID");
	if (!mid.isNull()) TextUtils::replaceChildText(mid, moduleId);

	QDomElement titleEl = root.firstChildElement("title");
	if (titleEl.isNull()) {
		titleEl = doc.createElement("title");
		root.insertBefore(titleEl, root.firstChild().isNull() ? QDomNode() : root.firstChild());
	}
	TextUtils::replaceChildText(titleEl, title.isEmpty() ? QStringLiteral("Untitled part") : title);

	root.setAttribute(referenceFileKey(), moduleId + ".fzp");

	QDomElement date = root.firstChildElement("date");
	if (date.isNull()) { date = doc.createElement("date"); root.appendChild(date); }
	TextUtils::replaceChildText(date, QDate::currentDate().toString(Qt::ISODate));

	QDomElement authorEl = root.firstChildElement("author");
	if (authorEl.isNull()) { authorEl = doc.createElement("author"); root.appendChild(authorEl); }
	TextUtils::replaceChildText(authorEl, author);

	// Family/variant are per-part labels that must be unique to the new part, not the template's.
	QDomElement properties = root.firstChildElement("properties");
	if (properties.isNull()) { properties = doc.createElement("properties"); root.appendChild(properties); }
	setProperty(doc, properties, QStringLiteral("family"), guid);
	setProperty(doc, properties, QStringLiteral("variant"), QStringLiteral("variant 1"));

	return doc;
}

}

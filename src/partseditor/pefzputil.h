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

#ifndef PEFZPUTIL_H
#define PEFZPUTIL_H

#include <QDomDocument>
#include <QString>

// Pure FZP DOM transforms for part authoring, kept window-free so they golden-test in the headless
// test_pesvgeditor suite (which deliberately does NOT link the MainWindow spine that PEMainWindow drags in).
namespace PEFzpUtil {

// The referenceFile attribute key (must match the "referenceFile" string PEMainWindow reads for provenance).
QString referenceFileKey();

// Upsert a <property name="key">value</property> child of @p properties in @p doc (creates it if absent).
void setProperty(QDomDocument & doc, QDomElement & properties, const QString & key, const QString & value);

// Build the fzp a brand-new part starts from, given a template fzp already parsed into @p templateDoc.
// KEEPS the template's <connectors> and every view's <layers image> + <layerId> list so each view tab has a
// real layer group to author into and every tab renders instead of coming up blank. RENEWS the identity so the
// result is a distinct part rather than an in-place copy: a fresh <moduleID> ("newPart_<guid>"), title,
// referenceFile, date, author, and a de-duplicated family/variant. It does NOT mint netlist-correct terminals
// (that needs the B/C terminal-authoring handle); a new part carries the template's pins until then.
QDomDocument buildNewPartFzp(const QDomDocument & templateDoc, const QString & guid,
                             const QString & title, const QString & author);

}

#endif // PEFZPUTIL_H

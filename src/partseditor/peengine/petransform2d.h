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

#ifndef PEENGINE_PETRANSFORM2D_H
#define PEENGINE_PETRANSFORM2D_H

#include <QPointF>
#include <QTransform>
#include <QString>

// peengine value layer -- S0 scaffold. The local transform of a node and the parser
// for an SVG `transform` attribute. This is the value that PERenderState composes
// (parent.currentTransform() * local) at paint time; it is NEVER baked into the
// geometry (rewrite doc 2.3, 5.2 -- "a transform is composed by the walk, never
// flattened"). We reuse QTransform as the concrete matrix so composition and
// point mapping come from Qt, and parse the full command list (matrix/translate/
// scale/rotate/skewX/skewY) exactly as authored.
namespace PEEngine {

// Parse an SVG `transform` attribute into a matrix. Composes each command in order
// (left-to-right post-multiplication, i.e. the SVG matrix pre-concatenation).
// Returns false if the text has no recognized command (the caller leaves the node's
// local transform as identity rather than silently mis-transforming).
bool parseTransform(const QString & text, QTransform * out);

// Serialize a matrix back to the canonical SVG `matrix(a,b,c,d,e,f)` form so a typed
// transform write (e.g. a <path> move composing a translate) lands on the raw DOM
// element in a form parseTransform reads back exactly. An identity matrix returns an
// empty string (the caller drops the attribute rather than writing `matrix(1,0,0,1,0,0)`).
QString transformToString(const QTransform & t);

} // namespace PEEngine


#endif // PEENGINE_PETRANSFORM2D_H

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

#ifndef PEENGINE_PEGEOM_H
#define PEENGINE_PEGEOM_H

#include "penode.h"

#include <QPainterPath>
#include <QPointF>
#include <QList>
#include <QVariant>
#include <QVector>

// ============================================================================
// S3: the per-kind geometry decode (rewrite doc 2.2 / S3). A geometry node's raw
// geometry attrs (x/y/width/height/rx/ry/cx/cy/r/x1../points/d) are decoded ONCE
// into a QPainterPath in the ELEMENT'S OWN LOCAL COORDS (the element transform is
// NOT baked -- rewrite 5.2; it is composed later by PERenderState). The <path>
// command table (implicit-repeat M/L/H/V/C/S/Q/T + A/a arcs, full-ellipse +
// near-full-arc guards) mirrors the corrected legacy decoder byte-for-byte, so a
// path decodes to the SAME geometry the app renders. This is a fresh engine
// decoder operating on the typed PEGeometryElement, not on QDomElement.
// ============================================================================
namespace PEEngine {

// Decode a geometry element's local geometry into `out`. Returns false if the tag
// is unknown or its required geometry attrs are missing/malformed.
bool localPath(const PEGeometryElement & el, QPainterPath & out);

// A <text> has no QPainterPath; its local box is its font-metric rect at (x,y)
// honouring text-anchor (rewrite: text is selectable/movable, so it needs a box).
// Returns a bounding rect in the element's own local coords (empty if no x/size).
QRectF textBounds(const PETextElement & el);

// The em a <text> is authored at, in the ELEMENT'S OWN user units (SVG semantics: one user unit is one
// pixel in that local coordinate system). The live raw attribute wins (so an edit repaints), falling back
// to the cascade-resolved value (so a size declared on an enclosing <g> applies), then to 12.
qreal textUserFontSize(const PETextElement & el);

// The font family: the first entry of the CSS font-family list, unquoted. Part svgs author
// font-family="'Droid Sans'" -- the quotes are CSS syntax, not part of the name, and feeding them to
// QFont::setFamily() defeats the match. Raw attribute wins, then the cascade.
QString textFontFamily(const PETextElement & el);

// The SVG 1.1 elliptical-arc -> cubic subdivision (shared by the path 'A'/'a'
// command). Exposed for the golden that pins an arc decodes to a disc, not pac-man.
void arcToCubics(QPainterPath * path, QPointF start, QPointF end,
                 double rx, double ry, double xAxisRotDeg, bool largeArc, bool sweepFlag);

// Fold one path command + its (implicit-repeat) args into `path`, advancing the running
// pen state (`cursor`, `subpathStart`, `lastControl`, `lastCurve`). The engine decodes a
// raw 'd' by walking the parser symbol stack directly (no QObject signal/slot), calling
// this once per command -- byte-consistent with SVGPathRunner::runPath's fold.
void foldCommand(QPainterPath * path, QChar command, bool relative, const QList<double> & args,
                 QPointF & cursor, QPointF & subpathStart, QPointF & lastControl, QChar & lastCurve);

// Decode a raw 'd' into an absolute QPainterPath by lexing/parsing with the app's own
// grammar and folding each command with foldCommand (same geometry the app renders).
bool decodePathD(const QString & d, QPainterPath & out);

} // namespace PEEngine

#endif // PEENGINE_PEGEOM_H


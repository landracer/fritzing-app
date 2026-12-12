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

#ifndef PEENGINE_PEEDIT_H
#define PEENGINE_PEEDIT_H

#include "penode.h"

#include <QPointF>
#include <QRectF>
#include <QString>
#include <QVector>

// ============================================================================
// S5: the EDITING PRIMITIVES (rewrite doc 2.5 / 3.2 / S5). These are the same
// *behaviors* the old PEPrimitiveGeom had, but they operate on the typed nodes
// the engine owns (the very handles PEScene::hitTest hands back) and NEVER bake a
// transform into coordinates -- a move of a <path> composes a translate onto the
// node's own local transform (lossless, encoding-agnostic), and every other kind
// rewrites its OWN geometry attrs, which the S3 localPath() re-reads. A commit is
// one call on one live node handle; undo (S6) reverses it by replaying the inverse
// on the SAME handle.
//
// The contract (rewrite 2.5): a move/resize is verified by the DECODED geometry
// (localPath()/localBounds()), not the raw attribute string, so a relative/arc path
// whose implicit-lineto folding the old d-editor got wrong is no longer at risk --
// we never re-encode a path's geometry by hand, we either translate the transform
// (move) or re-encode the DECODED QPainterPath absolute (node edit).
// ============================================================================
namespace PEEngine {

namespace PEEdit {

// The editable kind of a node (mirrors the old PEPrimGeom::Kind mapping).
enum class Kind { Unknown, Group, Rect, Circle, Ellipse, Line, Polyline, Polygon, Path, Text };
Kind kindOf(const PENode * node);
QString kindName(Kind k);

// Translate a node by `delta` in its OWN local user units. rect/ellipse/text -> x/y;
// line -> x1/y1/x2/y2; circle -> cx/cy; polyline/polygon -> every point pair;
// **path -> compose translate(delta) onto the node's own transform (never touches
// `d`)**. Returns false for a group/unknown/undecodable node (no fake edit).
bool moveBy(PEGraphicsElement * node, QPointF delta);

// Fit a node's geometry to the box `to`, per kind (rect -> x/y/w/h; line -> endpoints;
// ellipse -> cx/cy/rx/ry from box; polyline/polygon -> scale the point list from `from`
// to `to`; circle -> uniform r from the larger axis, stays round). `from` is the node's
// current localBounds (what the point-list kinds scale from). text/path/group are NOT
// box-resizable -> return false.
bool resizeTo(PEGeometryElement * node, const QRectF & from, const QRectF & to);

// True when `node`'s kind supports a per-axis box resize (rect/ellipse/line/polyline/
// polygon). A <circle> stays move-only-uniform (single r); a <path> is node-edited; a
// <text> is re-typed. Drives whether the editor draws resize grips.
bool isResizable(const PENode * node);

// ---- path node editing -----------------------------------------------------
// The end-anchor of every decoded segment of a <path>, in the node's OWN local coords
// (the ancestor transform is NOT applied -- the caller composes it, exactly as paint
// does). Empty for a non-path / undecodable 'd'.
QVector<QPointF> pathAnchors(const PEGeometryElement * el);

// Replace the anchor of segment `index` with `anchor` (local coords) and write the
// re-encoded 'd' back, re-encoded ABSOLUTE from the DECODED path (M/L/C/Z) -- the
// rewrite rule that bypasses every implicit-fold/relative-desync bug. False for a
// non-path, out-of-range index, or undecodable 'd'.
bool editPathAnchor(PEGeometryElement * el, int index, QPointF anchor);

// ---- style / text property edits ------------------------------------------
// These read/write the node's OWN raw attrs (the loader already folded the cascade
// into them at load), and return false when there is nothing to write.
bool setStrokeWidth(PEGraphicsElement * node, double width);
double strokeWidth(const PEGraphicsElement * node);

bool setTextContent(PETextElement * node, const QString & text);   // writes #text#
QString textContent(const PETextElement * node);
bool setFontSize(PETextElement * node, double size);
bool setFontFamily(PETextElement * node, const QString & family);
bool setTextColor(PETextElement * node, const QColor & color);      // writes fill=

// ---- layer move ------------------------------------------------------------
// Reparent `node` into the layer-group container whose id == `layerId` (the old
// moveSelectedToLayer). Returns true if a group with that id was found and the node
// was moved there; false (and NO mutation) if the layer group does not exist (never
// mis-file on the <svg> root).
bool moveToLayer(PEGraphicsElement * node, const QString & layerId);

} // namespace PEEdit

} // namespace PEEngine

#endif // PEENGINE_PEEDIT_H

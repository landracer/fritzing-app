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

#ifndef PEITEMPLAN_H
#define PEITEMPLAN_H

#include <QDomElement>
#include <QString>
#include <QStringList>
#include <QVector>

// The pure itemization decision that drives PESvgEditor::rebuildScene, kept free of the
// QGraphicsView/QSvgRenderer widget stack so it is headless-golden-testable (Qt Core/Xml only).
namespace PEItemPlan {

// Prefix marking a Planned::id as synthetic rather than a real element id in the document. A synthetic
// unit is a container that was itemized so that art with no id of its own still gets painted (see plan()
// rule 2). Ids are unique by construction, so this prefix cannot collide with a genuine one, and
// anything that resolves a Planned::id back to an element for EDITING must skip synthetic ids -- they are
// deliberately not addressable, because moving one would move art the user never selected.
inline QString syntheticPrefix() { return QStringLiteral("\xC2\xA7synthetic\xC2\xA7"); }   // U+00A7 section signs
inline bool isSyntheticId(const QString & id) { return id.startsWith(syntheticPrefix()); }

// True when `e` is a standalone graphic primitive (rect/circle/ellipse/line/polyline/polygon/path/text) with
// computable geometry -- i.e. a complete object the user can select and edit REGARDLESS of whether the file
// gave it an `id`. An id-less <g> (opaque art) is NOT a leaf and stays whole+unselectable. This is the exact
// rule plan() uses to decide a unit is editable, exposed here so the editor's normalizeIds() pass can mint an
// id onto exactly the same set of elements, keeping the planner and the selection-identity source in lockstep.
bool isEditableLeaf(const QDomElement & e);

// One entry in the planned itemization: a direct handle to the element that becomes one scene unit, its
// id (a genuine element id, or a synthetic marker for id-less art -- see syntheticPrefix), and whether it
// is an editable leaf (carries data(0) -> selectable/movable) or art rendered whole (not selectable).
//
// `el` is the authoritative reference: rebuildScene paints exactly THIS element. It must NOT be re-resolved
// by id for synthetic units, because every id-less element of the same tag shares the SAME synthetic id
// (`§synthetic§line`), so findById would hand back the same first element for all of them and all but one
// would render blank -- which is exactly how the schematic zig-zag body (9 id-less <line>s) lost 8 of its
// 9 lines while the two id'd pin lines drew fine. A QDomElement is a lightweight implicit-shared handle into
// m_doc's live tree; m_doc is held as a member, so the handle stays valid for the life of the plan.
struct Planned {
	QDomElement el;
	QString id;
	bool editable;
};

// Walk `root` once and return one Planned per disjoint subtree:
//   1. editable leaf (id'd primitive with bounds) -> {id, true}   (selectable/movable leaf)
//   2. anything else that carries drawable art      -> {id, false} (rendered whole, uneditable); if that
//      container has no id of its own it is given a synthetic one so the art is still painted
//   3. group with editable descendants and no id-less art -> recurse (its editable children become
//      rule-1 entries, so an editable pad inside a copper group stays individually selectable)
// Because a container is either rendered whole OR descended into (never both), each element is covered
// exactly once -- the sole-renderer no-duplication guarantee.
//
// Rule 2 exists because an editable leaf's identity is its id, and a great deal of real library art has
// no id at all. Itemizing only id'd leaves silently discarded it: on the reference resistor's schematic
// view 9 of its 13 primitives (the whole zig-zag body, drawn as id-less <line>s) were dropped, leaving
// just the two zero-sized terminal rects -- which is why that tab rendered empty while breadboard, whose
// art happens to be id'd, looked fine. Art is never optional: it must render. The cost, taken on purpose,
// is that id-less art is not individually selectable, because there is nothing to select it by.
//
// `visibleLayers`, when non-empty, restricts which top-level layer groups are considered (the
// fzp-declared layers for a view).
QVector<Planned> plan(const QDomElement & root, const QStringList & visibleLayers);

} // namespace PEItemPlan

#endif // PEITEMPLAN_H

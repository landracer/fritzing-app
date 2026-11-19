// PEItemPlan -- the pure itemization decision behind PESvgEditor::rebuildScene (docs/design/
// pe-sole-renderer.md). No QGraphicsScene/QSvgRenderer: it operates purely on the QDomDocument tree,
// so the hybrid render model is golden-tested headlessly in tests/auto/test_pesvgeditor.
// SPDX-License-Identifier: GPL-3.0-or-later   Copyright (c) 2026 Fritzing

#include "peitemplan.h"
#include <QSet>
#include "peprimitivegeom.h"

#include <functional>

namespace PEItemPlan {

// A graphic element is *editable* when it has an id AND its kind is a modelled primitive with
// computable bounds (rect/circle/ellipse/line/polyline/polygon). `<path>`/`<text>` are not
// yet editable (no localBounds / deferred path decode), and a `<g>` is a container, not a leaf.
static bool isEditableGraphic(const QDomElement & e)
{
	const PEPrimGeom::Kind k = PEPrimGeom::kindFor(e);
	const bool graphic = k != PEPrimGeom::Kind::Group && k != PEPrimGeom::Kind::Unknown;
	if (e.attribute(QStringLiteral("id")).isEmpty() || !graphic) return false;
	// A <path> is editable iff its anchors decode (node-editing works on them); localBounds is deferred for
	// paths, so use pathAnchors instead. Every other primitive is editable iff it has a non-empty box.
	if (k == PEPrimGeom::Kind::Path) return !PEPrimGeom::pathAnchors(e).isEmpty();

	// "Has a computable box" means the box is non-degenerate in at least ONE axis -- NOT QRectF::isValid().
	// QRectF::isValid() requires width>0 AND height>0, but a horizontal line (a resistor/pad edge, a
	// schematic wire) is legitimately height==0 and a vertical one width==0, so isValid() is FALSE for them.
	// Using it silently dropped every axis-aligned line/edge from the editable set, which is the real cause
	// of "I can't click/select the pads" on PCB and schematic parts: their pins/pads are straight lines.
	// A single point (both extents zero, e.g. the two-terminal connector markers) stays non-selectable, as
	// before, because there is nothing there to click.
	const QRectF b = PEPrimGeom::localBounds(e);
	return b.width() > 0.0 || b.height() > 0.0;
}

// True when any descendant of `e` is an editable graphic (rule for "descend so the pad becomes its
// own item") -- i.e. whether `e`'s subtree should be decomposed to per-leaf items instead of painted
// whole. Breadboard's opaque art has no id'd primitive -> false -> whole-group item; pcb's copper group
// holds connector0pad -> true -> descend to the pad.
static bool subtreeHasEditableGraphic(const QDomElement & e)
{
	for (QDomElement c = e.firstChildElement(); !c.isNull(); c = c.nextSiblingElement()) {
		if (isEditableGraphic(c)) return true;
		if (subtreeHasEditableGraphic(c)) return true;
	}
	return false;
}

// True when `e`'s subtree contains at least one element worth painting -- itself a primitive/<text>, or a
// descendant that is. Used only to avoid emitting an empty whole-group unit (a group that holds nothing
// but groups with no leaves adds no ink and no selectable item, so painting it whole is pointless).
static bool subtreeHasPaintableLeaf(const QDomElement & e)
{
	for (QDomElement c = e.firstChildElement(); !c.isNull(); c = c.nextSiblingElement()) {
		const PEPrimGeom::Kind k = PEPrimGeom::kindFor(c);
		if (k != PEPrimGeom::Kind::Group && k != PEPrimGeom::Kind::Unknown) return true;   // a real leaf
		if (subtreeHasPaintableLeaf(c)) return true;
	}
	return false;
}

// Does this element carry art that needs painting -- itself, or anything below it?
static bool hasArt(const QDomElement & e)
{
	if (PEPrimGeom::kindFor(e) != PEPrimGeom::Kind::Unknown) return true;   // a primitive, <text> or <g>
	return false;
}

// The id a planned unit is reported under. A real id when the container has one; a synthetic marker
// otherwise, so that id-less art still forms an item and gets painted. See syntheticPrefix().
static QString unitIdFor(const QDomElement & e)
{
	const QString id = e.attribute(QStringLiteral("id"));
	if (!id.isEmpty()) return id;
	return syntheticPrefix() + e.tagName().toLower();
}

QVector<Planned> plan(const QDomElement & root, const QStringList & visibleLayers)
{
	QVector<Planned> out;

	// The layer filter should drop only a top-level group that is a DECLARED sibling layer -- i.e. one whose
	// id is a known canonical layer but is not among the layers this view declares (so a silkscreen group is
	// hidden on a copper-only view). It must NEVER drop art that simply isn't a recognised layer group.
	//
	// The old rule hid every top-level child whose id was not in visibleLayers, which blanked whole views:
	// the fzp declares <layer layerId="icon"/> for the icon view, but a great many real icon svgs have no
	// <g id="icon"> at all -- their art sits directly under <svg> or under a tool-generated group (Inkscape's
	// g20/g22, "Layer_1", etc.). The filter then discarded all of it and the Icon tab rendered empty, while
	// breadboard/pcb/schematic happened to name their group after the declared layer and looked fine. A part
	// with real artwork should never render empty just because its group id does not match the layer id.
	static const QSet<QString> kKnownLayers = {
		QStringLiteral("module"), QStringLiteral("breadboard"), QStringLiteral("schematic"),
		QStringLiteral("icon"), QStringLiteral("pcb"), QStringLiteral("silkscreen"),
		QStringLiteral("silkscreen0"), QStringLiteral("copper0"), QStringLiteral("copper1"),
		QStringLiteral("copper2"), QStringLiteral("copper3"), QStringLiteral("copper4"),
		QStringLiteral("copper5"), QStringLiteral("copper6"), QStringLiteral("copper7"),
		QStringLiteral("holes"), QStringLiteral("keepout"), QStringLiteral("soldermask"),
		QStringLiteral("soldermask0"), QStringLiteral("solderpaste"), QStringLiteral("background")
	};
	const auto isDeclaredSiblingLayer = [&](const QString & id) {
		return !visibleLayers.isEmpty() && !id.isEmpty()
		       && kKnownLayers.contains(id) && !visibleLayers.contains(id);
	};

	// One step of the descent, applied at every nested level (the top level below calls it per root child):
	// for each child c,
	//   - an editable leaf primitive -> emit it (rule 1, selectable/movable);
	//   - a group WITH an editable descendant -> descend into it (rule 3), so each pad/pin inside becomes
	//     its own selectable item. Any id-less art in that subtree is NOT lost: the self-paint renderer
	//     resolves fill/stroke through the ancestor chain (styleOf), so an id-less line still paints with
	//     its group's colour even though it is not individually selectable.
	//   - anything else carrying art -> emit it whole (rule 2, uneditable), under its own id or a synthetic
	//     one when it has none (opaque art like a breadboard body or a schematic zig-zag).
	std::function<void(const QDomElement &)> walk = [&](const QDomElement & e) {
		for (QDomElement c = e.firstChildElement(); !c.isNull(); c = c.nextSiblingElement()) {
			if (isEditableGraphic(c)) { out.append({ c.attribute(QStringLiteral("id")), true }); continue; }
			if (!hasArt(c)) continue;                       // comments, <defs>, metadata: nothing to paint
			const bool group = PEPrimGeom::kindFor(c) == PEPrimGeom::Kind::Group;
			if (group && subtreeHasEditableGraphic(c)) { walk(c); continue; }
			if (group && !subtreeHasPaintableLeaf(c)) continue;   // empty group: no ink, no item
			out.append({ unitIdFor(c), false });
		}
	};

	// Top level: for each direct child of <svg>, apply the layer filter (see isDeclaredSiblingLayer), then
	// either emit an opaque whole-group unit, a top-level editable leaf, or descend. `walk(root)` handles
	// the descend/leaf/whole-group decision identically at every level; the only thing special about the top
	// level is the layer filter, which applies to a top-level group's id.
	for (QDomElement e = root.firstChildElement(); !e.isNull(); e = e.nextSiblingElement()) {
		const QString id = e.attribute(QStringLiteral("id"));
		if (isDeclaredSiblingLayer(id)) continue;   // a declared sibling layer the view does not show
		if (!hasArt(e)) continue;
		if (isEditableGraphic(e)) { out.append({ id, true }); continue; }
		const bool group = PEPrimGeom::kindFor(e) == PEPrimGeom::Kind::Group;
		if (group && subtreeHasEditableGraphic(e)) { walk(e); continue; }
		if (group && !subtreeHasPaintableLeaf(e)) continue;
		out.append({ unitIdFor(e), false });
	}
	return out;
}

} // namespace PEItemPlan

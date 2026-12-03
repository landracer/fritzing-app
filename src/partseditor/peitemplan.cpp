// PEItemPlan -- the pure itemization decision behind PESvgEditor::rebuildScene (docs/design/
// pe-sole-renderer.md). No QGraphicsScene/QSvgRenderer: it operates purely on the QDomDocument tree,
// so the hybrid render model is golden-tested headlessly in tests/auto/test_pesvgeditor.
// SPDX-License-Identifier: GPL-3.0-or-later   Copyright (c) 2026 Fritzing

#include "peitemplan.h"
#include <QSet>
#include "peprimitivegeom.h"

#include <functional>

namespace PEItemPlan {

// A graphic element is *editable* when its kind is a modelled primitive with computable bounds. Since F,
// <path> and <text> are first-class: a path's bounds decode (the flattened shape) and it is additionally
// node-editable via its anchors; a text has a font-metric box and is movable. A <g> is a container, not a leaf.
//
// It NO LONGER requires an `id` attribute. A standalone leaf primitive is a complete object the user should
// be able to click, drag and resize regardless of whether the shipped file bothered to give it an id -- the
// id was never part of "can this be edited", only of "can I resolve the selection back to it". That identity
// is now supplied upstream: PESvgEditor::normalizeIds mints a unique id onto every editable id-less leaf at
// load (it reuses THIS predicate), so by the time plan() runs a leaf either already has an id or will get
// one. The synthetic fallback below still covers the pure headless planner (unit tests / a raw-svg open with
// no part context), where no normalization pass has run -- there a leaf gets a stable synthetic id so it is at
// least itemized and painted; after normalizeIds the editor resolves it by the real id that pass assigned.
bool isEditableLeaf(const QDomElement & e)
{
	const PEPrimGeom::Kind k = PEPrimGeom::kindFor(e);
	const bool graphic = k != PEPrimGeom::Kind::Group && k != PEPrimGeom::Kind::Unknown;
	if (!graphic) return false;
	// A <path> is editable iff its anchors decode (node-editing works on them). localBounds now also decodes
	// for a path, but the anchors are the tighter, honest edit affordance, so gate on those. Text and every
	// other primitive is editable iff it has a non-empty box.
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

static bool isEditableGraphic(const QDomElement & e) { return isEditableLeaf(e); }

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

// True when `e`'s subtree holds any descendant that is NOT an editable graphic -- an id-less leaf, an opaque
// sub-group, or a raster. Used with subtreeHasEditableGraphic so a MIXED group (some editable, some id-less art)
// is painted WHOLE rather than descended (descending double-paints the opaque art -- the PCB artifact).
static bool subtreeHasNonEditableGraphic(const QDomElement & e)
{
	for (QDomElement c = e.firstChildElement(); !c.isNull(); c = c.nextSiblingElement()) {
		if (!isEditableGraphic(c)) return true;
		if (subtreeHasNonEditableGraphic(c)) return true;
	}
	return false;
}

// True when `e`'s subtree contains at least one element worth painting -- itself a primitive/<text>/<image>,
// or a descendant that is. Used only to avoid emitting an empty whole-group unit (a group that holds nothing
// but groups with no leaves adds no ink and no selectable item, so painting it whole is pointless). A raster
// <image> is art (it paints) even though it is not a modelled editable primitive.
static bool subtreeHasPaintableLeaf(const QDomElement & e)
{
	for (QDomElement c = e.firstChildElement(); !c.isNull(); c = c.nextSiblingElement()) {
		const PEPrimGeom::Kind k = PEPrimGeom::kindFor(c);
		if (k != PEPrimGeom::Kind::Group && k != PEPrimGeom::Kind::Unknown) return true;   // a real leaf
		if (c.tagName().compare(QLatin1String("image"), Qt::CaseInsensitive) == 0) return true;   // a raster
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

// The canonical Fritzing layer-group ids. A <g> carrying one of these as its id IS a layer group; anything
// else is generic nested markup. Used both to drop a declared sibling layer a view does not show, and (in
// the descent) to stop the walk so each layer's own primitives become units addressable by their real layer.
// Hoisted to file scope because BOTH the top-level filter and the recursive walk need it, and descendGroup().
static const QSet<QString> kKnownLayers = {
	QStringLiteral("module"), QStringLiteral("breadboard"), QStringLiteral("schematic"),
	QStringLiteral("icon"), QStringLiteral("pcb"), QStringLiteral("silkscreen"),
	QStringLiteral("silkscreen0"), QStringLiteral("copper0"), QStringLiteral("copper1"),
	QStringLiteral("copper2"), QStringLiteral("copper3"), QStringLiteral("copper4"),
	QStringLiteral("copper5"), QStringLiteral("copper6"), QStringLiteral("copper7"),
	QStringLiteral("holes"), QStringLiteral("keepout"), QStringLiteral("soldermask"),
	QStringLiteral("soldermask0"), QStringLiteral("solderpaste"), QStringLiteral("background")
};

static bool isLayerGroup(const QDomElement & e)
{
	return PEPrimGeom::kindFor(e) == PEPrimGeom::Kind::Group &&
	       kKnownLayers.contains(e.attribute(QStringLiteral("id")));
}

// The rule both loops share. A group is DESCENDED (each editable descendant becomes its own selectable unit)
// only when it is a canonical layer, or when it holds an editable graphic AND no non-editable art (leaf or
// sub-group). A canonical layer is always descended (per-leaf addressability + recolour); a mixed id'd group
// is painted WHOLE because descending would make the opaque art paint twice (the PCB "artifact"), so the user
// edits it as one object; a group with no editable leaf at all (an opaque breadboard body) is painted WHOLE.
static bool descendGroup(const QDomElement & e)
{
	if (isLayerGroup(e)) return true;   // a copper/silkscreen layer is always per-leaf (addressability + recolour)
	return subtreeHasEditableGraphic(e) && !subtreeHasNonEditableGraphic(e);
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
	const auto isDeclaredSiblingLayer = [&](const QString & id) {
		return !visibleLayers.isEmpty() && !id.isEmpty()
		       && kKnownLayers.contains(id) && !visibleLayers.contains(id);
	};

	// Is c a recognised Fritzing layer group? See the file-scope isLayerGroup() (the rule is shared with
	// descendGroup()). A layer group is a hard boundary: its own art is emitted relative to it (so its id can
	// be resolved back to the layer), and any layer group nested INSIDE it (copper1 inside copper0) is
	// descended into as its own boundary rather than swallowed by the parent. This is what keeps the PCB copper
	// pair -- and every per-layer recolour -- consistent instead of the whole outer layer painting as one blob.

	// Decide the units for one container `e`, iterating its direct children. Shared by the top level and the
	// recursive descent so the rule is identical at every depth. For each child c:
	//   - editable leaf primitive with an id -> emit it (rule 1, selectable/movable);
	//   - a group that is a LAYER GROUP or that has an editable descendant -> DESCEND (rule 3), so each
	//     pad/pin and each nested layer's own primitives become individually-addressable units. Id-less art
	//     inside still paints (styleOf resolves inherited colour), it is just not selectable;
	//   - anything else carrying art -> emit it WHOLE (rule 2, uneditable), under its own id or a synthetic
	//     one when it has none (opaque art like a breadboard body or a schematic zig-zag body run).
	// The layer-group descend is the crucial part: a <g id="copper0"> whose only art lives in a nested
	// <g id="copper1"> must NOT be painted whole -- that is what repainted the whole footprint as one copper0
	// box (the PCB artifact) and mis-coloured copper1's pads as copper0 (the wrong layer colours). Descending
	// resolves each pad to the innermost layer it actually lives in, exactly as the app recolours per declared
	// layer (ItemBase::setUpImage colors by layerAttributes.viewLayerID, not by walking to an outer ancestor).
	std::function<void(const QDomElement &)> walkOne = [&](const QDomElement & e) {
		for (QDomElement c = e.firstChildElement(); !c.isNull(); c = c.nextSiblingElement()) {
			if (isEditableGraphic(c)) {
				const QString cid = c.attribute(QStringLiteral("id"));
				out.append({ c, cid.isEmpty() ? syntheticPrefix() + c.tagName().toLower() : cid, true });
				continue;
			}
			if (!hasArt(c)) continue;                       // comments, <defs>, metadata: nothing to paint
			const bool group = PEPrimGeom::kindFor(c) == PEPrimGeom::Kind::Group;
			if (group && descendGroup(c)) { walkOne(c); continue; }
			if (group && !subtreeHasPaintableLeaf(c)) continue;   // empty group: no ink, no item
			out.append({ c, unitIdFor(c), false });
		}
	};

	// Top level: for each direct child of <svg>, apply the layer filter (see isDeclaredSiblingLayer), then
	// either emit an opaque whole-group unit, a top-level editable leaf, or descend via walkOne.
	for (QDomElement e = root.firstChildElement(); !e.isNull(); e = e.nextSiblingElement()) {
		const QString id = e.attribute(QStringLiteral("id"));
		if (isDeclaredSiblingLayer(id)) continue;   // a declared sibling layer the view does not show
		if (!hasArt(e)) continue;
		if (isEditableGraphic(e)) {
			out.append({ e, id.isEmpty() ? syntheticPrefix() + e.tagName().toLower() : id, true });
			continue;
		}
		const bool group = PEPrimGeom::kindFor(e) == PEPrimGeom::Kind::Group;
		if (group && descendGroup(e)) { walkOne(e); continue; }
		if (group && !subtreeHasPaintableLeaf(e)) continue;
		out.append({ e, unitIdFor(e), false });
	}
	return out;
}

} // namespace PEItemPlan

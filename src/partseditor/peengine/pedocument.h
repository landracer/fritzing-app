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

#ifndef PEENGINE_PEDOCUMENT_H
#define PEENGINE_PEDOCUMENT_H

#include "penode.h"

#include <QDomDocument>
#include <QString>

// ============================================================================
// The loader (rewrite doc S1): bytes/DOM -> typed tree. This is where the cascade
// is computed ONCE by walking ancestors, style= is parsed as a CSS declaration
// block, and normalizeIds mints a stable per-leaf id. The DOM is the source of
// truth; we never mutate it (rewrite 2.5 Save stays lossless).
//
// The walk is pre-order: a child's resolved state = resolve(parent's resolved
// state, child's presentation attrs), where the child's attrs are the union of its
// raw presentation attributes AND the declarations lifted out of its style=
// attribute (a style= declaration wins over the presentation attribute per CSS
// specificity). A geometry leaf that has no id is minted a unique one so it is a
// selectable unit (rewrite 5.3, 5.6); an id-less group is NOT minted one (it is
// not selectable, only inherited-through).
// ============================================================================
namespace PEEngine {

class PEDocument {
public:
    // Parse an SVG document from an already-parsed QDomDocument, producing the
    // typed tree with resolved cascade + transform and minted leaf ids.
    static std::unique_ptr<PEElement> load(const QDomDocument & doc);

    // A de-colliding per-leaf id generator: base -> base, base-01, base-02...
    // A content-derived synthetic id CANNOT be used for a run of identical
    // primitives (they collide); a counter over the tree order is stable across
    // select->move->rebuild->re-select->undo because the tree order is stable.
    class IdNormalizer {
    public:
        QString mint(const QString & base = QStringLiteral("pe"));
    private:
        QHash<QString, int> m_used;
    };
};

} // namespace PEEngine

#endif // PEENGINE_PEDOCUMENT_H

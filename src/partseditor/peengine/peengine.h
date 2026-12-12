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

#ifndef PEENGINE_PEENGINE_H
#define PEENGINE_PEENGINE_H

// Umbrella for the parts-editor ENGINE (docs/design/pe-engine-rewrite.md). S0 is the
// scaffold: the typed value layer the parser resolves SVG attributes into. S1 (the
// parser + typed DOM + cascade), S2 (render-state + paint-server/clip/mask/marker/use)
// and S3 (localPath per-kind geometry decode + full path command table) build on these.
// The old self-paint stack (peselfpaintitem/peitemplan/peprimitivegeom/petransform/pepath)
// is frozen and does NOT use any of this -- this is the replacement backbone.

#include "pepaint.h"
#include "pelength.h"
#include "petransform2d.h"
#include "pelayoutstate.h"
#include "penode.h"
#include "perenderstate.h"
#include "pedocument.h"
#include "pegeom.h"
#include "pescene.h"
#include "peedit.h"
#include "peundo.h"
#include "pemodel.h"

#endif // PEENGINE_PEENGINE_H

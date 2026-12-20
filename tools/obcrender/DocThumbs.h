// obcrender doc-thumbs (DocThumbs.cpp): the geometry plugin pictures of the user manual.
#pragma once

#include <QString>

namespace obc::doc {

// One PNG per category, plugins-geometry-<category>.png, in `outDir`; cells of `cell` px.
int geometryThumbs(const QString &outDir, int cell);

} // namespace obc::doc

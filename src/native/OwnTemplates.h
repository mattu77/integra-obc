// OBC's own scene templates, used when the engine-saved ones are not compiled
// in (OBC_ENGINE_DATA off): the fresh V4 / V3 scene, the parts scenes that new
// objects are copied from, and the image and material asset layouts, built in
// memory element by element.
//
// The builder writes only what the format specifications name
// (specs/format/scene-data.md S§n, element-stream.md ES§n, vdb-container.md
// V§n, asset-data.md AD§n, and the render / plugin specs they cite) or what
// OBC's own code reads and writes. Content the specifications call opaque is
// left out; a reader takes its defaults for an absent field.
#pragma once

#include "codec/AssetPackage.h"
#include "codec/ElementStream.h"

#include <QHash>
#include <QString>

namespace obc::native::own {

struct TemplateSet {
    codec::AssetItem v4, v3, image, material;
    QHash<QString, codec::AssetItem> parts;  // "parts_v4", "parts_v3", "parts_v3b", "parts_ext"
    QHash<QString, codec::Element> partsDocs; // their stream roots (one child: the document 0690)
};

TemplateSet buildTemplates();

} // namespace obc::native::own

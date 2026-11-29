// Wavefront OBJ / MTL export of a container's geometry (specs/protocol/obc-export.md OX§3):
// every mesh below a container — the containers of a merged or imported geometry, built-in and
// plugin geometry as the renderer tessellates it — as one `o` / `g` part, in the space of that
// container. Pure data: the command (CmdExport.cpp) puts the geometry asset on a container of
// a private scene and writes the files. An OBC extension.
#pragma once

#include "FbxExport.h"

#include "render/LiveScene.h"

#include <QByteArray>
#include <QList>
#include <QString>
#include <QStringList>

namespace obc::native::objexport {

struct Options {
    bool textures = true; // TEXTURES: `map_Kd` and the images
};

struct Result {
    QByteArray obj;
    QByteArray mtl;                    // empty: no part has a material
    QString mtlName;                   // its file name (the `mtllib` line)
    QList<fbxexport::SideFile> files;  // the images (PNG)
    int parts = 0;
    qsizetype vertices = 0, triangles = 0;
    QStringList notes;
};

// `baseName`: the main file's base name (the MTL is `<baseName>.mtl`, spaces as `_`).
Result build(render::LiveScene &live, const render::LiveNode &root, const QString &baseName, const Options &options);

} // namespace obc::native::objexport

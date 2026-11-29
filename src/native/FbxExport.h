// FBX scene export, the mapping (specs/protocol/obc-export.md, cited OX§n): what a scene —
// the renderer's plugin host with the scene's current state (render::LiveScene) — becomes as an
// FBX 7.4 document (codec/FbxFile.h node tree, written by codec/FbxWrite.h). Pure data: the
// command (CmdExport.cpp) resolves the scene and writes the files. An OBC extension; the
// mapping is the inverse of the import's (FbxImport.h, specs/protocol/fbx-import.md).
#pragma once

#include "codec/FbxFile.h"
#include "render/LiveScene.h"

#include <QByteArray>
#include <QList>
#include <QString>
#include <QStringList>

namespace obc::native::fbxexport {

struct Options {
    bool textures = true;  // TEXTURES: Texture / Video objects and the images
    bool embed = false;    // EMBED: the images as Video Content instead of files
    bool animation = true; // ANIMATION: the directors as animation stacks
    bool skinning = true;  // SKINNING: VertexBone / VertexSkin as limb nodes and a skin deformer
    bool ascii = false;    // ASCII: the text form
    double frameRate = 50; // GlobalSettings TimeMode / CustomFrameRate
};

struct SideFile {
    QString name;    // file name beside the FBX
    QByteArray data; // PNG
};

struct Result {
    codec::fbx::Document document;
    QList<SideFile> files; // the images of TEXTURES 1, EMBED 0
    QStringList notes;     // what was not exported (OX§4.9)
    // Counts, for the tests and the log.
    int models = 0, meshes = 0, materials = 0, textures = 0, stacks = 0, curves = 0, bones = 0, clusters = 0, lights = 0;
};

// `fbxFile`: the main file's path (the absolute FileName of the textures is beside it).
Result build(render::LiveScene &live, const Options &options, const QString &fbxFile);

// The FBX RotationOrder of a container's rotation order field 034E (the inverse of
// fbximport::rotationOrderField).
int fbxRotationOrder(quint32 field);

} // namespace obc::native::fbxexport

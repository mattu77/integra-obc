// Asset descriptions other than scenes (specs/format/asset-data.md, cited
// AD§n): images, materials, meshes, icon units; fonts stay opaque.
#pragma once

#include "ElementStream.h"
#include "SceneData.h"

#include <QByteArray>
#include <QList>
#include <QString>

#include <functional>
#include <optional>

namespace obc::codec {

// Picture 0591 (AD§2.2): rows bottom-up, no padding, OpenGL pixel format.
struct ImagePicture {
    static constexpr quint32 GlRgba = 0x1908, GlRgb = 0x1907, GlLuminance = 0x1909;
    // One- and two-channel pictures (AD§2.2, RT§2.5.1): alpha only; luminance then alpha.
    static constexpr quint32 GlAlpha = 0x1906, GlLuminanceAlpha = 0x190A;
    // Float pictures (HDR environment images): little-endian f32 / f16 per channel.
    static constexpr quint32 GlRgba32F = 0x8814, GlRgb32F = 0x8815, GlRgba16F = 0x881A, GlRgb16F = 0x881B;
    quint32 width = 0;
    quint32 height = 0;
    quint32 glFormat = GlRgba;
    QByteArray pixels; // stored order (bottom row first)

    int bytesPerPixel() const; // 0 for unknown formats
    int channels() const;      // 0 for unknown formats
    bool isFloat() const;      // f32 or f16 channels
    // Channel c (< channels()) of the stored pixel index i as a float (8-bit: /255).
    float channel(qsizetype i, int c) const;
    bool isValid() const;
    QByteArray rowTopDown(quint32 y) const;
};

struct ImageMipLevel { // AD§2.4
    QByteArray unitName; // MMLevel.nn
    quint32 width = 0;
    quint32 height = 0;
    QByteArray data; // S3TC blocks, from the MMLevel unit (empty if not loaded)
};

struct ImageAsset {
    QByteArray name;            // 0599
    ImagePicture picture;       // 0592/0591
    quint32 compression[3] = {0, 0, 0}; // 0B5B, 0B5C, 0B65
    QList<ImageMipLevel> levels; // 0B5F list; data filled by decodeUnits

    // From the decoded `Data` element stream.
    static std::optional<ImageAsset> decode(const Element &root, QString *error = nullptr);
    // `unit(name)` returns a decoded (unframed) unit or an empty array.
    static std::optional<ImageAsset> decodeUnits(const std::function<QByteArray(const QByteArray &)> &unit,
                                                 QString *error = nullptr);
    // A fresh `Data` element stream for an uncompressed picture, in the layout
    // the engine writes (AD§2.1).
    static QByteArray encodeData(const QByteArray &name, const ImagePicture &picture);
};

// Arrays of a mesh 0750 (AD§3.1).
struct MeshData {
    QList<quint32> indices;
    QList<float> positions; // x y z …
    QList<float> normals;
    QList<float> tangents;
    QList<float> texcoords; // u v …
    int meshCount = 0;      // 0750 elements found (base + LOD copies)

    static std::optional<MeshData> decode(const Element &geometryRoot);
};

struct MaterialAsset { // AD§4
    std::unique_ptr<Element> root;
    SceneMaterial material;
    static std::optional<MaterialAsset> decode(QByteArrayView dataUnit, QString *error = nullptr);
    QByteArray encode();
};

// Icon units (V§5.3) and TransparentIcon (V§5.4).
struct IconImage {
    QByteArray format; // "JPEG"
    quint16 width = 0;
    quint16 height = 0;
    QByteArray data; // the JPEG file
    static std::optional<IconImage> decode(const Element &root);
};

struct TransparentIcon {
    quint32 width = 0;
    quint32 height = 0;
    QByteArray pixels; // 4 bytes per pixel, channel order not verified (C-V4)
    static std::optional<TransparentIcon> decode(const Element &root);
};

// Mip-level blob of an MMLevel unit (AD§2.4).
std::optional<ImageMipLevel> decodeMipLevelUnit(const Element &root);

} // namespace obc::codec

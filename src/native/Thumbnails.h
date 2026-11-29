// Thumbnails of the binary channel 6998 (R2j; specs/protocol/engine-command-link.md
// "Thumbnails", vectors specs/protocol/thumbnail-vectors/r2j.json): the key
// forms (plugin class, object handle, hub asset by uuid or pool path), the
// stored-icon resampling, the classic and V4 material previews, the image
// icon panel written on save and the fixed fallback icon.
//
// The pictures are drawn on the CPU (a few thousand pixels at the GUI's 32 /
// 64): no GPU context is shared with the program output, and material
// previews of a changed material run on the global thread pool, cached by
// their parameters and size, so the control and program threads never wait.
#pragma once

#include "codec/AssetPackage.h"
#include "codec/ElementStream.h"
#include "render/SceneEvaluator.h"

#include <QByteArray>
#include <QHash>
#include <QImage>
#include <QObject>
#include <QString>

#include <array>
#include <functional>
#include <optional>

namespace obc::native {

class Interpreter;
struct Container;
class Runtime;

namespace thumbs {

// Classic material (S§9.1): the badge colour is 0603; the sphere uses it too.
struct ClassicMaterial {
    std::array<float, 3> color{0.8f, 0.8f, 0.8f};
    std::array<float, 3> specular{0, 0, 0};
    std::array<float, 3> emission{0, 0, 0};
    float shininess = 0;
};

// V4 material definition (render/mt.md PMT): the material as the renderer
// draws it (R4M terms, the colour texture with the UV transform, the further
// maps) and the key of everything the picture depends on (PMT§5.2).
struct V4Material {
    bool invisible = false; // PIM§3.3: only the dark checkerboard
    render::MaterialInfo material = [] {
        render::MaterialInfo m;
        m.kind = render::MaterialInfo::Pbr;
        return m;
    }();
    std::optional<render::TextureInfo> texture;
    render::V4Maps maps;
    QByteArray key; // definition object, class, texture uuids and contents

    bool phong() const { return material.kind == render::MaterialInfo::Phong; }
};

// The definition of a container's slot 1 with its texture images (the
// scene's link list), or of a definition asset's Data root; control thread.
std::optional<V4Material> v4MaterialOf(Runtime &rt, const Container &k);
V4Material v4MaterialOf(const codec::Element &object, quint32 cls, const std::function<QImage(quint32 ref)> &image,
                        const QByteArray &imageKey, const QHash<QString, QString> &side = {});

// The stored 64×64 Icon resampled to w×h: integer up-scaling by nearest
// neighbour, integer down-scaling by box average, anything else stretched
// bilinearly (no letterbox).
QImage resampleStored(const QImage &icon, int w, int h);
// A JPEG icon unit ("Icon", "IconSmall", "IconLarge") decoded.
std::optional<QImage> storedIcon(const codec::AssetItem &item, const QByteArray &unit = QByteArrayLiteral("Icon"));

// Badge preview (black background, hexagon in the material colour, black ring,
// lit sphere r = 0.266·size). Non-square sizes are stretched.
QImage classicMaterialPreview(const ClassicMaterial &m, int w, int h);
// V4 preview (PMT§1): the GPU render of MaterialPreviewRenderer when it is
// enabled, else the CPU fallback. An Invisible definition draws only the
// checkerboard (0,0,0) / (53,56,61) of w/8 squares (PIM§3.3 [V]). Any thread.
QImage v4MaterialPreview(const V4Material &m, int w, int h);
// The CPU fallback (PMT§5.3): the §1 geometry, bilinear texture maps through
// the material's UV transform, the §1.3 light, SH9 irradiance × K_d and the
// prefiltered default environment with the split-sum terms for PBR, R4M§3
// Phong, emissive, encoded ^(1/2.2), 3 × 3 samples per pixel.
QImage v4MaterialPreviewCpu(const V4Material &m, int w, int h);

// Image icon: colour on top of its alpha as grey (W×2H panel) when the image
// has alpha, else the picture; fitted into w×h and centred on grey 209.
QImage imageIconPanel(const QImage &image, int w, int h);
// `image` fitted (aspect kept) into w×h, centred on `background`.
QImage letterbox(const QImage &image, int w, int h, QRgb background);
// The fixed fallback icon (a grey gift), RGBA.
QImage fallbackIcon(int w, int h);
// A scene without a stored icon: a dark tile.
QImage emptySceneIcon(int w, int h);

// PNG of an image (≤ 65 535 bytes: stronger compression first, else empty).
QByteArray encodePng(const QImage &image);

} // namespace thumbs

// Answers GET_ICON_PNG keys from the interpreter's runtime and asset store.
// Control (interpreter) thread only.
class ThumbnailService : public QObject
{
public:
    using Done = std::function<void(QByteArray png)>;
    struct Answer {
        QByteArray png;                          // the answer now …
        std::function<void(Done)> later;         // … or later (asset fetch, preview render)
    };
    // A plugin class key → its icon drawn at w×h (RGBA); null when none.
    using ClassIconLookup = std::function<QImage(const QString &key, int w, int h)>;

    explicit ThumbnailService(Interpreter &in, ClassIconLookup classIcons, QObject *parent = nullptr);
    Answer request(const QString &key, int w, int h);

    // Counters (tests, console).
    int previewsRendered() const { return m_rendered; }
    int previewsCached() const { return int(m_previews.size()); }
    int invalidations() const { return m_invalidations; }
    // Drops the cached previews of an object (ICON_CHANGED, PMT§5.2).
    void invalidate(qint64 handle);

private:
    Answer objectIcon(const QString &key, int w, int h);
    Answer assetIcon(const codec::AssetId &id, int w, int h);
    Answer poolPathIcon(int type, const QString &path, int w, int h);
    Answer classIcon(const QString &key, int w, int h, bool *found);
    Answer preview(const QByteArray &cacheKey, std::function<QImage()> render);
    Answer fallback(int w, int h);
    QString get(const QString &command);

    Interpreter &m_in;
    ClassIconLookup m_classIcons;
    QHash<QByteArray, QByteArray> m_previews; // params + size → PNG
    QHash<QByteArray, QList<Done>> m_pending; // renders in flight → their waiting answers
    QMultiHash<qint64, QByteArray> m_keysOf;  // object handle → its preview keys
    int m_rendered = 0;
    int m_invalidations = 0;
};

} // namespace obc::native

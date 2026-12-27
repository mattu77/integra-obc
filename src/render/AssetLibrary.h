// Assets referenced by a scene (images, geometry assets), found by uuid in
// directories of `.vdb` blobs and in `.via` archives (specs/format/), and the
// loading of the scene itself.
#pragma once

#include "codec/AssetId.h"
#include "codec/AssetPackage.h"
#include "codec/SceneData.h"

#include <QHash>
#include <QImage>
#include <QSize>
#include <QString>
#include <QStringList>

#include <memory>
#include <optional>

namespace obc::render {

struct GeometryModel;
class Font;

class TextureFont;

// A font asset resolved to its font file (asset-data.md §5): FONT 51 → BASE_FONT
// 148 (`Original` = the TTF, `0499` = k), FONT_FACE 321 → FONT_FILE 319.
struct FontAsset {
    std::shared_ptr<Font> font; // null: the asset holds no readable font file
    double k = 0;               // classic: internal units per font unit (0499); 0 unknown
    double unitsPerScene = 80;  // classic: 0496
    QString family, style;      // from the asset, for a system stand-in
    // A FONT (51): its texture glyphs (TE§5.2, §5.5; TextTexture.h) — the stored atlas and
    // quads, read when first drawn, and the glyphs OBC generates. Null for other font assets.
    std::shared_ptr<TextureFont> texture;
    // A BASE_FONT's character map `0484` (AD§5.3): character → glyph index, the key of a
    // FONT's stored glyphs. Null when the asset has none.
    std::shared_ptr<const QHash<quint32, quint32>> characterMap;
};

// A MATERIAL_DEFINITION asset (its Data root 0600, scene-data.md §6.2, §9.6):
// the decoded V4 material points into `root`; its texture references index
// the asset's own link list `references`.
struct MaterialDefinitionAsset {
    codec::Element root;
    codec::SceneV4Material material;
    QList<codec::AssetId> references;
};

struct LoadedScene {
    codec::AssetItem item; // units and references of the scene asset
    std::unique_ptr<codec::SceneDocument> document;
    QString name() const { return QString::fromUtf8(item.name); }
};

class AssetLibrary
{
public:
    // A directory (searched recursively for *.vdb and *.via), a .vdb or a .via.
    void addPath(const QString &path);
    // Items of an already parsed archive / blob.
    void addItem(const codec::AssetItem &item);
    // Grows with every addItem / addPath: a lookup that failed may succeed after it changed.
    quint64 generation() const { return m_generation; }

    bool contains(const codec::AssetId &id) const;
    std::optional<codec::AssetItem> item(const codec::AssetId &id) const;
    // Top-down RGBA8888 picture of an image asset (asset-data.md §2), cached.
    QImage image(const codec::AssetId &id);
    // Pixel size of an image asset (the picture's 0594, AD§2) without
    // converting the picture; cached per image. Invalid when unresolvable.
    QSize imageSize(const codec::AssetId &id);
    // The meshes of a geometry asset (AD§3: inline mesh or merged / imported
    // tree), built once and shared; null when unresolvable.
    std::shared_ptr<const GeometryModel> geometry(const codec::AssetId &id);

    // A material definition asset, decoded once; null when unknown or not one.
    std::shared_ptr<const MaterialDefinitionAsset> materialDefinition(const codec::AssetId &id);

    // A font asset (types 51, 148, 319, 321), resolved once; nullopt when the
    // item is unknown or no font asset.
    std::optional<FontAsset> font(const codec::AssetId &id);

    const QStringList &errors() const { return m_errors; }

    // Loads a scene from a .vdb blob or from a .via archive (the item named
    // `itemName`, or the first scene). Every item of an archive is also added
    // to `library` when given, so its references resolve.
    static std::optional<LoadedScene> loadScene(const QString &path, const QString &itemName = {},
                                                AssetLibrary *library = nullptr, QString *error = nullptr);

private:
    quint64 m_generation = 0;
    void scanDirectory(const QString &dir);
    void addArchive(const QString &path);

    QHash<codec::AssetId, QString> m_blobFiles;          // id → .vdb path (loaded on demand)
    mutable QHash<codec::AssetId, codec::AssetItem> m_items; // parsed items (archives, explicit, loaded blobs)
    QHash<codec::AssetId, QImage> m_images;
    QHash<codec::AssetId, QSize> m_imageSizes;
    QHash<codec::AssetId, std::shared_ptr<const GeometryModel>> m_geometry;
    QHash<codec::AssetId, std::optional<FontAsset>> m_fonts;
    // The texture glyphs of a FONT outlive m_fonts (which is emptied when a font part arrives):
    // their atlas pages keep the glyphs made so far and their textures.
    QHash<codec::AssetId, std::shared_ptr<TextureFont>> m_textureFonts;
    QHash<codec::AssetId, std::shared_ptr<const MaterialDefinitionAsset>> m_definitions;
    QStringList m_errors;
};

} // namespace obc::render

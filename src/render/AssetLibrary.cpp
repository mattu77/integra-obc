#include "AssetLibrary.h"

#include "CustomGeometry.h"
#include "Font.h"
#include "TextTexture.h"

#include "codec/AssetData.h"
#include "codec/BlockFraming.h"
#include "codec/Bytes.h"
#include "codec/ClassicFont.h"
#include "codec/ElementStream.h"
#include "codec/ImageConvert.h"
#include "codec/VdbFile.h"
#include "codec/ViaArchive.h"

#include <QDebug>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>

namespace obc::render {

namespace {

QByteArray readAll(const QString &path, QString *error)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        if (error)
            *error = path + QStringLiteral(": ") + f.errorString();
        return {};
    }
    return f.readAll();
}

std::optional<codec::AssetItem> itemFromBlobFile(const QString &path, QString *error)
{
    const QByteArray data = readAll(path, error);
    if (data.isEmpty())
        return std::nullopt;
    auto vdb = codec::VdbFile::parse(data, error);
    if (!vdb)
        return std::nullopt;
    return codec::itemFromVdb(*vdb);
}

} // namespace

void AssetLibrary::addItem(const codec::AssetItem &item)
{
    ++m_generation;
    // A changed item replaces its decoded image (a library copied from
    // another one keeps the images of unchanged items).
    if (auto it = m_items.constFind(item.id); it != m_items.cend() && (it->checksum != item.checksum || it->units.size() != item.units.size())) {
        m_images.remove(item.id);
        m_imageSizes.remove(item.id);
        m_geometry.remove(item.id);
        m_fonts.clear(); // fonts chain through their references
    } else if (auto sz = m_imageSizes.constFind(item.id); sz != m_imageSizes.cend() && !sz->isValid()) {
        m_imageSizes.erase(sz); // asked for before the item was known
    }
    // A font part arriving after its FONT was resolved (a font assigned while the scene is shown,
    // text-fix.md §4): the chained font lookups are redone.
    if (!m_items.contains(item.id) && (item.type == 51 || item.type == 148 || item.type == 319 || item.type == 321))
        m_fonts.clear();
    m_items.insert(item.id, item);
}

void AssetLibrary::addPath(const QString &path)
{
    const QFileInfo fi(path);
    if (fi.isDir()) {
        scanDirectory(path);
    } else if (path.endsWith(QLatin1String(".via"), Qt::CaseInsensitive)) {
        addArchive(path);
    } else if (fi.isFile()) {
        // A blob: the id is in the header (vdb-container.md §3).
        QFile f(path);
        if (f.open(QIODevice::ReadOnly)) {
            const QByteArray head = f.read(codec::VdbHeader::Size);
            if (codec::VdbFile::looksLikeBlob(head))
                m_blobFiles.insert(codec::AssetId::fromWire(head.mid(codec::VdbHeader::Id, 16)), path);
        }
    } else {
        m_errors << path + QStringLiteral(": not found");
    }
}

void AssetLibrary::scanDirectory(const QString &dir)
{
    QDirIterator it(dir, {QStringLiteral("*.vdb"), QStringLiteral("*.via")}, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext())
        addPath(it.next());
}

void AssetLibrary::addArchive(const QString &path)
{
    QString e;
    const QByteArray data = readAll(path, &e);
    auto via = data.isEmpty() ? std::nullopt : codec::ViaArchive::parse(data, &e);
    if (!via) {
        m_errors << path + QStringLiteral(": ") + e;
        return;
    }
    for (const codec::AssetItem &item : codec::itemsFromArchive(*via))
        addItem(item);
}

bool AssetLibrary::contains(const codec::AssetId &id) const
{
    return m_items.contains(id) || m_blobFiles.contains(id);
}

std::optional<codec::AssetItem> AssetLibrary::item(const codec::AssetId &id) const
{
    if (auto it = m_items.constFind(id); it != m_items.constEnd())
        return *it;
    if (auto it = m_blobFiles.constFind(id); it != m_blobFiles.constEnd()) {
        QString e;
        auto item = itemFromBlobFile(*it, &e);
        if (item)
            m_items.insert(id, *item);
        return item;
    }
    return std::nullopt;
}

QImage AssetLibrary::image(const codec::AssetId &id)
{
    if (auto it = m_images.constFind(id); it != m_images.constEnd())
        return *it;
    QImage img;
    if (auto it = item(id)) {
        auto unit = [&](const QByteArray &name) -> QByteArray {
            const codec::AssetUnit *u = it->unit(name);
            return u ? u->decoded().raw : QByteArray();
        };
        QString e;
        if (auto a = codec::ImageAsset::decodeUnits(unit, &e))
        {
            const QImage decoded = codec::pictureToImage(a->picture);
            img = decoded.convertToFormat(QImage::Format_RGBA8888);
            if (const quint32 f = codec::textureFormat(decoded))
                img.setText(QStringLiteral("obc.gl"), QString::number(f, 16)); // RT§2.5.1
        } else
            m_errors << id.toEngineString() + QStringLiteral(": ") + e;
    }
    m_images.insert(id, img);
    return img;
}

QSize AssetLibrary::imageSize(const codec::AssetId &id)
{
    if (auto it = m_imageSizes.constFind(id); it != m_imageSizes.constEnd())
        return *it;
    QSize size;
    if (auto it = m_images.constFind(id); it != m_images.constEnd()) {
        size = it->size();
    } else if (auto it = item(id)) {
        // Only the Data unit: the mip levels are not needed for the size.
        auto unit = [&](const QByteArray &name) -> QByteArray {
            const codec::AssetUnit *u = name == "Data" ? it->unit(name) : nullptr;
            return u ? u->decoded().raw : QByteArray();
        };
        if (auto a = codec::ImageAsset::decodeUnits(unit))
            size = QSize(int(a->picture.width), int(a->picture.height));
    }
    if (size.isEmpty())
        size = QSize();
    m_imageSizes.insert(id, size);
    return size;
}

std::shared_ptr<const GeometryModel> AssetLibrary::geometry(const codec::AssetId &id)
{
    if (auto it = m_geometry.constFind(id); it != m_geometry.cend())
        return it.value();
    std::shared_ptr<const GeometryModel> model;
    if (auto it = item(id))
        if (const codec::AssetUnit *u = it->unit("Data"))
            model = geometryModelFromData(u->decoded().raw, it->referenceIds());
    if (model || contains(id))
        m_geometry.insert(id, model);
    return model;
}

std::shared_ptr<const MaterialDefinitionAsset> AssetLibrary::materialDefinition(const codec::AssetId &id)
{
    if (auto it = m_definitions.constFind(id); it != m_definitions.cend())
        return it.value();
    std::shared_ptr<MaterialDefinitionAsset> md;
    if (auto it = item(id)) {
        const codec::AssetUnit *u = it->unit("Data");
        codec::ParseResult pr = u ? codec::ElementStream::parse(u->decoded().raw) : codec::ParseResult{};
        // The class: TypeInfo <0006 [00 00 lo hi 00 00]>, else Data attribute material=phong|pbr|invisible.
        quint32 cls = 0;
        if (const codec::AssetUnit *t = it->unit("TypeInfo")) {
            codec::ParseResult tp = codec::ElementStream::parse(t->decoded().raw);
            const codec::Element *e = tp.ok ? tp.root.child(0x0006) : nullptr;
            const QByteArray p = e ? e->payload() : QByteArray();
            if (p.size() >= 4)
                cls = quint8(p[2]) | quint32(quint8(p[3])) << 8;
        }
        const QByteArray attr = u ? u->attributes.value(1).toLower() : QByteArray();
        if (cls != codec::SceneV4Material::ClassPhong && cls != codec::SceneV4Material::ClassPbr && cls != codec::SceneV4Material::ClassInvisible)
            cls = attr == "material=phong"       ? codec::SceneV4Material::ClassPhong
                  : attr == "material=invisible" ? codec::SceneV4Material::ClassInvisible // PIM§3.3
                                                 : (attr.startsWith("material=") || it->unit("TypeInfo") ? codec::SceneV4Material::ClassPbr : 0);
        if (pr.ok && cls && pr.root.child(0x0600)) {
            md = std::make_shared<MaterialDefinitionAsset>();
            md->root = std::move(pr.root);
            md->material = codec::decodeV4MaterialObject(md->root.child(0x0600), cls);
            md->references = it->referenceIds();
        }
    }
    if (md || contains(id))
        m_definitions.insert(id, md);
    return md;
}

namespace {

// The first element `id` below `e` (depth first), or null.
const codec::Element *findElement(const codec::Element &e, quint16 id)
{
    for (const codec::Element &c : e.children) {
        if (c.id == id)
            return &c;
        if (const codec::Element *f = findElement(c, id))
            return f;
    }
    return nullptr;
}

// The 0410 value of key `key` in a key/value table (ES§6.3).
const codec::Element *tableEntry(const codec::Element *t, quint32 key)
{
    if (!t)
        return nullptr;
    for (const codec::Element &c : t->children) {
        const QByteArray p = c.id == 0x0007 ? c.payload() : QByteArray();
        if (p.size() == 4 && codec::readU32(p.constData()) == key)
            return c.child(0x0410);
    }
    return nullptr;
}

QString stringValue(const codec::Element *e)
{
    const QByteArray p = e ? e->payload() : QByteArray();
    if (p.size() < 2 || codec::readU16(p.constData()) != p.size() - 2)
        return {};
    return QString::fromUtf8(p.mid(2));
}

std::optional<quint32> u32Value(const codec::Element *e)
{
    const QByteArray p = e ? e->payload() : QByteArray();
    return p.size() == 4 ? std::optional<quint32>(codec::readU32(p.constData())) : std::nullopt;
}

std::optional<float> f32Value(const codec::Element *e)
{
    const QByteArray p = e ? e->payload() : QByteArray();
    return p.size() == 4 ? std::optional<float>(codec::f32At(p)) : std::nullopt;
}

codec::Element unitTree(const codec::AssetItem &item, const QByteArray &name)
{
    const codec::AssetUnit *u = item.unit(name);
    if (!u)
        return {};
    codec::ParseResult r = codec::ElementStream::parse(u->decoded().raw);
    return r.ok ? std::move(r.root) : codec::Element{};
}

// The embedded font file of an `Original` unit (AD§5.1, §5.3): its blob.
QByteArray embeddedFontFile(const codec::AssetItem &item)
{
    const codec::Element root = unitTree(item, "Original");
    const codec::Element *blob = findElement(root, codec::Element::BlobId);
    return blob && blob->hasBlob ? blob->blob : QByteArray();
}

} // namespace

std::optional<FontAsset> AssetLibrary::font(const codec::AssetId &id)
{
    if (auto it = m_fonts.constFind(id); it != m_fonts.cend())
        return *it;
    const auto it = item(id);
    if (!it)
        return std::nullopt;
    std::optional<FontAsset> out;
    auto referenced = [&](quint16 type) -> std::optional<codec::AssetId> {
        for (const codec::AssetId &r : it->referenceIds())
            if (auto ri = item(r); ri && ri->type == type)
                return r;
        return std::nullopt;
    };
    QString error;
    switch (it->type) {
    case 51: // FONT → its base font (AD§5.4)
        if (auto b = referenced(148))
            out = font(*b);
        if (!out) {
            // Unknown base font: the family from the asset's name ("arial-regular").
            m_errors << id.toEngineString() + QStringLiteral(": font %1: base font missing").arg(QString::fromUtf8(it->name));
            qWarning().noquote() << "font" << QString::fromUtf8(it->name) << "has no base font in the asset server, using a system font";
            FontAsset f;
            f.family = QString::fromUtf8(it->name).section(u'-', 0, 0);
            out = f;
        }
        {
            // The texture glyphs of this variant (AD§5.4.3), decoded when a text first draws them.
            std::shared_ptr<TextureFont> &texture = m_textureFonts[id];
            if (!texture) {
                const codec::AssetItem item = *it;
                texture = std::make_shared<TextureFont>(
                    [item]() -> std::shared_ptr<const codec::ClassicFontData> {
                        if (auto d = codec::ClassicFontData::decode(unitTree(item, "Data")))
                            return std::make_shared<const codec::ClassicFontData>(std::move(*d));
                        return nullptr;
                    },
                    out->characterMap);
            }
            out->texture = texture;
        }
        break;
    case 148: { // BASE_FONT (AD§5.3)
        FontAsset f;
        const codec::Element data = unitTree(*it, "Data");
        if (const codec::Element *b = findElement(data, 0x04B8)) {
            f.family = stringValue(b->child(0x04A9));
            f.style = stringValue(b->child(0x049A));
            f.k = f32Value(b->child(0x0499)).value_or(0);
            f.unitsPerScene = f32Value(b->child(0x0496)).value_or(80);
            if (!(f.unitsPerScene > 0))
                f.unitsPerScene = 80;
            // 0484: [u16 n] + n × (u16 character, u16 glyph index).
            if (const codec::Element *m = b->child(0x0484); m && m->payloadSize() >= 2) {
                const QByteArray p = m->payload();
                const int n = std::min<int>(codec::readU16(p.constData()), int((p.size() - 2) / 4));
                auto map = std::make_shared<QHash<quint32, quint32>>();
                map->reserve(n);
                for (int i = 0; i < n; ++i)
                    map->insert(codec::readU16(p.constData() + 2 + 4 * i), codec::readU16(p.constData() + 4 + 4 * i));
                if (!map->isEmpty())
                    f.characterMap = std::move(map);
            }
        }
        f.font = Font::fromData(embeddedFontFile(*it), 0, &error);
        if (!f.font)
            m_errors << id.toEngineString() + QStringLiteral(": base font: ") + error;
        if (f.family.isEmpty() && f.font)
            f.family = f.font->family(), f.style = f.font->style();
        out = f;
        break;
    }
    case 321: { // FONT_FACE → FONT_FILE (AD§5.2)
        FontAsset f;
        const codec::Element data = unitTree(*it, "Data");
        const codec::Element *t = findElement(data, 0x20F1);
        const int face = int(u32Value(tableEntry(t, 1)).value_or(0));
        f.family = stringValue(tableEntry(t, 3));
        f.style = stringValue(tableEntry(t, 4));
        if (auto file = referenced(319))
            if (auto fi = item(*file))
                f.font = Font::fromData(embeddedFontFile(*fi), face, &error);
        out = f;
        break;
    }
    case 319: { // FONT_FILE (AD§5.1)
        FontAsset f;
        f.font = Font::fromData(embeddedFontFile(*it), 0, &error);
        if (f.font)
            f.family = f.font->family(), f.style = f.font->style();
        out = f;
        break;
    }
    default:
        break;
    }
    m_fonts.insert(id, out);
    return out;
}

std::optional<LoadedScene> AssetLibrary::loadScene(const QString &path, const QString &itemName, AssetLibrary *library,
                                                   QString *error)
{
    const QByteArray data = readAll(path, error);
    if (data.isEmpty())
        return std::nullopt;
    QList<codec::AssetItem> items;
    if (codec::VdbFile::looksLikeBlob(data)) {
        auto vdb = codec::VdbFile::parse(data, error);
        if (!vdb)
            return std::nullopt;
        items.append(codec::itemFromVdb(*vdb));
    } else if (codec::ViaArchive::looksLikeArchive(data)) {
        auto via = codec::ViaArchive::parse(data, error);
        if (!via)
            return std::nullopt;
        items = codec::itemsFromArchive(*via);
    } else {
        if (error)
            *error = path + QStringLiteral(": neither a .vdb blob nor a .via archive");
        return std::nullopt;
    }
    if (library)
        for (const codec::AssetItem &i : items)
            library->addItem(i);
    for (const codec::AssetItem &i : items) {
        if (i.type != 48) // scene
            continue;
        if (!itemName.isEmpty() && QString::fromUtf8(i.name) != itemName && !i.path.endsWith(itemName))
            continue;
        const codec::AssetUnit *u = i.unit("Data");
        if (!u)
            continue;
        LoadedScene s;
        s.item = i;
        auto doc = codec::SceneDocument::decode(u->decoded().raw, i.referenceIds(), error);
        if (!doc)
            return std::nullopt;
        s.document = std::make_unique<codec::SceneDocument>(std::move(*doc));
        if (const codec::AssetUnit *v = i.unit("VERSION"))
            s.document->vizVersion = codec::VersionUnit::lastVizVersion(v->bytes);
        return s;
    }
    if (error)
        *error = path + QStringLiteral(": no scene item") + (itemName.isEmpty() ? QString() : QStringLiteral(" named ") + itemName);
    return std::nullopt;
}

} // namespace obc::render

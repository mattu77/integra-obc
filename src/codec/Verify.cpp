#include "Verify.h"

#include "AssetData.h"
#include "AssetPackage.h"
#include "ElementStream.h"
#include "SceneData.h"
#include "VdbFile.h"
#include "ViaArchive.h"

#include <QFile>
#include <QFileInfo>

#include <functional>

namespace obc::codec {

bool VerifyReport::allOk() const
{
    if (kind == Failed)
        return false;
    if (kind == NotAsset)
        return true;
    return problems.isEmpty();
}

namespace {

void checkItem(const AssetItem &it, bool hasRefs, VerifyReport &r, const VerifyOptions &opt)
{
    const QString label = QStringLiteral("%1 (%2)").arg(QString::fromLatin1(it.name), it.id.toEngineString());
    QByteArray dataStream;
    for (const AssetUnit &u : it.units) {
        ++r.units;
        if (u.bytes.isEmpty()) {
            ++r.emptyUnits;
            continue;
        }
        if (!u.framed || u.name() == "VERSION") {
            ++r.versionUnits;
            const auto v = VersionUnit::parse(u.bytes);
            if (v && v->serialize() == u.bytes)
                ++r.versionOk;
            else
                r.problems << QStringLiteral("%1: VERSION unit does not parse/round-trip").arg(label);
            continue;
        }
        ++r.framedUnits;
        const UnframeResult un = BlockFraming::unframe(u.bytes);
        if (!un.ok) {
            r.problems << QStringLiteral("%1: unit %2: %3").arg(label, QString::fromLatin1(u.name()), un.error);
            continue;
        }
        ++r.unframeOk;
        const ParseResult pr = ElementStream::parse(un.raw);
        if (!pr.ok) {
            r.problems << QStringLiteral("%1: unit %2: %3 at %4").arg(label, QString::fromLatin1(u.name()), pr.error).arg(pr.errorOffset);
            continue;
        }
        ++r.tokenizeOk;
        if (pr.unterminated || pr.foreignCloses || pr.strayCloses)
            ++r.legacyUnits;
        if (ElementStream::serialize(pr.root) == un.raw)
            ++r.roundTripOk;
        else
            r.problems << QStringLiteral("%1: unit %2 does not re-serialize identically").arg(label, QString::fromLatin1(u.name()));
        if (u.name() == "Data")
            dataStream = un.raw;
        if (opt.assetModel && it.type == 49 && u.name() == "Data") {
            ++r.images;
            QString err;
            auto img = ImageAsset::decode(pr.root, &err);
            if (img && img->picture.isValid())
                ++r.imagesDecoded;
            else if (img && img->picture.bytesPerPixel() == 0)
                r.otherImageFormats.append(img->picture.glFormat);
            else
                r.problems << QStringLiteral("%1: image: %2").arg(label, img ? QStringLiteral("pixel size/format mismatch") : err);
        }
        if (opt.assetModel && it.type == 47 && u.name() == "Data") {
            ++r.materials;
            if (MaterialAsset::decode(un.raw))
                ++r.materialsDecoded;
            else
                r.problems << QStringLiteral("%1: material does not decode").arg(label);
        }
        if (opt.assetModel && it.type == 50 && u.name() == "Data") {
            ++r.geometries;
            if (MeshData::decode(pr.root))
                ++r.meshesDecoded;
        }
    }
    if (opt.sceneModel && it.type == 48 && !dataStream.isEmpty()) {
        ++r.scenes;
        QString err;
        auto doc = SceneDocument::decode(dataStream, it.referenceIds(), &err);
        if (doc) {
            ++r.scenesDecoded;
            // Every container entry of the scene tree is in the model (entries
            // inside geometry objects belong to the geometry, S§8.2).
            std::function<int(const Element &)> entries = [&](const Element &e) {
                int n = 0;
                for (const Element &c : e.children) {
                    if (c.id == 0x0581)
                        continue;
                    if (c.id == 0x07C4 && c.child(0x0300))
                        ++n;
                    n += entries(c);
                }
                return n;
            };
            const Element *tree = doc->root().path({0x0690, 0x07C0});
            const int inTree = tree ? entries(*tree) : 0;
            r.containers += int(doc->allContainers().size());
            if (inTree != doc->allContainers().size())
                r.problems << QStringLiteral("%1: %2 container entries in the tree, %3 in the model")
                                  .arg(label)
                                  .arg(inTree)
                                  .arg(doc->allContainers().size());
            if (doc->encode() == dataStream)
                ++r.scenesRoundTrip;
            else
                r.problems << QStringLiteral("%1: scene decode -> encode differs").arg(label);
        } else {
            r.problems << QStringLiteral("%1: scene does not decode: %2").arg(label, err);
        }
    }
    ++r.checksumItems;
    const CheckValue cv = it.computeChecksum();
    if (cv.loHiBytes() == it.checksum)
        ++r.checksumMatch;
    else if (hasRefs)
        ++r.checksumMismatchRefs;
    else
        ++r.checksumMismatchNoRefs;
}

qint64 firstDiff(QByteArrayView a, QByteArrayView b)
{
    const qsizetype n = std::min(a.size(), b.size());
    for (qsizetype i = 0; i < n; ++i)
        if (a[i] != b[i])
            return i;
    return a.size() == b.size() ? -1 : n;
}

} // namespace

VerifyReport verifyFile(const QString &path, const VerifyOptions &opt)
{
    VerifyReport r;
    r.path = path;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        r.error = f.errorString();
        return r;
    }
    r.bytes = f.size();
    uchar *map = r.bytes > 0 ? f.map(0, r.bytes) : nullptr;
    QByteArray all;
    if (!map && r.bytes > 0)
        all = f.readAll();
    const QByteArray data = map ? QByteArray::fromRawData(reinterpret_cast<const char *>(map), qsizetype(r.bytes)) : all;

    if (VdbFile::looksLikeBlob(data)) {
        r.kind = VerifyReport::Vdb;
        QString err;
        const auto vdb = VdbFile::parse(data, &err);
        if (!vdb) {
            r.kind = VerifyReport::Failed;
            r.error = err;
            return r;
        }
        r.items = 1;
        r.standardLayout = vdb->hasStandardLayout();
        const QByteArrayView logical = QByteArrayView(data).first(vdb->logicalEnd());
        const QByteArray re = vdb->reassemble(false);
        r.containerRoundTrip = re == logical;
        if (!r.containerRoundTrip)
            r.firstDifference = firstDiff(re, logical);
        r.layoutRoundTrip = vdb->reassemble(true) == logical;
        if (!r.layoutRoundTrip)
            r.problems << QStringLiteral("blob does not re-assemble with its own layout");
        checkItem(itemFromVdb(*vdb), !vdb->links()[VdbFile::References].isEmpty(), r, opt);
        return r;
    }
    if (ViaArchive::looksLikeArchive(data)) {
        r.kind = VerifyReport::Via;
        QString err;
        const auto via = ViaArchive::parse(data, &err, true);
        if (!via) {
            r.kind = VerifyReport::Failed;
            r.error = err;
            return r;
        }
        r.items = int(via->files.size());
        const CheckValue hc = ViaArchive::computeHeaderChecksum(data);
        r.headerChecksumOk = hc.hiLoBytes() == via->header.checksum;
        if (!r.headerChecksumOk)
            r.problems << QStringLiteral("archive header checksum differs");
        // Rebuild from records and compare piece by piece (no full copy).
        const QList<QByteArray> pieces = via->serializePieces();
        qint64 pos = 0;
        r.containerRoundTrip = true;
        for (const QByteArray &p : pieces) {
            if (pos + p.size() > data.size() || QByteArrayView(data).sliced(pos, p.size()) != QByteArrayView(p)) {
                r.containerRoundTrip = false;
                const qint64 d = pos + p.size() > data.size() ? data.size() : pos + firstDiff(p, QByteArrayView(data).sliced(pos, p.size()));
                r.firstDifference = d;
                break;
            }
            pos += p.size();
        }
        if (r.containerRoundTrip && pos != data.size()) {
            r.containerRoundTrip = false;
            r.firstDifference = pos;
        }
        const QList<AssetItem> items = itemsFromArchive(*via);
        for (qsizetype i = 0; i < items.size(); ++i)
            checkItem(items[i], !via->files[i].references.isEmpty(), r, opt);
        return r;
    }
    r.kind = VerifyReport::NotAsset;
    return r;
}

} // namespace obc::codec

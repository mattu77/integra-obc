#include "ViaArchive.h"

#include "Bytes.h"

#include <QIODevice>
#include <QStringList>

namespace obc::codec {

namespace {

enum RecordKind : quint16 { KindComment = 1, KindUser = 3, KindFile = 4, KindLink = 5, KindFolder = 6, KindUnit = 7 };

constexpr int BaseSize = 18; // u64 end, u64 next, u16 kind (AR§2)

struct RecordBase {
    quint64 start = 0;
    quint64 end = 0;
    quint64 next = 0;
    quint16 kind = 0;
};

bool readBase(ByteReader &r, quint64 at, RecordBase *b)
{
    r.seek(qsizetype(at));
    b->start = at;
    b->end = r.u64();
    b->next = r.u64();
    b->kind = r.u16();
    return r.ok() && b->end >= at + BaseSize && b->end <= quint64(r.size());
}

QByteArray tailTo(ByteReader &r, quint64 end)
{
    if (quint64(r.pos()) >= end)
        return {};
    return r.bytes(qsizetype(end) - r.pos()).toByteArray();
}

ViaPaddedString readPadded(ByteReader &r, int capacity)
{
    ViaPaddedString s;
    const quint16 n = r.u16();
    const int len = std::min<int>(n, capacity);
    s.bytes = r.bytes(len).toByteArray();
    s.rest = r.bytes(capacity - len).toByteArray();
    return s;
}

void writePadded(ByteWriter &w, const ViaPaddedString &s, int capacity)
{
    QByteArray b = s.bytes.left(capacity);
    w.string16(b);
    QByteArray rest = s.rest.left(capacity - b.size());
    rest.resize(capacity - b.size(), '\0');
    w.bytes(rest);
}

void writeBase(ByteWriter &w, quint64 end, quint64 next, quint16 kind)
{
    w.u64(end);
    w.u64(next);
    w.u16(kind);
}

} // namespace

// --- small types ---------------------------------------------------------------

QString ViaVersion::toString() const
{
    const QByteArray &b = raw;
    if (b.size() < 8)
        return {};
    const quint16 patch = readU16(b.constData() + 2) & 0x7FFF;
    return QStringLiteral("%1.%2.%3.%4").arg(quint8(b[0])).arg(quint8(b[1])).arg(patch).arg(readU32(b.constData() + 4));
}

ViaVersion ViaVersion::fromString(const QString &s)
{
    ViaVersion v;
    const QStringList p = s.split(u'.');
    v.raw[0] = char(p.value(0).toUInt());
    v.raw[1] = char(p.value(1).toUInt());
    const quint16 patch = quint16(p.value(2).toUInt() & 0x7FFF);
    v.raw[2] = char(patch & 0xff);
    v.raw[3] = char(patch >> 8);
    writeU32(v.raw.data() + 4, p.value(3).toUInt());
    return v;
}

QByteArray ViaPaddedString::trimmed() const
{
    QByteArray b = bytes;
    while (!b.isEmpty() && (b.back() == ' ' || b.back() == '\0'))
        b.chop(1);
    return b;
}

ViaPaddedString ViaPaddedString::padded(const QByteArray &text, int capacity)
{
    ViaPaddedString s;
    s.bytes = text.left(capacity);
    s.bytes.resize(capacity, ' ');
    return s;
}

QByteArray ViaUnit::bytes() const
{
    if (fragments.size() == 1)
        return fragments.first().data;
    QByteArray b;
    b.reserve(dataSize());
    for (const Fragment &f : fragments)
        b += f.data;
    return b;
}

void ViaUnit::setBytes(const QByteArray &bytes)
{
    fragments.clear();
    size = quint32(bytes.size());
    if (bytes.size() <= MaxFragment) {
        if (!bytes.isEmpty())
            fragments.append({0, bytes, 0});
        return;
    }
    fragments.reserve((bytes.size() + MaxFragment - 1) / MaxFragment);
    for (qsizetype at = 0; at < bytes.size(); at += MaxFragment)
        fragments.append({quint16(fragments.size()), bytes.mid(at, MaxFragment), 0});
}

qsizetype ViaUnit::dataSize() const
{
    qsizetype n = 0;
    for (const Fragment &f : fragments)
        n += f.data.size();
    return n;
}

const ViaUnit *ViaFile::unit(const QByteArray &n) const
{
    for (const ViaUnit &u : units)
        if (u.name() == n)
            return &u;
    return nullptr;
}

ViaUnit *ViaFile::unit(const QByteArray &n)
{
    for (ViaUnit &u : units)
        if (u.name() == n)
            return &u;
    return nullptr;
}

// --- reading -------------------------------------------------------------------

bool ViaArchive::looksLikeArchive(QByteArrayView d)
{
    if (d.size() < ViaHeader::Size)
        return false;
    return d.startsWith("VIZ3ARCH") || d.startsWith("VIZX") || d.sliced(4, 4) == "ARCX";
}

CheckValue ViaArchive::computeHeaderChecksum(QByteArrayView data)
{
    CheckValue cv;
    if (data.size() > ViaHeader::Size)
        cv.stepPieces(data.sliced(ViaHeader::Size), 1024);
    return cv;
}

std::optional<ViaArchive> ViaArchive::parse(const QByteArray &data, QString *error, bool referenceInput)
{
    auto fail = [error](const QString &msg) -> std::optional<ViaArchive> {
        if (error)
            *error = msg;
        return std::nullopt;
    };
    if (!looksLikeArchive(data))
        return fail(QStringLiteral("not a VIZ3ARCH archive"));
    auto slice = [&data, referenceInput](qsizetype at, qsizetype n) {
        return referenceInput ? QByteArray::fromRawData(data.constData() + at, n) : data.mid(at, n);
    };

    ViaArchive a;
    ViaHeader &h = a.header;
    ByteReader r(data);
    h.magic = r.bytes(8).toByteArray();
    h.format = r.u16();
    if (h.format == 0x78)
        return fail(QStringLiteral("32-bit archive layout (header format 0x78) is not supported"));
    if (h.magic != "VIZ3ARCH")
        return fail(QStringLiteral("extended archive header (%1) is not supported").arg(QString::fromLatin1(h.magic)));
    h.archiveVersion.raw = r.bytes(8).toByteArray();
    h.totalFileSize = r.u64();
    h.totalDataSize = r.u64();
    h.fileCount = r.u32();
    h.created = r.i64();
    h.modified = r.i64();
    h.newestFile = r.i64();
    h.firstFile = r.u64();
    h.firstKeyword = r.u64();
    h.firstFolder = r.u64();
    h.firstUser = r.u64();
    h.firstFree = r.u64();
    h.comment = r.u64();
    h.extHeader = r.u64();
    h.quickInfo = r.u64();
    h.firstAddon = r.u64();
    h.userId = r.u16();
    h.appIdentifier = r.bytes(8).toByteArray();
    h.serverVersion.raw = r.bytes(8).toByteArray();
    h.clientVersion.raw = r.bytes(8).toByteArray();
    h.appVersion.raw = r.bytes(8).toByteArray();
    h.checksum = r.bytes(8).toByteArray();
    h.userName = readPadded(r, 64);
    h.server = readPadded(r, 256);
    h.application = readPadded(r, 64);
    h.serverRoot = readPadded(r, 256);
    if (!r.ok() || r.pos() != ViaHeader::Size)
        return fail(QStringLiteral("truncated archive header"));
    const bool v5 = h.format == ViaHeader::Format5x;

    // File records (AR§5).
    quint64 at = h.firstFile;
    int guard = 0;
    while (at) {
        if (++guard > 10000000)
            return fail(QStringLiteral("file record list does not end"));
        RecordBase b;
        if (!readBase(r, at, &b) || b.kind != KindFile)
            return fail(QStringLiteral("bad file record at %1").arg(at));
        ViaFile f;
        f.read = {b.start, b.end, b.next};
        f.id = AssetId::fromWire(r.bytes(16));
        f.checksum = r.bytes(8).toByteArray();
        f.usage = r.u32();
        f.owner = r.u16();
        f.type = r.u16();
        f.rights = r.u32();
        f.created = r.i64();
        f.modified = r.i64();
        const quint16 unitCount = r.u16();
        f.readUnitCount = unitCount;
        f.keywordCount = r.u8();
        f.zipped = r.u8();
        const quint32 refCount = r.u32();
        f.readRefCount = refCount;
        f.readUnitsPos = r.u64();
        f.readRefsPos = r.u64();
        f.readKeywordsPos = r.u64();
        f.readLinkPos = r.u64();
        f.readIconPos = r.u64();
        f.readFirstIconPos = r.u64();
        f.name = r.string16();
        f.typeName = r.string16();
        if (v5) {
            f.originalChecksum = r.string16();
            f.expiration = r.i64();
        }
        if (!r.ok())
            return fail(QStringLiteral("truncated file record at %1").arg(at));
        // Header tail: up to the first sub-record.
        quint64 firstSub = f.readUnitsPos;
        for (quint64 p : {f.readRefsPos, f.readLinkPos})
            if (p && p < firstSub)
                firstSub = p;
        f.headerTail = tailTo(r, b.start + firstSub);

        if (refCount) {
            r.seek(qsizetype(b.start + f.readRefsPos));
            for (quint32 i = 0; i < refCount && r.ok(); ++i) {
                ViaReference ref;
                ref.id = AssetId::fromWire(r.bytes(16));
                ref.checksum = r.bytes(8).toByteArray();
                ref.type = r.u32();
                f.references.append(ref);
            }
        }
        quint64 linkAt = f.readLinkPos ? b.start + f.readLinkPos : 0;
        quint64 lastLinkEnd = 0;
        while (linkAt && r.ok()) {
            RecordBase lb;
            if (!readBase(r, linkAt, &lb) || lb.kind != KindLink)
                return fail(QStringLiteral("bad link-name record at %1").arg(linkAt));
            ViaLinkName ln;
            ln.read = {lb.start, lb.end, lb.next};
            ln.fileId = AssetId::fromWire(r.bytes(16));
            ln.folderId = AssetId::fromWire(r.bytes(16));
            ln.entryPoint = r.u8();
            ln.name = r.string16();
            ln.folderId2 = AssetId::fromWire(r.bytes(16));
            ln.tail = tailTo(r, lb.end);
            f.links.append(ln);
            lastLinkEnd = lb.end;
            linkAt = lb.next;
        }
        // Add-on count (and add-ons) between the link names and the units.
        if (lastLinkEnd && lastLinkEnd <= b.start + f.readUnitsPos) {
            r.seek(qsizetype(lastLinkEnd));
            f.addonBlock = tailTo(r, b.start + f.readUnitsPos);
        } else {
            f.addonBlock.clear();
        }

        quint64 unitAt = unitCount ? b.start + f.readUnitsPos : 0;
        while (unitAt && r.ok()) {
            RecordBase ub;
            if (!readBase(r, unitAt, &ub) || ub.kind != KindUnit)
                return fail(QStringLiteral("bad unit record at %1").arg(unitAt));
            ViaUnit u;
            u.read = {ub.start, ub.end, ub.next};
            u.index = r.u8();
            u.size = r.u32();
            const quint32 fragTablePos = r.u32();
            u.readTablePos = fragTablePos;
            const quint8 k = r.u8();
            for (quint8 i = 0; i < k && r.ok(); ++i)
                u.attributes.append(r.string16());
            r.seek(qsizetype(ub.start + fragTablePos));
            const quint16 nf = r.u16();
            for (quint16 i = 0; i < nf && r.ok(); ++i) {
                ViaUnit::Fragment fr;
                fr.index = r.u16();
                const quint32 len = r.u32();
                if (!r.has(len))
                    return fail(QStringLiteral("unit fragment runs past the end at %1").arg(r.pos()));
                fr.readOffset = quint64(r.pos());
                fr.data = slice(r.pos(), len);
                r.seek(r.pos() + len);
                u.fragments.append(fr);
            }
            u.tail = tailTo(r, ub.end);
            f.units.append(u);
            unitAt = ub.next;
        }
        if (!r.ok())
            return fail(QStringLiteral("truncated file record at %1").arg(at));
        a.files.append(f);
        at = b.next;
    }

    // Folder records (AR§6).
    at = h.firstFolder;
    guard = 0;
    while (at) {
        if (++guard > 10000000)
            return fail(QStringLiteral("folder list does not end"));
        RecordBase b;
        if (!readBase(r, at, &b) || b.kind != KindFolder)
            return fail(QStringLiteral("bad folder record at %1").arg(at));
        ViaFolder fo;
        fo.read = {b.start, b.end, b.next};
        fo.readBody = data.mid(qsizetype(b.start) + BaseSize, qsizetype(b.end - b.start) - BaseSize);
        fo.id = AssetId::fromWire(r.bytes(16));
        fo.parent = AssetId::fromWire(r.bytes(16));
        fo.entryPoint = r.u8();
        fo.name = r.string16();
        fo.owner = r.u16();
        fo.kind = r.u16();
        fo.created = r.i64();
        fo.modified = r.i64();
        fo.rights = r.u32();
        fo.keywordCount = r.u8();
        fo.addonCount = r.u16();
        fo.unknown = r.u8();
        if (v5)
            fo.expiration = r.i64();
        if (!r.ok() || quint64(r.pos()) > b.end)
            return fail(QStringLiteral("truncated folder record at %1").arg(at));
        fo.tail = tailTo(r, b.end);
        a.folders.append(fo);
        at = b.next;
    }

    // User records (AR§7): the password string exists in newer versions only;
    // take the variant that ends exactly at the record end.
    at = h.firstUser;
    guard = 0;
    while (at) {
        if (++guard > 1000000)
            return fail(QStringLiteral("user list does not end"));
        RecordBase b;
        if (!readBase(r, at, &b) || b.kind != KindUser)
            return fail(QStringLiteral("bad user record at %1").arg(at));
        const qsizetype bodyAt = r.pos();
        auto readUser = [&](bool withPassword, ViaUser *u) {
            r.seek(bodyAt);
            u->id = r.u32();
            u->groupId = r.u32();
            u->rights = r.u32();
            u->login = r.string16();
            u->hasPassword = withPassword;
            if (withPassword)
                u->password = r.string16();
            u->groupName = r.string16();
            u->fullName = r.string16();
            u->active = r.u8();
            return r.ok() && quint64(r.pos()) <= b.end;
        };
        ViaUser u;
        bool ok = readUser(true, &u) && quint64(r.pos()) == b.end;
        if (!ok) {
            ViaUser u2;
            if (readUser(false, &u2) && quint64(r.pos()) == b.end) {
                u = u2;
                ok = true;
            }
        }
        if (!ok) {
            r = ByteReader(data);
            if (!readUser(true, &u))
                return fail(QStringLiteral("bad user record at %1").arg(at));
        }
        u.tail = tailTo(r, b.end);
        u.read = {b.start, b.end, b.next};
        a.users.append(u);
        at = b.next;
    }

    // Comment (AR§8).
    if (h.comment) {
        RecordBase b;
        if (!readBase(r, h.comment, &b) || b.kind != KindComment)
            return fail(QStringLiteral("bad comment record at %1").arg(h.comment));
        ViaComment c;
        c.capacity = r.u16();
        c.text = r.string16();
        if (!r.ok() || quint64(r.pos()) > b.end)
            return fail(QStringLiteral("truncated comment record"));
        c.padding = tailTo(r, b.end);
        a.comment = c;
    }
    return a;
}

// --- writing -------------------------------------------------------------------

QList<QByteArray> ViaArchive::serializePieces() const
{
    QList<QByteArray> pieces;
    pieces.append(QByteArray()); // header, filled in at the end
    quint64 off = ViaHeader::Size;
    auto putPiece = [&pieces, &off](const QByteArray &b) {
        if (b.isEmpty())
            return;
        pieces.append(b);
        off += quint64(b.size());
    };
    const bool v5 = header.format == ViaHeader::Format5x;

    const quint64 firstFile = files.isEmpty() ? 0 : off;
    qint64 newest = 0;
    for (qsizetype fi = 0; fi < files.size(); ++fi) {
        const ViaFile &f = files[fi];
        newest = std::max(newest, f.modified);
        const quint64 start = off;
        // Sizes of the parts, to fill the positions.
        quint64 hdrSize = BaseSize + 108 + 2 + quint64(f.name.size()) + 2 + quint64(f.typeName.size());
        if (v5)
            hdrSize += 2 + quint64(f.originalChecksum.size()) + 8;
        hdrSize += quint64(f.headerTail.size());
        const quint64 refsPos = f.references.isEmpty() ? 0 : hdrSize;
        const quint64 linkPos = hdrSize + 28 * quint64(f.references.size());
        quint64 linksSize = 0;
        QList<quint64> linkSizes;
        for (const ViaLinkName &ln : f.links) {
            const quint64 s = BaseSize + 16 + 16 + 1 + 2 + quint64(ln.name.size()) + 16 + quint64(ln.tail.size());
            linkSizes.append(s);
            linksSize += s;
        }
        const quint64 unitsPos = linkPos + linksSize + quint64(f.addonBlock.size());
        QList<quint64> unitSizes;
        QList<quint64> unitHdrSizes;
        quint64 iconPos = 0, firstIconPos = 0;
        quint64 upos = unitsPos;
        for (const ViaUnit &u : f.units) {
            quint64 hs = BaseSize + 1 + 4 + 4 + 1;
            for (const QByteArray &attr : u.attributes)
                hs += 2 + quint64(attr.size());
            hs += 2 + 6 * quint64(u.fragments.size());
            const quint64 s = hs + quint64(u.dataSize()) + quint64(u.tail.size());
            unitHdrSizes.append(hs);
            unitSizes.append(s);
            if (u.name() == "Icon" && !iconPos)
                iconPos = upos;
            if (u.name().startsWith("Icon") && !firstIconPos)
                firstIconPos = upos;
            upos += s;
        }
        const quint64 recEnd = start + upos;
        const quint64 next = fi + 1 < files.size() ? recEnd : 0;

        ByteWriter w;
        writeBase(w, recEnd, next, KindFile);
        w.bytes(f.id.wire());
        w.bytes(f.checksum.left(8).leftJustified(8, '\0', true));
        w.u32(f.usage);
        w.u16(f.owner);
        w.u16(f.type);
        w.u32(f.rights);
        w.i64(f.created);
        w.i64(f.modified);
        w.u16(quint16(f.units.size()));
        w.u8(f.keywordCount);
        w.u8(f.zipped);
        w.u32(quint32(f.references.size()));
        w.u64(f.units.isEmpty() ? 0 : unitsPos);
        w.u64(refsPos);
        w.u64(0); // keywords
        w.u64(f.links.isEmpty() ? 0 : linkPos);
        w.u64(iconPos);
        w.u64(firstIconPos);
        w.string16(f.name);
        w.string16(f.typeName);
        if (v5) {
            w.string16(f.originalChecksum);
            w.i64(f.expiration);
        }
        w.bytes(f.headerTail);
        for (const ViaReference &ref : f.references) {
            w.bytes(ref.id.wire());
            w.bytes(ref.checksum.left(8).leftJustified(8, '\0', true));
            w.u32(ref.type);
        }
        quint64 lpos = start + linkPos;
        for (qsizetype li = 0; li < f.links.size(); ++li) {
            const ViaLinkName &ln = f.links[li];
            const quint64 lend = lpos + linkSizes[li];
            writeBase(w, lend, li + 1 < f.links.size() ? lend : 0, KindLink);
            w.bytes(ln.fileId.wire());
            w.bytes(ln.folderId.wire());
            w.u8(ln.entryPoint);
            w.string16(ln.name);
            w.bytes(ln.folderId2.wire());
            w.bytes(ln.tail);
            lpos = lend;
        }
        w.bytes(f.addonBlock);
        putPiece(w.data());

        quint64 uat = start + unitsPos;
        for (qsizetype ui = 0; ui < f.units.size(); ++ui) {
            const ViaUnit &u = f.units[ui];
            const quint64 uend = uat + unitSizes[ui] - quint64(u.tail.size());
            const quint64 unext = ui + 1 < f.units.size() ? uat + unitSizes[ui] : 0;
            ByteWriter uw;
            writeBase(uw, uend + quint64(u.tail.size()), unext, KindUnit);
            uw.u8(u.index);
            uw.u32(quint32(u.dataSize()));
            quint32 tablePos = BaseSize + 10;
            for (const QByteArray &attr : u.attributes)
                tablePos += 2 + quint32(attr.size());
            uw.u32(tablePos);
            uw.u8(quint8(u.attributes.size()));
            for (const QByteArray &attr : u.attributes)
                uw.string16(attr);
            uw.u16(quint16(u.fragments.size()));
            if (u.fragments.isEmpty()) {
                putPiece(uw.data());
            }
            for (qsizetype k = 0; k < u.fragments.size(); ++k) {
                uw.u16(u.fragments[k].index);
                uw.u32(quint32(u.fragments[k].data.size()));
                putPiece(uw.data());
                uw = ByteWriter();
                putPiece(u.fragments[k].data);
            }
            putPiece(u.tail);
            uat += unitSizes[ui];
        }
        Q_ASSERT(off == recEnd);
    }

    const quint64 firstFolder = folders.isEmpty() ? 0 : off;
    const bool v5f = v5;
    for (qsizetype i = 0; i < folders.size(); ++i) {
        const ViaFolder &fo = folders[i];
        ByteWriter w;
        writeBase(w, 0, 0, KindFolder);
        w.bytes(fo.id.wire());
        w.bytes(fo.parent.wire());
        w.u8(fo.entryPoint);
        w.string16(fo.name);
        w.u16(fo.owner);
        w.u16(fo.kind);
        w.i64(fo.created);
        w.i64(fo.modified);
        w.u32(fo.rights);
        w.u8(fo.keywordCount);
        w.u16(fo.addonCount);
        w.u8(fo.unknown);
        if (v5f)
            w.i64(fo.expiration);
        w.bytes(fo.tail);
        const quint64 end = off + quint64(w.size());
        w.patchU64(0, end);
        w.patchU64(8, i + 1 < folders.size() ? end : 0);
        putPiece(w.data());
    }

    const quint64 firstUser = users.isEmpty() ? 0 : off;
    for (qsizetype i = 0; i < users.size(); ++i) {
        const ViaUser &u = users[i];
        ByteWriter w;
        writeBase(w, 0, 0, KindUser);
        w.u32(u.id);
        w.u32(u.groupId);
        w.u32(u.rights);
        w.string16(u.login);
        if (u.hasPassword)
            w.string16(u.password);
        w.string16(u.groupName);
        w.string16(u.fullName);
        w.u8(u.active);
        w.bytes(u.tail);
        const quint64 end = off + quint64(w.size());
        w.patchU64(0, end);
        w.patchU64(8, i + 1 < users.size() ? end : 0);
        putPiece(w.data());
    }

    quint64 commentPos = 0;
    if (comment) {
        ByteWriter w;
        writeBase(w, 0, 0, KindComment);
        w.u16(comment->capacity);
        w.string16(comment->text);
        w.bytes(comment->padding);
        commentPos = off;
        w.patchU64(0, off + quint64(w.size()));
        putPiece(w.data());
    }

    // Header (AR§3); the checksum covers everything after it.
    PieceChecker pc(1024);
    for (qsizetype i = 1; i < pieces.size(); ++i)
        pc.feed(pieces[i]);
    const CheckValue cv = pc.finish();

    const ViaHeader &h = header;
    ByteWriter w;
    w.bytes(h.magic.left(8).leftJustified(8, '\0', true));
    w.u16(h.format);
    w.bytes(h.archiveVersion.raw);
    w.u64(off);
    w.u64(firstFolder ? firstFolder - firstFile : (firstFile ? off - firstFile : 0));
    w.u32(quint32(files.size()));
    w.i64(h.created);
    w.i64(h.modified);
    w.i64(h.newestFile ? h.newestFile : newest);
    w.u64(firstFile);
    w.u64(h.firstKeyword);
    w.u64(firstFolder);
    w.u64(firstUser);
    w.u64(h.firstFree);
    w.u64(commentPos);
    w.u64(h.extHeader);
    w.u64(h.quickInfo);
    w.u64(h.firstAddon);
    w.u16(h.userId);
    w.bytes(h.appIdentifier.left(8).leftJustified(8, '\0', true));
    w.bytes(h.serverVersion.raw);
    w.bytes(h.clientVersion.raw);
    w.bytes(h.appVersion.raw);
    w.bytes(cv.hiLoBytes());
    writePadded(w, h.userName, 64);
    writePadded(w, h.server, 256);
    writePadded(w, h.application, 64);
    writePadded(w, h.serverRoot, 256);
    pieces[0] = w.data();
    return pieces;
}

QByteArray ViaArchive::serialize() const
{
    const QList<QByteArray> pieces = serializePieces();
    QByteArray out;
    qsizetype n = 0;
    for (const QByteArray &p : pieces)
        n += p.size();
    out.reserve(n);
    for (const QByteArray &p : pieces)
        out += p;
    return out;
}

bool ViaArchive::write(QIODevice *dev) const
{
    for (const QByteArray &p : serializePieces())
        if (dev->write(p) != p.size())
            return false;
    return true;
}

// --- paths ---------------------------------------------------------------------

const ViaFolder *ViaArchive::folder(const AssetId &id) const
{
    for (const ViaFolder &f : folders)
        if (f.id == id && f.kind != 0)
            return &f;
    return nullptr;
}

QString ViaArchive::folderPath(const AssetId &id) const
{
    QStringList parts;
    AssetId cur = id;
    for (int guard = 0; guard < 256 && !cur.isNull(); ++guard) {
        const ViaFolder *f = folder(cur);
        if (!f)
            return {};
        parts.prepend(textFromBytes(f->name));
        cur = f->parent;
    }
    return parts.join(u'/');
}

QString ViaArchive::itemPath(const ViaFile &f, int link) const
{
    if (link >= f.links.size())
        return {};
    const ViaLinkName &ln = f.links[link];
    const QString dir = folderPath(ln.folderId);
    if (dir.isEmpty() && !ln.folderId.isNull())
        return {};
    return dir.isEmpty() ? textFromBytes(ln.name) : dir + u'/' + textFromBytes(ln.name);
}

} // namespace obc::codec

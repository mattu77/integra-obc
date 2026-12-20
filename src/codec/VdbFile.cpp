#include "VdbFile.h"

#include "Bytes.h"

#include <algorithm>

namespace obc::codec {

// --- VERSION -------------------------------------------------------------------

std::optional<VersionUnit> VersionUnit::parse(QByteArrayView bytes)
{
    VersionUnit v;
    const qsizetype nul = bytes.indexOf('\0');
    if (nul < 0)
        return std::nullopt;
    v.xml = bytes.first(nul).toByteArray();
    ByteReader r(bytes, nul + 1);
    const quint32 n = r.u32();
    if (!r.ok() || !r.has(qsizetype(n) * 20))
        return std::nullopt;
    for (quint32 i = 0; i < n; ++i) {
        Revision rev;
        rev.time = r.u32();
        rev.x = r.bytes(8).toByteArray();
        rev.userId = r.u32();
        rev.action = r.u32();
        v.revisions.append(rev);
    }
    const quint32 m = r.u32();
    for (quint32 i = 0; i < m && r.ok(); ++i) {
        Note note;
        note.time = r.u32();
        note.text = r.string16();
        note.terminator = r.u8();
        v.notes.append(note);
    }
    if (!r.ok())
        return std::nullopt;
    v.tail = r.bytes(r.remaining()).toByteArray();
    return v;
}

QString VersionUnit::lastVizVersion() const
{
    for (const Note &n : notes) {
        if (n.text.contains(";archive="))
            continue;
        QByteArray app, ver;
        for (const QByteArray &part : n.text.split(';')) {
            const QByteArray t = part.trimmed();
            if (t.startsWith("app="))
                app = t.mid(4).trimmed();
            else if (t.startsWith("ver="))
                ver = t.mid(4).trimmed();
        }
        if (app.compare("viz", Qt::CaseInsensitive) == 0 && !ver.isEmpty())
            return QString::fromLatin1(ver);
    }
    return {};
}

QString VersionUnit::lastVizVersion(QByteArrayView unitBytes)
{
    const auto v = parse(unitBytes);
    return v ? v->lastVizVersion() : QString();
}

QByteArray VersionUnit::serialize() const
{
    ByteWriter w;
    w.bytes(xml);
    w.u8(0);
    w.u32(quint32(revisions.size()));
    for (const Revision &rev : revisions) {
        w.u32(rev.time);
        QByteArray x = rev.x.left(8);
        x.resize(8, '\0');
        w.bytes(x);
        w.u32(rev.userId);
        w.u32(rev.action);
    }
    w.u32(quint32(notes.size()));
    for (const Note &note : notes) {
        w.u32(note.time);
        w.string16(note.text);
        w.u8(note.terminator);
    }
    w.bytes(tail);
    return w.data();
}

VersionUnit VersionUnit::fresh(const QByteArray &xml, quint32 time, quint32 userId, const QByteArray &noteText)
{
    VersionUnit v;
    v.xml = xml;
    Revision rev;
    rev.time = time;
    rev.userId = userId;
    rev.action = 0x10000300; // created by save
    v.revisions.append(rev);
    Note note;
    note.time = time;
    note.text = noteText;
    v.notes.append(note);
    return v;
}

// --- VdbUnit -------------------------------------------------------------------

QByteArray VdbUnit::attribute(quint16 key) const
{
    for (const Attribute &a : attributes)
        if (a.key == key)
            return a.value;
    return {};
}

// --- VdbFile -------------------------------------------------------------------

bool VdbFile::looksLikeBlob(QByteArrayView bytes)
{
    return bytes.size() >= VdbHeader::Size && readU32(bytes.data()) == 20 && readU32(bytes.data() + 4) == VdbHeader::Size;
}

std::optional<VdbFile> VdbFile::parse(QByteArrayView bytes, QString *error)
{
    auto fail = [error](const QString &msg) -> std::optional<VdbFile> {
        if (error)
            *error = msg;
        return std::nullopt;
    };
    if (!looksLikeBlob(bytes))
        return fail(QStringLiteral("not an asset blob (header format/size)"));
    VdbFile f;
    f.m_fileSize = bytes.size();
    f.m_header = bytes.first(VdbHeader::Size).toByteArray();
    f.m_dirOffset = f.headerU32(VdbHeader::DirectoryOffset);
    f.m_linkOffset = f.headerU32(VdbHeader::LinkListsOffset);
    const quint32 lastCount = f.headerU32(VdbHeader::LastCountOffset);
    f.m_logicalEnd = qsizetype(lastCount) + 4;
    if (f.m_logicalEnd > bytes.size() || f.m_dirOffset >= bytes.size() || f.m_linkOffset >= bytes.size())
        return fail(QStringLiteral("header offsets past the end of the file"));

    // Attribute table (V§4.1).
    ByteReader r(bytes, VdbHeader::Size);
    const quint16 count = r.u16();
    for (quint16 i = 0; i < count && r.ok(); ++i) {
        VdbUnit u;
        u.index = r.u16();
        const quint16 na = r.u16();
        for (quint16 k = 0; k < na && r.ok(); ++k) {
            VdbUnit::Attribute a;
            a.key = r.u16();
            a.value = r.string32();
            u.attributes.append(a);
        }
        f.m_units.append(u);
    }
    if (!r.ok())
        return fail(QStringLiteral("truncated unit attribute table"));
    const qsizetype attrEnd = r.pos();

    // Directory (V§4.2).
    r.seek(f.m_dirOffset);
    // The directory normally lists every unit of the attribute table in the
    // same order (V§4.2). Some old blobs list fewer; the others are then
    // treated as empty (QUESTIONS.md, C-I1).
    const quint16 dirCount = r.u16();
    for (VdbUnit &u : f.m_units)
        u.framed = !u.isVersion();
    for (quint16 i = 0; i < dirCount && r.ok(); ++i) {
        const quint16 index = r.u16();
        const quint32 nf = r.u32();
        auto it = std::find_if(f.m_units.begin(), f.m_units.end(), [index](const VdbUnit &u) { return u.index == index; });
        if (it == f.m_units.end())
            return fail(QStringLiteral("directory names unknown unit %1").arg(index));
        it->inDirectory = true;
        f.m_dirOrder.append(index);
        if (!r.has(qsizetype(nf) * 13))
            return fail(QStringLiteral("truncated directory"));
        for (quint32 k = 0; k < nf; ++k) {
            VdbFragment fr;
            fr.index = r.u32();
            fr.size = r.u32();
            fr.offset = r.u32();
            fr.framed = r.u8();
            if (qsizetype(fr.offset) + fr.size > bytes.size())
                return fail(QStringLiteral("fragment of unit %1 runs past the end").arg(index));
            it->fragments.append(fr);
            it->bytes.append(bytes.sliced(fr.offset, fr.size));
        }
        it->framed = nf == 0 ? !it->isVersion() : it->fragments.first().framed != 0;
    }
    if (!r.ok())
        return fail(QStringLiteral("truncated directory"));
    const qsizetype dirEnd = r.pos();

    // Link lists (V§6): four counted lists; the last count is at header[0x0C].
    r.seek(f.m_linkOffset);
    for (int l = 0; l < 4 && r.ok(); ++l) {
        const quint32 n = r.u32();
        if (!r.has(qsizetype(n) * 16))
            return fail(QStringLiteral("truncated link list %1").arg(l));
        for (quint32 k = 0; k < n; ++k)
            f.m_links[size_t(l)].append(AssetId::fromWire(r.bytes(16)));
    }
    if (!r.ok())
        return fail(QStringLiteral("truncated link lists"));

    // Layout check: fragments contiguous in unit order from the end of the
    // attribute table; anything up to the directory is the gap (V§2).
    qsizetype pos = attrEnd;
    for (const VdbUnit &u : std::as_const(f.m_units))
        for (const VdbFragment &fr : u.fragments) {
            if (qsizetype(fr.offset) != pos)
                f.m_standardLayout = false;
            pos = qsizetype(fr.offset) + fr.size;
        }
    if (pos > qsizetype(f.m_dirOffset) || dirEnd != qsizetype(f.m_linkOffset))
        f.m_standardLayout = false;
    if (f.m_standardLayout)
        f.m_gapBeforeDir = bytes.sliced(pos, qsizetype(f.m_dirOffset) - pos).toByteArray();
    f.m_source = bytes.first(f.m_logicalEnd).toByteArray();
    return f;
}

quint32 VdbFile::headerU32(int off) const
{
    return readU32(m_header.constData() + off);
}

quint16 VdbFile::headerU16(int off) const
{
    return readU16(m_header.constData() + off);
}

void VdbFile::setHeaderU32(int off, quint32 v)
{
    writeU32(m_header.data() + off, v);
}

void VdbFile::setHeaderU16(int off, quint16 v)
{
    m_header[off] = char(v & 0xff);
    m_header[off + 1] = char(v >> 8);
}

AssetId VdbFile::id() const
{
    return AssetId::fromWire(QByteArrayView(m_header).sliced(VdbHeader::Id, 16));
}

void VdbFile::setId(const AssetId &id)
{
    m_header.replace(VdbHeader::Id, 16, id.wire());
}

QByteArray VdbFile::name() const
{
    const quint32 n = std::min<quint32>(headerU32(VdbHeader::NameLength), 256);
    return m_header.mid(VdbHeader::Name, qsizetype(n));
}

void VdbFile::setName(const QByteArray &name)
{
    const QByteArray n = name.left(256);
    setHeaderU32(VdbHeader::NameLength, quint32(n.size()));
    QByteArray field = n;
    field.resize(256, '\0');
    m_header.replace(VdbHeader::Name, 256, field);
}

const VdbUnit *VdbFile::unit(const QByteArray &name) const
{
    for (const VdbUnit &u : m_units)
        if (u.name() == name)
            return &u;
    return nullptr;
}

VdbUnit *VdbFile::unit(const QByteArray &name)
{
    for (VdbUnit &u : m_units)
        if (u.name() == name)
            return &u;
    return nullptr;
}

CheckValue VdbFile::computeChecksum() const
{
    QList<const VdbUnit *> order;
    for (const VdbUnit &u : m_units)
        order.append(&u);
    std::stable_sort(order.begin(), order.end(), [](const VdbUnit *a, const VdbUnit *b) { return a->index < b->index; });
    CheckValue cv;
    for (const VdbUnit *u : std::as_const(order))
        if (!u->isVersion())
            cv.stepPieces(u->bytes, BlockFraming::FragmentSize);
    // V§7: then one step per reference of link list 2, in order, over the
    // referenced blob's name (the 32 upper-case hex digits of its id, V§1).
    for (const AssetId &r : m_links[2])
        cv.step(r.toFileName().toLatin1());
    return cv;
}

bool VdbFile::checksumMatches() const
{
    const CheckValue cv = computeChecksum();
    return cv.lo() == storedChecksumLo() && cv.hi() == storedChecksumHi();
}

QByteArray VdbFile::serializeAttributeTable(const QList<VdbUnit> &units)
{
    ByteWriter w;
    w.u16(quint16(units.size()));
    for (const VdbUnit &u : units) {
        w.u16(u.index);
        w.u16(quint16(u.attributes.size()));
        for (const VdbUnit::Attribute &a : u.attributes) {
            w.u16(a.key);
            w.string32(a.value);
        }
    }
    return w.data();
}

namespace {

// `order`: unit indices in directory order (all units when empty).
void writeDirectory(ByteWriter &w, const QList<VdbUnit> &units, const QList<QList<VdbFragment>> &frags,
                    const QList<quint16> &order = {})
{
    QList<qsizetype> pos;
    if (order.isEmpty()) {
        for (qsizetype i = 0; i < units.size(); ++i)
            pos.append(i);
    } else {
        for (quint16 idx : order)
            for (qsizetype i = 0; i < units.size(); ++i)
                if (units[i].index == idx) {
                    pos.append(i);
                    break;
                }
    }
    w.u16(quint16(pos.size()));
    for (qsizetype i : std::as_const(pos)) {
        w.u16(units[i].index);
        w.u32(quint32(frags[i].size()));
        for (const VdbFragment &fr : frags[i]) {
            w.u32(fr.index);
            w.u32(fr.size);
            w.u32(fr.offset);
            w.u8(fr.framed);
        }
    }
}

void writeLinks(ByteWriter &w, const std::array<QList<AssetId>, 4> &links, qsizetype *lastCount)
{
    for (int l = 0; l < 4; ++l) {
        if (l == 3)
            *lastCount = w.size();
        w.u32(quint32(links[size_t(l)].size()));
        for (const AssetId &id : links[size_t(l)])
            w.bytes(id.wire());
    }
}

} // namespace

QByteArray VdbFile::reassemble(bool preserveLayout) const
{
    if (preserveLayout) {
        // Known regions written over the source bytes; the gaps keep their bytes.
        QByteArray out = m_source;
        auto put = [&out](qsizetype at, const QByteArray &b) {
            if (at + b.size() > out.size())
                out.resize(at + b.size(), '\0');
            out.replace(at, b.size(), b);
        };
        put(0, m_header);
        put(VdbHeader::Size, serializeAttributeTable(m_units));
        QList<QList<VdbFragment>> frags;
        for (const VdbUnit &u : m_units) {
            qsizetype pos = 0;
            for (const VdbFragment &fr : u.fragments) {
                put(fr.offset, u.bytes.mid(pos, fr.size));
                pos += fr.size;
            }
            frags.append(u.fragments);
        }
        ByteWriter dir;
        writeDirectory(dir, m_units, frags, m_dirOrder);
        put(m_dirOffset, dir.data());
        ByteWriter links;
        qsizetype last = 0;
        writeLinks(links, m_links, &last);
        put(m_linkOffset, links.data());
        return out;
    }

    ByteWriter w;
    w.bytes(m_header);
    w.bytes(serializeAttributeTable(m_units));
    QList<QList<VdbFragment>> frags;
    for (const VdbUnit &u : m_units) {
        QList<VdbFragment> fl;
        qsizetype pos = 0;
        for (const VdbFragment &orig : u.fragments) {
            VdbFragment fr = orig;
            fr.offset = quint32(w.size());
            w.bytes(QByteArrayView(u.bytes).sliced(pos, fr.size));
            pos += fr.size;
            fl.append(fr);
        }
        frags.append(fl);
    }
    w.bytes(m_gapBeforeDir);
    const qsizetype dirOff = w.size();
    writeDirectory(w, m_units, frags, m_dirOrder);
    const qsizetype linkOff = w.size();
    qsizetype last = 0;
    ByteWriter links;
    writeLinks(links, m_links, &last);
    w.bytes(links.data());
    QByteArray out = w.data();
    writeU32(out.data() + VdbHeader::DirectoryOffset, quint32(dirOff));
    writeU32(out.data() + VdbHeader::LinkListsOffset, quint32(linkOff));
    writeU32(out.data() + VdbHeader::LastCountOffset, quint32(linkOff + last));
    return out;
}

QByteArray VdbFile::write(bool clearUninitialised) const
{
    QByteArray header = m_header;
    if (clearUninitialised) {
        auto zero = [&header](int off, int len) { header.replace(off, len, QByteArray(len, '\0')); };
        zero(0x046, 40);
        const int n = int(std::min<quint32>(headerU32(VdbHeader::NameLength), 256));
        zero(VdbHeader::Name + n, 256 - n);
        zero(0x194, VdbHeader::Size - 0x194);
    }
    header.replace(VdbHeader::RecordFormat, 4, QByteArray("\x01\x00\x01\x03", 4));
    writeU32(header.data() + VdbHeader::Format, 20);
    writeU32(header.data() + VdbHeader::HeaderSize, VdbHeader::Size);

    ByteWriter w;
    w.bytes(header);
    w.bytes(serializeAttributeTable(m_units));
    QList<QList<VdbFragment>> frags;
    quint32 total = 0;
    for (const VdbUnit &u : m_units) {
        QList<VdbFragment> fl;
        for (qsizetype pos = 0, k = 0; pos < u.bytes.size(); pos += BlockFraming::FragmentSize, ++k) {
            VdbFragment fr;
            fr.index = quint32(k);
            fr.size = quint32(std::min<qsizetype>(BlockFraming::FragmentSize, u.bytes.size() - pos));
            fr.offset = quint32(w.size());
            fr.framed = u.framed ? 1 : 0;
            w.bytes(QByteArrayView(u.bytes).sliced(pos, fr.size));
            fl.append(fr);
        }
        total += quint32(u.bytes.size());
        frags.append(fl);
    }
    const qsizetype dirOff = w.size();
    writeDirectory(w, m_units, frags);
    const qsizetype linkOff = w.size();
    qsizetype last = 0;
    ByteWriter links;
    writeLinks(links, m_links, &last);
    w.bytes(links.data());
    QByteArray out = w.data();
    char *h = out.data();
    writeU32(h + VdbHeader::DirectoryOffset, quint32(dirOff));
    writeU32(h + VdbHeader::LinkListsOffset, quint32(linkOff));
    writeU32(h + VdbHeader::LastCountOffset, quint32(linkOff + last));
    writeU32(h + VdbHeader::Size1, total);
    writeU32(h + VdbHeader::Size2, total);
    const CheckValue cv = computeChecksum();
    writeU32(h + VdbHeader::Checksum, cv.lo());
    writeU32(h + VdbHeader::Checksum + 4, cv.hi());
    return out;
}

} // namespace obc::codec

#include "Describe.h"

#include "Bytes.h"

#include <QCryptographicHash>
#include <QJsonArray>

namespace obc::codec {

namespace {

QString sha256(QByteArrayView b)
{
    return QString::fromLatin1(QCryptographicHash::hash(b, QCryptographicHash::Sha256).toHex());
}

QJsonArray idList(const QList<AssetId> &ids)
{
    QJsonArray a;
    for (const AssetId &id : ids)
        a.append(id.toHex());
    return a;
}

QJsonArray latin1List(const QList<QByteArray> &l)
{
    QJsonArray a;
    for (const QByteArray &b : l)
        a.append(QString::fromLatin1(b));
    return a;
}

} // namespace

QString hexU32(quint32 v, int width)
{
    return QStringLiteral("0x%1").arg(v, width, 16, QLatin1Char('0'));
}

QString spacedHex(QByteArrayView b)
{
    return QString::fromLatin1(b.toByteArray().toHex(' '));
}

QJsonObject describeVdb(const VdbFile &v, QByteArrayView source)
{
    QJsonObject o;
    if (!source.isEmpty()) {
        o[QStringLiteral("file_size")] = qint64(source.size());
        o[QStringLiteral("sha256")] = sha256(source);
    }
    o[QStringLiteral("logical_end")] = qint64(v.logicalEnd());
    QJsonObject h;
    h[QStringLiteral("header_format")] = qint64(v.headerU32(VdbHeader::Format));
    h[QStringLiteral("header_size")] = qint64(v.headerU32(VdbHeader::HeaderSize));
    h[QStringLiteral("directory_offset")] = qint64(v.headerU32(VdbHeader::DirectoryOffset));
    h[QStringLiteral("last_list_count_offset")] = qint64(v.headerU32(VdbHeader::LastCountOffset));
    h[QStringLiteral("link_lists_offset")] = qint64(v.headerU32(VdbHeader::LinkListsOffset));
    h[QStringLiteral("record_format")] = spacedHex(v.recordFormat());
    h[QStringLiteral("id_wire")] = v.id().toHex();
    h[QStringLiteral("created")] = qint64(v.created());
    h[QStringLiteral("rights")] = hexU32(v.rights(), 4);
    h[QStringLiteral("size")] = qint64(v.headerU32(VdbHeader::Size1));
    h[QStringLiteral("owner")] = v.owner();
    h[QStringLiteral("name")] = QString::fromLatin1(v.name());
    h[QStringLiteral("type")] = v.type();
    h[QStringLiteral("checksum_lo")] = hexU32(v.storedChecksumLo());
    h[QStringLiteral("checksum_hi")] = hexU32(v.storedChecksumHi());
    h[QStringLiteral("modified")] = qint64(v.modified());
    h[QStringLiteral("time_0x18c")] = qint64(v.headerU32(VdbHeader::Time18C));
    h[QStringLiteral("time_0x190")] = qint64(v.headerU32(VdbHeader::Time190));
    o[QStringLiteral("header")] = h;

    QJsonArray units;
    for (const VdbUnit &u : v.units()) {
        QJsonObject uo;
        uo[QStringLiteral("index")] = u.index;
        QJsonArray attrs;
        for (const VdbUnit::Attribute &a : u.attributes)
            attrs.append(QString::fromLatin1(a.value));
        uo[QStringLiteral("attributes")] = attrs;
        uo[QStringLiteral("size")] = qint64(u.bytes.size());
        QJsonArray frags;
        for (const VdbFragment &f : u.fragments)
            frags.append(QJsonObject{{QStringLiteral("index"), qint64(f.index)},
                                     {QStringLiteral("size"), qint64(f.size)},
                                     {QStringLiteral("offset"), qint64(f.offset)},
                                     {QStringLiteral("framed"), int(f.framed)}});
        uo[QStringLiteral("fragments")] = frags;
        uo[QStringLiteral("sha256")] = sha256(u.bytes);
        if (u.framed && !u.bytes.isEmpty()) {
            const UnframeResult r = BlockFraming::unframe(u.bytes);
            QJsonArray blocks;
            for (const FrameBlock &b : r.blocks)
                blocks.append(QJsonObject{{QStringLiteral("block_len"), qint64(b.blockLen)},
                                          {QStringLiteral("raw_len"), qint64(b.rawLen)},
                                          {QStringLiteral("kind"), b.stored ? QStringLiteral("stored") : QStringLiteral("zlib")}});
            uo[QStringLiteral("blocks")] = blocks;
            if (r.ok) {
                uo[QStringLiteral("decoded_size")] = qint64(r.raw.size());
                uo[QStringLiteral("decoded_sha256")] = sha256(r.raw);
            }
        }
        units.append(uo);
    }
    o[QStringLiteral("units")] = units;
    o[QStringLiteral("link_lists")] = QJsonObject{{QStringLiteral("folders"), idList(v.links()[0])},
                                                  {QStringLiteral("referenced_by"), idList(v.links()[1])},
                                                  {QStringLiteral("references"), idList(v.links()[2])},
                                                  {QStringLiteral("list3"), idList(v.links()[3])}};
    const CheckValue cv = v.computeChecksum();
    o[QStringLiteral("checksum_computed")] = QJsonObject{{QStringLiteral("lo"), hexU32(cv.lo())}, {QStringLiteral("hi"), hexU32(cv.hi())}};
    o[QStringLiteral("checksum_matches_stored")] = v.checksumMatches();
    return o;
}

QJsonObject describeVia(const ViaArchive &a, QByteArrayView source)
{
    QJsonObject o;
    if (!source.isEmpty()) {
        o[QStringLiteral("size")] = qint64(source.size());
        o[QStringLiteral("sha256")] = sha256(source);
        const CheckValue cv = ViaArchive::computeHeaderChecksum(source);
        o[QStringLiteral("header_checksum_computed")] =
            QJsonObject{{QStringLiteral("lo"), hexU32(cv.lo())}, {QStringLiteral("hi"), hexU32(cv.hi())}};
    }
    const ViaHeader &h = a.header;
    QJsonObject ho;
    ho[QStringLiteral("magic")] = QString::fromLatin1(h.magic);
    ho[QStringLiteral("hdrsize")] = h.format;
    ho[QStringLiteral("archive_version")] = h.archiveVersion.toString();
    ho[QStringLiteral("total_file_size")] = qint64(h.totalFileSize);
    ho[QStringLiteral("total_data_size")] = qint64(h.totalDataSize);
    ho[QStringLiteral("nfiles")] = qint64(h.fileCount);
    ho[QStringLiteral("created")] = h.created;
    ho[QStringLiteral("modified")] = h.modified;
    ho[QStringLiteral("newest_file")] = h.newestFile;
    ho[QStringLiteral("first_file")] = qint64(h.firstFile);
    ho[QStringLiteral("first_keyword")] = qint64(h.firstKeyword);
    ho[QStringLiteral("first_path")] = qint64(h.firstFolder);
    ho[QStringLiteral("first_user")] = qint64(h.firstUser);
    ho[QStringLiteral("first_free")] = qint64(h.firstFree);
    ho[QStringLiteral("comment")] = qint64(h.comment);
    ho[QStringLiteral("ext_header")] = qint64(h.extHeader);
    ho[QStringLiteral("quickinfo")] = qint64(h.quickInfo);
    ho[QStringLiteral("first_addon")] = qint64(h.firstAddon);
    ho[QStringLiteral("user_id")] = h.userId;
    ho[QStringLiteral("app_identifier")] = QString::fromLatin1(h.appIdentifier.toHex());
    ho[QStringLiteral("server_version")] = h.serverVersion.toString();
    ho[QStringLiteral("client_version")] = h.clientVersion.toString();
    ho[QStringLiteral("app_version")] = h.appVersion.toString();
    ho[QStringLiteral("crc64")] = QString::fromLatin1(h.checksum.toHex());
    ho[QStringLiteral("strings")] = QJsonArray{QString::fromLatin1(h.userName.trimmed()), QString::fromLatin1(h.server.trimmed()),
                                              QString::fromLatin1(h.application.trimmed()),
                                              QString::fromLatin1(h.serverRoot.trimmed())};
    ho[QStringLiteral("end_of_strings")] = ViaHeader::Size;
    o[QStringLiteral("header")] = ho;
    o[QStringLiteral("header_checksum_stored_bytes")] = QString::fromLatin1(h.checksum.toHex());

    QJsonArray files;
    for (const ViaFile &f : a.files) {
        QJsonObject fo;
        fo[QStringLiteral("record")] = qint64(f.read.at);
        fo[QStringLiteral("end")] = qint64(f.read.end);
        fo[QStringLiteral("next")] = qint64(f.read.next);
        fo[QStringLiteral("id_wire")] = f.id.toHex();
        fo[QStringLiteral("checksum_bytes")] = QString::fromLatin1(f.checksum.toHex());
        fo[QStringLiteral("usage")] = hexU32(f.usage);
        fo[QStringLiteral("owner")] = f.owner;
        fo[QStringLiteral("type")] = f.type;
        fo[QStringLiteral("rights")] = QStringLiteral("0x%1").arg(f.rights, 0, 16);
        fo[QStringLiteral("created")] = f.created;
        fo[QStringLiteral("modified")] = f.modified;
        fo[QStringLiteral("unit_count")] = f.readUnitCount;
        fo[QStringLiteral("keyword_count")] = f.keywordCount;
        fo[QStringLiteral("zipped")] = f.zipped;
        fo[QStringLiteral("reference_count")] = qint64(f.readRefCount);
        fo[QStringLiteral("positions")] = QJsonObject{{QStringLiteral("units"), qint64(f.readUnitsPos)},
                                                      {QStringLiteral("references"), qint64(f.readRefsPos)},
                                                      {QStringLiteral("keywords"), qint64(f.readKeywordsPos)},
                                                      {QStringLiteral("first_link"), qint64(f.readLinkPos)},
                                                      {QStringLiteral("icon"), qint64(f.readIconPos)},
                                                      {QStringLiteral("first_icon"), qint64(f.readFirstIconPos)}};
        fo[QStringLiteral("name")] = QString::fromLatin1(f.name);
        fo[QStringLiteral("type_name")] = QString::fromLatin1(f.typeName);
        fo[QStringLiteral("path")] = a.itemPath(f);
        QJsonArray refs;
        for (const ViaReference &r : f.references)
            refs.append(QJsonObject{{QStringLiteral("id_wire"), r.id.toHex()},
                                    {QStringLiteral("checksum_bytes"), QString::fromLatin1(r.checksum.toHex())},
                                    {QStringLiteral("type"), qint64(r.type)}});
        fo[QStringLiteral("references")] = refs;
        QJsonArray links;
        for (const ViaLinkName &l : f.links)
            links.append(QJsonObject{{QStringLiteral("record"), qint64(l.read.at)},
                                     {QStringLiteral("end"), qint64(l.read.end)},
                                     {QStringLiteral("next"), qint64(l.read.next)},
                                     {QStringLiteral("folder"), l.folderId.toHex()},
                                     {QStringLiteral("entry_point"), l.entryPoint},
                                     {QStringLiteral("name"), QString::fromLatin1(l.name)}});
        fo[QStringLiteral("links")] = links;
        QJsonArray units;
        for (const ViaUnit &u : f.units) {
            QJsonObject uo;
            uo[QStringLiteral("record")] = qint64(u.read.at);
            uo[QStringLiteral("end")] = qint64(u.read.end);
            uo[QStringLiteral("next")] = qint64(u.read.next);
            uo[QStringLiteral("index")] = u.index;
            uo[QStringLiteral("size")] = qint64(u.size);
            uo[QStringLiteral("fragment_table_pos")] = qint64(u.readTablePos);
            uo[QStringLiteral("attributes")] = latin1List(u.attributes);
            QJsonArray frags;
            for (const ViaUnit::Fragment &fr : u.fragments)
                frags.append(QJsonObject{{QStringLiteral("index"), fr.index},
                                         {QStringLiteral("size"), qint64(fr.data.size())},
                                         {QStringLiteral("data_offset"), qint64(fr.readOffset)}});
            uo[QStringLiteral("fragments")] = frags;
            uo[QStringLiteral("sha256")] = sha256(u.bytes());
            units.append(uo);
        }
        fo[QStringLiteral("units")] = units;
        files.append(fo);
    }
    o[QStringLiteral("files")] = files;
    QJsonArray folders;
    for (const ViaFolder &f : a.folders)
        folders.append(QJsonObject{{QStringLiteral("record"), qint64(f.read.at)},
                                   {QStringLiteral("end"), qint64(f.read.end)},
                                   {QStringLiteral("next"), qint64(f.read.next)},
                                   {QStringLiteral("raw_after_kind"), spacedHex(f.readBody)},
                                   {QStringLiteral("name"), textFromBytes(f.name)},
                                   {QStringLiteral("id"), f.id.toHex()},
                                   {QStringLiteral("parent"), f.parent.toHex()},
                                   {QStringLiteral("kind"), f.kind}});
    o[QStringLiteral("folders")] = folders;
    QJsonArray users;
    for (const ViaUser &u : a.users)
        users.append(QJsonObject{{QStringLiteral("id"), qint64(u.id)},
                                 {QStringLiteral("i2"), qint64(u.groupId)},
                                 {QStringLiteral("rights"), qint64(u.rights)},
                                 {QStringLiteral("name"), QString::fromLatin1(u.login)},
                                 {QStringLiteral("group_name"), QString::fromLatin1(u.groupName)},
                                 {QStringLiteral("full_name"), QString::fromLatin1(u.fullName)},
                                 {QStringLiteral("has_password_field"), u.hasPassword}});
    o[QStringLiteral("users")] = users;
    if (a.comment)
        o[QStringLiteral("comment_text")] = QString::fromLatin1(a.comment->text);
    return o;
}

} // namespace obc::codec

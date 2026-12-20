// Asset-server blob `<GUID>.vdb` (specs/format/vdb-container.md, cited V§n)
// and the `VERSION` unit (V§5.5).
#pragma once

#include "AssetId.h"
#include "BlockFraming.h"

#include <QByteArray>
#include <QList>
#include <QString>

#include <array>
#include <optional>

namespace obc::codec {

// VERSION unit (not block-framed, V§5.5).
struct VersionUnit {
    struct Revision {
        quint32 time = 0;
        QByteArray x = QByteArray(8, '\0'); // unknown 8 bytes (C-V5)
        quint32 userId = 0;
        quint32 action = 0;
    };
    struct Note {
        quint32 time = 0;
        QByteArray text; // e.g. "app=viz;ver=5.3.0.60024"
        quint8 terminator = 0;
    };
    QByteArray xml; // without the NUL
    QList<Revision> revisions;
    QList<Note> notes;
    QByteArray tail; // bytes after the last note (none in the samples)

    static std::optional<VersionUnit> parse(QByteArrayView bytes);
    QByteArray serialize() const;
    // A fresh unit for a new file as V§5.5 describes for writers.
    static VersionUnit fresh(const QByteArray &xml, quint32 time, quint32 userId, const QByteArray &note);
    // The version of the newest note Viz itself wrote ("app=viz;ver=3.14.2.91637" →
    // "3.14.2.91637"; notes are newest first), skipping archive-import notes (";archive=") and
    // every other application's, OBC's included (OBC stores a scene as commanded, not its
    // plugins' results). Empty: no such note (RX§1.5.7 item 3).
    QString lastVizVersion() const;
    static QString lastVizVersion(QByteArrayView unitBytes);
};

struct VdbFragment {
    quint32 index = 0;
    quint32 size = 0;
    quint32 offset = 0;
    quint8 framed = 1;
};

struct VdbUnit {
    struct Attribute {
        quint16 key = 0;
        QByteArray value; // Latin-1
    };
    quint16 index = 0;
    QList<Attribute> attributes;
    QList<VdbFragment> fragments; // as read (offsets of the source file)
    QByteArray bytes;             // the unit's stored bytes, fragments concatenated
    bool framed = true;           // from the directory (VERSION: 0)
    bool inDirectory = false;     // listed in the unit directory (as read)

    QByteArray attribute(quint16 key) const;
    QByteArray name() const { return attribute(0); }
    QByteArray parameter() const { return attribute(1); }
    bool isVersion() const { return name() == "VERSION"; }
};

// Header field offsets (V§3).
namespace VdbHeader {
constexpr int Size = 668;
constexpr int Format = 0x000, HeaderSize = 0x004, DirectoryOffset = 0x008, LastCountOffset = 0x00C,
              LinkListsOffset = 0x010, RecordFormat = 0x014, Id = 0x018, Created = 0x028, Rights = 0x02C,
              Size1 = 0x02E, Owner = 0x032, NameLength = 0x06E, Name = 0x072, Type = 0x172,
              Checksum = 0x174, Modified = 0x17E, One = 0x182, Size2 = 0x184, Time18C = 0x18C, Time190 = 0x190;
} // namespace VdbHeader

class VdbFile
{
public:
    enum LinkList { FolderLinks = 0, ReferencedBy = 1, References = 2, List3 = 3 };

    // Parses a blob. Never rejects on a checksum mismatch (V§7).
    static std::optional<VdbFile> parse(QByteArrayView bytes, QString *error = nullptr);
    // True if the bytes look like a blob (header format 20, size 668).
    static bool looksLikeBlob(QByteArrayView bytes);

    // Header accessors (the raw 668 bytes are kept, see header()).
    quint32 headerU32(int off) const;
    quint16 headerU16(int off) const;
    AssetId id() const;
    QByteArray name() const;
    quint16 type() const { return headerU16(VdbHeader::Type); }
    quint32 created() const { return headerU32(VdbHeader::Created); }
    quint32 modified() const { return headerU32(VdbHeader::Modified); }
    quint16 owner() const { return headerU16(VdbHeader::Owner); }
    quint16 rights() const { return headerU16(VdbHeader::Rights); }
    quint32 storedChecksumLo() const { return headerU32(VdbHeader::Checksum); }
    quint32 storedChecksumHi() const { return headerU32(VdbHeader::Checksum + 4); }
    QByteArray recordFormat() const { return m_header.mid(VdbHeader::RecordFormat, 4); }

    const QByteArray &header() const { return m_header; }
    QByteArray &header() { return m_header; }
    void setHeaderU32(int off, quint32 v);
    void setHeaderU16(int off, quint16 v);
    void setId(const AssetId &id);
    void setName(const QByteArray &name); // also clears the rest of the 256-byte field

    QList<VdbUnit> &units() { return m_units; }
    const QList<VdbUnit> &units() const { return m_units; }
    const VdbUnit *unit(const QByteArray &name) const;
    VdbUnit *unit(const QByteArray &name);
    std::array<QList<AssetId>, 4> &links() { return m_links; }
    const std::array<QList<AssetId>, 4> &links() const { return m_links; }

    qsizetype fileSize() const { return m_fileSize; }
    qsizetype logicalEnd() const { return m_logicalEnd; }
    // Bytes between the last unit payload and the directory (old in-place rewrites, V§2).
    const QByteArray &gapBeforeDirectory() const { return m_gapBeforeDir; }
    // True if the payload fragments are contiguous, in unit order, right after
    // the attribute table (the layout reassemble(false) reproduces).
    bool hasStandardLayout() const { return m_standardLayout; }

    // The check value of V§7 over the current unit bytes.
    CheckValue computeChecksum() const;
    bool checksumMatches() const;

    // Re-assembles the parsed parts as V§9 describes: the original header,
    // the attribute table, the unit bytes in unit order, the gap before the
    // directory, the directory (offsets recomputed), the link lists. With
    // preserveLayout the fragments go back to their original offsets and every
    // byte between known regions is copied from the source (lossless for any
    // file up to its logical end).
    QByteArray reassemble(bool preserveLayout = false) const;

    // A fresh blob (V§9 "Writing"): header fields 0x000–0x013 from the layout,
    // record format 01 00 01 03, sizes and checksum recomputed, fragments of
    // 51200 bytes, no gaps. Header bytes the server leaves uninitialised are
    // cleared when clearUninitialised is set.
    QByteArray write(bool clearUninitialised = true) const;

    // Unit helpers.
    static QByteArray serializeAttributeTable(const QList<VdbUnit> &units);

private:
    QByteArray m_header;
    QList<VdbUnit> m_units;
    std::array<QList<AssetId>, 4> m_links;
    qsizetype m_fileSize = 0;
    qsizetype m_logicalEnd = 0;
    bool m_standardLayout = true;
    QByteArray m_gapBeforeDir;
    QList<quint16> m_dirOrder; // unit indices in directory order, as read
    // preserveLayout support: the source bytes up to the logical end.
    QByteArray m_source;
    quint32 m_dirOffset = 0;
    quint32 m_linkOffset = 0;
};

} // namespace obc::codec

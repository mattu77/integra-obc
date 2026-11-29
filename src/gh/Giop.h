// GIOP 1.2 framing, request/reply headers, IOR and service contexts.
// Spec: specs/protocol/gh-corba.md §2, §3.3, §3.4.
#pragma once

#include "Cdr.h"

#include <QList>
#include <QMetaType>
#include <QString>

#include <functional>

namespace obc::gh {

constexpr int kGiopHeaderSize = 12;
constexpr quint32 kMaxGiopMessage = 64u * 1024u * 1024u;

enum class GiopMsgType : quint8 {
    Request = 0,
    Reply = 1,
    CancelRequest = 2,
    LocateRequest = 3,
    LocateReply = 4,
    CloseConnection = 5,
    MessageError = 6,
    Fragment = 7,
};

enum ReplyStatus : quint32 {
    NoException = 0,
    UserException = 1,
    SystemException = 2,
    LocationForward = 3,
    LocationForwardPerm = 4,
    NeedsAddressingMode = 5,
};

// Service context ids used by the hub (§3.3).
constexpr quint32 kCtxCodeSets = 1;
constexpr quint32 kCtxBiDirIiop = 5;

struct ServiceContext {
    quint32 id = 0;
    QByteArray data; // encapsulation
};

struct ListenPoint {
    QString host;
    quint16 port = 0;
};

// --- IOR (§3.4) -------------------------------------------------------------

struct TaggedComponent {
    quint32 tag = 0;
    QByteArray data; // encapsulation, kept raw
};

struct IiopProfile {
    quint8 major = 1;
    quint8 minor = 2;
    QString host;
    quint16 port = 0;
    QByteArray objectKey;
    QList<TaggedComponent> components;
};

struct IorProfile {
    quint32 tag = 0;           // 0 = TAG_INTERNET_IOP
    QByteArray raw;            // profile_data as received (or as encoded)
    bool isIiop = false;
    IiopProfile iiop;
};

struct Ior {
    QString typeId;
    QList<IorProfile> profiles;

    bool isNil() const { return typeId.isEmpty() && profiles.isEmpty(); }
    QList<IiopProfile> iiopProfiles() const;

    void encode(CdrWriter &w) const;
    static Ior decode(CdrReader &r);

    // An IOR with one IIOP 1.2 profile per host, carrying the two standard
    // components (TAG_ORB_TYPE and TAG_CODE_SETS) the hub's own IORs carry.
    static Ior make(const QString &typeId, const QStringList &hosts, quint16 port, const QByteArray &objectKey);
};

QByteArray encodeIiopProfile(const IiopProfile &p);
IiopProfile decodeIiopProfile(const QByteArray &profileData, bool *ok = nullptr);
TaggedComponent orbTypeComponent();
TaggedComponent codeSetsComponent();

// --- service contexts -------------------------------------------------------

ServiceContext makeBiDirContext(const QList<ListenPoint> &points);
ServiceContext makeCodeSetsContext();
QList<ListenPoint> parseBiDirContext(const QByteArray &data, bool *ok = nullptr);

// --- messages ---------------------------------------------------------------

struct GiopMessage {
    bool valid = false;
    QString error;
    QByteArray bytes; // the whole message incl. the 12-byte header
    quint8 major = 1, minor = 2;
    quint8 flags = 0;
    GiopMsgType type = GiopMsgType::Request;
    bool littleEndian = true;

    quint32 requestId = 0;
    // Request
    quint8 responseFlags = 0;
    QByteArray objectKey;
    QString operation;
    // Reply
    quint32 replyStatus = 0;

    QList<ServiceContext> contexts;
    int bodyOffset = 0; // offset of the body in `bytes` (== size when empty)

    bool responseExpected() const { return (responseFlags & 0x03) != 0; }
    CdrReader body() const { return CdrReader(bytes, bodyOffset, 0, littleEndian); }
};
using BodyWriter = std::function<void(CdrWriter &)>;

// Parses a complete message (header + body).
GiopMessage parseGiop(const QByteArray &bytes);
// Size of the message at the start of `buf` (header + payload), or 0 if fewer
// than 12 bytes are available, or -1 if the header is not GIOP.
qint64 giopFrameSize(const QByteArray &buf);

struct EncodedMessage {
    QByteArray bytes;
    QVector<bool> padding;
};

EncodedMessage encodeRequest(quint32 requestId, bool responseExpected, const QByteArray &objectKey,
                             const QString &operation, const QList<ServiceContext> &contexts,
                             const BodyWriter &body);
EncodedMessage encodeReply(quint32 requestId, quint32 status, const QList<ServiceContext> &contexts,
                           const BodyWriter &body);
// With raw response flags (test-vector replay keeps the original value).
EncodedMessage encodeRequestFlags(quint32 requestId, quint8 responseFlags, const QByteArray &objectKey,
                                  const QString &operation, const QList<ServiceContext> &contexts,
                                  const BodyWriter &body);

} // namespace obc::gh

Q_DECLARE_METATYPE(obc::gh::Ior)

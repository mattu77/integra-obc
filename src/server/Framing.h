// The framing of the external command port 6100 (specs/output/protocol-6100.md
// PO§2, measured on the engine: vectors/framing/framing-6100.json): requests
// are the bytes up to a NUL, the first blank-separated token is the id (echoed
// verbatim), `-1` gets no reply, an id without a command is ignored; replies
// are `<id> <payload>\0`. Pure functions and a byte-stream parser, no sockets
// (CommandServer.h owns those), so the rules are unit-testable on their own.
#pragma once

#include <QByteArray>
#include <QString>

#include <vector>

namespace obc::server {

// One request cut from the stream.
struct Request {
    enum class Kind {
        Command, // id + command: execute; reply unless `silent`
        TooLong, // the request exceeded the size limit and was discarded up to its NUL (PO§2.1)
    };
    Kind kind = Kind::Command;
    QByteArray id;      // the first token, verbatim (may be any bytes but blanks)
    QByteArray command; // after the separator run, trailing blanks / CR / LF removed
    bool silent = false; // id "-1": fire and forget, also for errors (F03, F22)
    // `peak_get_icon …` (PO§2.3): no id; `command` is the whole request and the
    // executor's raw answer is written as it is (O5§4.3).
    bool bare = false;
};

// Splits a byte stream into requests (PO§2.1). Feed it whatever the socket
// delivers; partial requests are kept until their NUL arrives.
class RequestParser
{
public:
    static constexpr qsizetype DefaultMaxRequest = 16 * 1024 * 1024; // 16 MiB [I]

    explicit RequestParser(qsizetype maxRequest = DefaultMaxRequest) : m_max(maxRequest) {}

    // Appends the complete requests in `data` to `out`. Empty requests (a NUL
    // alone, an id alone, an id with blanks) produce nothing (F11, F12).
    void feed(const char *data, qsizetype size, std::vector<Request> &out);
    void feed(const QByteArray &data, std::vector<Request> &out) { feed(data.constData(), data.size(), out); }

    // Bytes held for an incomplete request (back-pressure accounting).
    qsizetype pendingBytes() const { return m_buffer.size(); }
    bool discarding() const { return m_discarding; }

    // Parses one complete request (without its NUL). False for an empty one.
    static bool parseOne(const QByteArray &bytes, Request *out);

private:
    QByteArray m_buffer;
    qsizetype m_max;
    bool m_discarding = false;     // over the limit: skip to the next NUL
    QByteArray m_discardId;        // the id read before the limit was hit
    QByteArray m_discardHead;      // the first bytes of the command (the error echo)
};

// Blanks of the framing: space and tab (F17, F18).
inline bool isBlank(char c) { return c == ' ' || c == '\t'; }

// The command text: UTF-8 when the bytes are valid UTF-8, otherwise each
// byte taken as Latin-1 (PO§2.1 [I]).
QString decodeCommand(const QByteArray &bytes);

// `<id> <payload>\0` (PO§2.2; an empty payload is "<id> \0").
QByteArray encodeReply(const QByteArray &id, const QString &payload);

// The error payload `ERROR <<echo> > : <reason>` (PO§2.2).
QString errorPayload(const QString &echo, const QString &reason);

} // namespace obc::server

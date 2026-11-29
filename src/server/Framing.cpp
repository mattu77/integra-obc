#include "Framing.h"

#include <QStringDecoder>

#include <cstring>

namespace obc::server {

namespace {

constexpr qsizetype kEchoHead = 80; // characters of a too-long command kept for the error echo [I]

bool isTrailing(char c)
{
    return isBlank(c) || c == '\r' || c == '\n';
}

} // namespace

bool RequestParser::parseOne(const QByteArray &bytes, Request *out)
{
    const char *p = bytes.constData();
    const qsizetype n = bytes.size();
    qsizetype i = 0;
    while (i < n && isBlank(p[i]))
        ++i;
    const qsizetype idStart = i;
    while (i < n && !isBlank(p[i]) && p[i] != '\r' && p[i] != '\n')
        ++i;
    if (i == idStart)
        return false; // nothing but blanks
    QByteArray id(p + idStart, i - idStart);
    while (i < n && isBlank(p[i]))
        ++i;
    qsizetype end = n;
    while (end > i && isTrailing(p[end - 1]))
        --end;
    if (end <= i)
        return false; // an id alone (F11, F12)
    out->kind = Request::Kind::Command;
    out->id = std::move(id);
    out->command = QByteArray(p + i, end - i);
    out->silent = out->id == "-1";
    out->bare = false;
    if (out->id == "peak_get_icon") {
        // PO§2.3 / O5§4.3: the sample sends no id; the whole request is the
        // command and the answer is a binary block without id or NUL.
        out->bare = true;
        out->command = out->id + ' ' + out->command;
    }
    return true;
}

void RequestParser::feed(const char *data, qsizetype size, std::vector<Request> &out)
{
    qsizetype pos = 0;
    while (pos < size) {
        const void *nul = std::memchr(data + pos, 0, size_t(size - pos));
        const qsizetype stop = nul ? static_cast<const char *>(nul) - data : size;
        if (m_discarding) {
            if (!nul)
                return; // still inside the oversized request
            Request r;
            r.kind = Request::Kind::TooLong;
            r.id = m_discardId;
            r.command = m_discardHead;
            r.silent = r.id.isEmpty() || r.id == "-1";
            out.push_back(std::move(r));
            m_discarding = false;
            m_discardId.clear();
            m_discardHead.clear();
            pos = stop + 1;
            continue;
        }
        const qsizetype chunk = stop - pos;
        if (m_buffer.size() + chunk > m_max) {
            // Over the limit: keep the id and the head of the command for the
            // error reply, drop the rest up to the NUL (PO§2.1).
            m_buffer.append(data + pos, std::min(chunk, qsizetype(4096)));
            Request head;
            if (parseOne(m_buffer, &head)) {
                m_discardId = head.id;
                m_discardHead = head.command.left(kEchoHead);
            }
            m_buffer.clear();
            m_buffer.squeeze();
            m_discarding = true;
            if (!nul)
                return;
            continue; // the NUL in this chunk ends it (handled above)
        }
        if (!nul) {
            m_buffer.append(data + pos, chunk);
            return;
        }
        Request r;
        if (m_buffer.isEmpty()) {
            if (parseOne(QByteArray::fromRawData(data + pos, chunk), &r)) {
                r.id.detach();
                r.command.detach();
                out.push_back(std::move(r));
            }
        } else {
            m_buffer.append(data + pos, chunk);
            if (parseOne(m_buffer, &r))
                out.push_back(std::move(r));
            m_buffer.clear();
            if (m_buffer.capacity() > 1 << 20)
                m_buffer.squeeze();
        }
        pos = stop + 1;
    }
}

QString decodeCommand(const QByteArray &bytes)
{
    QStringDecoder utf8(QStringDecoder::Utf8, QStringDecoder::Flag::Stateless);
    QString s = utf8(bytes);
    if (!utf8.hasError())
        return s;
    return QString::fromLatin1(bytes);
}

QByteArray encodeReply(const QByteArray &id, const QString &payload)
{
    QByteArray out;
    const QByteArray p = payload.toUtf8();
    out.reserve(id.size() + p.size() + 2);
    out += id;
    out += ' ';
    out += p;
    out += '\0';
    return out;
}

QString errorPayload(const QString &echo, const QString &reason)
{
    return QStringLiteral("ERROR <%1 > : %2").arg(echo, reason);
}

} // namespace obc::server

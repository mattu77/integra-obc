#include "ElementStream.h"

#include "Bytes.h"

#include <QCryptographicHash>

#include <cstring>

namespace obc::codec {

QString idHex(quint16 id)
{
    return QStringLiteral("%1").arg(id, 4, 16, QLatin1Char('0'));
}

// --- Element -----------------------------------------------------------------

QByteArray Element::payload() const
{
    QByteArray out;
    for (const Part &p : parts)
        if (p.kind == Part::Payload)
            out += p.bytes;
    return out;
}

qsizetype Element::payloadSize() const
{
    qsizetype n = 0;
    for (const Part &p : parts)
        if (p.kind == Part::Payload)
            n += p.bytes.size();
    return n;
}

void Element::setPayload(const QByteArray &bytes)
{
    bool placed = false;
    for (auto it = parts.begin(); it != parts.end();) {
        if (it->kind != Part::Payload) {
            ++it;
            continue;
        }
        if (!placed) {
            it->bytes = bytes;
            placed = true;
            ++it;
        } else {
            it = parts.erase(it);
        }
    }
    if (!placed && !bytes.isEmpty()) {
        Part p;
        p.bytes = bytes;
        parts.insert(parts.begin(), std::move(p));
    }
}

void Element::appendPayload(const QByteArray &bytes)
{
    if (!parts.empty() && parts.back().kind == Part::Payload) {
        parts.back().bytes += bytes;
        return;
    }
    Part p;
    p.bytes = bytes;
    parts.push_back(std::move(p));
}

int Element::childIndex(quint16 childId, int nth) const
{
    for (size_t i = 0; i < children.size(); ++i)
        if (children[i].id == childId && nth-- == 0)
            return int(i);
    return -1;
}

const Element *Element::child(quint16 childId, int nth) const
{
    const int i = childIndex(childId, nth);
    return i < 0 ? nullptr : &children[size_t(i)];
}

Element *Element::child(quint16 childId, int nth)
{
    const int i = childIndex(childId, nth);
    return i < 0 ? nullptr : &children[size_t(i)];
}

const Element *Element::path(std::initializer_list<quint16> ids) const
{
    const Element *e = this;
    for (quint16 id : ids) {
        e = e->child(id);
        if (!e)
            return nullptr;
    }
    return e;
}

Element *Element::path(std::initializer_list<quint16> ids)
{
    Element *e = this;
    for (quint16 id : ids) {
        e = e->child(id);
        if (!e)
            return nullptr;
    }
    return e;
}

Element &Element::appendChild(Element e)
{
    children.push_back(std::move(e));
    Part p;
    p.kind = Part::Child;
    p.child = int(children.size()) - 1;
    parts.push_back(std::move(p));
    return children.back();
}

Element &Element::insertChild(int partPos, Element e)
{
    if (partPos < 0 || partPos >= int(parts.size()))
        return appendChild(std::move(e));
    // The new child goes into children[] after every child that precedes partPos.
    int idx = 0;
    for (int i = 0; i < partPos; ++i)
        if (parts[size_t(i)].kind == Part::Child)
            ++idx;
    children.insert(children.begin() + idx, std::move(e));
    for (Part &p : parts)
        if (p.kind == Part::Child && p.child >= idx)
            ++p.child;
    Part p;
    p.kind = Part::Child;
    p.child = idx;
    parts.insert(parts.begin() + partPos, std::move(p));
    return children[size_t(idx)];
}

int Element::partOfChild(int index) const
{
    for (size_t i = 0; i < parts.size(); ++i)
        if (parts[i].kind == Part::Child && parts[i].child == index)
            return int(i);
    return -1;
}

void Element::removeChild(int index)
{
    if (index < 0 || index >= int(children.size()))
        return;
    const int pp = partOfChild(index);
    if (pp >= 0)
        parts.erase(parts.begin() + pp);
    children.erase(children.begin() + index);
    for (Part &p : parts)
        if (p.kind == Part::Child && p.child > index)
            --p.child;
}

qsizetype Element::elementCount() const
{
    qsizetype n = 1;
    for (const Element &c : children)
        n += c.elementCount();
    return n;
}

int Element::depth() const
{
    int d = 0;
    for (const Element &c : children)
        d = std::max(d, c.depth());
    return d + 1;
}

bool Element::hasLegacyEndings() const
{
    if (ending != Ending::Closed)
        return true;
    for (const Element &c : children)
        if (c.hasLegacyEndings())
            return true;
    return false;
}

Element Element::leaf(quint16 id, const QByteArray &payload)
{
    Element e(id);
    if (!payload.isEmpty())
        e.appendPayload(payload);
    return e;
}

Element Element::blobElement(const QByteArray &data)
{
    Element e(BlobId);
    e.hasBlob = true;
    e.blob = data;
    return e;
}

// --- parse ---------------------------------------------------------------------

ParseResult ElementStream::parse(QByteArrayView bytes)
{
    ParseResult r;
    std::vector<Element *> stack;
    stack.reserve(64);
    stack.push_back(&r.root);
    const char *d = bytes.data();
    const qsizetype n = bytes.size();
    qsizetype i = 0;
    auto fail = [&](const QString &msg, qsizetype at) {
        r.ok = false;
        r.error = msg;
        r.errorOffset = at;
        return r;
    };
    while (i < n) {
        if (quint8(d[i]) != 0xFE) {
            const void *hit = std::memchr(d + i, 0xFE, size_t(n - i));
            const qsizetype end = hit ? qsizetype(static_cast<const char *>(hit) - d) : n;
            stack.back()->appendPayload(QByteArray(d + i, end - i));
            i = end;
            continue;
        }
        if (i + 1 >= n)
            return fail(QStringLiteral("truncated token at end of stream"), i);
        if (quint8(d[i + 1]) == 0xFE) {
            stack.back()->appendPayload(QByteArray(1, char(0xFE)));
            i += 2;
            continue;
        }
        if (i + 2 >= n)
            return fail(QStringLiteral("truncated token at end of stream"), i);
        const quint16 t = quint16(quint8(d[i + 1]) << 8 | quint8(d[i + 2]));
        const qsizetype tokenAt = i;
        i += 3;
        if (t & 0x8000) {
            const quint16 w = quint16(~t);
            Element *top = stack.back();
            if (stack.size() > 1 && top->id == w) {
                top->ending = Element::Ending::Closed;
                stack.pop_back();
                continue;
            }
            int anc = -1;
            for (int k = int(stack.size()) - 2; k >= 1; --k)
                if (stack[size_t(k)]->id == w) {
                    anc = k;
                    break;
                }
            if (anc > 0) {
                while (int(stack.size()) - 1 > anc) {
                    stack.back()->ending = Element::Ending::Unterminated;
                    ++r.unterminated;
                    stack.pop_back();
                }
                stack.back()->ending = Element::Ending::Closed;
                stack.pop_back();
            } else if (stack.size() > 1) {
                top->ending = Element::Ending::Foreign;
                top->closeToken = t;
                ++r.foreignCloses;
                stack.pop_back();
            } else {
                Element::Part p;
                p.kind = Element::Part::StrayClose;
                p.token = t;
                r.root.parts.push_back(std::move(p));
                ++r.strayCloses;
            }
            continue;
        }
        Element &e = stack.back()->appendChild(Element(t));
        if (t == Element::BlobId) {
            if (i + 4 > n)
                return fail(QStringLiteral("truncated blob length"), tokenAt);
            const quint32 len = readU32(d + i);
            i += 4;
            if (qsizetype(len) > n - i)
                return fail(QStringLiteral("blob of %1 bytes runs past the end").arg(len), tokenAt);
            e.hasBlob = true;
            e.blob = QByteArray(d + i, qsizetype(len));
            i += qsizetype(len);
        }
        stack.push_back(&e);
    }
    while (stack.size() > 1) {
        stack.back()->ending = Element::Ending::Unterminated;
        ++r.unterminated;
        stack.pop_back();
    }
    r.ok = true;
    return r;
}

// --- serialize -----------------------------------------------------------------

namespace {

void appendEscaped(QByteArray &out, const QByteArray &b)
{
    const char *d = b.constData();
    const qsizetype n = b.size();
    qsizetype i = 0;
    while (i < n) {
        const void *hit = std::memchr(d + i, 0xFE, size_t(n - i));
        if (!hit) {
            out.append(d + i, n - i);
            return;
        }
        const qsizetype at = qsizetype(static_cast<const char *>(hit) - d);
        out.append(d + i, at + 1 - i);
        out.append(char(0xFE));
        i = at + 1;
    }
}

void appendToken(QByteArray &out, quint16 t)
{
    const char tok[3] = {char(0xFE), char(t >> 8), char(t & 0xff)};
    out.append(tok, 3);
}

void serializeParts(const Element &e, QByteArray &out)
{
    for (const Element::Part &p : e.parts) {
        switch (p.kind) {
        case Element::Part::Payload:
            appendEscaped(out, p.bytes);
            break;
        case Element::Part::Child:
            ElementStream::serializeElement(e.children[size_t(p.child)], out);
            break;
        case Element::Part::StrayClose:
            appendToken(out, p.token);
            break;
        }
    }
}

} // namespace

void ElementStream::serializeElement(const Element &e, QByteArray &out)
{
    appendToken(out, e.id);
    if (e.hasBlob) {
        char len[4];
        writeU32(len, quint32(e.blob.size()));
        out.append(len, 4);
        out.append(e.blob);
    }
    serializeParts(e, out);
    switch (e.ending) {
    case Element::Ending::Closed:
        appendToken(out, quint16(~e.id));
        break;
    case Element::Ending::Foreign:
        appendToken(out, e.closeToken);
        break;
    case Element::Ending::Unterminated:
        break;
    }
}

QByteArray ElementStream::serialize(const Element &root)
{
    QByteArray out;
    serializeParts(root, out);
    return out;
}

// --- text dumps ----------------------------------------------------------------

namespace {

void treeLines(const Element &e, int depth, int maxDepth, int maxHex, QString &out)
{
    const QByteArray pl = e.payload();
    QByteArray hex = pl.toHex(' ');
    if (maxHex >= 0 && pl.size() > maxHex)
        hex = pl.left(maxHex).toHex(' ') + " …";
    out += QString(depth * 2, u' ') + idHex(e.id) + QStringLiteral(" [%1] ").arg(pl.size()) + QString::fromLatin1(hex);
    if (e.hasBlob)
        out += QStringLiteral(" blob[%1] sha256=%2")
                   .arg(e.blob.size())
                   .arg(QString::fromLatin1(QCryptographicHash::hash(e.blob, QCryptographicHash::Sha256).toHex()));
    if (e.ending == Element::Ending::Unterminated)
        out += QStringLiteral(" (unterminated)");
    else if (e.ending == Element::Ending::Foreign)
        out += QStringLiteral(" (closed by %1)").arg(idHex(quint16(~e.closeToken)));
    out += u'\n';
    if (maxDepth >= 0 && depth >= maxDepth)
        return;
    for (const Element &c : e.children)
        treeLines(c, depth + 1, maxDepth, maxHex, out);
}

void outlineLines(const Element &e, int depth, int maxDepth, QString &out)
{
    out += QString(depth * 2, u' ') + idHex(e.id)
           + QStringLiteral(" payload=%1 elements=%2\n").arg(e.payloadSize()).arg(e.elementCount());
    if (depth >= maxDepth)
        return;
    for (const Element &c : e.children)
        outlineLines(c, depth + 1, maxDepth, out);
}

} // namespace

QString ElementStream::treeText(const Element &root, int maxDepth, int maxPayloadHex)
{
    QString out;
    for (const Element &c : root.children)
        treeLines(c, 0, maxDepth, maxPayloadHex, out);
    return out;
}

QString ElementStream::outlineText(const Element &root, int maxDepth)
{
    QString out;
    for (const Element &c : root.children)
        outlineLines(c, 0, maxDepth, out);
    return out;
}

} // namespace obc::codec

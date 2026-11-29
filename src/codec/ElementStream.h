// Tagged element serialization used inside every asset unit
// (specs/format/element-stream.md, cited ES§n).
//
// parse() builds a lossless tree: payload runs and children keep their exact
// interleaving, the raw blob of element 0x0005 is kept unescaped (ES§4), and
// legacy elements without a close token are recorded with the recovery rule of
// ES§5, so serialize(parse(s)) == s for every well-tokenized stream.
#pragma once

#include <QByteArray>
#include <QByteArrayView>
#include <QString>

#include <vector>

namespace obc::codec {

class Element
{
public:
    enum class Ending : quint8 {
        Closed,       // FE + ~id
        Unterminated, // no close token (legacy writers, ES§5)
        Foreign,      // closed by a token that names another id (closeToken)
    };
    // One piece of the content, in stream order.
    struct Part {
        enum Kind : quint8 { Payload, Child, StrayClose };
        Kind kind = Payload;
        int child = -1;   // Child: index into children
        QByteArray bytes; // Payload: unescaped bytes
        quint16 token = 0; // StrayClose (stream root only): the raw close token
    };

    static constexpr quint16 BlobId = 0x0005;

    Element() = default;
    explicit Element(quint16 id) : id(id) {}

    quint16 id = 0; // 0: the stream root (no tokens of its own)
    Ending ending = Ending::Closed;
    quint16 closeToken = 0; // Foreign only
    bool hasBlob = false;    // id 0x0005: u32 length + raw bytes follow the open token
    QByteArray blob;
    std::vector<Part> parts;
    std::vector<Element> children;

    // Payload pieces concatenated (what interpreting readers use, ES§3).
    QByteArray payload() const;
    qsizetype payloadSize() const;
    // Replaces the payload: the first payload piece takes the new bytes, the
    // other payload pieces are removed; without one the payload goes first.
    void setPayload(const QByteArray &bytes);

    // nth direct child with this id, or nullptr.
    const Element *child(quint16 childId, int nth = 0) const;
    Element *child(quint16 childId, int nth = 0);
    int childIndex(quint16 childId, int nth = 0) const;
    // Follows a path of direct child ids.
    const Element *path(std::initializer_list<quint16> ids) const;
    Element *path(std::initializer_list<quint16> ids);

    // Appends at the end of the content / inserts before content part `partPos`.
    Element &appendChild(Element e);
    Element &insertChild(int partPos, Element e);
    // Removes children[index] and its part.
    void removeChild(int index);
    // Position in `parts` of children[index].
    int partOfChild(int index) const;

    void appendPayload(const QByteArray &bytes);

    // This element and all descendants.
    qsizetype elementCount() const;
    int depth() const;
    // True if this element or a descendant is unterminated / foreign-closed.
    bool hasLegacyEndings() const;

    // Leaf helpers (ES§6.1).
    static Element leaf(quint16 id, const QByteArray &payload);
    static Element blobElement(const QByteArray &data);
};

struct ParseResult {
    bool ok = false;
    QString error;
    qsizetype errorOffset = -1;
    Element root; // id 0; normally one child (ES§3)
    // Statistics for verify tools.
    int unterminated = 0;
    int foreignCloses = 0;
    int strayCloses = 0;
};

class ElementStream
{
public:
    static ParseResult parse(QByteArrayView bytes);
    // Inverse of parse: payload FE doubled, blobs raw, endings as recorded.
    static QByteArray serialize(const Element &root);
    // Serializes one element (with its own tokens).
    static void serializeElement(const Element &e, QByteArray &out);

    // Text dump: one element per line, indented by depth,
    // "id [payload length] payload-hex" and " blob[n] sha256=…" (ES§9 .tree.txt).
    static QString treeText(const Element &root, int maxDepth = -1, int maxPayloadHex = -1);
    // Outline: "id payload=N elements=M" per element up to maxDepth (ES§9 outline).
    static QString outlineText(const Element &root, int maxDepth);
};

QString idHex(quint16 id); // "0690"

} // namespace obc::codec

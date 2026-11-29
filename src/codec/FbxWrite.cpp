#include "FbxWrite.h"

#include <QLocale>
#include <QString>
#include <QtEndian>

#include <cmath>
#include <cstring>
#include <limits>

namespace obc::codec::fbx {

// --- values ---------------------------------------------------------------------------------

namespace {

Value scalar(Value::Kind kind, char code)
{
    Value v;
    v.kind = kind;
    v.code = code;
    return v;
}

} // namespace

Value vInt(qint32 x)
{
    Value v = scalar(Value::Int, 'I');
    v.i = x;
    return v;
}

Value vLong(qint64 x)
{
    Value v = scalar(Value::Int, 'L');
    v.i = x;
    return v;
}

Value vBool(bool x)
{
    Value v = scalar(Value::Int, 'C');
    v.i = x ? 1 : 0;
    return v;
}

Value vDouble(double x)
{
    Value v = scalar(Value::Double, 'D');
    v.d = std::isfinite(x) ? x : 0.0;
    return v;
}

Value vFloat(float x)
{
    Value v = scalar(Value::Double, 'F');
    v.d = std::isfinite(x) ? double(x) : 0.0;
    return v;
}

Value vString(const QByteArray &s)
{
    Value v = scalar(Value::String, 'S');
    v.s = s;
    return v;
}

Value vString(const char *s)
{
    return vString(QByteArray(s));
}

Value vString(const QString &s)
{
    return vString(s.toUtf8());
}

Value vName(const QByteArray &cls, const QString &name)
{
    QByteArray s = name.toUtf8();
    s.append('\0');
    s.append('\1');
    s.append(cls);
    return vString(s);
}

Value vRaw(const QByteArray &bytes)
{
    Value v = scalar(Value::Raw, 'R');
    v.s = bytes;
    return v;
}

Value vInts(const QList<qint64> &x)
{
    Value v = scalar(Value::IntArray, 'i');
    v.ia = x;
    return v;
}

Value vLongs(const QList<qint64> &x)
{
    Value v = scalar(Value::IntArray, 'l');
    v.ia = x;
    return v;
}

Value vDoubles(const QList<double> &x)
{
    Value v = scalar(Value::DoubleArray, 'd');
    v.da = x;
    for (double &d : v.da)
        if (!std::isfinite(d))
            d = 0.0;
    return v;
}

Value vFloats(const QList<double> &x)
{
    Value v = vDoubles(x);
    v.code = 'f';
    return v;
}

Node node(const QByteArray &name, std::initializer_list<Value> props, std::initializer_list<Node> children)
{
    Node n;
    n.name = name;
    n.props = QList<Value>(props);
    n.children = QList<Node>(children);
    return n;
}

Node node(const QByteArray &name, const QList<Value> &props, const QList<Node> &children)
{
    Node n;
    n.name = name;
    n.props = props;
    n.children = children;
    return n;
}

Node block(const QByteArray &name, const QList<Value> &props, const QList<Node> &children)
{
    Node n = node(name, props, children);
    n.block = true;
    return n;
}

// --- binary ---------------------------------------------------------------------------------

namespace {

const char kMagic[] = "Kaydara FBX Binary  "; // 20 characters, then 00 1A 00
// The footer id and the closing bytes every reader of the format expects (OX§5.1).
const unsigned char kFooterId[16] = {0xfa, 0xbc, 0xab, 0x09, 0xd0, 0xc8, 0xd4, 0x66, 0xb1, 0x76, 0xfb, 0x83, 0x1c, 0xf7, 0x26, 0x7e};
const unsigned char kFooterMagic[16] = {0xf8, 0x5a, 0x8c, 0x6a, 0xde, 0xf5, 0xd9, 0x7e, 0xec, 0xe9, 0x0c, 0xe3, 0x75, 0x8f, 0x29, 0x0b};

template <typename T> void put(QByteArray &out, T v)
{
    v = qToLittleEndian(v);
    out.append(reinterpret_cast<const char *>(&v), qsizetype(sizeof(T)));
}

void putDouble(QByteArray &out, double d)
{
    quint64 u;
    std::memcpy(&u, &d, 8);
    put<quint64>(out, u);
}

void putFloat(QByteArray &out, float f)
{
    quint32 u;
    std::memcpy(&u, &f, 4);
    put<quint32>(out, u);
}

bool fitsInt32(qint64 v)
{
    return v >= std::numeric_limits<qint32>::min() && v <= std::numeric_limits<qint32>::max();
}

// The type code a value is written with: its own when it fits the kind, else one by kind.
char codeOf(const Value &v)
{
    switch (v.kind) {
    case Value::Int:
        if (v.code == 'Y' || v.code == 'C' || v.code == 'I' || v.code == 'L')
            return v.code;
        return fitsInt32(v.i) ? 'I' : 'L';
    case Value::Double:
        return v.code == 'F' ? 'F' : 'D';
    case Value::String:
        return 'S';
    case Value::Raw:
        return 'R';
    case Value::IntArray:
        if (v.code == 'i' || v.code == 'l' || v.code == 'b' || v.code == 'c')
            return v.code;
        for (qint64 x : v.ia)
            if (!fitsInt32(x))
                return 'l';
        return 'i';
    case Value::DoubleArray:
        return v.code == 'f' ? 'f' : 'd';
    }
    return 'I';
}

void binaryValue(QByteArray &out, const Value &v)
{
    const char code = codeOf(v);
    out.append(code);
    switch (code) {
    case 'Y': put<qint16>(out, qint16(v.i)); break;
    case 'C': out.append(char(v.i ? 1 : 0)); break;
    case 'I': put<qint32>(out, qint32(v.i)); break;
    case 'L': put<qint64>(out, v.i); break;
    case 'F': putFloat(out, float(v.d)); break;
    case 'D': putDouble(out, v.d); break;
    case 'S':
    case 'R':
        put<quint32>(out, quint32(v.s.size()));
        out.append(v.s);
        break;
    case 'i':
    case 'l':
    case 'b':
    case 'c': {
        const qsizetype elem = code == 'l' ? 8 : code == 'i' ? 4 : 1;
        put<quint32>(out, quint32(v.ia.size()));
        put<quint32>(out, 0); // not compressed
        put<quint32>(out, quint32(v.ia.size() * elem));
        out.reserve(out.size() + v.ia.size() * elem);
        for (qint64 x : v.ia) {
            if (code == 'l')
                put<qint64>(out, x);
            else if (code == 'i')
                put<qint32>(out, qint32(x));
            else
                out.append(char(x ? 1 : 0));
        }
        break;
    }
    case 'd':
    case 'f': {
        const qsizetype elem = code == 'd' ? 8 : 4;
        put<quint32>(out, quint32(v.da.size()));
        put<quint32>(out, 0);
        put<quint32>(out, quint32(v.da.size() * elem));
        out.reserve(out.size() + v.da.size() * elem);
        for (double x : v.da) {
            if (code == 'd')
                putDouble(out, x);
            else
                putFloat(out, float(x));
        }
        break;
    }
    default:
        break;
    }
}

void binaryNode(QByteArray &out, const Node &n, bool wide)
{
    const qsizetype start = out.size();
    const qsizetype word = wide ? 8 : 4;
    out.append(3 * word, '\0'); // end offset, property count, property list length
    out.append(char(quint8(qMin<qsizetype>(n.name.size(), 255))));
    out.append(n.name.left(255));
    const qsizetype propsStart = out.size();
    for (const Value &v : n.props)
        binaryValue(out, v);
    const qsizetype propsLen = out.size() - propsStart;
    // A nested list, closed by a null record; a node without values is always a block.
    if (n.block || !n.children.isEmpty() || n.props.isEmpty()) {
        for (const Node &c : n.children)
            binaryNode(out, c, wide);
        out.append(3 * word + 1, '\0');
    }
    auto patch = [&](qsizetype at, quint64 v) {
        if (wide) {
            const quint64 le = qToLittleEndian(v);
            std::memcpy(out.data() + at, &le, 8);
        } else {
            const quint32 le = qToLittleEndian(quint32(v));
            std::memcpy(out.data() + at, &le, 4);
        }
    };
    patch(start, quint64(out.size()));
    patch(start + word, quint64(n.props.size()));
    patch(start + 2 * word, quint64(propsLen));
}

} // namespace

QByteArray writeBinary(const Document &doc)
{
    const quint32 version = doc.version > 0 ? quint32(doc.version) : 7400;
    const bool wide = version >= 7500;
    QByteArray out;
    out.append(kMagic, 20);
    out.append('\0');
    out.append('\x1a');
    out.append('\0');
    put<quint32>(out, version);
    for (const Node &n : doc.root.children)
        binaryNode(out, n, wide);
    out.append(wide ? 25 : 13, '\0'); // the null record closing the top level
    out.append(reinterpret_cast<const char *>(kFooterId), 16);
    out.append(4, '\0');
    qsizetype pad = (16 - out.size() % 16) % 16;
    if (pad == 0)
        pad = 16;
    out.append(pad, '\0');
    put<quint32>(out, version);
    out.append(120, '\0');
    out.append(reinterpret_cast<const char *>(kFooterMagic), 16);
    return out;
}

// --- ASCII ----------------------------------------------------------------------------------

namespace {

QByteArray number(double d)
{
    if (!std::isfinite(d))
        return "0";
    if (d == 0)
        return "0"; // also −0
    return QByteArray::number(d, 'g', QLocale::FloatingPointShortest);
}

QByteArray quoted(QByteArray s)
{
    // "Name\0\1Class" → "Class::Name".
    const qsizetype z = s.indexOf(QByteArrayView("\0\1", 2));
    if (z >= 0)
        s = s.mid(z + 2) + "::" + s.left(z);
    s.replace('"', "&quot;");
    s.replace('\0', ' ');
    return '"' + s + '"';
}

bool isArray(const Value &v)
{
    return v.kind == Value::IntArray || v.kind == Value::DoubleArray;
}

void asciiNode(QByteArray &out, const Node &n, int depth)
{
    const QByteArray indent(depth, '\t');
    out += indent + n.name + ": ";
    const Value *array = nullptr;
    bool first = true;
    for (const Value &v : n.props) {
        if (isArray(v)) {
            array = &v;
            continue;
        }
        if (!first)
            out += ", ";
        first = false;
        switch (v.kind) {
        case Value::Int: out += QByteArray::number(v.i); break;
        case Value::Double: out += number(v.d); break;
        case Value::String: out += quoted(v.s); break;
        case Value::Raw: out += '"' + v.s.toBase64() + '"'; break;
        default: break;
        }
    }
    if (array) {
        const bool ints = array->kind == Value::IntArray;
        const qsizetype count = ints ? array->ia.size() : array->da.size();
        out += '*' + QByteArray::number(count) + " {\n" + indent + "\ta: ";
        // Key attribute data: the floats' bit patterns, as integers.
        const bool bits = !ints && n.name == "KeyAttrDataFloat";
        for (qsizetype i = 0; i < count; ++i) {
            if (i)
                out += ',';
            if (ints) {
                out += QByteArray::number(array->ia[i]);
            } else if (bits) {
                const float f = float(array->da[i]);
                qint32 u;
                std::memcpy(&u, &f, 4);
                out += QByteArray::number(u);
            } else {
                out += number(array->da[i]);
            }
        }
        out += '\n' + indent + "}\n";
        return;
    }
    if (n.block || !n.children.isEmpty() || n.props.isEmpty()) {
        out += " {\n";
        for (const Node &c : n.children)
            asciiNode(out, c, depth + 1);
        out += indent + "}\n";
    } else {
        out += '\n';
    }
}

} // namespace

QByteArray writeAscii(const Document &doc)
{
    const int version = doc.version > 0 ? doc.version : 7400;
    QByteArray out = "; FBX " + QByteArray::number(version / 1000) + '.' + QByteArray::number(version / 100 % 10) + '.' + QByteArray::number(version / 10 % 10)
                   + " project file\n; ----------------------------------------------------\n\n";
    for (const Node &n : doc.root.children) {
        asciiNode(out, n, 0);
        out += '\n';
    }
    return out;
}

QByteArray write(const Document &doc)
{
    return doc.ascii ? writeAscii(doc) : writeBinary(doc);
}

} // namespace obc::codec::fbx

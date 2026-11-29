// VizScript run-time values (specs/script/language.md VL§3, runtime.md VR§8.2).
// The language is statically typed, so most code knows what a slot holds;
// the tag is kept for Variants, map elements and memory management. Scalars,
// vertices and object references are stored inline; strings, colours,
// matrices, arrays, structures and the library types live in reference-
// counted boxes with copy-on-write (value semantics, VL§8).
#pragma once

#include <QByteArray>
#include <QJsonValue>
#include <QMap>

#include <array>
#include <cstring>
#include <utility>
#include <vector>

namespace obc::vs {

struct Type;
struct StructDef;

// What a Value holds at run time.
enum class VK : quint8 {
    Empty, // an empty Variant, an uninitialised slot
    Int,
    Double,
    Bool,
    String,
    Vertex,
    Color,
    Matrix,
    Object,
    Array,
    Struct,
    DateTime,
    Uuid,
    StringMap,
    Json,
    Ref, // a ByRef parameter: points at the caller's storage
};

// A reference to an engine object (VO§1): a handle of the host's model and
// the class it is seen as (sub-object views share their container's handle).
struct ObjRef {
    qint64 handle; // 0: Null
    quint32 cls;   // ClassInfo::id (trivial: Value keeps it in a union; brace-initialise)
    bool isNull() const { return handle == 0; }
    friend bool operator==(const ObjRef &a, const ObjRef &b) { return a.handle == b.handle && a.cls == b.cls; }
};

struct Box {
    int refs = 1;
    virtual ~Box() = default;
    virtual Box *clone() const = 0;
};

class Value;

struct StrBox final : Box {
    QByteArray s;
    explicit StrBox(QByteArray v) : s(std::move(v)) {}
    Box *clone() const override { return new StrBox(s); }
};
struct ColorBox final : Box {
    std::array<double, 4> c{0, 0, 0, 1};
    Box *clone() const override { return new ColorBox(*this); }
};
struct MatrixBox final : Box {
    std::array<double, 16> m{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}; // column-major (VL§3)
    Box *clone() const override { return new MatrixBox(*this); }
};
struct DateTimeBox final : Box {
    int year = 2000, month = 1, day = 1, hour = 0, minute = 0, second = 0;
    int dayOfWeek = 0, dayOfYear = 0; // filled by Normalize() (VO§2.9)
    Box *clone() const override { return new DateTimeBox(*this); }
};
struct UuidBox final : Box {
    std::array<quint8, 16> b{};
    Box *clone() const override { return new UuidBox(*this); }
};
struct JsonBox final : Box {
    QJsonValue j;
    Box *clone() const override { return new JsonBox(*this); }
};
struct ArrayBox;
struct StructBox;
struct StringMapBox;

class Value
{
public:
    Value() noexcept { m_u.i64 = 0; }
    ~Value() { release(); }
    Value(const Value &o) noexcept : m_k(o.m_k), m_u(o.m_u) { retain(); }
    Value(Value &&o) noexcept : m_k(o.m_k), m_u(o.m_u) { o.m_k = VK::Empty; }
    Value &operator=(const Value &o) noexcept
    {
        if (this != &o) {
            if (o.boxed())
                o.m_u.box->refs++;
            release();
            m_k = o.m_k;
            m_u = o.m_u;
        }
        return *this;
    }
    Value &operator=(Value &&o) noexcept
    {
        if (this != &o) {
            release();
            m_k = o.m_k;
            m_u = o.m_u;
            o.m_k = VK::Empty;
        }
        return *this;
    }

    static Value fromInt(qint32 v) { Value r; r.m_k = VK::Int; r.m_u.i = v; return r; }
    static Value fromDouble(double v) { Value r; r.m_k = VK::Double; r.m_u.d = v; return r; }
    static Value fromBool(bool v) { Value r; r.m_k = VK::Bool; r.m_u.b = v; return r; }
    static Value fromString(QByteArray s) { return fromBox(VK::String, new StrBox(std::move(s))); }
    static Value fromVertex(float x, float y, float z) { Value r; r.m_k = VK::Vertex; r.m_u.v[0] = x; r.m_u.v[1] = y; r.m_u.v[2] = z; return r; }
    static Value fromColor(double r, double g, double b, double a);
    static Value fromObject(ObjRef o) { Value r; r.m_k = VK::Object; r.m_u.o = o; return r; }
    static Value fromRef(Value *target) { Value r; r.m_k = VK::Ref; r.m_u.ref = target; return r; }
    static Value fromBox(VK k, Box *b) { Value r; r.m_k = k; r.m_u.box = b; return r; }

    // Back to Empty (a frame's registers on return).
    void clear() { release(); }
    // In-place scalar stores (the interpreter's hot paths).
    void setInt(qint32 v)
    {
        if (boxed())
            release();
        m_k = VK::Int;
        m_u.i = v;
    }
    void setDouble(double v)
    {
        if (boxed())
            release();
        m_k = VK::Double;
        m_u.d = v;
    }
    void setBool(bool v)
    {
        if (boxed())
            release();
        m_k = VK::Bool;
        m_u.i64 = 0;
        m_u.b = v;
    }

    VK kind() const { return m_k; }
    bool isEmpty() const { return m_k == VK::Empty; }
    qint32 i() const { return m_u.i; }
    double d() const { return m_u.d; }
    bool b() const { return m_u.b; }
    const float *v() const { return m_u.v; }
    float *vMut() { return m_u.v; }
    ObjRef obj() const { return m_k == VK::Object ? m_u.o : ObjRef{}; }
    Value *ref() const { return m_u.ref; }
    Box *box() const { return m_u.box; }

    // Numeric reads that follow the run-time kind (Variants, mixed slots).
    double toDouble() const;
    qint32 toInt() const;

    const QByteArray &str() const;
    QByteArray &strMut();
    const std::array<double, 4> &color() const { return static_cast<const ColorBox *>(m_u.box)->c; }
    std::array<double, 4> &colorMut() { return static_cast<ColorBox *>(detach())->c; }
    const std::array<double, 16> &matrix() const { return static_cast<const MatrixBox *>(m_u.box)->m; }
    std::array<double, 16> &matrixMut() { return static_cast<MatrixBox *>(detach())->m; }
    const DateTimeBox &dateTime() const { return *static_cast<const DateTimeBox *>(m_u.box); }
    DateTimeBox &dateTimeMut() { return *static_cast<DateTimeBox *>(detach()); }
    const UuidBox &uuid() const { return *static_cast<const UuidBox *>(m_u.box); }
    UuidBox &uuidMut() { return *static_cast<UuidBox *>(detach()); }
    const JsonBox &json() const { return *static_cast<const JsonBox *>(m_u.box); }
    JsonBox &jsonMut() { return *static_cast<JsonBox *>(detach()); }
    const ArrayBox &array() const;
    ArrayBox &arrayMut();
    const StructBox &structure() const;
    StructBox &structureMut();
    const StringMapBox &stringMap() const;
    StringMapBox &stringMapMut();

    // Exact equality of kind and value (map change detection, VR§4.5).
    bool sameAs(const Value &o) const;

    // Copy-on-write: a private box for writing.
    Box *detach()
    {
        if (m_u.box->refs > 1) {
            Box *c = m_u.box->clone();
            m_u.box->refs--;
            m_u.box = c;
        }
        return m_u.box;
    }

private:
    bool boxed() const { return m_k >= VK::String && m_k != VK::Vertex && m_k != VK::Object && m_k != VK::Ref; }
    void retain() const
    {
        if (boxed())
            m_u.box->refs++;
    }
    void release()
    {
        if (boxed() && --m_u.box->refs == 0)
            delete m_u.box;
        m_k = VK::Empty;
    }

    VK m_k = VK::Empty;
    union U {
        qint64 i64;
        qint32 i;
        double d;
        bool b;
        float v[3];
        ObjRef o;
        Value *ref;
        Box *box;
    } m_u;
};

struct ArrayBox final : Box {
    const Type *elem = nullptr;
    std::vector<Value> items;
    Box *clone() const override { return new ArrayBox(*this); }
};
struct StructBox final : Box {
    const StructDef *def = nullptr;
    std::vector<Value> fields;
    Box *clone() const override { return new StructBox(*this); }
};
struct StringMapBox final : Box {
    QMap<QByteArray, Value> map;
    Box *clone() const override { return new StringMapBox(*this); }
};

inline const ArrayBox &Value::array() const { return *static_cast<const ArrayBox *>(m_u.box); }
inline ArrayBox &Value::arrayMut() { return *static_cast<ArrayBox *>(detach()); }
inline const StructBox &Value::structure() const { return *static_cast<const StructBox *>(m_u.box); }
inline StructBox &Value::structureMut() { return *static_cast<StructBox *>(detach()); }
inline const StringMapBox &Value::stringMap() const { return *static_cast<const StringMapBox *>(m_u.box); }
inline StringMapBox &Value::stringMapMut() { return *static_cast<StringMapBox *>(detach()); }
inline const QByteArray &Value::str() const { return static_cast<const StrBox *>(m_u.box)->s; }
inline QByteArray &Value::strMut() { return static_cast<StrBox *>(detach())->s; }
inline Value Value::fromColor(double r, double g, double b, double a)
{
    auto *c = new ColorBox;
    c->c = {r, g, b, a};
    return fromBox(VK::Color, c);
}

} // namespace obc::vs

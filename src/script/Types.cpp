#include "Types.h"

#include <QFile>

#include <cmath>

static void initScriptResources()
{
    Q_INIT_RESOURCE(obcscript);
}

namespace obc::vs {

int StructDef::field(const QByteArray &lowerName) const
{
    for (int i = 0; i < fieldNames.size(); ++i)
        if (fieldNames[i].toLower() == lowerName)
            return i;
    return -1;
}

const QList<const MemberInfo *> *ClassInfo::find(const QByteArray &lowerName) const
{
    for (const ClassInfo *c = this; c; c = c->base)
        if (auto it = c->members.constFind(lowerName); it != c->members.cend())
            return &*it;
    return nullptr;
}

bool ClassInfo::derivesFrom(const ClassInfo *other) const
{
    for (const ClassInfo *c = this; c; c = c->base)
        if (c == other)
            return true;
    return false;
}

Types &Types::instance()
{
    static Types t;
    return t;
}

Type *Types::make(TK k, const QByteArray &name, const ClassInfo *cls)
{
    m_types.push_back(std::make_unique<Type>());
    Type *t = m_types.back().get();
    t->kind = k;
    t->name = name;
    t->cls = cls;
    return t;
}

namespace {

QByteArray readResource(const QString &path)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

} // namespace

Types::Types()
{
    initScriptResources();
    // Classes first (members refer to them by name).
    const QByteArray sig = readResource(QStringLiteral(":/obcscript/builtins.sig")) + '\n'
                           + readResource(QStringLiteral(":/obcscript/extra.sig"));
    for (const QByteArray &line : sig.split('\n')) {
        if (!line.startsWith("class "))
            continue;
        const QList<QByteArray> w = line.split(' ');
        if (m_classes.contains(w[1].toLower()))
            continue;
        m_classStore.push_back(std::make_unique<ClassInfo>());
        ClassInfo *c = m_classStore.back().get();
        c->name = w[1];
        c->id = quint32(m_classList.size());
        m_classList.append(c);
        m_classes.insert(w[1].toLower(), c);
    }
    for (const QByteArray &line : sig.split('\n'))
        if (line.startsWith("class ")) {
            const QList<QByteArray> w = line.split(' ');
            if (w.size() > 2 && !w[2].isEmpty() && m_classes.value(w[1].toLower()) && !m_classes.value(w[1].toLower())->base)
                m_classes.value(w[1].toLower())->base = m_classes.value(w[2].toLower());
        }
    m_global = m_classes.value("$global");

    auto valueClass = [&](const char *n) {
        ClassInfo *c = m_classes.value(QByteArray(n).toLower());
        if (c)
            c->valueType = true;
        return c;
    };
    m_void = make(TK::Void, "Void");
    m_int = make(TK::Integer, "Integer", valueClass("Integer"));
    m_double = make(TK::Double, "Double", valueClass("Double"));
    m_bool = make(TK::Boolean, "Boolean", valueClass("Boolean"));
    m_string = make(TK::String, "String", valueClass("String"));
    m_text = make(TK::Text, "Text", valueClass("Text"));
    m_vertex = make(TK::Vertex, "Vertex", valueClass("Vertex"));
    m_color = make(TK::Color, "Color", valueClass("Color"));
    m_matrix = make(TK::Matrix, "Matrix", valueClass("Matrix"));
    m_variant = make(TK::Variant, "Variant", valueClass("Variant"));
    m_dateTime = make(TK::DateTime, "DateTime", valueClass("DateTime"));
    m_uuid = make(TK::Uuid, "Uuid", valueClass("Uuid"));
    m_stringMap = make(TK::StringMap, "StringMap", valueClass("StringMap"));
    m_json = make(TK::Json, "Json", valueClass("Json"));
    m_null = make(TK::Null, "$null_type");
    m_script = make(TK::Script, "Script", valueClass("Script"));
    m_any = make(TK::Any, "Type");
    valueClass("Array");
    for (const Type *t : {m_void, m_int, m_double, m_bool, m_string, m_text, m_vertex, m_color, m_matrix, m_variant, m_dateTime,
                          m_uuid, m_stringMap, m_json, m_script})
        m_byName.insert(t->name.toLower(), t);
    for (ClassInfo *c : std::as_const(m_classes))
        if (!c->valueType && c != m_global && !m_byName.contains(c->name.toLower()))
            m_byName.insert(c->name.toLower(), object(c));

    load(sig);
    // VO§2.2: a container without an alpha reads Alpha.Value 100 (o10).
    if (auto *m = const_cast<MemberInfo *>(memberNamed("Alpha.Value")))
        m->nullDefault = Value::fromDouble(100.0);

    // Constants (VO§4).
    for (const QByteArray &line : readResource(QStringLiteral(":/obcscript/constants.tsv")).split('\n')) {
        if (line.isEmpty() || line.startsWith('#'))
            continue;
        const QList<QByteArray> w = line.split('\t');
        if (w.size() < 2)
            continue;
        Constant c;
        const QByteArray v = w[1].trimmed();
        if (w[0] == "True" || w[0] == "False") {
            continue; // keywords
        } else if (w[0] == "Null") {
            continue;
        } else if (w[0] == "M_PI") {
            c.type = m_double;
            c.value = Value::fromDouble(M_PI);
        } else if (v.contains('.')) {
            c.type = m_double;
            c.value = Value::fromDouble(v.toDouble());
        } else {
            c.type = m_int;
            c.value = Value::fromInt(v.toInt());
        }
        m_constants.insert(w[0].toLower(), c);
    }
}

const Type *Types::array(const Type *elem)
{
    if (auto it = m_arrays.constFind(elem); it != m_arrays.cend())
        return *it;
    Type *t = make(TK::Array, "Array[" + elem->name + ']', m_classes.value("array"));
    t->elem = elem;
    m_arrays.insert(elem, t);
    return t;
}

const Type *Types::object(const ClassInfo *cls)
{
    if (!cls)
        return nullptr;
    if (auto it = m_objects.constFind(cls); it != m_objects.cend())
        return *it;
    Type *t = make(TK::Object, cls->name, cls);
    m_objects.insert(cls, t);
    return t;
}

const Type *Types::objectNamed(const QByteArray &className)
{
    return object(m_classes.value(className.toLower()));
}

const Type *Types::selfType(const QByteArray &name, const ClassInfo *base)
{
    const QByteArray key = name + '/' + base->name;
    if (auto it = m_selves.constFind(key); it != m_selves.cend())
        return *it;
    Type *t = make(TK::Self, name, base);
    m_selves.insert(key, t);
    return t;
}

const Type *Types::parseTypeName(const QByteArray &name)
{
    if (name == "-")
        return nullptr;
    if (name == "Type")
        return m_any;
    if (name.startsWith("Array[") && name.endsWith(']')) {
        const Type *e = parseTypeName(name.mid(6, name.size() - 7));
        return e ? array(e) : nullptr;
    }
    if (const Type *t = m_byName.value(name.toLower()))
        return t;
    return m_variant;
}

void Types::load(const QByteArray &sig)
{
    ClassInfo *cur = nullptr;
    for (QByteArray line : sig.split('\n')) {
        line = line.trimmed();
        if (line.isEmpty() || line.startsWith('#'))
            continue;
        if (line.startsWith("class ")) {
            cur = m_classes.value(line.split(' ')[1].toLower());
            continue;
        }
        if (!cur)
            continue;
        auto m = std::make_unique<MemberInfo>();
        m->owner = cur;
        const bool dep = line.endsWith(" dep");
        if (dep)
            line.chop(4);
        m->deprecated = dep;
        if (line.startsWith("P ")) {
            const QList<QByteArray> w = line.split(' ');
            m->kind = MemberInfo::Property;
            m->name = w.value(1);
            m->type = parseTypeName(w.value(2));
            m->readOnly = w.value(3) == "ro";
        } else if (line.startsWith("M ")) {
            const qsizetype open = line.indexOf('(');
            const QList<QByteArray> w = line.left(open).trimmed().split(' ');
            m->kind = MemberInfo::Method;
            m->name = w.value(1);
            m->type = parseTypeName(w.value(2));
            const QByteArray ps = line.mid(open + 1, line.lastIndexOf(')') - open - 1);
            for (const QByteArray &p : ps.split(';')) {
                if (p.trimmed().isEmpty())
                    continue;
                QList<QByteArray> pw = p.trimmed().split(' ');
                Param par;
                if (pw.first() == "out") {
                    par.out = true;
                    pw.removeFirst();
                }
                par.name = pw.value(0);
                par.type = parseTypeName(pw.value(1));
                // The reference names some output parameters `…_out` without the [out] mark
                // (GetBoundingBox(v1_out, v2_out), written by the engine [V m01_bbox]).
                if (par.name.endsWith("_out"))
                    par.out = true;
                m->params.append(par);
            }
        } else {
            continue;
        }
        m->qualified = cur->name + '.' + m->name;
        QList<const MemberInfo *> &list = cur->members[m->name.toLower()];
        m->overload = int(list.size());
        m->id = int(m_memberList.size());
        list.append(m.get());
        m_memberList.append(m.get());
        if (!m_qualified.contains(m->qualified))
            m_qualified.insert(m->qualified, m.get());
        m_memberStore.push_back(std::move(m));
    }
}

const MemberInfo *Types::memberNamed(const QByteArray &qualified, int overload) const
{
    const MemberInfo *m = m_qualified.value(qualified);
    if (!m || overload == 0)
        return m;
    const auto it = m->owner->members.constFind(m->name.toLower());
    return it != m->owner->members.cend() && overload < it->size() ? it->at(overload) : nullptr;
}

const Types::Constant *Types::constant(const QByteArray &lowerName) const
{
    auto it = m_constants.constFind(lowerName);
    return it == m_constants.cend() ? nullptr : &*it;
}

Value defaultValue(const Type *t)
{
    if (!t)
        return {};
    switch (t->kind) {
    case TK::Integer:
        return Value::fromInt(0);
    case TK::Double:
        return Value::fromDouble(0);
    case TK::Boolean:
        return Value::fromBool(false);
    case TK::String:
    case TK::Text:
        return Value::fromString({});
    case TK::Vertex:
        return Value::fromVertex(0, 0, 0);
    case TK::Color:
        return Value::fromColor(0, 0, 0, 1);
    case TK::Matrix:
        return Value::fromBox(VK::Matrix, new MatrixBox);
    case TK::DateTime:
        return Value::fromBox(VK::DateTime, new DateTimeBox);
    case TK::Uuid:
        return Value::fromBox(VK::Uuid, new UuidBox);
    case TK::StringMap:
        return Value::fromBox(VK::StringMap, new StringMapBox);
    case TK::Json:
        return Value::fromBox(VK::Json, new JsonBox);
    case TK::Array: {
        auto *a = new ArrayBox;
        a->elem = t->elem;
        return Value::fromBox(VK::Array, a);
    }
    case TK::Struct: {
        auto *s = new StructBox;
        s->def = t->sdef;
        for (const Type *f : t->sdef->fieldTypes)
            s->fields.push_back(defaultValue(f));
        return Value::fromBox(VK::Struct, s);
    }
    case TK::Object:
    case TK::Self:
    case TK::Null:
    case TK::Script:
        return Value::fromObject({0, t->cls ? t->cls->id : 0});
    case TK::Void:
    case TK::Variant:
    case TK::Any:
        break;
    }
    return {};
}

} // namespace obc::vs

#include "FbxFile.h"

#include <QtEndian>

#include <zlib.h>

#include <cmath>
#include <cstring>

namespace obc::codec::fbx {

// --- node helpers -----------------------------------------------------------------------

const Node *Node::child(const char *n) const
{
    for (const Node &c : children)
        if (c.name == n)
            return &c;
    return nullptr;
}

QList<const Node *> Node::all(const char *n) const
{
    QList<const Node *> out;
    for (const Node &c : children)
        if (c.name == n)
            out.append(&c);
    return out;
}

QList<double> Node::doubles() const
{
    QList<double> out;
    for (const Value &v : props) {
        if (v.kind == Value::DoubleArray)
            return v.da;
        if (v.kind == Value::IntArray) {
            out.reserve(v.ia.size());
            for (qint64 i : v.ia)
                out.append(double(i));
            return out;
        }
    }
    for (const Value &v : props)
        if (v.isNumber())
            out.append(v.number());
    return out;
}

QList<qint64> Node::integers() const
{
    QList<qint64> out;
    for (const Value &v : props) {
        if (v.kind == Value::IntArray)
            return v.ia;
        if (v.kind == Value::DoubleArray) {
            out.reserve(v.da.size());
            for (double d : v.da)
                out.append(qint64(d));
            return out;
        }
    }
    for (const Value &v : props)
        if (v.isNumber())
            out.append(v.integer());
    return out;
}

QByteArray Node::string(int index) const
{
    int k = 0;
    for (const Value &v : props)
        if (v.kind == Value::String || v.kind == Value::Raw) {
            if (k++ == index)
                return v.s;
        }
    return {};
}

// --- binary -----------------------------------------------------------------------------

namespace {

const char kMagic[] = "Kaydara FBX Binary  ";

struct BinReader {
    const QByteArray &d;
    qsizetype pos = 0;
    bool wide = false; // version >= 7500: 64-bit record header
    QString error;

    bool need(qsizetype n)
    {
        if (n < 0 || pos + n > d.size()) {
            if (error.isEmpty())
                error = QStringLiteral("unexpected end of the file at offset %1").arg(pos);
            return false;
        }
        return true;
    }
    template <typename T> T get()
    {
        if (!need(qsizetype(sizeof(T))))
            return T{};
        T v;
        std::memcpy(&v, d.constData() + pos, sizeof(T));
        pos += qsizetype(sizeof(T));
        return qFromLittleEndian(v);
    }
    quint64 word() { return wide ? get<quint64>() : quint64(get<quint32>()); }

    bool array(char type, Value *v)
    {
        const quint32 count = get<quint32>(), encoding = get<quint32>(), stored = get<quint32>();
        v->code = type;
        const qsizetype elem = (type == 'd' || type == 'l') ? 8 : (type == 'b' || type == 'c') ? 1 : 4;
        if (!error.isEmpty() || !need(qsizetype(stored)))
            return false;
        if (quint64(count) * quint64(elem) > (quint64(1) << 31)) {
            error = QStringLiteral("array too large");
            return false;
        }
        QByteArray raw;
        if (encoding == 0) {
            if (qsizetype(count) * elem > qsizetype(stored)) {
                error = QStringLiteral("array shorter than its count");
                return false;
            }
            raw = QByteArray::fromRawData(d.constData() + pos, qsizetype(count) * elem);
        } else {
            raw.resize(qsizetype(count) * elem);
            uLongf len = uLongf(raw.size());
            const int rc = uncompress(reinterpret_cast<Bytef *>(raw.data()), &len, reinterpret_cast<const Bytef *>(d.constData() + pos), uLong(stored));
            if (rc != Z_OK || qsizetype(len) != raw.size()) {
                error = QStringLiteral("a compressed array cannot be unpacked");
                return false;
            }
        }
        pos += qsizetype(stored);
        const char *p = raw.constData();
        if (type == 'd' || type == 'f') {
            v->kind = Value::DoubleArray;
            v->da.resize(count);
            for (quint32 i = 0; i < count; ++i) {
                if (type == 'd') {
                    quint64 u;
                    std::memcpy(&u, p + i * 8, 8);
                    u = qFromLittleEndian(u);
                    double x;
                    std::memcpy(&x, &u, 8);
                    v->da[i] = x;
                } else {
                    quint32 u;
                    std::memcpy(&u, p + i * 4, 4);
                    u = qFromLittleEndian(u);
                    float x;
                    std::memcpy(&x, &u, 4);
                    v->da[i] = double(x);
                }
            }
        } else {
            v->kind = Value::IntArray;
            v->ia.resize(count);
            for (quint32 i = 0; i < count; ++i) {
                if (type == 'l') {
                    qint64 u;
                    std::memcpy(&u, p + i * 8, 8);
                    v->ia[i] = qFromLittleEndian(u);
                } else if (type == 'i') {
                    qint32 u;
                    std::memcpy(&u, p + i * 4, 4);
                    v->ia[i] = qFromLittleEndian(u);
                } else {
                    v->ia[i] = p[i] ? 1 : 0;
                }
            }
        }
        return true;
    }

    bool property(Value *v)
    {
        const char type = char(get<quint8>());
        v->code = type;
        switch (type) {
        case 'Y': v->kind = Value::Int; v->i = get<qint16>(); break;
        case 'C': v->kind = Value::Int; v->i = get<quint8>() ? 1 : 0; break;
        case 'I': v->kind = Value::Int; v->i = get<qint32>(); break;
        case 'L': v->kind = Value::Int; v->i = get<qint64>(); break;
        case 'F': {
            const quint32 u = get<quint32>();
            float f;
            std::memcpy(&f, &u, 4);
            v->kind = Value::Double;
            v->d = double(f);
            break;
        }
        case 'D': {
            const quint64 u = get<quint64>();
            double f;
            std::memcpy(&f, &u, 8);
            v->kind = Value::Double;
            v->d = f;
            break;
        }
        case 'S':
        case 'R': {
            const quint32 n = get<quint32>();
            if (!need(qsizetype(n)))
                return false;
            v->kind = type == 'S' ? Value::String : Value::Raw;
            v->s = d.mid(pos, qsizetype(n));
            pos += qsizetype(n);
            break;
        }
        case 'f':
        case 'd':
        case 'l':
        case 'i':
        case 'b':
        case 'c':
            return array(type, v);
        default:
            error = QStringLiteral("unknown property type 0x%1 at offset %2").arg(int(quint8(type)), 0, 16).arg(pos - 1);
            return false;
        }
        return error.isEmpty();
    }

    // false at a null record or on an error.
    bool node(Node *out, int depth)
    {
        const quint64 end = word(), count = word(), listLen = word();
        const quint8 nameLen = get<quint8>();
        if (!error.isEmpty())
            return false;
        if (end == 0)
            return false; // the null record closing a list
        if (depth > 64 || end > quint64(d.size()) || !need(nameLen)) {
            if (error.isEmpty())
                error = QStringLiteral("damaged node record at offset %1").arg(pos);
            return false;
        }
        out->name = d.mid(pos, nameLen);
        pos += nameLen;
        const qsizetype propsEnd = pos + qsizetype(listLen);
        out->props.reserve(qsizetype(qMin<quint64>(count, 64)));
        for (quint64 i = 0; i < count; ++i) {
            Value v;
            if (!property(&v))
                return false;
            out->props.append(std::move(v));
        }
        if (propsEnd <= d.size() && propsEnd >= pos)
            pos = propsEnd;
        out->block = pos < qsizetype(end);
        while (pos < qsizetype(end)) {
            Node c;
            if (!node(&c, depth + 1)) {
                if (!error.isEmpty())
                    return false;
                break;
            }
            out->children.append(std::move(c));
        }
        pos = qsizetype(end);
        return true;
    }
};

bool parseBinary(const QByteArray &data, Document *doc, QString *error)
{
    BinReader r{data, 0, false, {}};
    r.pos = 23;
    doc->version = int(r.get<quint32>());
    doc->ascii = false;
    r.wide = doc->version >= 7500;
    while (r.pos < data.size()) {
        Node n;
        if (!r.node(&n, 0))
            break;
        doc->root.children.append(std::move(n));
    }
    if (!r.error.isEmpty()) {
        if (error)
            *error = r.error;
        return false;
    }
    return true;
}

// --- ASCII ------------------------------------------------------------------------------

struct TextReader {
    const QByteArray &d;
    qsizetype pos = 0;
    QString error;

    bool atEnd() const { return pos >= d.size(); }
    char cur() const { return pos < d.size() ? d[pos] : '\0'; }
    void skipInline()
    {
        while (!atEnd() && (cur() == ' ' || cur() == '\t' || cur() == '\r'))
            ++pos;
    }
    void skipAll()
    {
        for (;;) {
            while (!atEnd() && (cur() == ' ' || cur() == '\t' || cur() == '\r' || cur() == '\n'))
                ++pos;
            if (cur() == ';') {
                while (!atEnd() && cur() != '\n')
                    ++pos;
                continue;
            }
            return;
        }
    }
    static Value scalar(const QByteArray &tok)
    {
        Value v;
        bool ok = false;
        const qint64 i = tok.toLongLong(&ok);
        if (ok) {
            v.kind = Value::Int;
            v.i = i;
            return v;
        }
        const double f = tok.toDouble(&ok);
        if (ok) {
            v.kind = Value::Double;
            v.d = f;
            return v;
        }
        v.kind = Value::String; // a bare word (T, Y, W, …)
        v.s = tok;
        return v;
    }
    QByteArray token()
    {
        const qsizetype a = pos;
        while (!atEnd() && !std::strchr(", \t\r\n{}", cur()))
            ++pos;
        return d.mid(a, pos - a);
    }
    bool array(Value *v)
    {
        ++pos; // '*'
        token(); // the count
        skipAll();
        if (cur() != '{') {
            error = QStringLiteral("array without a body at offset %1").arg(pos);
            return false;
        }
        ++pos;
        skipAll();
        if (cur() == 'a') {
            ++pos;
            skipInline();
            if (cur() == ':')
                ++pos;
        }
        bool allInt = true;
        QList<double> vals;
        for (;;) {
            skipAll();
            if (atEnd()) {
                error = QStringLiteral("array not closed");
                return false;
            }
            if (cur() == '}') {
                ++pos;
                break;
            }
            if (cur() == ',') {
                ++pos;
                continue;
            }
            const QByteArray t = token();
            if (t.isEmpty()) {
                error = QStringLiteral("unexpected character in an array at offset %1").arg(pos);
                return false;
            }
            const Value s = scalar(t);
            if (s.kind == Value::Double)
                allInt = false;
            vals.append(s.number());
        }
        if (allInt) {
            v->kind = Value::IntArray;
            v->ia.reserve(vals.size());
            for (double x : vals)
                v->ia.append(qint64(x));
        } else {
            v->kind = Value::DoubleArray;
            v->da = std::move(vals);
        }
        return true;
    }
    bool nodes(Node *parent, int depth)
    {
        for (;;) {
            skipAll();
            if (atEnd())
                return depth == 0;
            if (cur() == '}') {
                ++pos;
                return depth > 0;
            }
            const qsizetype a = pos;
            while (!atEnd() && cur() != ':' && cur() != '\n')
                ++pos;
            if (cur() != ':' || depth > 64) {
                error = QStringLiteral("expected a node name at offset %1").arg(a);
                return false;
            }
            Node n;
            n.name = d.mid(a, pos - a).trimmed();
            ++pos;
            bool afterComma = false;
            for (;;) {
                skipInline();
                if (atEnd())
                    break;
                const char c = cur();
                if (c == '\n' || c == ';') {
                    if (!afterComma)
                        break;
                    skipAll();
                    continue;
                }
                if (c == '{') {
                    ++pos;
                    n.block = true;
                    if (!nodes(&n, depth + 1)) {
                        if (error.isEmpty())
                            error = QStringLiteral("block not closed (node %1)").arg(QString::fromLatin1(n.name));
                        return false;
                    }
                    break;
                }
                if (c == '}')
                    break; // closes the parent
                if (c == ',') {
                    ++pos;
                    afterComma = true;
                    continue;
                }
                afterComma = false;
                Value v;
                if (c == '"') {
                    const qsizetype e = d.indexOf('"', pos + 1);
                    if (e < 0) {
                        error = QStringLiteral("string not closed at offset %1").arg(pos);
                        return false;
                    }
                    v.kind = Value::String;
                    v.s = d.mid(pos + 1, e - pos - 1);
                    v.s.replace("&quot;", "\"");
                    pos = e + 1;
                } else if (c == '*') {
                    if (!array(&v))
                        return false;
                } else {
                    const QByteArray t = token();
                    if (t.isEmpty()) {
                        error = QStringLiteral("unexpected character at offset %1").arg(pos);
                        return false;
                    }
                    v = scalar(t);
                }
                n.props.append(std::move(v));
            }
            parent->children.append(std::move(n));
        }
    }
};

bool looksAscii(const QByteArray &data)
{
    const QByteArray head = data.left(8192);
    return head.contains("FBXHeaderExtension") && !head.contains('\0');
}

bool parseAscii(const QByteArray &data, Document *doc, QString *error)
{
    TextReader r{data, 0, {}};
    doc->ascii = true;
    if (!r.nodes(&doc->root, 0)) {
        if (error)
            *error = r.error.isEmpty() ? QStringLiteral("unbalanced braces") : r.error;
        return false;
    }
    if (const Node *h = doc->root.child("FBXHeaderExtension"))
        if (const Node *v = h->child("FBXVersion"))
            doc->version = int(v->integers().value(0));
    return true;
}

} // namespace

bool isFbx(const QByteArray &data)
{
    return data.startsWith(kMagic) || looksAscii(data);
}

bool parse(const QByteArray &data, Document *doc, QString *error)
{
    *doc = Document();
    if (data.startsWith(kMagic) && data.size() >= 27)
        return parseBinary(data, doc, error);
    if (looksAscii(data))
        return parseAscii(data, doc, error);
    if (error)
        *error = QStringLiteral("not an FBX file");
    return false;
}

// --- scene level ------------------------------------------------------------------------

namespace {

// Binary: "Name\0\1Class"; ASCII: "Class::Name".
QString objectName(const QByteArray &s)
{
    const qsizetype z = s.indexOf(QByteArrayView("\0\1", 2));
    if (z >= 0)
        return QString::fromUtf8(s.left(z));
    const qsizetype c = s.indexOf("::");
    return QString::fromUtf8(c >= 0 ? s.mid(c + 2) : s);
}

// Properties70 `P: name, type, label, flags, values…` / Properties60 `Property: name, type, flags, values…`.
struct Props {
    QHash<QByteArray, QList<double>> numbers;
    QHash<QByteArray, QByteArray> strings;
};

Props readProps(const Node &obj)
{
    Props out;
    auto take = [&](const Node *list, const char *item, int skip) {
        if (!list)
            return;
        for (const Node &p : list->children) {
            if (p.name != item || p.props.isEmpty())
                continue;
            const QByteArray name = p.props[0].s;
            QList<double> nums;
            for (int i = skip; i < p.props.size(); ++i) {
                if (p.props[i].isNumber())
                    nums.append(p.props[i].number());
                else if (p.props[i].kind == Value::String && !out.strings.contains(name))
                    out.strings.insert(name, p.props[i].s);
            }
            if (!nums.isEmpty())
                out.numbers.insert(name, nums);
        }
    };
    take(obj.child("Properties70"), "P", 4);
    take(obj.child("Properties60"), "Property", 3);
    return out;
}

Vec3 vec(const Props &p, const char *name, Vec3 def)
{
    const QList<double> v = p.numbers.value(name);
    return v.size() >= 3 ? Vec3{v[0], v[1], v[2]} : def;
}

LayerElement layer(const Node &n, const char *values, const char *index)
{
    LayerElement e;
    if (const Node *c = n.child("Name"))
        e.name = QString::fromUtf8(c->string());
    if (const Node *c = n.child("MappingInformationType"))
        e.mapping = c->string();
    if (const Node *c = n.child("ReferenceInformationType"))
        e.reference = c->string();
    if (e.mapping == "ByVertice" || e.mapping == "ByVertex")
        e.mapping = "ByControlPoint";
    if (e.reference == "Index")
        e.reference = "IndexToDirect";
    if (const Node *c = n.child(values))
        e.values = c->doubles();
    if (index)
        if (const Node *c = n.child(index))
            e.index = c->integers();
    return e;
}

Mesh readMesh(const Node &n)
{
    Mesh m;
    if (const Node *c = n.child("Vertices"))
        m.vertices = c->doubles();
    if (const Node *c = n.child("PolygonVertexIndex"))
        m.polygonVertexIndex = c->integers();
    for (const Node *c : n.all("LayerElementNormal"))
        m.normals.append(layer(*c, "Normals", "NormalsIndex"));
    for (const Node *c : n.all("LayerElementUV"))
        m.uvs.append(layer(*c, "UV", "UVIndex"));
    for (const Node *c : n.all("LayerElementColor"))
        m.colors.append(layer(*c, "Colors", "ColorIndex"));
    if (const Node *c = n.child("LayerElementMaterial")) {
        m.materials = layer(*c, "Materials", nullptr);
        m.materials.index = c->child("Materials") ? c->child("Materials")->integers() : QList<qint64>();
        m.materials.values.clear();
    }
    if (const Node *c = n.child("LayerElementSmoothing")) {
        m.hasSmoothing = true;
        if (const Node *v = c->child("Smoothing"))
            m.smoothing = v->integers();
        if (const Node *v = c->child("MappingInformationType"))
            m.smoothingMapping = v->string();
    }
    return m;
}

Mat4 matrixOf(const Node *n)
{
    Mat4 m = identity();
    if (!n)
        return m;
    const QList<double> v = n->doubles();
    if (v.size() >= 16)
        for (int i = 0; i < 16; ++i)
            m[size_t(i)] = v[i];
    return m;
}

struct Link {
    qint64 child = 0, parent = 0;
    QByteArray property; // OP
};

} // namespace

double Settings::frameRate() const
{
    switch (timeMode) {
    case 1: return 120;
    case 2: return 100;
    case 3: return 60;
    case 4: return 50;
    case 5: return 48;
    case 6: return 30;
    case 7: return 30;       // drop frame
    case 8: return 29.97;    // NTSC drop
    case 9: return 29.97;    // NTSC full
    case 10: return 25;
    case 11: return 24;
    case 12: return 1000;
    case 13: return 23.976;
    case 14: return customFrameRate > 0 ? customFrameRate : 0;
    case 15: return 96;
    case 16: return 72;
    case 17: return 59.94;
    case 18: return 119.88;
    default: return 0; // 0 = the application's default
    }
}

bool load(const QByteArray &data, Scene *scene, QString *error)
{
    Document doc;
    return parse(data, &doc, error) && load(doc, scene, error);
}

bool load(const Document &doc, Scene *scene, QString *error)
{
    *scene = Scene();
    scene->version = doc.version;
    const Node *objects = doc.root.child("Objects");
    if (!objects) {
        if (error)
            *error = QStringLiteral("the file has no Objects section");
        return false;
    }

    if (const Node *gs = doc.root.child("GlobalSettings")) {
        const Props p = readProps(*gs);
        auto num = [&](const char *n, double def) { return p.numbers.value(n, {def}).value(0, def); };
        Settings &s = scene->settings;
        s.upAxis = int(num("UpAxis", 1));
        s.upAxisSign = int(num("UpAxisSign", 1));
        s.frontAxis = int(num("FrontAxis", 2));
        s.frontAxisSign = int(num("FrontAxisSign", 1));
        s.coordAxis = int(num("CoordAxis", 0));
        s.coordAxisSign = int(num("CoordAxisSign", 1));
        s.unitScaleFactor = num("UnitScaleFactor", 1);
        s.timeMode = int(num("TimeMode", 0));
        s.customFrameRate = num("CustomFrameRate", -1);
        s.timeSpanStart = qint64(num("TimeSpanStart", 0));
        s.timeSpanStop = qint64(num("TimeSpanStop", 0));
    }

    // Object ids: the first number (7.x) or, for the name-keyed 6.x layout, a made-up one.
    QHash<QByteArray, qint64> byName;
    qint64 synthetic = -1000;
    auto idOf = [&](const Node &n) {
        if (!n.props.isEmpty() && n.props[0].isNumber())
            return n.props[0].integer();
        const QByteArray key = n.string(0);
        if (!byName.contains(key))
            byName.insert(key, synthetic--);
        return byName.value(key);
    };
    byName.insert("Model::Scene", 0);

    enum Kind { KModel, KMesh, KMaterial, KTexture, KVideo, KSkin, KCluster, KStack, KLayer, KCurveNode, KCurve, KAttribute, KOther };
    QHash<qint64, Kind> kinds;
    QHash<qint64, Cluster> clusters;
    QHash<qint64, CurveNode> curveNodes;
    QHash<qint64, Curve> curves;
    QHash<qint64, AnimLayer> layers;
    QHash<qint64, AnimStack> stacks;
    QList<qint64> stackOrder;
    struct Video {
        QString fileName, relativeFileName;
        QByteArray content;
    };
    QHash<qint64, Video> videos;

    for (const Node &o : objects->children) {
        const qint64 id = idOf(o);
        const QString name = objectName(o.string(0));
        const QByteArray sub = o.string(1);
        if (o.name == "Model") {
            Model m;
            m.id = id;
            m.name = name;
            m.type = sub;
            const Props p = readProps(o);
            m.props = p.numbers;
            m.strings = p.strings;
            scene->modelOrder.append(id);
            m.translation = vec(p, "Lcl Translation", m.translation);
            m.rotation = vec(p, "Lcl Rotation", m.rotation);
            m.scaling = vec(p, "Lcl Scaling", m.scaling);
            m.preRotation = vec(p, "PreRotation", m.preRotation);
            m.postRotation = vec(p, "PostRotation", m.postRotation);
            m.rotationOffset = vec(p, "RotationOffset", m.rotationOffset);
            m.rotationPivot = vec(p, "RotationPivot", m.rotationPivot);
            m.scalingOffset = vec(p, "ScalingOffset", m.scalingOffset);
            m.scalingPivot = vec(p, "ScalingPivot", m.scalingPivot);
            m.geometricTranslation = vec(p, "GeometricTranslation", m.geometricTranslation);
            m.geometricRotation = vec(p, "GeometricRotation", m.geometricRotation);
            m.geometricScaling = vec(p, "GeometricScaling", m.geometricScaling);
            m.rotationOrder = int(p.numbers.value("RotationOrder", {0}).value(0));
            m.rotationActive = p.numbers.value("RotationActive", {0}).value(0) != 0;
            m.inheritType = int(p.numbers.value("InheritType", {0}).value(0));
            m.visibility = p.numbers.value("Visibility", {1}).value(0);
            if (o.child("Vertices")) { // 6.x: the mesh lives in the model
                Mesh mesh = readMesh(o);
                mesh.id = synthetic--;
                mesh.name = name;
                m.geometry = mesh.id;
                kinds.insert(mesh.id, KMesh);
                scene->meshes.insert(mesh.id, mesh);
            }
            scene->models.insert(id, m);
            kinds.insert(id, KModel);
        } else if (o.name == "Geometry") {
            if (sub != "Mesh" && !o.child("Vertices"))
                continue; // shapes, lines, NURBS: not read
            Mesh m = readMesh(o);
            m.id = id;
            m.name = name;
            scene->meshes.insert(id, m);
            kinds.insert(id, KMesh);
        } else if (o.name == "Material") {
            Material m;
            m.id = id;
            m.name = name;
            if (const Node *c = o.child("ShadingModel"))
                m.shadingModel = QString::fromLatin1(c->string());
            m.props = readProps(o).numbers;
            scene->materials.insert(id, m);
            kinds.insert(id, KMaterial);
        } else if (o.name == "Texture") {
            Texture t;
            t.id = id;
            t.name = name;
            if (const Node *c = o.child("FileName"))
                t.fileName = QString::fromUtf8(c->string());
            if (const Node *c = o.child("RelativeFilename"))
                t.relativeFileName = QString::fromUtf8(c->string());
            const Props p = readProps(o);
            t.uvSet = QString::fromUtf8(p.strings.value("UVSet"));
            t.translation = vec(p, "Translation", t.translation);
            t.scaling = vec(p, "Scaling", t.scaling);
            t.rotation = vec(p, "Rotation", t.rotation);
            if (const Node *c = o.child("ModelUVTranslation")) {
                const QList<double> v = c->doubles();
                if (v.size() >= 2 && !p.numbers.contains("Translation"))
                    t.translation = {v[0], v[1], 0};
            }
            if (const Node *c = o.child("ModelUVScaling")) {
                const QList<double> v = c->doubles();
                if (v.size() >= 2 && !p.numbers.contains("Scaling"))
                    t.scaling = {v[0], v[1], 1};
            }
            scene->textures.insert(id, t);
            kinds.insert(id, KTexture);
        } else if (o.name == "Video") {
            Video v;
            if (const Node *c = o.child("Filename"))
                v.fileName = QString::fromUtf8(c->string());
            if (const Node *c = o.child("FileName"))
                v.fileName = QString::fromUtf8(c->string());
            if (const Node *c = o.child("RelativeFilename"))
                v.relativeFileName = QString::fromUtf8(c->string());
            if (const Node *c = o.child("Content")) {
                for (const Value &val : c->props) {
                    if (val.kind == Value::Raw)
                        v.content += val.s;
                    else if (val.kind == Value::String)
                        v.content += doc.ascii ? QByteArray::fromBase64(val.s) : val.s;
                }
            }
            videos.insert(id, v);
            kinds.insert(id, KVideo);
        } else if (o.name == "Deformer") {
            if (sub == "Skin") {
                Skin s;
                s.id = id;
                scene->skins.insert(id, s);
                kinds.insert(id, KSkin);
            } else if (sub == "Cluster") {
                Cluster c;
                c.id = id;
                if (const Node *n = o.child("Indexes"))
                    c.indexes = n->integers();
                if (const Node *n = o.child("Weights"))
                    c.weights = n->doubles();
                c.transform = matrixOf(o.child("Transform"));
                c.transformLink = matrixOf(o.child("TransformLink"));
                clusters.insert(id, c);
                kinds.insert(id, KCluster);
            }
        } else if (o.name == "AnimationStack") {
            AnimStack s;
            s.id = id;
            s.name = name;
            const Props p = readProps(o);
            s.localStart = qint64(p.numbers.value("LocalStart", {0}).value(0));
            s.localStop = qint64(p.numbers.value("LocalStop", {0}).value(0));
            stacks.insert(id, s);
            stackOrder.append(id);
            kinds.insert(id, KStack);
        } else if (o.name == "AnimationLayer") {
            AnimLayer l;
            l.id = id;
            l.name = name;
            layers.insert(id, l);
            kinds.insert(id, KLayer);
        } else if (o.name == "AnimationCurveNode") {
            CurveNode n;
            n.id = id;
            const Props p = readProps(o);
            for (auto it = p.numbers.begin(); it != p.numbers.end(); ++it)
                n.defaults.insert(it.key(), it.value().value(0));
            curveNodes.insert(id, n);
            kinds.insert(id, KCurveNode);
        } else if (o.name == "AnimationCurve") {
            Curve c;
            if (const Node *n = o.child("Default"))
                c.defaultValue = n->doubles().value(0);
            if (const Node *n = o.child("KeyTime"))
                c.times = n->integers();
            if (const Node *n = o.child("KeyValueFloat"))
                for (double v : n->doubles())
                    c.values.append(float(v));
            QList<qint64> flags, counts;
            QList<double> data;
            if (const Node *n = o.child("KeyAttrFlags"))
                flags = n->integers();
            if (const Node *n = o.child("KeyAttrDataFloat")) {
                // A float array; ASCII files (and integer arrays) hold the floats' bit patterns.
                bool bits = false;
                for (const Value &v : n->props)
                    bits = bits || v.kind == Value::IntArray || v.kind == Value::Int;
                if (bits) {
                    for (qint64 i : n->integers()) {
                        const quint32 u = quint32(i);
                        float fl;
                        std::memcpy(&fl, &u, 4);
                        data.append(double(fl));
                    }
                } else {
                    data = n->doubles();
                }
            }
            if (const Node *n = o.child("KeyAttrRefCount"))
                counts = n->integers();
            for (int run = 0; run < flags.size(); ++run) {
                const qint64 n = counts.value(run, 1);
                std::array<float, 4> d{0, 0, 0, 0};
                for (int k = 0; k < 4; ++k)
                    d[size_t(k)] = float(data.value(run * 4 + k));
                for (qint64 k = 0; k < n && c.flags.size() < c.times.size(); ++k) {
                    c.flags.append(flags[run]);
                    c.data.append(d);
                }
            }
            while (c.flags.size() < c.times.size()) {
                c.flags.append(c.flags.isEmpty() ? 0x4 : c.flags.last());
                c.data.append(c.data.isEmpty() ? std::array<float, 4>{0, 0, 0, 0} : c.data.last());
            }
            if (c.values.size() < c.times.size())
                c.times.resize(c.values.size());
            curves.insert(id, c);
            kinds.insert(id, KCurve);
        } else if (o.name == "NodeAttribute") {
            Attribute a;
            a.id = id;
            a.type = sub;
            a.props = readProps(o).numbers;
            scene->attributes.insert(id, a);
            kinds.insert(id, KAttribute);
        }
    }

    // Connections, in file order.
    QList<Link> links;
    if (const Node *cs = doc.root.child("Connections")) {
        auto ref = [&](const Value &v) {
            if (v.isNumber())
                return v.integer();
            if (!byName.contains(v.s))
                byName.insert(v.s, synthetic--);
            return byName.value(v.s);
        };
        for (const Node &c : cs->children) {
            if ((c.name != "C" && c.name != "Connect") || c.props.size() < 3)
                continue;
            Link l;
            l.child = ref(c.props[1]);
            l.parent = ref(c.props[2]);
            if (c.props[0].s == "OP" && c.props.size() >= 4)
                l.property = c.props[3].s;
            else if (c.props[0].s != "OO")
                continue;
            links.append(l);
        }
    }
    auto kind = [&](qint64 id) { return kinds.value(id, KOther); };
    for (const Link &l : links) {
        const Kind ck = kind(l.child), pk = kind(l.parent);
        if (ck == KModel && (pk == KModel || l.parent == 0 || pk == KOther) && pk != KCluster && l.property.isEmpty()) {
            if (pk == KModel) {
                scene->models[l.child].parent = l.parent;
                scene->models[l.parent].children.append(l.child);
            } else if (l.parent == 0) {
                scene->roots.append(l.child);
            }
        } else if (ck == KMesh && pk == KModel) {
            scene->models[l.parent].geometry = l.child;
        } else if (ck == KAttribute && pk == KModel) {
            scene->models[l.parent].attribute = l.child;
        } else if (ck == KMaterial && pk == KModel) {
            scene->models[l.parent].materials.append(l.child);
        } else if (ck == KTexture && pk == KMaterial) {
            scene->materials[l.parent].textures.insert(l.property.isEmpty() ? QByteArray("DiffuseColor") : l.property, l.child);
        } else if (ck == KVideo && pk == KTexture) {
            Texture &t = scene->textures[l.parent];
            const Video &v = videos[l.child];
            t.content = v.content;
            if (t.fileName.isEmpty())
                t.fileName = v.fileName;
            if (t.relativeFileName.isEmpty())
                t.relativeFileName = v.relativeFileName;
        } else if (ck == KSkin && pk == KMesh) {
            scene->skins[l.child].geometry = l.parent;
            scene->meshes[l.parent].skins.append(l.child);
        } else if (ck == KModel && pk == KCluster) {
            clusters[l.parent].bone = l.child;
        } else if (ck == KCurve && pk == KCurveNode) {
            curveNodes[l.parent].channels.insert(l.property, curves.value(l.child));
        } else if (ck == KCurveNode && pk != KLayer && !l.property.isEmpty()) {
            curveNodes[l.child].target = l.parent;
            curveNodes[l.child].property = l.property;
        }
    }
    // Containers of containers once their members are complete.
    for (const Link &l : links)
        if (kind(l.child) == KCluster && kind(l.parent) == KSkin)
            scene->skins[l.parent].clusters.append(clusters.value(l.child));
    for (const Link &l : links)
        if (kind(l.child) == KCurveNode && kind(l.parent) == KLayer)
            layers[l.parent].nodes.append(curveNodes.value(l.child));
    for (const Link &l : links)
        if (kind(l.child) == KLayer && kind(l.parent) == KStack)
            stacks[l.parent].layers.append(layers.value(l.child));
    for (qint64 id : std::as_const(stackOrder))
        scene->stacks.append(stacks.value(id));
    // Models never connected to anything are roots too (some writers omit the link to 0).
    for (auto it = scene->models.begin(); it != scene->models.end(); ++it)
        if (it->parent == 0 && !scene->roots.contains(it.key()))
            scene->roots.append(it.key());
    return true;
}

// --- evaluation helpers -----------------------------------------------------------------

double evaluate(const Curve &c, qint64 ticks)
{
    const qsizetype n = qMin(c.times.size(), c.values.size());
    if (n == 0)
        return c.defaultValue;
    if (ticks <= c.times[0])
        return double(c.values[0]);
    if (ticks >= c.times[n - 1])
        return double(c.values[n - 1]);
    qsizetype lo = 0, hi = n - 1;
    while (hi - lo > 1) {
        const qsizetype mid = (lo + hi) / 2;
        (c.times[mid] <= ticks ? lo : hi) = mid;
    }
    const double v0 = double(c.values[lo]), v1 = double(c.values[hi]);
    const double dt = double(c.times[hi] - c.times[lo]) / double(TicksPerSecond);
    const double t = dt > 0 ? (double(ticks - c.times[lo]) / double(TicksPerSecond)) / dt : 0;
    const qint64 flags = c.flags.value(lo, 0x4);
    if (flags & 0x2) // constant; 0x100 = takes the next key's value
        return (flags & 0x100) ? v1 : v0;
    if (flags & 0x8) {
        const double m0 = double(c.data.value(lo)[0]), m1 = double(c.data.value(lo)[1]);
        const double t2 = t * t, t3 = t2 * t;
        return (2 * t3 - 3 * t2 + 1) * v0 + (t3 - 2 * t2 + t) * dt * m0 + (-2 * t3 + 3 * t2) * v1 + (t3 - t2) * dt * m1;
    }
    return v0 + (v1 - v0) * t;
}

Mat4 identity()
{
    return {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
}

Mat4 multiply(const Mat4 &a, const Mat4 &b)
{
    Mat4 r{};
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j) {
            double s = 0;
            for (int k = 0; k < 4; ++k)
                s += a[size_t(i * 4 + k)] * b[size_t(k * 4 + j)];
            r[size_t(i * 4 + j)] = s;
        }
    return r;
}

namespace {

Mat4 translate(const Vec3 &t, double sign = 1)
{
    Mat4 m = identity();
    m[12] = sign * t[0];
    m[13] = sign * t[1];
    m[14] = sign * t[2];
    return m;
}

Mat4 scale(const Vec3 &s)
{
    Mat4 m = identity();
    m[0] = s[0];
    m[5] = s[1];
    m[10] = s[2];
    return m;
}

// Row-vector rotation about one axis (0 X, 1 Y, 2 Z), degrees.
Mat4 axisRotation(int axis, double deg)
{
    const double a = deg * 3.14159265358979323846 / 180.0, c = std::cos(a), s = std::sin(a);
    Mat4 m = identity();
    const int i = (axis + 1) % 3, j = (axis + 2) % 3;
    m[size_t(i * 4 + i)] = c;
    m[size_t(i * 4 + j)] = s;
    m[size_t(j * 4 + i)] = -s;
    m[size_t(j * 4 + j)] = c;
    return m;
}

// Euler angles applied in the order's axis sequence (row vectors: first axis first).
Mat4 euler(const Vec3 &deg, int order)
{
    static const int seq[6][3] = {{0, 1, 2}, {0, 2, 1}, {1, 2, 0}, {1, 0, 2}, {2, 0, 1}, {2, 1, 0}};
    const int *s = seq[order >= 0 && order < 6 ? order : 0];
    return multiply(multiply(axisRotation(s[0], deg[size_t(s[0])]), axisRotation(s[1], deg[size_t(s[1])])), axisRotation(s[2], deg[size_t(s[2])]));
}

Mat4 transposed3(const Mat4 &m) // the inverse of a pure rotation
{
    Mat4 r = m;
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j)
            r[size_t(i * 4 + j)] = m[size_t(j * 4 + i)];
    return r;
}

} // namespace

Mat4 rotationMatrix(const Vec3 &degrees, int order)
{
    return euler(degrees, order);
}

Mat4 localMatrix(const Model &m, const Vec3 &t, const Vec3 &r, const Vec3 &s)
{
    // Row vectors: the chain is applied right to left of the column-vector formula.
    Mat4 x = translate(m.scalingPivot, -1);
    x = multiply(x, scale(s));
    x = multiply(x, translate(m.scalingPivot));
    x = multiply(x, translate(m.scalingOffset));
    x = multiply(x, translate(m.rotationPivot, -1));
    x = multiply(x, transposed3(euler(m.postRotation, 0)));
    x = multiply(x, euler(r, m.rotationOrder));
    x = multiply(x, euler(m.preRotation, 0));
    x = multiply(x, translate(m.rotationPivot));
    x = multiply(x, translate(m.rotationOffset));
    x = multiply(x, translate(t));
    return x;
}

} // namespace obc::codec::fbx

#include "SceneTree.h"

#include "engine/ReplyParser.h"

namespace obc {

// ---------------------------------------------------------------------------
// Items

TreeItem TreeItem::fromToken(const QString &token)
{
    TreeItem it;
    it.token = token;
    auto after = [&](QLatin1String prefix) { return token.mid(prefix.size()); };
    if (token.startsWith(QLatin1String("GEOM*"))) {
        it.kind = Kind::Geometry;
        it.object = after(QLatin1String("GEOM*"));
    } else if (token.startsWith(QLatin1String("SCENE*"))) {
        it.kind = Kind::Subscene;
        it.object = after(QLatin1String("SCENE*"));
    } else if (token.startsWith(QLatin1String("MATERIAL_DEFINITION*"))) {
        it.kind = Kind::MaterialDefinition;
        it.object = after(QLatin1String("MATERIAL_DEFINITION*"));
    } else if (token.startsWith(QLatin1String("MATERIAL*"))) {
        it.kind = Kind::Material;
        it.object = after(QLatin1String("MATERIAL*"));
    } else if (token.startsWith(QLatin1String("IMAGE*"))) {
        it.kind = Kind::Texture;
        it.object = after(QLatin1String("IMAGE*"));
    } else if (token.startsWith(u'#')) {
        // #c*TRANSFORMATION, #c*FUNCTION*<Name>, #c*ANIMATION, #c*<BUILTIN>
        const qsizetype star = token.indexOf(u'*');
        const QString rest = star < 0 ? QString() : token.mid(star + 1);
        if (rest == QLatin1String("TRANSFORMATION")) {
            it.kind = Kind::Transformation;
        } else if (rest.startsWith(QLatin1String("FUNCTION*"))) {
            it.kind = Kind::Function;
            it.name = rest.mid(9);
        } else if (rest == QLatin1String("ANIMATION")) {
            it.kind = Kind::Animation;
            it.name = rest;
        } else if (!rest.isEmpty() && !rest.contains(u'*')) {
            it.kind = Kind::BuiltIn;
            it.name = rest;
        } else if (rest.startsWith(QLatin1String("SHADER*")) && rest.count(u'*') == 1) {
            // The instance location `#c*SHADER*<Name>` (the answer of `#c*SHADER GET`, PSH§2.5).
            it.kind = Kind::BuiltIn;
            it.name = QStringLiteral("SHADER");
            it.cls = rest.mid(7);
        } else {
            it.kind = Kind::Other;
            it.name = rest;
        }
    }
    return it;
}

QString TreeItem::propertyPath() const
{
    switch (kind) {
    case Kind::Transformation:
        return {};
    case Kind::Geometry:
        return QStringLiteral("GEOM");
    case Kind::Subscene:
        return QStringLiteral("SUBSCENE");
    case Kind::Material:
        return QStringLiteral("MATERIAL");
    case Kind::Texture:
        // The IMAGE*#i token's property is TEXTURE (#c*TEXTURE DELETE, Q25 answer).
        return QStringLiteral("TEXTURE");
    case Kind::MaterialDefinition:
        return QStringLiteral("MATERIAL_DEFINITION");
    case Kind::Function:
        return QStringLiteral("FUNCTION*") + name;
    case Kind::BuiltIn:
    case Kind::Animation:
        return name;
    case Kind::Other:
        return token.startsWith(u'#') ? name : QString();
    }
    return {};
}

namespace {
QString prettify(const QString &id)
{
    QStringList words = id.split(u'_', Qt::SkipEmptyParts);
    for (QString &w : words)
        w = w.left(1).toUpper() + w.mid(1).toLower();
    return words.join(u' ');
}
} // namespace

QString TreeItem::displayName() const
{
    switch (kind) {
    case Kind::Transformation:
        return QStringLiteral("Transformation");
    case Kind::Geometry:
        return QStringLiteral("Geometry");
    case Kind::Subscene:
        return QStringLiteral("Subscene");
    case Kind::Material:
        return QStringLiteral("Material");
    case Kind::Texture:
        return QStringLiteral("Texture");
    case Kind::MaterialDefinition:
        return QStringLiteral("Material Definition");
    case Kind::Function:
        return name;
    case Kind::BuiltIn:
        if (isShader() && !cls.isEmpty())
            return cls;
        return prettify(name);
    case Kind::Animation:
        return prettify(name);
    case Kind::Other:
        return name.isEmpty() ? token : name;
    }
    return token;
}

// ---------------------------------------------------------------------------
// Rows

QString SceneTreeRow::pathString() const
{
    QStringList parts;
    for (int p : path)
        parts << QString::number(p);
    return parts.join(u'/');
}

QString SceneTreeRow::parentPathString() const
{
    QStringList parts;
    for (int i = 0; i + 1 < path.size(); ++i)
        parts << QString::number(path[i]);
    return parts.join(u'/');
}

QList<int> parseTreePath(QStringView path)
{
    QList<int> out;
    for (QStringView part : path.split(u'/')) {
        bool ok = false;
        const int v = part.toInt(&ok);
        if (!ok || v < 1)
            return {};
        out.append(v);
    }
    return out;
}

QList<SceneTreeRow> parseTreeGetEx(QStringView payload)
{
    QList<SceneTreeRow> out;
    const QList<ReplyValue> rows = ReplyParser::parse(payload);
    for (const ReplyValue &v : rows) {
        if (!v.isList() || v.size() < 3)
            continue;
        SceneTreeRow r;
        r.path = parseTreePath(v.at(0).toString());
        bool okHandle = false;
        r.handle = v.at(1).toInt(&okHandle);
        if (r.path.isEmpty() || !okHandle || r.handle <= 0)
            continue;
        r.name = v.at(2).toString();
        bool ok = false;
        const int open = v.at(3).toInt(&ok);
        r.open = ok ? qBound(-1, open, 1) : -1;
        const int label = v.at(4).toInt(&ok);
        r.label = ok ? label : 0;
        const ReplyValue &details = v.at(5);
        if (details.isList()) {
            r.hasDetails = true;
            // Tokens are already split on whitespace (double spaces give no
            // empty tokens). A brace group belongs to the item before it.
            int numbers = 0;
            for (qsizetype i = 0; i < details.size(); ++i) {
                const ReplyValue &t = details.at(i);
                if (t.isList()) {
                    if (!r.items.isEmpty())
                        r.items.last().brace = t.toStringList();
                    continue;
                }
                const QString s = t.toString();
                if (s.isEmpty())
                    continue;
                if (numbers < 2 && r.items.isEmpty()) {
                    bool isNum = false;
                    const int n = s.toInt(&isNum);
                    if (isNum) {
                        if (numbers == 0)
                            r.active = n != 0;
                        else
                            r.locked = n != 0;
                        ++numbers;
                        continue;
                    }
                }
                r.items.append(TreeItem::fromToken(s));
            }
        }
        out.append(r);
    }
    return out;
}

ContainerData parseDataEx(QStringView payload, bool withLabel)
{
    ContainerData d;
    const QList<ReplyValue> v = ReplyParser::parse(payload);
    const int fixed = withLabel ? 4 : 3;
    if (v.size() < fixed)
        return d;
    d.name = v.at(0).toString();
    d.active = v.at(1).toInt() != 0;
    d.locked = v.at(2).toInt() != 0;
    d.label = withLabel ? v.at(3).toInt() : 0;
    for (qsizetype i = fixed; i < v.size(); ++i) {
        const ReplyValue &g = v.at(i);
        if (!g.isList() || g.size() < 3)
            continue;
        ContainerData::Property p;
        p.typeId = g.at(0).toString();
        p.kind = g.at(1).toString();
        p.location = g.at(2).toString();
        const ReplyValue &icon = g.at(3);
        if (icon.isList() && icon.at(0).toString() == QLatin1String("ICON"))
            p.icon = icon.at(1).toString();
        d.properties.append(p);
    }
    d.valid = true;
    return d;
}

// ---------------------------------------------------------------------------
// Model

SceneTreeModel::SceneTreeModel(QObject *parent)
    : QAbstractItemModel(parent)
{
    qRegisterMetaType<obc::TreeItem>();
    qRegisterMetaType<QList<obc::TreeItem>>();
    rebuild();
}

SceneTreeModel::~SceneTreeModel() = default;

QList<QPair<int, int>> SceneTreeModel::structureOf(const QList<SceneTreeRow> &rows)
{
    QHash<QString, int> byPath;
    QList<QPair<int, int>> out;
    out.reserve(rows.size());
    for (const SceneTreeRow &r : rows) {
        int parent = 0;
        QList<int> p = r.path;
        while (p.size() > 1) {
            p.removeLast();
            QStringList parts;
            for (int x : p)
                parts << QString::number(x);
            const int h = byPath.value(parts.join(u'/'));
            if (h) {
                parent = h;
                break;
            }
        }
        byPath.insert(r.pathString(), r.handle);
        out.append({r.handle, parent});
    }
    return out;
}

void SceneTreeModel::rebuild()
{
    m_nodes.clear();
    m_byHandle.clear();
    m_nodes.push_back(std::make_unique<Node>());
    Node *root = m_nodes.front().get();
    // Parent = nearest earlier row whose path is this row's path minus its
    // last component (§1.2); if that row is missing (get_all = 0 or a
    // malformed reply), the nearest existing ancestor, else the root.
    QHash<QString, Node *> byPath;
    for (int i = 0; i < m_rows.size(); ++i) {
        const SceneTreeRow &r = m_rows[i];
        if (m_byHandle.contains(r.handle))
            continue; // duplicate handle: keep the first
        Node *parent = root;
        QList<int> p = r.path;
        while (p.size() > 1) {
            p.removeLast();
            QStringList parts;
            for (int x : p)
                parts << QString::number(x);
            if (Node *n = byPath.value(parts.join(u'/'))) {
                parent = n;
                break;
            }
        }
        auto node = std::make_unique<Node>();
        node->rowIndex = i;
        node->parent = parent;
        node->row = int(parent->children.size());
        parent->children.push_back(node.get());
        byPath.insert(r.pathString(), node.get());
        m_byHandle.insert(r.handle, node.get());
        m_nodes.push_back(std::move(node));
    }
}

void SceneTreeModel::applyShaderClasses()
{
    QHash<int, QString> kept;
    for (SceneTreeRow &r : m_rows)
        for (TreeItem &i : r.items)
            if (i.isShader()) {
                if (i.cls.isEmpty())
                    i.cls = m_shaderClass.value(r.handle);
                if (!i.cls.isEmpty())
                    kept.insert(r.handle, i.cls);
            }
    m_shaderClass = kept;
}

QList<int> SceneTreeModel::shaderHandles() const
{
    QList<int> out;
    for (const SceneTreeRow &r : m_rows)
        for (const TreeItem &i : r.items)
            if (i.isShader()) {
                out.append(r.handle);
                break;
            }
    return out;
}

void SceneTreeModel::setShaderClass(int handle, const QString &name)
{
    Node *n = m_byHandle.value(handle);
    if (!n)
        return;
    bool changed = false;
    for (TreeItem &i : m_rows[n->rowIndex].items)
        if (i.isShader() && i.cls != name) {
            i.cls = name;
            changed = true;
        }
    if (name.isEmpty())
        m_shaderClass.remove(handle);
    else
        m_shaderClass.insert(handle, name);
    if (changed)
        emitChanged(handle);
}

bool SceneTreeModel::setRows(const QList<SceneTreeRow> &rows)
{
    if (!m_rows.isEmpty() && structureOf(rows) == structureOf(m_rows) && rows.size() == m_rows.size()) {
        const QList<SceneTreeRow> old = m_rows;
        m_rows = rows;
        applyShaderClasses();
        // Same handles in the same places: node->rowIndex stays valid.
        for (int i = 0; i < m_rows.size(); ++i) {
            if (!(old[i] == m_rows[i]))
                emitChanged(m_rows[i].handle);
        }
        return false;
    }
    beginResetModel();
    m_rows = rows;
    applyShaderClasses();
    rebuild();
    endResetModel();
    return true;
}

const SceneTreeRow *SceneTreeModel::row(int handle) const
{
    Node *n = m_byHandle.value(handle);
    return n ? &m_rows[n->rowIndex] : nullptr;
}

QModelIndex SceneTreeModel::indexForNode(Node *n) const
{
    if (!n || n->rowIndex < 0)
        return {};
    return createIndex(n->row, 0, n);
}

QModelIndex SceneTreeModel::indexForHandle(int handle) const
{
    return indexForNode(m_byHandle.value(handle));
}

int SceneTreeModel::handleAt(const QModelIndex &index) const
{
    Node *n = nodeFor(index);
    return n && n->rowIndex >= 0 ? m_rows[n->rowIndex].handle : 0;
}

int SceneTreeModel::parentHandle(int handle) const
{
    Node *n = m_byHandle.value(handle);
    if (!n || !n->parent || n->parent->rowIndex < 0)
        return 0;
    return m_rows[n->parent->rowIndex].handle;
}

QList<int> SceneTreeModel::ancestors(int handle) const
{
    QList<int> out;
    for (int p = parentHandle(handle); p; p = parentHandle(p))
        out.append(p);
    return out;
}

bool SceneTreeModel::isAncestor(int ancestor, int handle) const
{
    return ancestors(handle).contains(ancestor);
}

QList<int> SceneTreeModel::descendants(int handle) const
{
    QList<int> out;
    Node *n = m_byHandle.value(handle);
    if (!n)
        return out;
    std::vector<Node *> stack(n->children.rbegin(), n->children.rend());
    while (!stack.empty()) {
        Node *c = stack.back();
        stack.pop_back();
        out.append(m_rows[c->rowIndex].handle);
        stack.insert(stack.end(), c->children.rbegin(), c->children.rend());
    }
    return out;
}

QList<int> SceneTreeModel::rootHandles() const
{
    QList<int> out;
    if (m_nodes.empty())
        return out;
    for (Node *c : m_nodes.front()->children)
        out.append(m_rows[c->rowIndex].handle);
    return out;
}

int SceneTreeModel::lastRootHandle() const
{
    const QList<int> roots = rootHandles();
    return roots.isEmpty() ? 0 : roots.last();
}

QList<int> SceneTreeModel::handlesInOrder() const
{
    QList<int> out;
    out.reserve(m_rows.size());
    for (const SceneTreeRow &r : m_rows)
        if (m_byHandle.contains(r.handle))
            out.append(r.handle);
    return out;
}

void SceneTreeModel::emitChanged(int handle)
{
    const QModelIndex i = indexForHandle(handle);
    if (!i.isValid())
        return;
    emit dataChanged(i, i);
    // Effective visibility of descendants may change too.
    Node *n = m_byHandle.value(handle);
    if (n && !n->children.empty()) {
        std::vector<Node *> stack(n->children.begin(), n->children.end());
        while (!stack.empty()) {
            Node *c = stack.back();
            stack.pop_back();
            const QModelIndex ci = indexForNode(c);
            emit dataChanged(ci, ci, {EffectiveActiveRole});
            stack.insert(stack.end(), c->children.begin(), c->children.end());
        }
    }
}

void SceneTreeModel::setName(int handle, const QString &name)
{
    if (Node *n = m_byHandle.value(handle)) {
        m_rows[n->rowIndex].name = name;
        emitChanged(handle);
    }
}

void SceneTreeModel::setActive(int handle, bool on)
{
    if (Node *n = m_byHandle.value(handle)) {
        m_rows[n->rowIndex].active = on;
        emitChanged(handle);
    }
}

void SceneTreeModel::setLocked(int handle, bool on)
{
    if (Node *n = m_byHandle.value(handle)) {
        m_rows[n->rowIndex].locked = on;
        emitChanged(handle);
    }
}

void SceneTreeModel::setOpen(int handle, int open)
{
    if (Node *n = m_byHandle.value(handle)) {
        if (m_rows[n->rowIndex].open >= 0)
            m_rows[n->rowIndex].open = open;
    }
}

void SceneTreeModel::applyContainerData(int handle, const ContainerData &d)
{
    Node *n = m_byHandle.value(handle);
    if (!n || !d.valid)
        return;
    SceneTreeRow &r = m_rows[n->rowIndex];
    r.name = d.name;
    r.active = d.active;
    r.locked = d.locked;
    r.label = d.label;
    emitChanged(handle);
}

SceneTreeModel::Node *SceneTreeModel::nodeFor(const QModelIndex &index) const
{
    if (!index.isValid())
        return m_nodes.empty() ? nullptr : m_nodes.front().get();
    return static_cast<Node *>(index.internalPointer());
}

QModelIndex SceneTreeModel::index(int row, int column, const QModelIndex &parent) const
{
    if (column != 0 || row < 0)
        return {};
    Node *p = nodeFor(parent);
    if (!p || row >= int(p->children.size()))
        return {};
    return createIndex(row, column, p->children[size_t(row)]);
}

QModelIndex SceneTreeModel::parent(const QModelIndex &child) const
{
    if (!child.isValid())
        return {};
    Node *n = nodeFor(child);
    Node *p = n ? n->parent : nullptr;
    if (!p || p->rowIndex < 0)
        return {};
    return createIndex(p->row, 0, p);
}

int SceneTreeModel::rowCount(const QModelIndex &parent) const
{
    if (parent.column() > 0)
        return 0;
    Node *p = nodeFor(parent);
    return p ? int(p->children.size()) : 0;
}

int SceneTreeModel::columnCount(const QModelIndex &) const
{
    return 1;
}

Qt::ItemFlags SceneTreeModel::flags(const QModelIndex &index) const
{
    if (!index.isValid())
        return Qt::ItemIsDropEnabled;
    return Qt::ItemIsSelectable | Qt::ItemIsEnabled | Qt::ItemIsDragEnabled | Qt::ItemIsDropEnabled;
}

QVariant SceneTreeModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid())
        return {};
    const Node *n = nodeFor(index);
    if (!n || n->rowIndex < 0)
        return {};
    const SceneTreeRow &r = m_rows[n->rowIndex];
    switch (role) {
    case Qt::DisplayRole:
    case Qt::EditRole:
        return r.name;
    case Qt::ToolTipRole:
        return QStringLiteral("%1  (#%2, %3)").arg(r.name).arg(r.handle).arg(r.pathString());
    case HandleRole:
        return r.handle;
    case PathRole:
        return r.pathString();
    case DepthRole:
        return r.depth();
    case LocationRole:
        return r.location();
    case OpenRole:
        return r.open;
    case LabelRole:
        return r.label;
    case ActiveRole:
        return r.active;
    case LockedRole:
        return r.locked;
    case MergedRole:
        return r.merged();
    case ItemsRole:
        return QVariant::fromValue(r.shownItems());
    case EffectiveActiveRole: {
        for (const Node *p = n; p && p->rowIndex >= 0; p = p->parent)
            if (!m_rows[p->rowIndex].active)
                return false;
        return true;
    }
    default:
        return {};
    }
}

QHash<int, QByteArray> SceneTreeModel::roleNames() const
{
    auto r = QAbstractItemModel::roleNames();
    r.insert(HandleRole, "handle");
    r.insert(PathRole, "path");
    r.insert(DepthRole, "depth");
    r.insert(LocationRole, "location");
    r.insert(OpenRole, "open");
    r.insert(LabelRole, "label");
    r.insert(ActiveRole, "active");
    r.insert(LockedRole, "locked");
    r.insert(MergedRole, "merged");
    r.insert(ItemsRole, "items");
    r.insert(EffectiveActiveRole, "effectiveActive");
    return r;
}

} // namespace obc

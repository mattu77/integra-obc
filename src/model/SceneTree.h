// Scene tree data parsed from `#<scene>*TREE GET_EX 1 1 0 1`, and a Qt model for it.
// See specs/protocol/scene-tree-commands.md §1 and specs/ui/scene-tree.md.
#pragma once

#include <QAbstractItemModel>
#include <QHash>
#include <QList>
#include <QMetaType>
#include <QString>
#include <QStringList>

#include <memory>
#include <vector>

namespace obc {

// One property of a container (an item of the GET_EX details group, §1.3).
struct TreeItem {
    enum class Kind {
        Transformation,     // #c*TRANSFORMATION
        Geometry,           // GEOM*#g
        Subscene,           // SCENE*<uuid> {ICON SUBSCENE}
        Material,           // MATERIAL*#m (classic)
        Texture,            // IMAGE*#i (classic)
        MaterialDefinition, // MATERIAL_DEFINITION*#d (Viz Engine material)
        Function,           // #c*FUNCTION*<Name>
        BuiltIn,            // #c*<BUILTIN> (ALPHA, EXPERT, LIGHT, KEY, GLOBAL_ILLUM_SETTINGS, …)
        Animation,          // #c*ANIMATION
        Other,              // anything else: kept and shown with a generic icon
    };
    Kind kind = Kind::Other;
    QString token;  // the token exactly as received, e.g. "GEOM*#4127", "#6151*FUNCTION*Grid"
    QString object; // object part where there is one: "#4127", "<uuid>", else empty
    QString name;   // plugin / built-in name: "Grid", "ALPHA", "GLOBAL_ILLUM_SETTINGS"
    QStringList brace; // contents of a brace group that followed the token ({ICON SUBSCENE} -> ICON, SUBSCENE)
    // The class of the classic shader in the `#c*SHADER` slot ("SoftMask"; PSH§2.5): not part of
    // the token, read with `#c*SHADER GET` (SceneSession). Empty while unknown.
    QString cls;
    bool isShader() const { return kind == Kind::BuiltIn && name == QLatin1String("SHADER"); }

    // Container-relative property path, used for `#c*<path> DELETE` and
    // `#dst*<path> SET #src*<path>`: "GEOM", "MATERIAL_DEFINITION",
    // "FUNCTION*Grid", "ALPHA", "SUBSCENE", … Empty for TRANSFORMATION.
    QString propertyPath() const;
    // Short user-facing label ("Geometry", "Grid", "Alpha", …).
    QString displayName() const;
    bool deletable() const { return kind != Kind::Transformation && !propertyPath().isEmpty(); }
    // Dragged onto another container to copy it (P-03; the transformation too, OBC rule).
    bool copyable() const { return kind == Kind::Transformation || deletable(); }
    // Kept in the data but not shown by the editor: the GI settings built-in (OBC has no global
    // illumination, user decision 2026-11-20; the scene keeps and saves it unchanged).
    bool hiddenInEditor() const { return kind == Kind::BuiltIn && name == QLatin1String("GLOBAL_ILLUM_SETTINGS"); }

    static TreeItem fromToken(const QString &token);
    bool operator==(const TreeItem &o) const
    {
        return kind == o.kind && token == o.token && brace == o.brace && cls == o.cls;
    }
};

// One row of GET_EX (§1.2).
struct SceneTreeRow {
    QList<int> path;   // 1-based sibling indexes, e.g. {1, 12, 2}
    int handle = 0;    // container handle, addressed as #<handle>
    QString name;
    int open = -1;     // -1 no children, 0 collapsed, 1 expanded
    int label = 0;     // colour label index; -1 = merged compound object
    bool active = true;
    bool locked = false;
    bool hasDetails = false; // false when GET_EX was sent with get_details = 0
    QList<TreeItem> items;
    // `items` without the ones the editor does not show (TreeItem::hiddenInEditor).
    QList<TreeItem> shownItems() const
    {
        QList<TreeItem> out;
        for (const TreeItem &i : items)
            if (!i.hiddenInEditor())
                out.append(i);
        return out;
    }

    int depth() const { return int(path.size()); }
    QString pathString() const;
    QString parentPathString() const;
    QString location() const { return QStringLiteral("#%1").arg(handle); }
    bool merged() const { return label == -1; }
    int colorLabel() const { return label < 0 ? 0 : label; }
    bool hasChildren() const { return open >= 0; }

    bool operator==(const SceneTreeRow &o) const
    {
        return path == o.path && handle == o.handle && name == o.name && open == o.open && label == o.label
               && active == o.active && locked == o.locked && items == o.items;
    }
};

// Parses a whole GET_EX reply (§1.2–1.4). Rows that do not have the
// minimal shape are skipped; unknown item kinds are kept (Kind::Other).
QList<SceneTreeRow> parseTreeGetEx(QStringView payload);
QList<int> parseTreePath(QStringView path); // "1/12/2" -> {1,12,2}; empty on error

// `#c*DATA_EX GET 1` (§1.5): name, active, lock, label, then one group per
// property `{<type id> <kind> <location> [{ICON <icon object>}]}`.
struct ContainerData {
    QString name;
    bool active = true;
    bool locked = false;
    int label = 0;
    struct Property {
        QString typeId;   // "BUILT_IN*GEOM*Rectangle", "ALPHA", "MATERIAL_DEFINITION*RenderSystemMaterialPBR"
        QString kind;     // "GEOM", "FUNCTION", "MATERIAL_DEFINITION", "ALPHA", …
        QString location; // "#10863*GEOM"
        QString icon;     // "GEOM*#10876", "SUBSCENE", or empty
    };
    // Not shown by the editor (the GI settings built-in, as TreeItem::hiddenInEditor).
    static bool hiddenInEditor(const Property &p) { return p.kind == QLatin1String("GLOBAL_ILLUM_SETTINGS"); }
    QList<Property> properties;
    bool valid = false;
};
ContainerData parseDataEx(QStringView payload, bool withLabel = true);

class SceneTreeModel : public QAbstractItemModel
{
    Q_OBJECT
public:
    enum Roles {
        HandleRole = Qt::UserRole + 1,
        PathRole,         // "1/2/3"
        DepthRole,
        LocationRole,     // "#4114"
        OpenRole,         // -1/0/1
        LabelRole,        // raw label field (-1 = merged)
        ActiveRole,
        LockedRole,
        MergedRole,
        ItemsRole,        // QList<TreeItem>
        EffectiveActiveRole, // false if this row or an ancestor is hidden
    };

    explicit SceneTreeModel(QObject *parent = nullptr);
    ~SceneTreeModel() override;

    // Replaces the content. When the structure (handles and parents, in order)
    // is unchanged only dataChanged() is emitted, so views keep their state;
    // otherwise the model is reset. Returns true if it was reset.
    bool setRows(const QList<SceneTreeRow> &rows);
    void setFromPayload(const QString &payload) { setRows(parseTreeGetEx(payload)); }
    void clear() { setRows({}); }

    int containerCount() const { return int(m_rows.size()); }
    const QList<SceneTreeRow> &rows() const { return m_rows; } // depth-first order
    const SceneTreeRow *row(int handle) const;
    bool contains(int handle) const { return m_byHandle.contains(handle); }
    QModelIndex indexForHandle(int handle) const;
    int handleAt(const QModelIndex &index) const;
    int parentHandle(int handle) const;            // 0 for root containers / unknown
    QList<int> ancestors(int handle) const;        // nearest first
    bool isAncestor(int ancestor, int handle) const;
    QList<int> descendants(int handle) const;      // depth-first, without `handle`
    QList<int> rootHandles() const;
    int lastRootHandle() const;                    // 0 for an empty tree
    QList<int> handlesInOrder() const;             // depth-first

    // Local updates after property operations (§1.6: no re-read).
    void setName(int handle, const QString &name);
    void setActive(int handle, bool on);
    void setLocked(int handle, bool on);
    void setOpen(int handle, int open);
    void applyContainerData(int handle, const ContainerData &d);
    // The class of a container's classic shader (TreeItem::cls); kept over re-reads of the tree
    // until the container is gone. An empty name forgets it.
    void setShaderClass(int handle, const QString &name);
    QString shaderClass(int handle) const { return m_shaderClass.value(handle); }
    QList<int> shaderHandles() const; // the containers with a `#c*SHADER` item

    QModelIndex index(int row, int column, const QModelIndex &parent = {}) const override;
    QModelIndex parent(const QModelIndex &child) const override;
    int rowCount(const QModelIndex &parent = {}) const override;
    int columnCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
    Qt::ItemFlags flags(const QModelIndex &index) const override;
    QHash<int, QByteArray> roleNames() const override;

private:
    struct Node {
        int rowIndex = -1; // into m_rows; -1 for the root
        Node *parent = nullptr;
        std::vector<Node *> children;
        int row = 0;
    };
    Node *nodeFor(const QModelIndex &index) const;
    QModelIndex indexForNode(Node *n) const;
    void rebuild();
    void emitChanged(int handle);
    static QList<QPair<int, int>> structureOf(const QList<SceneTreeRow> &rows); // (handle, parent handle)

    QList<SceneTreeRow> m_rows;
    std::vector<std::unique_ptr<Node>> m_nodes; // owner; [0] is the root
    QHash<int, Node *> m_byHandle;
    QHash<int, QString> m_shaderClass;
    void applyShaderClasses();
};

} // namespace obc

Q_DECLARE_METATYPE(obc::TreeItem)

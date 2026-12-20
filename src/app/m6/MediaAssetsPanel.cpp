#include "MediaAssetsPanel.h"

#include "ClipControls.h"

#include "DragMime.h"
#include "Theme.h"
#include "help/HelpIds.h"
#include "help/HelpMenu.h"
#include "props/PropWidgets.h"

#include "assets/ServerTreeModel.h"
#include "engine/CommandBackend.h"
#include "model/SceneSession.h"
#include "model/SceneTree.h"
#include "model/TreeCommands.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDragEnterEvent>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QMenu>
#include <QMimeData>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSplitter>
#include <QTabWidget>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

namespace obc {

namespace {

enum Role { ListRole = Qt::UserRole + 1, IndexRole, ChannelRole, SpecialRole };

QString listTitle(const QString &l)
{
    return l == QLatin1String("DVE")       ? QObject::tr("DVE")
           : l == QLatin1String("TEXTURE") ? QObject::tr("Texture")
           : l == QLatin1String("ZONES")   ? QObject::tr("Background / Foreground")
                                           : QObject::tr("Hybrid");
}

// The Scene drop zone of the GFX tab (GFX§8.6) and the Image drop zone of the Image tab
// (image-channels.md IC§5): a scene / an image from the Asset View; right-click Clear.
class GfxSceneZone : public QLabel
{
public:
    std::function<void(const QString &uuid)> dropped;
    std::function<void()> cleared;
    explicit GfxSceneZone(QWidget *parent, int accepted = gh::ObjectType::Scene) : QLabel(parent), m_accepted(accepted)
    {
        setAcceptDrops(true);
        setFrameShape(QFrame::StyledPanel);
        setMinimumHeight(40);
        setAlignment(Qt::AlignCenter);
        setToolTip(accepted == gh::ObjectType::Image ? QObject::tr("Drop an image from the Asset View; right-click to clear")
                                                     : QObject::tr("Drop a scene from the Asset View; right-click to clear"));
    }

private:
    int m_accepted;

protected:
    bool sceneOf(const QMimeData *m, QString *uuid) const
    {
        if (!m || !m->hasFormat(QString::fromLatin1(kAssetMimeType)))
            return false;
        for (const DraggedAsset &a : decodeDraggedAssets(m->data(QString::fromLatin1(kAssetMimeType))))
            if (a.type == m_accepted) {
                *uuid = a.id.toEngineString();
                return true;
            }
        return false;
    }
    void dragEnterEvent(QDragEnterEvent *e) override
    {
        QString u;
        if (sceneOf(e->mimeData(), &u)) {
            e->setDropAction(Qt::CopyAction);
            e->accept();
        } else {
            e->ignore();
        }
    }
    void dropEvent(QDropEvent *e) override
    {
        QString u;
        if (!sceneOf(e->mimeData(), &u)) {
            e->ignore();
            return;
        }
        e->setDropAction(Qt::CopyAction);
        e->accept();
        if (dropped)
            dropped(u);
    }
    void contextMenuEvent(QContextMenuEvent *e) override
    {
        QMenu menu(this);
        QAction *clear = menu.addAction(QObject::tr("Clear"));
        if (menu.exec(e->globalPos()) == clear && cleared)
            cleared();
    }
};

} // namespace

// --- the lists ---------------------------------------------------------------------------

namespace {

QString draggedAsset(const QMimeData *m, int type)
{
    if (!m || !m->hasFormat(QString::fromLatin1(kAssetMimeType)))
        return {};
    for (const DraggedAsset &a : decodeDraggedAssets(m->data(QString::fromLatin1(kAssetMimeType))))
        if (a.type == type)
            return a.id.toEngineString();
    return {};
}

QString draggedScene(const QMimeData *m)
{
    return draggedAsset(m, gh::ObjectType::Scene);
}

// An image of the Asset View (image-channels.md IC§5).
QString draggedImage(const QMimeData *m)
{
    return draggedAsset(m, gh::ObjectType::Image);
}

} // namespace

void MediaListView::dragEnterEvent(QDragEnterEvent *e)
{
    if (!draggedScene(e->mimeData()).isEmpty() || !draggedImage(e->mimeData()).isEmpty()) {
        e->setDropAction(Qt::CopyAction);
        e->accept();
        return;
    }
    if (e->mimeData()->hasFormat(QString::fromLatin1(kPluginMime))) {
        const DraggedPlugin p = decodePlugin(e->mimeData()->data(QString::fromLatin1(kPluginMime)));
        if (media::liveChannelOf(p.id) || media::graphicsEntryOf(p.id) >= 0) {
            e->acceptProposedAction();
            return;
        }
        e->ignore();
        return;
    }
    QTreeWidget::dragEnterEvent(e);
}

void MediaListView::dragMoveEvent(QDragMoveEvent *e)
{
    if (!draggedScene(e->mimeData()).isEmpty()) {
        e->setDropAction(Qt::CopyAction);
        e->accept();
        return;
    }
    if (!draggedImage(e->mimeData()).isEmpty()) {
        // An image: onto an Image channel's entry, or anywhere on the DVE list (IC§5).
        const QTreeWidgetItem *at = itemAt(e->position().toPoint());
        if (at && (media::isImage(at->data(0, ChannelRole).toInt()) || at->data(0, ListRole).toString() == QLatin1String("DVE"))) {
            e->setDropAction(Qt::CopyAction);
            e->accept();
        } else {
            e->ignore();
        }
        return;
    }
    if (e->mimeData()->hasFormat(QString::fromLatin1(kPluginMime))) {
        e->acceptProposedAction();
        return;
    }
    QTreeWidget::dragMoveEvent(e);
}

void MediaListView::dropEvent(QDropEvent *e)
{
    if (const QString uuid = draggedScene(e->mimeData()); !uuid.isEmpty()) {
        QTreeWidgetItem *at = itemAt(e->position().toPoint());
        e->setDropAction(Qt::CopyAction);
        e->accept();
        // Onto a GFX channel's entry: that channel shows the scene (whatever its list).
        if (const int n = at ? at->data(0, ChannelRole).toInt() : 0; media::isGfx(n)) {
            emit gfxSceneDropped(n, uuid);
            return;
        }
        const bool texture = at && at->data(0, ListRole).toString() == QLatin1String("TEXTURE");
        emit sceneDropped(uuid, texture);
        return;
    }
    if (const QString uuid = draggedImage(e->mimeData()); !uuid.isEmpty()) {
        QTreeWidgetItem *at = itemAt(e->position().toPoint());
        // Onto an Image channel's entry: that channel's image (whatever its list); on the DVE
        // list elsewhere: the first free Image channel becomes a DVE with it (IC§5).
        if (const int n = at ? at->data(0, ChannelRole).toInt() : 0; media::isImage(n)) {
            e->setDropAction(Qt::CopyAction);
            e->accept();
            emit imageDropped(n, uuid);
        } else if (at && at->data(0, ListRole).toString() == QLatin1String("DVE")) {
            e->setDropAction(Qt::CopyAction);
            e->accept();
            emit imageAssetDropped(uuid);
        } else {
            e->ignore();
        }
        return;
    }
    if (e->mimeData()->hasFormat(QString::fromLatin1(kPluginMime))) {
        // A Live asset dropped on the manager becomes a DVE (LI§5, "drag it onto the Media Asset side bar").
        const DraggedPlugin p = decodePlugin(e->mimeData()->data(QString::fromLatin1(kPluginMime)));
        if (const int n = media::liveChannelOf(p.id))
            emit liveAssetDropped(n);
        else if (const int g = media::graphicsEntryOf(p.id); g >= 0)
            emit graphicsEntryDropped(g == 1);
        e->acceptProposedAction();
        return;
    }
    // Reordering inside the DVE list: MOVE_ENTRY <from> <to> AFTER|BEFORE (LI§2.5).
    QTreeWidgetItem *src = currentItem();
    QTreeWidgetItem *dst = itemAt(e->position().toPoint());
    e->ignore();
    if (!src || !dst || src == dst || src->data(0, ListRole).toString() != QLatin1String("DVE")
        || dst->data(0, ListRole).toString() != QLatin1String("DVE"))
        return;
    const QRect r = visualItemRect(dst);
    const bool after = e->position().toPoint().y() > r.center().y();
    emit dveMoved(src->data(0, IndexRole).toInt(), dst->data(0, IndexRole).toInt(), after);
}

// --- the panel ---------------------------------------------------------------------------

MediaAssetsPanel::MediaAssetsPanel(CommandBackend *link, SceneSession *session, SceneTreeModel *tree, QWidget *parent)
    : QWidget(parent), m_link(link), m_session(session), m_tree(tree), m_media(new MediaAssetSession(link, this))
{
    help::setHelpId(this, help::id::EditorPropsMedia);
    setObjectName(QStringLiteral("propertyBody"));
    setAttribute(Qt::WA_StyledBackground, true);
    auto *lay = new QVBoxLayout(this);
    lay->setContentsMargins(4, 4, 4, 4);
    auto *head = new QHBoxLayout;
    auto *title = new QLabel(tr("Media Assets"), this);
    title->setObjectName(QStringLiteral("sectionHeader"));
    head->addWidget(title, 1);
    auto *refresh = new QToolButton(this);
    refresh->setIcon(theme::icon(QStringLiteral("refresh")));
    refresh->setToolTip(tr("Read the lists again"));
    head->addWidget(refresh);
    lay->addLayout(head);
    auto *split = new QSplitter(Qt::Vertical, this);
    m_lists = new MediaListView(split);
    m_lists->setColumnCount(3);
    m_lists->setHeaderLabels({tr("Name"), tr("Channel"), tr("Source")});
    m_lists->header()->setStretchLastSection(false);
    m_lists->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_lists->header()->setSectionResizeMode(1, QHeaderView::Interactive);
    m_lists->setColumnWidth(1, 64);
    m_lists->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    m_lists->setColumnHidden(2, true); // the source status: OBC renderers only (rebuild)
    m_lists->setRootIsDecorated(true);
    m_lists->setDragEnabled(true);
    m_lists->setAcceptDrops(true);
    m_lists->setDropIndicatorShown(true);
    m_lists->setDragDropMode(QAbstractItemView::DragDrop);
    m_lists->setDefaultDropAction(Qt::MoveAction);
    m_lists->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed);
    m_lists->setContextMenuPolicy(Qt::CustomContextMenu);
    split->addWidget(m_lists);
    auto *bottom = new QWidget(split);
    auto *bl = new QVBoxLayout(bottom);
    bl->setContentsMargins(0, 0, 0, 0);
    m_title = new QLabel(tr("Select a channel"), bottom);
    m_title->setObjectName(QStringLiteral("sectionHeader"));
    bl->addWidget(m_title);
    m_status = new QLabel(bottom);
    m_status->setStyleSheet(QStringLiteral("color: #9a9ea3;"));
    m_status->setWordWrap(true);
    bl->addWidget(m_status);
    m_tabs = new QTabWidget(bottom);
    // The Clip section of a Clip channel (CL§7), shown for Clip channels only.
    {
        auto *scroll = new QScrollArea;
        scroll->setWidgetResizable(true);
        m_clipControls = new ClipControls(link, m_media, scroll);
        scroll->setWidget(m_clipControls);
        m_clipTab = m_tabs->addTab(scroll, tr("Clip"));
        connect(m_clipControls, &ClipControls::statusMessage, this, &MediaAssetsPanel::statusMessage);
    }
    m_gfxTab = m_tabs->addTab(buildGfxTab(), tr("GFX")); // GFX channels only (GFX§8.6)
    m_imageTab = m_tabs->addTab(buildImageTab(), tr("Image")); // Image channels only (image-channels.md IC§5)
    m_tabs->addTab(buildTab(QStringLiteral("Transformation")), tr("Transformation"));
    m_tabs->addTab(buildTab(QStringLiteral("Content")), tr("Content"));
    // The original's Keyer, Color Correction, Talent Reflection and SHM Aux tabs are left out:
    // OBC does not draw them (OBC: removed, user decision 2026-11-20; live-inputs.md LI§5). The
    // renderer still answers and stores those properties, so scenes keep them.
    m_tabs->setEnabled(false);
    bl->addWidget(m_tabs, 1);
    split->addWidget(bottom);
    split->setStretchFactor(0, 1);
    split->setStretchFactor(1, 2);
    lay->addWidget(split, 1);

    m_reload = new QTimer(this);
    m_reload->setSingleShot(true);
    m_reload->setInterval(150);
    connect(m_reload, &QTimer::timeout, this, &MediaAssetsPanel::loadChannel);
    m_poll = new QTimer(this);
    m_poll->setInterval(1000);
    connect(m_poll, &QTimer::timeout, this, &MediaAssetsPanel::pollStatus);
    connect(refresh, &QToolButton::clicked, m_media, &MediaAssetSession::refresh);
    connect(m_media, &MediaAssetSession::changed, this, &MediaAssetsPanel::rebuild);
    connect(m_media, &MediaAssetSession::error, this, &MediaAssetsPanel::statusMessage);
    connect(m_lists, &MediaListView::liveAssetDropped, this, [this](int n) { m_media->addAsDve(n); });
    connect(m_lists, &MediaListView::graphicsEntryDropped, this, [this](bool fg) { m_media->setGraphicsTarget(fg, true); });
    connect(m_lists, &MediaListView::dveMoved, m_media, &MediaAssetSession::move);
    connect(m_lists, &MediaListView::sceneDropped, this, &MediaAssetsPanel::addGfxScene);
    connect(m_lists, &MediaListView::gfxSceneDropped, this, &MediaAssetsPanel::setGfxScene);
    connect(m_lists, &MediaListView::imageDropped, this, &MediaAssetsPanel::setImage);
    connect(m_lists, &MediaListView::imageAssetDropped, this, &MediaAssetsPanel::addImage);
    connect(m_lists, &QWidget::customContextMenuRequested, this, &MediaAssetsPanel::contextMenu);
    connect(m_lists, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem *it) {
        if (m_loading)
            return; // the lists being rebuilt
        const int n = it ? it->data(0, ChannelRole).toInt() : 0;
        m_pinned = false;
        if (n != m_channel) {
            m_channel = n;
            loadChannel();
        }
    });
    connect(m_lists, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem *it, int column) {
        if (m_loading || column != 0)
            return;
        const int n = it->data(0, ChannelRole).toInt();
        if (!n)
            return;
        const bool on = it->checkState(0) == Qt::Checked;
        const media::Entry e = m_media->list(it->data(0, ListRole).toString()).value(it->data(0, IndexRole).toInt());
        if (it->data(0, ListRole).toString() == QLatin1String("ZONES")) {
            if (on != e.active)
                m_media->setZoneActive(e.fourth, on);
            return;
        }
        if (on != e.active)
            m_media->setActive(n, on);
        else if (it->text(0) != e.name && !it->text(0).isEmpty())
            m_media->rename(n, it->text(0));
    });
    // An undo / redo or a tree change may change the lists.
    if (m_session) {
        connect(m_session, &SceneSession::undoRedoApplied, m_media, [this] { m_media->refresh(); });
        connect(m_session, &SceneSession::treeRefreshed, m_media, [this] {
            if (isVisible())
                m_media->refresh();
        });
    }
}

QWidget *MediaAssetsPanel::buildTab(const QString &group)
{
    auto *scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    auto *page = new QWidget;
    auto *form = new QFormLayout(page);
    QCheckBox *lockPos = nullptr;
    if (group == QLatin1String("Transformation")) {
        lockPos = new QCheckBox(tr("Keep the picture in place when the center moves"), page);
        lockPos->setObjectName(QStringLiteral("lockPos"));
        lockPos->setChecked(true);
        form->addRow(lockPos);
    }
    for (const media::PanelField &f : media::panelFields()) {
        if (group != QLatin1String(f.group))
            continue;
        const QString prop = QString::fromLatin1(f.property);
        const QString label = tr(f.label);
        QWidget *w = nullptr;
        switch (f.kind) {
        case media::PanelField::Float: {
            // The property editors' number field (drag, arrows, typing with expressions).
            auto *nf = new ui::NumberField(page);
            nf->setFloat(true);
            nf->setRange(-100000, 100000);
            const bool center = prop == QLatin1String("CENTER_X") || prop == QLatin1String("CENTER_Y");
            auto send = [this, prop, center, lockPos](double v) {
                if (center)
                    m_media->gestureCenter(prop.endsWith(u'X'), v, lockPos && lockPos->isChecked());
                else
                    m_media->gestureProperty(prop, QString::number(v));
                m_reload->start(); // clamps and LOCK_POS move other values
            };
            connect(nf, &ui::NumberField::committed, this, [this, prop, label, center, lockPos](double v) {
                if (m_loading || !m_channel)
                    return;
                if (center)
                    m_media->setCenter(m_channel, prop.endsWith(u'X'), v, lockPos && lockPos->isChecked());
                else
                    m_media->setProperty(m_channel, prop, QString::number(v), label);
                m_reload->start();
            });
            // A drag: one undo step, the picture follows the pointer.
            connect(nf, &ui::NumberField::dragStarted, this, [this, label] {
                if (!m_loading && m_channel)
                    m_media->beginGesture(m_channel, label);
            });
            connect(nf, &ui::NumberField::dragged, this, send);
            connect(nf, &ui::NumberField::dragFinished, this, [this] {
                m_media->endGesture();
                m_reload->start();
            });
            w = nf;
            break;
        }
        case media::PanelField::Bool: {
            auto *cb = new QCheckBox(page);
            connect(cb, &QCheckBox::toggled, this, [this, prop, label](bool on) {
                if (!m_loading && m_channel)
                    m_media->setProperty(m_channel, prop, on ? QStringLiteral("1") : QStringLiteral("0"), label);
            });
            w = cb;
            break;
        }
        case media::PanelField::Enum: {
            auto *combo = new QComboBox(page);
            // Readable labels; the item data is the command value.
            for (const QString &v : QString::fromLatin1(f.enums).split(u' '))
                combo->addItem(media::enumLabel(v), v);
            connect(combo, &QComboBox::activated, this, [this, combo, prop, label] {
                if (!m_loading && m_channel)
                    m_media->setProperty(m_channel, prop, combo->currentData().toString(), label);
            });
            w = combo;
            break;
        }
        case media::PanelField::Text:
        case media::PanelField::Color: {
            auto *le = new QLineEdit(page);
            if (f.kind == media::PanelField::Text)
                le->setPlaceholderText(tr("#container (empty: none)"));
            connect(le, &QLineEdit::editingFinished, this, [this, le, prop, label, color = f.kind == media::PanelField::Color] {
                if (m_loading || !m_channel)
                    return;
                const QString v = le->text().trimmed().section(u' ', 0, color ? 2 : 0);
                m_media->setProperty(m_channel, prop, v.isEmpty() ? QStringLiteral("\"\"") : v, label);
            });
            w = le;
            break;
        }
        }
        w->setObjectName(prop);
        m_fields.insert(prop, w);
        if (f.kind == media::PanelField::Float && f.def) {
            // As the property editors: the label is blue while the value is not the default,
            // and a click on it resets the value.
            auto *fl = new ui::FieldLabel(label, page);
            fl->setObjectName(QStringLiteral("fieldLabel")); // styled as the property editors' labels
            fl->setProperty("field", prop);
            const QString def = QString::fromLatin1(f.def);
            connect(fl, &ui::FieldLabel::resetRequested, this, [this, prop, label, def, lockPos] {
                if (m_loading || !m_channel)
                    return;
                if (prop == QLatin1String("CENTER_X") || prop == QLatin1String("CENTER_Y"))
                    m_media->setCenter(m_channel, prop.endsWith(u'X'), def.toDouble(), lockPos && lockPos->isChecked());
                else
                    m_media->setProperty(m_channel, prop, def, tr("Reset %1").arg(label));
                m_reload->start();
            });
            m_resetLabels.insert(prop, {fl, def.toDouble()});
            form->addRow(fl, w);
        } else {
            form->addRow(label, w);
        }
    }
    scroll->setWidget(page);
    return scroll;
}

QWidget *MediaAssetsPanel::buildGfxTab()
{
    auto *scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    auto *page = new QWidget;
    auto *form = new QFormLayout(page);
    auto *zone = new GfxSceneZone(page);
    zone->setObjectName(QStringLiteral("gfxScene"));
    zone->dropped = [this](const QString &uuid) {
        if (m_channel)
            setGfxScene(m_channel, uuid);
    };
    zone->cleared = [this] {
        if (m_channel)
            setGfxScene(m_channel, QString());
    };
    m_gfxScene = zone;
    form->addRow(tr("Scene"), zone);
    // Play controls on the channel's scene.
    auto *play = new QWidget(page);
    auto *ph = new QHBoxLayout(play);
    ph->setContentsMargins(0, 0, 0, 0);
    const struct {
        const char *icon, *tip, *verb;
    } buttons[] = {{"to-start", "To start", "SHOW 0.0"}, {"play", "Play", "START"}, {"stop", "Stop", "STOP"}, {"continue", "Continue", "CONTINUE"}};
    for (const auto &b : buttons) {
        auto *tb = new QToolButton(play);
        tb->setIcon(theme::icon(QLatin1String(b.icon)));
        tb->setToolTip(tr(b.tip));
        tb->setObjectName(QStringLiteral("gfxPlay_") + QString::fromLatin1(b.verb).section(u' ', 0, 0));
        const QString verb = QLatin1String(b.verb);
        connect(tb, &QToolButton::clicked, this, [this, verb] {
            if (m_channel)
                m_media->gfxStage(m_channel, verb);
        });
        ph->addWidget(tb);
    }
    ph->addStretch(1);
    form->addRow(QString(), play);
    auto addBool = [&](const char *prop, const QString &label, const QString &tip) {
        auto *cb = new QCheckBox(label, page);
        cb->setToolTip(tip);
        cb->setObjectName(QLatin1String(prop));
        const QString p = QLatin1String(prop);
        connect(cb, &QCheckBox::toggled, this, [this, p, label](bool on) {
            if (!m_loading && m_channel)
                m_media->setProperty(m_channel, p, on ? QStringLiteral("1") : QStringLiteral("0"), label);
        });
        m_gfxFields.insert(p, cb);
        form->addRow(QString(), cb);
    };
    addBool("CONTROLLED_ANIMATION", tr("Controlled"), tr("The scene's play controls also start and stop this channel's scene"));
    addBool("FORCE_KEY", tr("Force Key"), tr("Key the whole channel picture even without key information"));
    auto *camera = new QComboBox(page);
    camera->setObjectName(QStringLiteral("CURRENT_CAMERA"));
    camera->addItem(tr("Main Scene"), QStringLiteral("MAIN_SCENE"));
    camera->addItem(tr("Auto"), QStringLiteral("AUTO"));
    for (int i = 1; i <= 16; ++i)
        camera->addItem(QString::number(i), QString::number(i));
    connect(camera, &QComboBox::activated, this, [this, camera] {
        if (!m_loading && m_channel)
            m_media->setProperty(m_channel, QStringLiteral("CURRENT_CAMERA"), camera->currentData().toString(), tr("Camera"));
    });
    m_gfxFields.insert(QStringLiteral("CURRENT_CAMERA"), camera);
    form->addRow(tr("Camera"), camera);
    auto *def = new QCheckBox(tr("Default Resolution"), page);
    def->setObjectName(QStringLiteral("RESOLUTION_DEFAULT"));
    m_gfxFields.insert(QStringLiteral("RESOLUTION_DEFAULT"), def);
    form->addRow(QString(), def);
    auto *res = new QWidget(page);
    auto *rh = new QHBoxLayout(res);
    rh->setContentsMargins(0, 0, 0, 0);
    auto *rx = new QSpinBox(res), *ry = new QSpinBox(res);
    for (QSpinBox *sp : {rx, ry}) {
        sp->setRange(1, 16384);
        sp->setKeyboardTracking(false);
        rh->addWidget(sp);
    }
    rx->setObjectName(QStringLiteral("gfxResolutionX"));
    ry->setObjectName(QStringLiteral("gfxResolutionY"));
    m_gfxFields.insert(QStringLiteral("RESOLUTION*X"), rx);
    m_gfxFields.insert(QStringLiteral("RESOLUTION*Y"), ry);
    form->addRow(tr("Resolution X / Y"), res);
    connect(def, &QCheckBox::toggled, this, [this, rx, ry](bool on) {
        rx->setEnabled(!on);
        ry->setEnabled(!on);
        if (!m_loading && m_channel) {
            m_media->setProperty(m_channel, QStringLiteral("RESOLUTION_DEFAULT"), on ? QStringLiteral("1") : QStringLiteral("0"), tr("Default Resolution"));
            QTimer::singleShot(200, this, &MediaAssetsPanel::loadChannel);
        }
    });
    for (QSpinBox *sp : {rx, ry})
        connect(sp, &QSpinBox::valueChanged, this, [this, rx, ry] {
            if (!m_loading && m_channel)
                m_media->setProperty(m_channel, QStringLiteral("RESOLUTION"), QStringLiteral("%1 %2").arg(rx->value()).arg(ry->value()), tr("Resolution"));
        });
    auto *requested = new QLineEdit(page);
    requested->setObjectName(QStringLiteral("REQUESTED_FORMAT"));
    connect(requested, &QLineEdit::editingFinished, this, [this, requested] {
        if (!m_loading && m_channel)
            m_media->setProperty(m_channel, QStringLiteral("REQUESTED_FORMAT"), ReplyParser::quote(requested->text()), tr("Requested Format"));
    });
    m_gfxFields.insert(QStringLiteral("REQUESTED_FORMAT"), requested);
    form->addRow(tr("Requested Format"), requested);
    auto *active = new QLabel(page);
    active->setObjectName(QStringLiteral("ACTIVE_FORMAT"));
    m_gfxFields.insert(QStringLiteral("ACTIVE_FORMAT"), active);
    form->addRow(tr("Active Format"), active);
    for (const char *prop : {"COLOR_BLEND_MODE", "KEY_BLEND_MODE"}) {
        auto *combo = new QComboBox(page);
        combo->setObjectName(QLatin1String(prop));
        combo->addItem(tr("Default"), QStringLiteral("DEFAULT"));
        combo->addItem(tr("Alpha Blend"), QStringLiteral("ALPHA_BLEND"));
        combo->addItem(tr("Premultiplied Alpha"), QStringLiteral("PREMULTIPLIED_ALPHA"));
        const QString p = QLatin1String(prop);
        const QString label = p.startsWith(u'C') ? tr("Color Blend Mode") : tr("Key Blend Mode");
        connect(combo, &QComboBox::activated, this, [this, combo, p, label] {
            if (!m_loading && m_channel)
                m_media->setProperty(m_channel, p, combo->currentData().toString(), label);
        });
        m_gfxFields.insert(p, combo);
        form->addRow(label, combo);
    }
    scroll->setWidget(page);
    return scroll;
}

QWidget *MediaAssetsPanel::buildImageTab()
{
    auto *scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    auto *page = new QWidget;
    auto *form = new QFormLayout(page);
    auto *zone = new GfxSceneZone(page, gh::ObjectType::Image);
    zone->setObjectName(QStringLiteral("imageZone"));
    zone->dropped = [this](const QString &uuid) {
        if (m_channel)
            setImage(m_channel, uuid);
    };
    zone->cleared = [this] {
        if (m_channel)
            setImage(m_channel, QString());
    };
    m_imageZone = zone;
    form->addRow(tr("Image"), zone);
    auto *composition = new QLabel(tr("Software Composition"), page);
    composition->setObjectName(QStringLiteral("sectionHeader"));
    form->addRow(composition);
    for (const char *prop : {"COLOR_BLEND_MODE", "KEY_BLEND_MODE"}) {
        const QString p = QLatin1String(prop);
        const bool color = p.startsWith(u'C');
        auto *combo = new QComboBox(page);
        combo->setObjectName(color ? QStringLiteral("imageColorBlend") : QStringLiteral("imageKeyBlend"));
        combo->addItem(tr("Alpha Blending"), QStringLiteral("ALPHA_BLEND"));
        combo->addItem(tr("Premultiplied Alpha"), QStringLiteral("PREMULTIPLIED_ALPHA"));
        const QString label = color ? tr("Color") : tr("Key");
        connect(combo, &QComboBox::activated, this, [this, combo, p, color] {
            if (!m_loading && m_channel)
                m_media->setProperty(m_channel, p, combo->currentData().toString(), color ? tr("Color Blend Mode") : tr("Key Blend Mode"));
        });
        m_imageFields.insert(p, combo);
        form->addRow(label, combo);
    }
    scroll->setWidget(page);
    return scroll;
}

void MediaAssetsPanel::loadImage(const QHash<QString, QString> &v)
{
    for (auto it = m_imageFields.cbegin(); it != m_imageFields.cend(); ++it)
        if (auto *combo = qobject_cast<QComboBox *>(*it))
            combo->setCurrentIndex(std::max(0, combo->findData(v.value(it.key()))));
    const int n = m_channel;
    const QString image = v.value(QStringLiteral("IMAGE"));
    if (image != m_image)
        m_imageSize.clear();
    m_image = image;
    if (m_imageZone)
        m_imageZone->setText(image.isEmpty() ? tr("Drop an image here") : media::imageDisplayName(image));
    if (image.isEmpty())
        return;
    // The image's name (a uuid: its hub name) and pixel size, when the renderer knows them.
    m_media->readImageInfo(image, [this, n, image](const QString &name, const QString &size) {
        if (n != m_channel || image != m_image)
            return;
        if (m_imageZone && !name.isEmpty())
            m_imageZone->setText(name);
        const QStringList wh = size.split(u' ', Qt::SkipEmptyParts);
        m_imageSize = wh.size() == 2 && wh[0].toInt() > 0 && wh[1].toInt() > 0 ? size : QString();
        updateStatusLine();
    });
}

void MediaAssetsPanel::loadGfx(const QHash<QString, QString> &v)
{
    for (auto it = m_gfxFields.cbegin(); it != m_gfxFields.cend(); ++it) {
        const QString val = v.value(it.key());
        if (auto *cb = qobject_cast<QCheckBox *>(*it))
            cb->setChecked(val == QLatin1String("1"));
        else if (auto *combo = qobject_cast<QComboBox *>(*it))
            combo->setCurrentIndex(std::max(0, combo->findData(val)));
        else if (auto *le = qobject_cast<QLineEdit *>(*it))
            le->setText(val);
        else if (auto *lab = qobject_cast<QLabel *>(*it))
            lab->setText(val);
    }
    const QStringList res = v.value(QStringLiteral("RESOLUTION")).split(u' ');
    const bool def = v.value(QStringLiteral("RESOLUTION_DEFAULT")) == QLatin1String("1");
    if (auto *rx = qobject_cast<QSpinBox *>(m_gfxFields.value(QStringLiteral("RESOLUTION*X")))) {
        rx->setValue(res.value(0).toInt());
        rx->setEnabled(!def);
    }
    if (auto *ry = qobject_cast<QSpinBox *>(m_gfxFields.value(QStringLiteral("RESOLUTION*Y")))) {
        ry->setValue(res.value(1).toInt());
        ry->setEnabled(!def);
    }
    const int n = m_channel;
    m_media->readGfxScene(n, [this, n](const QString &h, const QString &name) {
        if (n == m_channel && m_gfxScene)
            m_gfxScene->setText(h.isEmpty() ? tr("Drop a scene here") : name);
    });
}

void MediaAssetsPanel::setScene(const QString &scene)
{
    m_channel = 0;
    m_media->setScene(scene);
    loadChannel();
}

void MediaAssetsPanel::showEvent(QShowEvent *e)
{
    QWidget::showEvent(e);
    m_media->refresh();
    m_poll->start(); // the lists (changes made elsewhere: tree drops, other clients) and the sources' status
}

void MediaAssetsPanel::hideEvent(QHideEvent *e)
{
    QWidget::hideEvent(e);
    m_poll->stop();
}

void MediaAssetsPanel::rebuild()
{
    m_loading = true;
    const int keep = m_channel;
    m_lists->clear();
    QTreeWidgetItem *current = nullptr;
    for (const QString &l : {QStringLiteral("DVE"), QStringLiteral("TEXTURE"), QStringLiteral("HYBRID"), QStringLiteral("ZONES")}) {
        if (l == QLatin1String("ZONES")) {
            // The channels on the image zones (Global Settings → Image and Media Asset Placement).
            const QList<media::Entry> zones = m_media->list(l);
            if (zones.isEmpty())
                continue;
            auto *top = new QTreeWidgetItem(m_lists, {listTitle(l)});
            top->setFlags(Qt::ItemIsEnabled);
            top->setData(0, ListRole, l);
            top->setData(0, IndexRole, -1);
            for (int i = 0; i < zones.size(); ++i) {
                const media::Entry &e = zones[i];
                const int n = e.liveChannel();
                auto *it = new QTreeWidgetItem(top);
                it->setText(0, QStringLiteral("%1: %2").arg(e.name, media::channelLabel(n)));
                it->setText(1, e.id);
                it->setData(0, ListRole, l);
                it->setData(0, IndexRole, i);
                it->setData(0, ChannelRole, n);
                it->setIcon(0, theme::icon(media::channelIcon(n)));
                it->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
                it->setCheckState(0, e.active ? Qt::Checked : Qt::Unchecked);
                it->setToolTip(0, tr("%1 on the %2 image zone (Global Settings); the check box is the zone's Active").arg(media::channelLabel(n), e.name));
                it->setText(2, m_sourceStatus.value(n));
                if (n && n == keep && !current)
                    current = it;
            }
            top->setExpanded(true);
            continue;
        }
        auto *top = new QTreeWidgetItem(m_lists, {listTitle(l)});
        top->setFlags(Qt::ItemIsEnabled | Qt::ItemIsDropEnabled);
        top->setData(0, ListRole, l);
        top->setData(0, IndexRole, -1);
        const QList<media::Entry> entries = m_media->list(l);
        for (int i = 0; i < entries.size(); ++i) {
            const media::Entry &e = entries[i];
            auto *it = new QTreeWidgetItem(top);
            it->setText(0, e.name + (e.hybrid ? QStringLiteral("  H") : QString())); // "a small H" (LI§5)
            it->setText(1, e.id);
            it->setData(0, ListRole, l);
            it->setData(0, IndexRole, i);
            const int n = e.liveChannel();
            it->setData(0, ChannelRole, n);
            if (e.special()) {
                // Background / Foreground: the scene's graphics (GMA§2.5); removable, the
                // Foreground can be reordered.
                it->setData(0, SpecialRole, e.id);
                Qt::ItemFlags flags = Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsDropEnabled;
                if (e.id == QLatin1String("FOREGROUND"))
                    flags |= Qt::ItemIsDragEnabled;
                it->setFlags(flags);
                it->setForeground(0, QColor(0x9a, 0x9e, 0xa3));
                it->setToolTip(0, tr("The scene's %1 graphics in the DVE composite").arg(e.name.toLower()));
                continue;
            }
            it->setIcon(0, theme::icon(media::channelIcon(n)));
            Qt::ItemFlags flags = Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable;
            if (!e.hybrid)
                flags |= Qt::ItemIsEditable;
            if (l == QLatin1String("DVE"))
                flags |= Qt::ItemIsDragEnabled | Qt::ItemIsDropEnabled;
            it->setFlags(flags);
            it->setCheckState(0, e.active ? Qt::Checked : Qt::Unchecked);
            if (e.hybrid)
                it->setText(0, e.name);
            it->setToolTip(0, e.hybrid ? tr("%1 (Hybrid: DVE and texture)").arg(e.name) : e.name);
            it->setText(2, m_sourceStatus.value(n));
            if (n && n == keep && !current)
                current = it;
        }
        top->setExpanded(true);
    }
    if (current)
        m_lists->setCurrentItem(current);
    m_loading = false;
    if (current)
        m_pinned = false;
    else if (keep && !m_pinned) {
        m_channel = 0;
        loadChannel();
    }
    m_lists->setColumnHidden(2, !m_media->liveInputs() && !m_media->clipPlayers());
    if (isVisible())
        m_poll->start();
}

void MediaAssetsPanel::selectChannel(int channel)
{
    for (int t = 0; t < m_lists->topLevelItemCount(); ++t)
        for (int i = 0; i < m_lists->topLevelItem(t)->childCount(); ++i)
            if (m_lists->topLevelItem(t)->child(i)->data(0, ChannelRole).toInt() == channel) {
                m_lists->setCurrentItem(m_lists->topLevelItem(t)->child(i));
                return;
            }
    // No list shows it (TARGET INACTIVE: an image zone's channel, a channel picked in the Plugins
    // panel): selected all the same, until another entry is chosen.
    {
        const QSignalBlocker block(m_lists);
        m_lists->setCurrentItem(nullptr);
    }
    m_channel = channel;
    m_pinned = channel > 0;
    loadChannel();
}

void MediaAssetsPanel::editChannel(int channel)
{
    selectChannel(channel);
    if (media::isImage(channel))
        m_tabs->setCurrentIndex(m_imageTab);
    else if (media::isGfx(channel))
        m_tabs->setCurrentIndex(m_gfxTab);
    else if (media::isClip(channel))
        m_tabs->setCurrentIndex(m_clipTab);
}

void MediaAssetsPanel::setGfxScene(int channel, const QString &scene)
{
    if (!media::isGfx(channel) || m_media->scene().isEmpty())
        return;
    m_media->setGfxScene(channel, scene);
    if (channel != m_channel)
        editChannel(channel);
    // Shown when the renderer has assigned it (the link answers in order).
    m_media->readGfxScene(channel, [this, channel](const QString &, const QString &) {
        if (channel == m_channel)
            loadChannel();
        m_media->refresh();
    });
}

void MediaAssetsPanel::setImage(int channel, const QString &image)
{
    if (!media::isImage(channel) || m_media->scene().isEmpty())
        return;
    m_media->setImage(channel, image);
    if (channel != m_channel)
        editChannel(channel);
    // Shown when the renderer has stored it (the link answers in order).
    m_link->send(media::propertyGet(m_media->scene(), channel, QStringLiteral("IMAGE")), this, [this, channel](const EngineReply &) {
        if (channel == m_channel)
            loadChannel();
        m_media->refresh();
    });
}

void MediaAssetsPanel::addImage(const QString &uuid)
{
    // IC§5: the first Image channel that is INACTIVE and has no image; one bracket.
    const QString S = m_media->scene();
    if (!m_link || S.isEmpty())
        return;
    auto probe = std::make_shared<std::function<void(int)>>();
    *probe = [this, S, uuid, probe](int n) {
        if (n > 32) {
            emit statusMessage(tr("All Media Assets are already in use!"));
            return;
        }
        const int channel = media::ImagePictureBase + n;
        const QString loc = media::channelLocation(S, channel);
        m_link->send(loc + QStringLiteral("*IMAGE GET"), this, [this, loc, n, channel, uuid, probe](const EngineReply &i) {
            m_link->send(loc + QStringLiteral("*TARGET GET"), this, [this, loc, n, channel, uuid, probe, i](const EngineReply &t) {
                if (!i.ok() || !i.payload.trimmed().isEmpty() || t.payload.trimmed() != QLatin1String("INACTIVE")) {
                    (*probe)(n + 1);
                    return;
                }
                m_link->send(cmd::rememberStart({loc}, QStringLiteral("Add Image %1").arg(n)));
                m_link->send(loc + QStringLiteral("*IMAGE SET ") + uuid);
                m_link->send(loc + QStringLiteral("*TARGET SET DVE"), this, [this, channel](const EngineReply &) {
                    m_media->refresh();
                    selectChannel(channel);
                });
                m_link->send(cmd::rememberEnd());
            });
        });
    };
    (*probe)(1);
}

void MediaAssetsPanel::loadChannel()
{
    const int n = m_channel;
    m_tabs->setEnabled(n > 0);
    m_tabs->setTabVisible(m_clipTab, media::isClip(n));
    m_tabs->setTabVisible(m_gfxTab, media::isGfx(n));
    m_tabs->setTabVisible(m_imageTab, media::isImage(n));
    if (!media::isImage(n)) {
        m_image.clear();
        m_imageSize.clear();
    }
    m_clipControls->setChannel(m_media->scene(), media::isClip(n) ? media::clipChannel(n) : 0);
    if (!n) {
        m_title->setText(tr("Select a channel"));
        m_status->clear();
        return;
    }
    m_media->readChannel(n, [this, n](const QHash<QString, QString> &v) {
        if (n != m_channel)
            return;
        m_loading = true;
        m_title->setText(tr("%1 — %2 (%3)").arg(media::channelLabel(n), v.value(QStringLiteral("CHANNEL_NAME")), v.value(QStringLiteral("TARGET"))));
        for (auto it = m_fields.cbegin(); it != m_fields.cend(); ++it) {
            const QString val = v.value(it.key());
            if (auto *nf = qobject_cast<ui::NumberField *>(*it)) {
                if (!nf->isEditing()) // a drag or typing in progress keeps its value
                    nf->setValue(val.toDouble());
                if (const ResetLabel r = m_resetLabels.value(it.key()); r.label)
                    r.label->setNonDefault(!val.isEmpty() && !qFuzzyCompare(1.0 + val.toDouble(), 1.0 + r.def));
            }
            else if (auto *cb = qobject_cast<QCheckBox *>(*it))
                cb->setChecked(val == QLatin1String("1"));
            else if (auto *combo = qobject_cast<QComboBox *>(*it))
                combo->setCurrentIndex(std::max(0, combo->findData(val)));
            else if (auto *le = qobject_cast<QLineEdit *>(*it))
                le->setText(val);
        }
        if (media::isGfx(n))
            loadGfx(v);
        if (media::isImage(n))
            loadImage(v);
        m_loading = false;
        m_resolution = v.value(QStringLiteral("RESOLUTION"));
        updateStatusLine();
    });
}

void MediaAssetsPanel::updateStatusLine()
{
    if (!m_channel) {
        m_status->clear();
        return;
    }
    if (media::isImage(m_channel)) {
        // IC§5: the image's pixel size when it is known, else "no image" (a string whose size
        // the renderer does not tell: the string alone).
        m_status->setText(!m_imageSize.isEmpty() ? tr("Image %1").arg(QString(m_imageSize).replace(u' ', QStringLiteral(" × ")))
                          : m_image.isEmpty()    ? tr("no image")
                                                 : media::imageDisplayName(m_image));
        return;
    }
    QString line = tr("Picture %1").arg(QString(m_resolution).replace(u' ', QStringLiteral(" × ")));
    if (!media::isGfx(m_channel) && (media::isClip(m_channel) ? m_media->clipPlayers() : m_media->liveInputs())) {
        const QString st = m_sourceStatus.value(m_channel);
        line += QStringLiteral(" · ") + (st.isEmpty() ? (media::isClip(m_channel) ? tr("no clip in the player") : tr("no source in the renderer's configuration")) : st);
    }
    m_status->setText(line);
}

void MediaAssetsPanel::pollStatus()
{
    static int tick = 0;
    if (++tick % 2 == 0)
        m_media->refresh(); // every 2 s while shown
    if (!m_media->liveInputs() && !m_media->clipPlayers())
        return;
    QList<int> channels;
    for (const QString &l : {QStringLiteral("DVE"), QStringLiteral("TEXTURE"), QStringLiteral("ZONES")})
        for (const media::Entry &e : m_media->list(l))
            if (const int n = e.liveChannel(); n && !channels.contains(n))
                channels << n;
    if (m_channel && !channels.contains(m_channel))
        channels << m_channel;
    m_media->readStatus(channels, [this](const QHash<int, QString> &st) {
        bool changed = false;
        for (auto it = st.cbegin(); it != st.cend(); ++it) {
            const QString shown = it.value() == QLatin1String("NO_SOURCE") || it.value() == QLatin1String("EMPTY") ? QString() : it.value();
            changed = changed || m_sourceStatus.value(it.key()) != shown;
            m_sourceStatus.insert(it.key(), shown);
        }
        if (!changed)
            return;
        updateStatusLine();
        for (int t = 0; t < m_lists->topLevelItemCount(); ++t)
            for (int i = 0; i < m_lists->topLevelItem(t)->childCount(); ++i) {
                QTreeWidgetItem *it = m_lists->topLevelItem(t)->child(i);
                it->setText(2, m_sourceStatus.value(it->data(0, ChannelRole).toInt()));
            }
    });
}

void MediaAssetsPanel::contextMenu(const QPoint &pos)
{
    QTreeWidgetItem *it = m_lists->itemAt(pos);
    const QString special = it ? it->data(0, SpecialRole).toString() : QString();
    if (!special.isEmpty()) {
        // The graphics entries: Remove → the graphics target INACTIVE (GMA§2.5, GMA-Q2).
        QMenu menu(this);
        const bool fg = special == QLatin1String("FOREGROUND");
        menu.addAction(theme::icon(QStringLiteral("trash")), tr("Remove"), this, [this, fg] { m_media->setGraphicsTarget(fg, false); });
        menu.exec(m_lists->viewport()->mapToGlobal(pos));
        return;
    }
    if (it && it->data(0, ListRole).toString() == QLatin1String("DVE") && it->data(0, IndexRole).toInt() < 0) {
        // The DVE header: a removed Background / Foreground back (as the drag from Built Ins).
        bool bg = false, fg = false;
        for (const media::Entry &e : m_media->list(QStringLiteral("DVE"))) {
            bg = bg || e.id == QLatin1String("BACKGROUND");
            fg = fg || e.id == QLatin1String("FOREGROUND");
        }
        if (bg && fg)
            return;
        QMenu menu(this);
        if (!bg)
            menu.addAction(tr("Add Background"), this, [this] { m_media->setGraphicsTarget(false, true); });
        if (!fg)
            menu.addAction(tr("Add Foreground"), this, [this] { m_media->setGraphicsTarget(true, true); });
        menu.exec(m_lists->viewport()->mapToGlobal(pos));
        return;
    }
    const int n = it ? it->data(0, ChannelRole).toInt() : 0;
    if (!n)
        return;
    const QString list = it->data(0, ListRole).toString();
    const int index = it->data(0, IndexRole).toInt();
    if (list == QLatin1String("ZONES")) {
        const media::Entry e = m_media->list(list).value(index);
        QMenu menu(this);
        menu.addAction(theme::icon(QStringLiteral("trash")), tr("Remove from %1").arg(e.name), this, [this, zone = e.fourth] { m_media->clearZone(zone); });
        menu.exec(m_lists->viewport()->mapToGlobal(pos));
        return;
    }
    QMenu menu(this);
    entryMenu(&menu, it);
    menu.exec(m_lists->viewport()->mapToGlobal(pos));
}

void MediaAssetsPanel::entryMenu(QMenu *menu, QTreeWidgetItem *it)
{
    const int n = it ? it->data(0, ChannelRole).toInt() : 0;
    if (!n)
        return;
    const QString list = it->data(0, ListRole).toString();
    const int index = it->data(0, IndexRole).toInt();
    // An Image channel works as DVE only (image-channels.md IC§5): no "Set to Texture" / "Set to Hybrid".
    if (!media::isImage(n))
        menu->addAction(tr("Set to Texture"), this, [this, n] { m_media->setTarget(n, QStringLiteral("TEXTURE")); });
    menu->addAction(tr("Set to DVE"), this, [this, n] { m_media->setTarget(n, QStringLiteral("DVE")); });
    if (!media::isImage(n))
        menu->addAction(tr("Set to Hybrid"), this, [this, n] { m_media->setTarget(n, QStringLiteral("HYBRID")); });
    menu->addSeparator();
    if (list != QLatin1String("DVE"))
        menu->addAction(tr("Jump to Container"), this, [this, n] { jumpToContainers(n); });
    menu->addAction(tr("Rename"), this, [this, it] { m_lists->editItem(it, 0); });
    menu->addAction(theme::icon(QStringLiteral("trash")), tr("Remove"), this, [this, list, index] { m_media->remove(list, index); });
}

void MediaAssetsPanel::jumpToContainers(int channel)
{
    // The containers whose classic texture or V4 colour slot shows the channel (LI§5 "Jump to Container").
    if (!m_link || !m_tree || !m_session)
        return;
    const QString want = media::liveAssetId(channel).mid(15); // LIVE<n> / CLIP<n>
    auto found = std::make_shared<QList<int>>();
    auto remaining = std::make_shared<int>(0);
    auto finish = [this, found, channel] {
        if (found->isEmpty())
            emit statusMessage(tr("No container shows %1 as texture").arg(media::channelLabel(channel)));
        else
            m_session->select(*found);
    };
    QList<QPair<int, QString>> asks;
    for (int h : m_tree->handlesInOrder()) {
        const SceneTreeRow *r = m_tree->row(h);
        if (!r)
            continue;
        for (const TreeItem &i : r->items) {
            if (i.kind == TreeItem::Kind::Texture)
                asks << qMakePair(h, QStringLiteral("#%1*TEXTURE*NAME GET").arg(h));
            else if (i.kind == TreeItem::Kind::MaterialDefinition)
                asks << qMakePair(h, QStringLiteral("#%1*MATERIAL_DEFINITION*COLOR GET").arg(h));
        }
    }
    if (asks.isEmpty()) {
        finish();
        return;
    }
    *remaining = int(asks.size());
    for (const auto &[h, cmd] : asks) {
        const int handle = h;
        m_link->send(cmd, this, [this, handle, want, found, remaining, finish](const EngineReply &r) {
            const QString p = r.payload.trimmed();
            auto done = [&] {
                if (--*remaining == 0)
                    finish();
            };
            if (r.ok() && p == want && !found->contains(handle))
                found->append(handle);
            if (r.ok() && p.startsWith(u'#') && !p.contains(u'*')) {
                // A V4 slot answers the channel image's bare handle: its NAME is the channel.
                ++*remaining;
                m_link->send(p + QStringLiteral("*NAME GET"), this, [handle, want, found, remaining, finish](const EngineReply &n) {
                    if (n.ok() && n.payload.trimmed() == want && !found->contains(handle))
                        found->append(handle);
                    if (--*remaining == 0)
                        finish();
                });
            }
            done();
        });
    }
}

void MediaAssetsPanel::addGfxScene(const QString &uuid, bool texture)
{
    // GFX§8.6: the first channel of `AVAILABLE GET GFX` without a scene and INACTIVE; one bracket.
    const QString S = m_media->scene();
    if (!m_link || S.isEmpty())
        return;
    auto probe = std::make_shared<std::function<void(int)>>();
    *probe = [this, S, uuid, texture, probe](int n) {
        if (n > 32) {
            emit statusMessage(tr("All Media Assets are already in use!"));
            return;
        }
        const QString loc = QStringLiteral("%1*GFX*%2").arg(S).arg(n);
        m_link->send(loc + QStringLiteral(" GET_OBJECT"), this, [this, loc, n, uuid, texture, probe](const EngineReply &o) {
            m_link->send(loc + QStringLiteral("*TARGET GET"), this, [this, loc, n, uuid, texture, probe, o](const EngineReply &t) {
                if (!o.ok() || !o.payload.trimmed().isEmpty() || t.payload.trimmed() != QLatin1String("INACTIVE")) {
                    (*probe)(n + 1);
                    return;
                }
                m_link->send(cmd::rememberStart({loc}, QStringLiteral("Add GFX%1").arg(n)));
                m_link->send(loc + QStringLiteral(" SET_OBJECT ") + uuid, this, [this](const EngineReply &r) {
                    if (!r.ok())
                        emit statusMessage(tr("Scene cannot be added."));
                });
                m_link->send(loc + QStringLiteral("*TARGET SET ") + (texture ? QStringLiteral("TEXTURE") : QStringLiteral("DVE")));
                m_link->send(cmd::rememberEnd());
                m_media->refresh();
            });
        });
    };
    (*probe)(1);
}

void MediaAssetsPanel::addMediaAsset(const QString &id, bool hybrid)
{
    const int n = media::liveChannelOf(id);
    if (!n)
        return;
    if (hybrid)
        m_media->addAsHybrid(n);
    else
        m_media->addAsDve(n);
}

} // namespace obc

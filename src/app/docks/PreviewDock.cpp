#include "PreviewDock.h"

#include "EngineController.h"
#include "EngineBackend.h"
#include "Widgets.h"
#include "model/SceneLifecycle.h"
#include "model/SceneTree.h"

#include <QLabel>
#include <QLoggingCategory>
#include <QPushButton>
#include <QRegularExpression>
#include <QTimer>
#include <QVBoxLayout>

namespace obc {

Q_LOGGING_CATEGORY(lcPreview, "obc.preview")

namespace {

const QRegularExpression &handleRe()
{
    static const QRegularExpression re(QStringLiteral("#\\d+"));
    return re;
}

// Commands the preview never forwards: engine hosting, reads that only cost
// time in the shadow, and anything that writes outside the scene.
bool forwardable(const QString &c)
{
    static const QRegularExpression skip(QStringLiteral(
        R"(^(EDITOR (INFO|CREATE)|EDITOR\*\d+ (WINDOW_|GET_WINDOW_INFO|SNAPSHOT)|MAIN|DATABASE|CONFIGURATION|ARCHIVE|KEY2|TRIO|GLOBAL\*|SCENE_EDITOR\*|RENDERER\*|SCENE (LOAD|NEW|SAVE|SAVE_AS|CLOSE|RELOAD|INFO)|IMAGE |GEOM |FUNCTION |SHADER |RENDERER_SHADER_PLUGIN )|\sGET\w*(\s|$))"));
    return !skip.match(c).hasMatch();
}

// Tree rows without handles, for the divergence check.
QString treeSignature(const QString &payload)
{
    QStringList out;
    for (const SceneTreeRow &r : parseTreeGetEx(payload))
        out << QStringLiteral("%1 %2 %3 %4 %5").arg(r.pathString(), r.name).arg(r.open).arg(r.active).arg(r.locked);
    return out.join(u'\n');
}

} // namespace

PreviewDock::PreviewDock(EngineController *engine, EngineBackend *viz, QWidget *parent)
    : QWidget(parent)
    , m_engine(engine)
    , m_viz(viz)
{
    m_layout = new QVBoxLayout(this);
    m_layout->setContentsMargins(0, 0, 0, 0);
    m_layout->setSpacing(0);
    auto *bar = new QHBoxLayout;
    bar->setContentsMargins(6, 3, 6, 3);
    m_status = new QLabel(tr("Preview not started"), this);
    m_resync = new QPushButton(tr("Resync"), this);
    m_resync->setVisible(false);
    bar->addWidget(m_status, 1);
    bar->addWidget(m_resync);
    m_layout->addLayout(bar);
    connect(m_resync, &QPushButton::clicked, this, &PreviewDock::resync);
    m_check = new QTimer(this);
    m_check->setInterval(2000);
    connect(m_check, &QTimer::timeout, this, &PreviewDock::checkDivergence);
    connect(engine, &EngineController::sceneChanged, this, [this](const QString &h) {
        if (h != m_engineScene && m_active)
            resync();
    });
    connect(engine, &EngineController::sceneSaved, this, [this] {
        if (m_active)
            QTimer::singleShot(500, this, &PreviewDock::resync);
    });
    connect(engine, &EngineController::sceneReverted, this, [this] {
        if (m_active)
            resync();
    });
    // Time follows the editor's STATUS polling (NV§7: no clock of its own).
    connect(engine->playback(), &anim::PlaybackController::status, this, [this](const QString &d, bool, double t) {
        if (!m_shadow || !m_inSync)
            return;
        if (const QString s = m_toShadow.value(d); !s.isEmpty())
            m_shadow->post(QStringLiteral("%1 SHOW %2").arg(s).arg(t, 0, 'g', 9));
    });
    if (viz) {
        connect(viz, &EngineBackend::commandTee, this, &PreviewDock::onCommand);
        connect(viz, &EngineBackend::replyTee, this, &PreviewDock::onReply);
    }
}

PreviewDock::~PreviewDock()
{
    // The private renderer is ours: it is ended with the dock (SL§5.1 step 3 rules).
    if (m_shadow)
        m_shadow->shutdown();
}

QString PreviewDock::statusText() const
{
    return m_status->text();
}

void PreviewDock::setActive(bool on)
{
    if (m_active == on)
        return;
    m_active = on;
    if (on) {
        ensureShadow();
        resync();
        m_check->start();
    } else {
        m_check->stop();
    }
}

void PreviewDock::ensureShadow()
{
    if (m_shadow)
        return;
    // SV§6.3: a second link to a private local obc-renderer.
    m_shadow = std::make_unique<EngineBackend>();
    m_shadow->makePrivateRenderer(RendererInstance);
    m_shadow->setLoggingEnabled(false);
    connect(m_shadow.get(), &CommandBackend::handshakeFinished, this, [this] {
        if (m_active)
            resync();
    });
    connect(m_shadow.get(), &CommandBackend::sceneViewReady, this, [this](const QString &editor) {
        m_shadowEditor = editor;
        showShadowScene();
    });
    connect(m_shadow.get(), &EngineBackend::rendererStateChanged, this, [this](EngineBackend::RendererState st, const QString &text) {
        if (st == EngineBackend::RendererState::Running)
            return;
        m_inSync = false;
        m_resync->setVisible(false);
        m_status->setText(tr("OBC Renderer: %1").arg(text));
    });
    m_status->setText(tr("Starting the OBC renderer…"));
    const SceneViewHandle h = m_shadow->createSceneView(this);
    if (h.widget) {
        m_view = h.widget;
    } else {
        m_view = ui::placeholder(tr("No OBC renderer view available."), this);
        m_view->setAutoFillBackground(true);
    }
    m_layout->addWidget(m_view, 1);
    m_shadow->start();
}

void PreviewDock::showShadowScene()
{
    if (m_shadow && !m_shadowEditor.isEmpty() && !m_shadowScene.isEmpty())
        m_shadow->send(scmd::showOnEditor(m_shadowEditor, m_shadowScene));
}

void PreviewDock::setInSync(bool on, const QString &why)
{
    m_inSync = on;
    m_resync->setVisible(!on && !m_loading);
    if (on)
        m_status->setText(tr("OBC Renderer preview — in sync with the connected Renderer"));
    else if (m_loading)
        m_status->setText(tr("Loading the scene from the asset server…"));
    else
        m_status->setText(why.isEmpty() ? tr("Out of sync — Resync") : tr("Out of sync — Resync (%1)").arg(why));
    if (!on && !why.isEmpty()) {
        qCInfo(lcPreview).noquote() << "divergence:" << why;
        emit divergence(why);
    }
}

void PreviewDock::resync()
{
    if (!m_shadow || !m_shadow->handshakeDone())
        return; // the handshake calls it again
    m_toShadow.clear();
    m_pendingShadowReply.clear();
    m_awaitingShadow.clear();
    m_engineReplies.clear();
    m_engineScene = m_engine->sceneHandle();
    const QString uuid = m_engine->sceneUuid();
    if (!m_shadowScene.isEmpty())
        m_shadow->send(scmd::close(m_shadowScene));
    m_shadowScene.clear();
    if (m_engineScene.isEmpty() || uuid.isEmpty()) {
        // A never-saved scene has no hub copy to load: no engine writes for a preview (NV§7).
        m_loading = false;
        m_inSync = false;
        m_resync->setVisible(false);
        m_status->setText(m_engineScene.isEmpty() ? tr("No scene") : tr("The scene was never saved: nothing to preview yet"));
        return;
    }
    m_loading = true;
    setInSync(false);
    m_shadow->send(QStringLiteral("SCENE LOAD \"%1\" -1").arg(uuid), this, [this, uuid](const EngineReply &r) {
        m_loading = false;
        const auto h = reply::toHandle(r);
        if (!h) {
            setInSync(false, tr("load failed: %1").arg(r.errorReason));
            return;
        }
        m_shadowScene = *h;
        m_toShadow.insert(m_engineScene, m_shadowScene);
        showShadowScene();
        mapTrees();
    });
}

void PreviewDock::mapTrees()
{
    // Containers by tree position, directors by name (both scenes come from
    // the same saved file).
    const QString scene = m_engineScene;
    auto engineTree = std::make_shared<QString>();
    m_engine->link()->send(scene + QStringLiteral("*TREE GET_EX 1 1 0 1"), this, [engineTree](const EngineReply &r) {
        *engineTree = r.payload;
    });
    m_engine->link()->send(scene + QStringLiteral("*STAGE GET_ALL_DIRECTORS"), this, [this, engineTree, scene](const EngineReply &dirs) {
        if (!m_shadow || scene != m_engineScene)
            return;
        m_shadow->send(m_shadowScene + QStringLiteral("*TREE GET_EX 1 1 0 1"), this, [this, engineTree, dirs](const EngineReply &t) {
            const QList<SceneTreeRow> a = parseTreeGetEx(*engineTree), b = parseTreeGetEx(t.payload);
            for (qsizetype i = 0; i < a.size() && i < b.size(); ++i)
                if (a[i].path == b[i].path)
                    m_toShadow.insert(a[i].location(), b[i].location());
            m_shadow->send(m_shadowScene + QStringLiteral("*STAGE GET_ALL_DIRECTORS"), this, [this, dirs](const EngineReply &d) {
                static const QRegularExpression re(QStringLiteral("\\{(#\\d+) (\\S+) ([^}]*)\\}"));
                QHash<QString, QString> byName;
                for (auto it = re.globalMatch(d.payload); it.hasNext();) {
                    const auto m = it.next();
                    byName.insert(m.captured(3).trimmed(), m.captured(1));
                }
                for (auto it = re.globalMatch(dirs.payload); it.hasNext();) {
                    const auto m = it.next();
                    if (const QString s = byName.value(m.captured(3).trimmed()); !s.isEmpty())
                        m_toShadow.insert(m.captured(1), s);
                }
                setInSync(true);
            });
        });
    });
}

QString PreviewDock::translate(const QString &command) const
{
    QString out;
    qsizetype last = 0;
    for (auto it = handleRe().globalMatch(command); it.hasNext();) {
        const auto m = it.next();
        const QString s = m_toShadow.value(m.captured(0));
        if (s.isEmpty())
            return {};
        out += command.mid(last, m.capturedStart() - last) + s;
        last = m.capturedEnd();
    }
    out += command.mid(last);
    // The engine's editor is the shadow's view.
    static const QRegularExpression editor(QStringLiteral("^EDITOR\\*\\d+"));
    out.replace(editor, m_shadowEditor.isEmpty() ? QStringLiteral("EDITOR*1") : m_shadowEditor);
    return out;
}

void PreviewDock::onCommand(qint64 tee, const QString &command, bool expectsReply)
{
    if (!m_shadow || !m_inSync || m_shadowScene.isEmpty() || !forwardable(command))
        return;
    const QString c = translate(command);
    if (c.isEmpty())
        return; // an object the shadow does not know (yet): the divergence check finds the effect
    if (!expectsReply) {
        m_shadow->post(c);
        return;
    }
    // Replies are discarded, except new handles: the engine's and the
    // shadow's answers to the same command map onto each other.
    m_awaitingShadow.insert(tee, true);
    m_shadow->send(c, this, [this, tee](const EngineReply &r) {
        m_awaitingShadow.remove(tee);
        if (auto it = m_engineReplies.find(tee); it != m_engineReplies.end()) {
            const auto e = reply::toHandle(*it), s = reply::toHandle(r);
            if (e && s)
                m_toShadow.insert(*e, *s);
            m_engineReplies.erase(it);
        } else {
            m_pendingShadowReply.insert(tee, r.payload);
        }
    });
}

void PreviewDock::onReply(qint64 tee, const EngineReply &reply)
{
    if (auto it = m_pendingShadowReply.find(tee); it != m_pendingShadowReply.end()) {
        EngineReply s;
        s.payload = *it;
        const auto e = reply::toHandle(reply), sh = reply::toHandle(s);
        if (e && sh)
            m_toShadow.insert(*e, *sh);
        m_pendingShadowReply.erase(it);
    } else if (m_awaitingShadow.contains(tee)) {
        m_engineReplies.insert(tee, reply);
    }
}

void PreviewDock::checkDivergence()
{
    if (!m_shadow || !m_shadow->isConnected() || !m_inSync || !isVisible() || m_engineScene != m_engine->sceneHandle())
        return;
    auto engineTree = std::make_shared<QString>();
    m_engine->link()->send(m_engineScene + QStringLiteral("*TREE GET_EX 1 1 0 1"), this,
                           [engineTree](const EngineReply &r) { *engineTree = r.payload; });
    const QList<int> sel = m_engine->session()->selection();
    const QString selected = sel.isEmpty() ? QString() : QStringLiteral("#%1").arg(sel.first());
    auto engineTf = std::make_shared<QString>();
    if (!selected.isEmpty())
        m_engine->link()->send(selected + QStringLiteral("*TRANSFORMATION*POSROTSCALING GET"), this,
                               [engineTf](const EngineReply &r) { *engineTf = r.payload; });
    m_engine->link()->send(QStringLiteral("MAIN VERSION"), this, [this, engineTree, engineTf, selected](const EngineReply &) {
        if (!m_shadow)
            return;
        m_shadow->send(m_shadowScene + QStringLiteral("*TREE GET_EX 1 1 0 1"), this, [this, engineTree, engineTf, selected](const EngineReply &t) {
            if (treeSignature(*engineTree) != treeSignature(t.payload)) {
                setInSync(false, tr("scene tree differs"));
                return;
            }
            const QString s = selected.isEmpty() ? QString() : m_toShadow.value(selected);
            if (s.isEmpty())
                return;
            m_shadow->send(s + QStringLiteral("*TRANSFORMATION*POSROTSCALING GET"), this, [this, engineTf](const EngineReply &r) {
                if (r.payload.trimmed() != engineTf->trimmed())
                    setInSync(false, tr("transformation of the selected container differs"));
            });
        });
    });
}

} // namespace obc

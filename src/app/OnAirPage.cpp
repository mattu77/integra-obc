#include "OnAirPage.h"

#include "EngineBackend.h"
#include "Theme.h"
#include "viewchannel/ViewProtocol.h"
#include "viewclient/SurfaceView.h"

#include <QAction>
#include <QComboBox>
#include <QDateTime>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QScreen>
#include <QSettings>
#include <QShortcut>
#include <QSplitter>
#include <QTabWidget>
#include <QTableWidget>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

namespace obc {

// The program monitor at the output format's own pixel size (1:1) when it fits,
// otherwise scaled down with the format's aspect ratio, centred on black. With two
// pictures (fill and key) they are beside or above each other, whichever shows them larger.
class MonitorFrame : public QWidget
{
public:
    explicit MonitorFrame(QWidget *parent) : QWidget(parent)
    {
        setAutoFillBackground(true);
        QPalette p = palette();
        p.setColor(QPalette::Window, Qt::black);
        setPalette(p);
    }
    void setContent(QWidget *w)
    {
        m_content = w;
        if (w) {
            w->setParent(this);
            w->show();
        }
        place();
    }
    void setNativePixels(QSize px)
    {
        if (px.isEmpty() || px == m_native)
            return;
        m_native = px;
        place();
    }
    // Two pictures; `layoutChanged` is called when beside / stacked changes.
    void setTwoPictures(bool on)
    {
        m_two = on;
        place();
    }
    bool stacked() const { return m_two && m_stacked; }
    std::function<void()> layoutChanged;

protected:
    void resizeEvent(QResizeEvent *) override { place(); }

private:
    void place()
    {
        if (!m_content)
            return;
        const qreal dpr = devicePixelRatioF() > 0 ? devicePixelRatioF() : 1.0;
        QSizeF native = QSizeF(m_native) / dpr; // logical size of a 1:1 picture
        if (m_two) {
            // The scale each arrangement leaves the pictures at (1 at most).
            auto scale = [this](QSizeF s) { return std::min({1.0, width() / s.width(), height() / s.height()}); };
            const QSizeF beside(native.width() * 2, native.height()), above(native.width(), native.height() * 2);
            const bool stacked = scale(above) > scale(beside);
            native = stacked ? above : beside;
            if (stacked != m_stacked) {
                m_stacked = stacked;
                if (layoutChanged)
                    layoutChanged();
            }
        }
        QSizeF s = native;
        if (s.width() > width() || s.height() > height())
            s = native.scaled(QSizeF(size()), Qt::KeepAspectRatio);
        const QSize is(std::max(1, int(s.width())), std::max(1, int(s.height())));
        m_content->setGeometry(QRect(QPoint((width() - is.width()) / 2, (height() - is.height()) / 2), is));
    }
    QWidget *m_content = nullptr;
    QSize m_native{1920, 1080};
    bool m_two = false, m_stacked = false;
};

namespace {

// Pixel size of a video format name such as 1080P_6000_SMPTE424M, 2160P…, 720P…, PAL, NTSC.
QSize formatPixels(const QString &format)
{
    const QString f = format.toUpper();
    if (f.startsWith(QLatin1String("PAL")))
        return {720, 576};
    if (f.startsWith(QLatin1String("NTSC")))
        return {720, 486};
    static const QRegularExpression re(QStringLiteral("^(\\d{3,4})[PI]"));
    const QRegularExpressionMatch m = re.match(f);
    switch (m.hasMatch() ? m.captured(1).toInt() : 0) {
    case 4320: return {7680, 4320};
    case 2160: return {3840, 2160};
    case 1080: return {1920, 1080};
    case 720: return {1280, 720};
    case 576: return {720, 576};
    case 486: return {720, 486};
    default: return {};
    }
}

const char *const kLayerWords[3] = {"BACK_LAYER", "MAIN_LAYER", "FRONT_LAYER"};
const char *const kLayerNames[3] = {"Back", "Main", "Front"};

QHash<QString, QString> keyValues(const QString &payload)
{
    QHash<QString, QString> out;
    for (const QString &line : payload.split(u'\n', Qt::SkipEmptyParts)) {
        const qsizetype eq = line.indexOf(u'=');
        if (eq > 0)
            out.insert(line.left(eq).trimmed(), line.mid(eq + 1).trimmed());
    }
    return out;
}

// `{<id> <type> <enabled> <state> "<target>"} …` (SL§7.2).
struct OutputRow {
    QString id, type, state, target;
    bool enabled = false;
};
QList<OutputRow> parseOutputs(const QString &payload)
{
    QList<OutputRow> rows;
    static const QRegularExpression re(QStringLiteral("\\{(\\S+) (\\S+) ([01]) (\\S+) \"((?:[^\"\\\\]|\\\\.)*)\"\\}"));
    for (auto it = re.globalMatch(payload); it.hasNext();) {
        const auto m = it.next();
        OutputRow r;
        r.id = m.captured(1);
        r.type = m.captured(2);
        r.enabled = m.captured(3) == QLatin1String("1");
        r.state = m.captured(4);
        r.target = m.captured(5);
        rows << r;
    }
    return rows;
}

// `{ <path> #<handle> "<name>" <open> <row> 0 0 } …` (DIRECTOR_TREE).
QList<QPair<QString, QString>> parseDirectorTree(const QString &payload)
{
    QList<QPair<QString, QString>> out;
    static const QRegularExpression re(QStringLiteral("\\{\\s*(\\S+)\\s+(#\\d+)\\s+\"([^\"]*)\""));
    for (auto it = re.globalMatch(payload); it.hasNext();) {
        const auto m = it.next();
        if (!m.captured(1).contains(u'/') || m.captured(1).count(u'/') <= 1) // top-level directors
            out.append({m.captured(2), m.captured(3)});
    }
    return out;
}

QToolButton *barButton(QWidget *parent, const QString &text, const QString &tip, bool checkable = false)
{
    auto *b = new QToolButton(parent);
    b->setText(text);
    b->setToolTip(tip);
    b->setCheckable(checkable);
    b->setAutoRaise(true);
    b->setToolButtonStyle(Qt::ToolButtonTextOnly);
    return b;
}

} // namespace

// The Performance panel's 10 s timeline: green per second, red when a frame was late or dropped.
class OnAirTimeline : public QWidget
{
public:
    explicit OnAirTimeline(QWidget *parent) : QWidget(parent) { setMinimumHeight(18); }
    void push(bool bad)
    {
        m_cells.append(bad);
        while (m_cells.size() > 10)
            m_cells.removeFirst();
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.fillRect(rect(), QColor(37, 39, 42));
        const int n = 10;
        const qreal w = qreal(width()) / n;
        for (int i = 0; i < m_cells.size(); ++i) {
            const int slot = n - m_cells.size() + i;
            p.fillRect(QRectF(slot * w + 1, 2, w - 2, height() - 4), m_cells[i] ? QColor(231, 72, 86) : QColor(119, 246, 172));
        }
    }

private:
    QList<bool> m_cells;
};

OnAirPage::OnAirPage(EngineBackend *engine, QWidget *parent) : QWidget(parent), m_engine(engine)
{
    setObjectName(QStringLiteral("onAirPage"));
    setAutoFillBackground(true);
    QPalette pal = palette();
    pal.setColor(QPalette::Window, QColor(54, 57, 61)); // OA§1.5: the page background
    setPalette(pal);
    setFocusPolicy(Qt::StrongFocus);
    build();
    m_statsTimer = new QTimer(this);
    m_statsTimer->setInterval(1000);
    connect(m_statsTimer, &QTimer::timeout, this, &OnAirPage::pollStatistics);
    m_infoTimer = new QTimer(this);
    connect(m_infoTimer, &QTimer::timeout, this, [this] {
        pollInfo();
        pollClients();
    });
    m_outputsTimer = new QTimer(this);
    m_outputsTimer->setInterval(2000);
    connect(m_outputsTimer, &QTimer::timeout, this, &OnAirPage::pollOutputs);
    m_directorTimer = new QTimer(this);
    m_directorTimer->setInterval(200); // SL§7.3: 5 Hz polling of the shown directors
    connect(m_directorTimer, &QTimer::timeout, this, &OnAirPage::pollDirectorStatus);
}

OnAirPage::~OnAirPage()
{
    deactivate();
}

void OnAirPage::build()
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(8, 6, 8, 8);
    root->setSpacing(6);

    // Header (OA§2.3): format left, clock and measured rate centre, product and badge right.
    auto *header = new QHBoxLayout;
    m_format = new QLabel(QStringLiteral("—"), this);
    m_format->setObjectName(QStringLiteral("onAirFormat"));
    m_clock = new QLabel(QString(), this);
    m_clock->setAlignment(Qt::AlignCenter);
    m_product = new QLabel(QStringLiteral("OBC Renderer"), this);
    m_badge = new QLabel(tr("ON AIR"), this);
    m_badge->setStyleSheet(QStringLiteral("background: #c50f1f; color: white; font-weight: bold; padding: 2px 10px; border-radius: 3px;"));
    header->addWidget(m_format);
    header->addStretch(1);
    header->addWidget(m_clock);
    header->addStretch(1);
    header->addWidget(m_product);
    header->addSpacing(10);
    header->addWidget(m_badge);
    root->addLayout(header);

    // Toolbar, the original's order (OA§1.3 / §2.3), OBC's own words.
    auto *bar = new QHBoxLayout;
    bar->setSpacing(2);
    struct Anim {
        const char *key, *text, *tip;
    };
    for (const Anim &a : {Anim{"back", "|◀", "Back: directors to their start"}, Anim{"play", "▶", "Play the selected directors"},
                          Anim{"stop", "■", "Stop the selected directors"}, Anim{"continue", "|▶", "Continue after a stop point"}}) {
        auto *b = barButton(this, QString::fromUtf8(a.text), tr(a.tip));
        b->setObjectName(QStringLiteral("onAir_") + QLatin1String(a.key));
        const QString key = QLatin1String(a.key);
        connect(b, &QToolButton::clicked, this, [this, key] { animation(key); });
        bar->addWidget(b);
    }
    bar->addSpacing(12);
    m_directorsButton = barButton(this, tr("Directors"), tr("Director Control"), true);
    m_infoButton = barButton(this, tr("On Air Information"), tr("On Air Information"), true);
    m_outputsButton = barButton(this, tr("Video Output"), tr("The renderer's outputs (Alt+V)"), true);
    m_performanceButton = barButton(this, tr("Performance"), tr("Performance Monitor"), true);
    for (QToolButton *b : {m_directorsButton, m_infoButton, m_outputsButton, m_performanceButton}) {
        connect(b, &QToolButton::toggled, this, &OnAirPage::updatePanelsVisibility);
        bar->addWidget(b);
    }
    auto *overlays = barButton(this, tr("Overlays"), tr("Renderer overlays in the window output"));
    auto *menu = new QMenu(overlays);
    m_overlayPerformance = menu->addAction(tr("Performance Bar"));
    m_overlayPerformance->setCheckable(true);
    connect(m_overlayPerformance, &QAction::toggled, this, &OnAirPage::setOverlay);
    overlays->setMenu(menu);
    overlays->setPopupMode(QToolButton::InstantPopup);
    bar->addWidget(overlays);
    // The program monitor's picture (OA§2.3, OBC's own).
    bar->addSpacing(12);
    m_preview = new QComboBox(this);
    m_preview->setObjectName(QStringLiteral("onAir_preview"));
    m_preview->addItem(tr("Preview: None"), QStringLiteral("none"));
    m_preview->addItem(tr("Preview: Fill"), QStringLiteral("fill"));
    m_preview->addItem(tr("Preview: Key"), QStringLiteral("key"));
    m_preview->addItem(tr("Preview: Fill + Key"), QStringLiteral("both"));
    m_preview->setToolTip(tr("What the program monitor shows"));
    m_fillMode = new QComboBox(this);
    m_fillMode->setObjectName(QStringLiteral("onAir_fillMode"));
    m_fillMode->addItem(tr("Shaped fill"), false);
    m_fillMode->addItem(tr("Unshaped fill"), true);
    m_fillMode->setToolTip(tr("Shaped: the fill as it is, multiplied by the key (the picture over black).\nUnshaped: the fill divided by the key."));
    connect(m_preview, &QComboBox::currentIndexChanged, this, [this] {
        layoutChanged();
        applyPreview();
    });
    connect(m_fillMode, &QComboBox::currentIndexChanged, this, [this] {
        layoutChanged();
        applyPreview();
    });
    bar->addWidget(m_preview);
    bar->addWidget(m_fillMode);
    bar->addStretch(1);
    auto *workspace = barButton(this, tr("Workspace"), tr("Back to the workspace (Esc, Ctrl+Q)"));
    workspace->setObjectName(QStringLiteral("onAir_workspace"));
    connect(workspace, &QToolButton::clicked, this, &OnAirPage::leaveRequested);
    bar->addWidget(workspace);
    root->addLayout(bar);

    // Body: the panels at the left, the program monitor at the right.
    auto *split = m_split = new QSplitter(Qt::Horizontal, this);
    m_side = new QWidget(split);
    auto *side = new QVBoxLayout(m_side);
    side->setContentsMargins(0, 0, 0, 0);
    m_directorsPanel = buildDirectors();
    m_infoPanel = buildInfo();
    m_outputsPanel = buildOutputs();
    m_performancePanel = buildPerformance();
    for (QWidget *w : {m_directorsPanel, m_infoPanel, m_outputsPanel, m_performancePanel}) {
        side->addWidget(w);
        w->hide();
    }
    side->addStretch(1);
    m_monitorHolder = new QWidget(split);
    m_monitorLayout = new QVBoxLayout(m_monitorHolder);
    m_monitorLayout->setContentsMargins(0, 0, 0, 0);
    m_monitorNote = new QLabel(tr("Program monitor: no view channel"), m_monitorHolder);
    m_monitorNote->setAlignment(Qt::AlignCenter);
    m_monitorLayout->addWidget(m_monitorNote);
    split->addWidget(m_side);
    split->addWidget(m_monitorHolder);
    split->setStretchFactor(0, 0);
    split->setStretchFactor(1, 1);
    split->setSizes({420, 1100});
    root->addWidget(split, 1);
    m_side->hide();
    connect(split, &QSplitter::splitterMoved, this, [this] {
        m_splitSizes = m_split->sizes();
        layoutChanged();
    });
    applyLayoutState(storedLayout());

    // Page shortcuts (OA§2.2 / §2.5): Esc and Ctrl+Q back, Alt+C the console.
    auto shortcut = [this](const QKeySequence &k, std::function<void()> fn) {
        auto *s = new QShortcut(k, this);
        s->setContext(Qt::WidgetWithChildrenShortcut);
        connect(s, &QShortcut::activated, this, fn);
    };
    shortcut(QKeySequence(Qt::Key_Escape), [this] { emit leaveRequested(); });
    shortcut(QKeySequence(Qt::CTRL | Qt::Key_Q), [this] { emit leaveRequested(); });
    shortcut(QKeySequence(Qt::ALT | Qt::Key_V), [this] { m_outputsButton->toggle(); });
}

QWidget *OnAirPage::buildDirectors()
{
    // OA§2.3: three columns (Back, Main, Front) with each layer scene's directors and
    // status; multi-select; All / None; the toolbar's animation buttons act on the selection.
    auto *w = new QWidget(this);
    auto *v = new QVBoxLayout(w);
    v->setContentsMargins(0, 0, 0, 0);
    v->addWidget(new QLabel(tr("<b>Director Control</b>"), w));
    auto *cols = new QHBoxLayout;
    for (int i = 0; i < 3; ++i) {
        auto *col = new QVBoxLayout;
        col->addWidget(new QLabel(tr(kLayerNames[i]), w));
        m_layerScenes[i] = new QLabel(tr("Empty"), w);
        m_layerScenes[i]->setStyleSheet(QStringLiteral("color: #9a9ea3;"));
        col->addWidget(m_layerScenes[i]);
        m_layerLists[i] = new QListWidget(w);
        m_layerLists[i]->setSelectionMode(QAbstractItemView::ExtendedSelection);
        m_layerLists[i]->setMinimumHeight(120);
        col->addWidget(m_layerLists[i]);
        cols->addLayout(col);
    }
    v->addLayout(cols);
    auto *row = new QHBoxLayout;
    auto *all = new QPushButton(tr("All"), w);
    auto *none = new QPushButton(tr("None"), w);
    connect(all, &QPushButton::clicked, this, [this] {
        for (QListWidget *l : m_layerLists)
            l->selectAll();
    });
    connect(none, &QPushButton::clicked, this, [this] {
        for (QListWidget *l : m_layerLists)
            l->clearSelection();
    });
    row->addWidget(all);
    row->addWidget(none);
    row->addStretch(1);
    v->addLayout(row);
    return w;
}

QWidget *OnAirPage::buildInfo()
{
    auto *w = new QWidget(this);
    auto *v = new QVBoxLayout(w);
    v->setContentsMargins(0, 0, 0, 0);
    auto *top = new QHBoxLayout;
    top->addWidget(new QLabel(tr("<b>On Air Information</b>"), w));
    top->addStretch(1);
    m_infoInterval = new QComboBox(w);
    m_infoInterval->addItem(tr("No Automatic Refresh"), 0);
    m_infoInterval->addItem(tr("Every 2 s"), 2000);
    m_infoInterval->addItem(tr("Every 5 s"), 5000);
    m_infoInterval->setCurrentIndex(1); // OA§2.3: default 2 s
    connect(m_infoInterval, &QComboBox::currentIndexChanged, this, [this] {
        const int ms = m_infoInterval->currentData().toInt();
        if (ms > 0 && m_active && m_infoPanel->isVisible())
            m_infoTimer->start(ms);
        else
            m_infoTimer->stop();
        m_infoStatus->setText(ms > 0 ? tr("Automatic refresh every %1 s").arg(ms / 1000) : tr("No Automatic Refresh"));
    });
    top->addWidget(m_infoInterval);
    auto *refresh = new QPushButton(tr("Refresh"), w);
    connect(refresh, &QPushButton::clicked, this, [this] {
        pollInfo();
        pollClients();
    });
    top->addWidget(refresh);
    v->addLayout(top);
    m_infoTabs = new QTabWidget(w);
    m_infoText = new QPlainTextEdit(w);
    m_infoText->setReadOnly(true);
    m_infoTabs->addTab(m_infoText, tr("Basic"));
    m_clients = new QTableWidget(0, 6, w);
    m_clients->setHorizontalHeaderLabels({tr("Client"), tr("Channel"), tr("IP-Address / Port"), tr("Connected since"), tr("Commands"), tr("Owner")});
    m_clients->horizontalHeader()->setStretchLastSection(true);
    m_clients->verticalHeader()->hide();
    m_clients->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_infoTabs->addTab(m_clients, tr("Clients"));
    v->addWidget(m_infoTabs);
    m_counters = new QLabel(w);
    v->addWidget(m_counters);
    m_infoStatus = new QLabel(tr("Automatic refresh every 2 s"), w);
    m_infoStatus->setStyleSheet(QStringLiteral("color: #9a9ea3;"));
    v->addWidget(m_infoStatus);
    return w;
}

QWidget *OnAirPage::buildOutputs()
{
    // OA§2.3 Outputs page: one row per output (kind, target, state); enable / edit / add / remove.
    auto *w = new QWidget(this);
    auto *v = new QVBoxLayout(w);
    v->setContentsMargins(0, 0, 0, 0);
    v->addWidget(new QLabel(tr("<b>Video Output</b>"), w));
    m_outputs = new QTableWidget(0, 5, w);
    m_outputs->setHorizontalHeaderLabels({tr("Output"), tr("Kind"), tr("Enabled"), tr("State"), tr("Target")});
    m_outputs->horizontalHeader()->setStretchLastSection(true);
    m_outputs->verticalHeader()->hide();
    m_outputs->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_outputs->setSelectionMode(QAbstractItemView::SingleSelection);
    m_outputs->setEditTriggers(QAbstractItemView::NoEditTriggers);
    connect(m_outputs, &QTableWidget::itemSelectionChanged, this, [this] {
        const int row = m_outputs->currentRow();
        if (row < 0 || !m_outputs->item(row, 0))
            return;
        const QString id = m_outputs->item(row, 0)->text();
        m_engine->send(QStringLiteral("MAIN*OBC_OUTPUTS*%1 GET").arg(id), this, [this](const EngineReply &r) {
            m_outputDetail->setPlainText(r.ok() ? r.payload : r.errorReason);
        });
    });
    v->addWidget(m_outputs);
    auto *row = new QHBoxLayout;
    const QList<QPair<QString, void (OnAirPage::*)()>> buttons{
        {tr("Enable / Disable"), &OnAirPage::toggleOutput}, {tr("Edit…"), &OnAirPage::editOutput},
        {tr("Add…"), &OnAirPage::addOutput}, {tr("Remove"), &OnAirPage::removeOutput}};
    for (const auto &[text, fn] : buttons) {
        auto *b = new QPushButton(text, w);
        connect(b, &QPushButton::clicked, this, fn);
        row->addWidget(b);
    }
    row->addStretch(1);
    v->addLayout(row);
    m_outputDetail = new QPlainTextEdit(w);
    m_outputDetail->setReadOnly(true);
    m_outputDetail->setMaximumHeight(160);
    v->addWidget(m_outputDetail);
    // OO§4.4 (NDI rows): the trademark line is shown with the NDI output (O3); none exists yet.
    return w;
}

QWidget *OnAirPage::buildPerformance()
{
    auto *w = new QWidget(this);
    auto *v = new QVBoxLayout(w);
    v->setContentsMargins(0, 0, 0, 0);
    v->addWidget(new QLabel(tr("<b>Performance Monitor</b>"), w));
    m_perfHeader = new QLabel(w);
    v->addWidget(m_perfHeader);
    m_perfTable = new QTableWidget(0, 2, w);
    m_perfTable->setHorizontalHeaderLabels({tr("Overview"), tr("Value")});
    m_perfTable->horizontalHeader()->setStretchLastSection(true);
    m_perfTable->verticalHeader()->hide();
    m_perfTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    v->addWidget(m_perfTable);
    m_timeline = new OnAirTimeline(w);
    v->addWidget(m_timeline);
    return w;
}

void OnAirPage::activate()
{
    if (m_active)
        return;
    m_active = true;
    m_seen = Seen();
    m_lastDropped = -1;
    m_version = m_engine->capabilities().tokenValue(QStringLiteral("version"));
    m_product->setText(QStringLiteral("OBC Renderer %1").arg(m_version));
    m_engine->send(QStringLiteral("CONFIGURATION*VIDEO*OUTPUT GET"), this, [this](const EngineReply &r) {
        if (r.ok()) {
            m_format->setText(r.trimmed());
            if (m_monitorFrame)
                m_monitorFrame->setNativePixels(formatPixels(m_format->text()));
            m_seen.format = true;
        }
    });
    applyPreview();
    pollStatistics();
    pollOutputs();
    pollDirectors();
    m_statsTimer->start();
    m_outputsTimer->start();
    updatePanelsVisibility();
    setFocus();
}

void OnAirPage::deactivate()
{
    if (!m_active)
        return;
    m_active = false;
    m_statsTimer->stop();
    m_infoTimer->stop();
    m_outputsTimer->stop();
    m_directorTimer->stop();
    closeMonitor();
}

void OnAirPage::closeMonitor()
{
    if (m_monitor) {
        if (m_monitorFrame) {
            m_monitorFrame->setContent(nullptr);
            m_monitorFrame->hide();
        }
        m_monitor = nullptr;
        m_engine->destroyProgramMonitor();
    }
    m_monitorNote->show();
}

// The program monitor as the toolbar asks for it: none (no surface: the renderer captures
// nothing for it), the fill, the key, or both (SV§6.2 SURFACE_MODE).
void OnAirPage::applyPreview()
{
    const QString what = m_preview->currentData().toString();
    m_fillMode->setEnabled(what == QLatin1String("fill") || what == QLatin1String("both"));
    if (!m_active)
        return;
    if (what == QLatin1String("none")) {
        closeMonitor();
        m_monitorNote->setText(tr("Preview is off"));
        return;
    }
    // SV§6.2: the program monitor on EDITOR*1.
    if (!m_monitorFrame) {
        m_monitorFrame = new MonitorFrame(m_monitorHolder);
        m_monitorLayout->addWidget(m_monitorFrame, 1);
        m_monitorFrame->layoutChanged = [this] { sendPreviewMode(); };
    }
    m_monitorFrame->setNativePixels(formatPixels(m_format->text()));
    if (!m_monitor) {
        m_monitor = m_engine->createProgramMonitor(m_monitorFrame);
        if (!m_monitor) {
            m_monitorNote->setText(tr("Program monitor: no view channel"));
            m_monitorNote->show();
            return;
        }
        m_monitorFrame->setContent(m_monitor);
        m_monitorFrame->show();
        m_monitorNote->hide();
        m_monitor->show();
    }
    m_monitorFrame->setTwoPictures(what == QLatin1String("both"));
    sendPreviewMode();
}

void OnAirPage::sendPreviewMode()
{
    if (!m_monitor || !m_monitorFrame)
        return;
    const QString what = m_preview->currentData().toString();
    int signal = viewchannel::MonitorFill;
    if (what == QLatin1String("key"))
        signal = viewchannel::MonitorKey;
    else if (what == QLatin1String("both"))
        signal = m_monitorFrame->stacked() ? viewchannel::MonitorFillKeyStacked : viewchannel::MonitorFillKeyBeside;
    m_monitor->setMonitorMode(signal, m_fillMode->currentData().toBool());
}

QVariantMap OnAirPage::layoutState() const
{
    // With no panel shown the side has no width: the one it had last is kept.
    QList<int> now = m_split->sizes();
    if (now.size() != 2 || now[0] <= 0 || now[1] <= 0)
        now = m_splitSizes;
    QVariantList sizes;
    for (int v : now)
        sizes << v;
    return {{QStringLiteral("directors"), m_directorsButton->isChecked()},
            {QStringLiteral("info"), m_infoButton->isChecked()},
            {QStringLiteral("outputs"), m_outputsButton->isChecked()},
            {QStringLiteral("performance"), m_performanceButton->isChecked()},
            {QStringLiteral("splitter"), sizes},
            {QStringLiteral("preview"), m_preview->currentData()},
            {QStringLiteral("unshaped"), m_fillMode->currentData()}};
}

void OnAirPage::applyLayoutState(const QVariantMap &state)
{
    m_applyingLayout = true;
    m_directorsButton->setChecked(state.value(QStringLiteral("directors")).toBool());
    m_infoButton->setChecked(state.value(QStringLiteral("info")).toBool());
    m_outputsButton->setChecked(state.value(QStringLiteral("outputs")).toBool());
    m_performanceButton->setChecked(state.value(QStringLiteral("performance")).toBool());
    QList<int> sizes;
    for (const QVariant &v : state.value(QStringLiteral("splitter")).toList())
        sizes << v.toInt();
    m_splitSizes = sizes.size() == 2 && sizes[0] > 0 && sizes[1] > 0 ? sizes : QList<int>{420, 1100};
    m_split->setSizes(m_splitSizes);
    m_preview->setCurrentIndex(std::max(0, m_preview->findData(state.value(QStringLiteral("preview"), QStringLiteral("fill")))));
    m_fillMode->setCurrentIndex(state.value(QStringLiteral("unshaped")).toBool() ? 1 : 0);
    m_applyingLayout = false;
    applyPreview();
}

QVariantMap OnAirPage::storedLayout()
{
    QSettings st;
    QVariantMap m = st.value(QStringLiteral("onair/layout")).toMap();
    // The monitor's picture as releases before the layout kept it.
    if (!m.contains(QStringLiteral("preview")) && st.contains(QStringLiteral("onair/preview")))
        m.insert(QStringLiteral("preview"), st.value(QStringLiteral("onair/preview")));
    if (!m.contains(QStringLiteral("unshaped")) && st.contains(QStringLiteral("onair/previewUnshaped")))
        m.insert(QStringLiteral("unshaped"), st.value(QStringLiteral("onair/previewUnshaped")));
    return m;
}

void OnAirPage::storeLayout(const QVariantMap &state)
{
    QSettings().setValue(QStringLiteral("onair/layout"), state);
}

void OnAirPage::layoutChanged()
{
    if (!m_applyingLayout)
        storeLayout(layoutState());
}

void OnAirPage::setPreview(const QString &what, bool unshaped)
{
    m_fillMode->setCurrentIndex(unshaped ? 1 : 0);
    m_preview->setCurrentIndex(std::max(0, m_preview->findData(what)));
}

OnAirPage::Seen OnAirPage::seen() const
{
    Seen s = m_seen;
    s.monitorFrames = m_monitor ? m_monitor->presentedFrames() : 0;
    return s;
}

QString OnAirPage::headerText() const
{
    return QStringLiteral("%1 | %2 | %3 | %4").arg(m_format->text(), m_clock->text(), m_product->text(), m_badge->text());
}

void OnAirPage::showPanel(const QString &name, bool on)
{
    QToolButton *b = name == QLatin1String("directors") ? m_directorsButton
                   : name == QLatin1String("info")      ? m_infoButton
                   : name == QLatin1String("outputs")   ? m_outputsButton
                                                        : m_performanceButton;
    b->setChecked(on);
}

void OnAirPage::updatePanelsVisibility()
{
    layoutChanged();
    m_directorsPanel->setVisible(m_directorsButton->isChecked());
    m_infoPanel->setVisible(m_infoButton->isChecked());
    m_outputsPanel->setVisible(m_outputsButton->isChecked());
    m_performancePanel->setVisible(m_performanceButton->isChecked());
    m_side->setVisible(m_directorsButton->isChecked() || m_infoButton->isChecked() || m_outputsButton->isChecked() || m_performanceButton->isChecked());
    if (!m_active)
        return;
    // Polling only for what is shown (OA§1.3: "Polling it costs performance").
    if (m_infoButton->isChecked()) {
        const int ms = m_infoInterval->currentData().toInt();
        if (!m_infoTimer->isActive()) {
            pollInfo(); // one read when it opens, as the original
            pollClients();
            if (ms > 0)
                m_infoTimer->start(ms);
        }
    } else {
        m_infoTimer->stop();
    }
    if (m_directorsButton->isChecked()) {
        pollDirectors();
        m_directorTimer->start();
    } else {
        m_directorTimer->stop();
    }
}

void OnAirPage::keyPressEvent(QKeyEvent *e)
{
    if (e->key() == Qt::Key_C && e->modifiers() == Qt::AltModifier) {
        emit showCommandsRequested();
        return;
    }
    QWidget::keyPressEvent(e);
}

// --- polling -----------------------------------------------------------------------------------

void OnAirPage::pollStatistics()
{
    m_engine->send(QStringLiteral("MAIN*ONAIR*STATISTICS GET"), this, [this](const EngineReply &r) { onStatistics(r); });
}

void OnAirPage::onStatistics(const EngineReply &r)
{
    if (!r.ok())
        return;
    m_seen.statistics = true;
    m_stats = keyValues(r.payload);
    const QString fps = m_stats.value(QStringLiteral("fps"));
    m_clock->setText(QStringLiteral("%1 · %2 fps").arg(m_stats.value(QStringLiteral("clock")), fps));
    if (m_format->text() == QLatin1String("—") && m_stats.contains(QStringLiteral("format"))) {
        m_format->setText(m_stats.value(QStringLiteral("format")));
        if (m_monitorFrame)
            m_monitorFrame->setNativePixels(formatPixels(m_format->text()));
    }
    // OA§2.3 Performance: CUR, MAX (1000 / render-thread CPU), interval p99 / max, dropped, late, GPU.
    const double cpu = m_stats.value(QStringLiteral("render_cpu_p99_ms")).toDouble();
    const QString max = cpu > 0 ? QString::number(1000.0 / cpu, 'f', 1) : QStringLiteral("—");
    m_perfHeader->setText(tr("Current: %1 fps   Maximum: %2 fps").arg(fps, max));
    const QList<QPair<QString, QString>> rows{
        {tr("Frame interval p50"), m_stats.value(QStringLiteral("interval_p50_ms")) + QStringLiteral(" ms")},
        {tr("Frame interval p99"), m_stats.value(QStringLiteral("interval_p99_ms")) + QStringLiteral(" ms")},
        {tr("Frame interval max"), m_stats.value(QStringLiteral("interval_max_ms")) + QStringLiteral(" ms")},
        {tr("Dropped program frames"), m_stats.value(QStringLiteral("dropped_total"))},
        {tr("Late frames (10 s)"), m_stats.value(QStringLiteral("late"))},
        {tr("Render thread CPU p99"), m_stats.value(QStringLiteral("render_cpu_p99_ms")) + QStringLiteral(" ms")},
        {tr("GPU p99"), m_stats.value(QStringLiteral("gpu_p99_ms")) + QStringLiteral(" ms")},
        {tr("Control clients"), m_stats.value(QStringLiteral("clients"))},
    };
    m_perfTable->setRowCount(int(rows.size()));
    for (int i = 0; i < rows.size(); ++i) {
        m_perfTable->setItem(i, 0, new QTableWidgetItem(rows[i].first));
        m_perfTable->setItem(i, 1, new QTableWidgetItem(rows[i].second));
    }
    const qint64 dropped = m_stats.value(QStringLiteral("dropped_total")).toLongLong();
    const bool bad = (m_lastDropped >= 0 && dropped > m_lastDropped) || m_stats.value(QStringLiteral("late")).toInt() > 0;
    m_lastDropped = dropped;
    m_timeline->push(bad);
}

void OnAirPage::pollInfo()
{
    m_engine->send(QStringLiteral("MAIN*ONAIR GET_INFO"), this, [this](const EngineReply &r) {
        if (!r.ok())
            return;
        m_seen.info = true;
        m_infoText->setPlainText(r.payload);
    });
}

void OnAirPage::pollClients()
{
    // SL§7.3: the 6100 clients (GET_PEER_INFO) and every channel (MAIN*OBC_CLIENTS GET).
    m_engine->send(QStringLiteral("MAIN*ONAIR GET_PEER_INFO"), this, [](const EngineReply &) {});
    m_engine->send(QStringLiteral("MAIN*OBC_CLIENTS GET"), this, [this](const EngineReply &r) {
        if (!r.ok())
            return;
        m_seen.clients = true;
        const QStringList lines = r.payload.split(u'\n', Qt::SkipEmptyParts);
        m_clients->setRowCount(int(lines.size()));
        QHash<QString, int> kinds;
        for (int i = 0; i < lines.size(); ++i) {
            const QStringList f = lines[i].split(u' ', Qt::SkipEmptyParts);
            for (int c = 0; c < 6; ++c)
                m_clients->setItem(i, c, new QTableWidgetItem(c == 5 ? (f.value(5) == QLatin1String("1") ? tr("yes") : QString()) : f.value(c)));
            ++kinds[f.value(1)];
        }
        // O5: the MUX / preview connections by kind; UDP command sources from the statistics (O5§2.2).
        m_counters->setText(tr("External: %1   Isolated: %2   Shared: %3   SharedFixed: %4   Preview: %5   UDP: %6")
                                .arg(kinds.value(QStringLiteral("6100")))
                                .arg(kinds.value(QStringLiteral("Isolated")))
                                .arg(kinds.value(QStringLiteral("Shared")))
                                .arg(kinds.value(QStringLiteral("SharedFixed")))
                                .arg(kinds.value(QStringLiteral("Preview")))
                                .arg(m_stats.value(QStringLiteral("udp_sources"), QStringLiteral("0"))));
    });
}

void OnAirPage::pollOutputs()
{
    m_engine->send(QStringLiteral("MAIN*OBC_OUTPUTS LIST"), this, [this](const EngineReply &r) {
        if (r.ok())
            outputsChanged(r.payload);
    });
}

void OnAirPage::outputsChanged(const QString &payload)
{
    m_seen.outputs = true;
    const QList<OutputRow> rows = parseOutputs(payload);
    const QString selected = m_outputs->currentRow() >= 0 && m_outputs->item(m_outputs->currentRow(), 0) ? m_outputs->item(m_outputs->currentRow(), 0)->text() : QString();
    m_outputs->blockSignals(true);
    m_outputs->setRowCount(int(rows.size()));
    m_windowOutputs.clear();
    for (int i = 0; i < rows.size(); ++i) {
        const OutputRow &o = rows[i];
        const QStringList cells{o.id, o.type, o.enabled ? tr("yes") : tr("no"), o.state, o.target};
        for (int c = 0; c < cells.size(); ++c)
            m_outputs->setItem(i, c, new QTableWidgetItem(cells[c]));
        if (o.type == QLatin1String("window"))
            m_windowOutputs << o.id;
        if (o.id == selected)
            m_outputs->selectRow(i);
    }
    m_outputs->blockSignals(false);
}

void OnAirPage::pollDirectors()
{
    for (int layer = 0; layer < 3; ++layer) {
        m_engine->send(QStringLiteral("RENDERER*%1 GET_OBJECT").arg(QLatin1String(kLayerWords[layer])), this, [this, layer](const EngineReply &r) {
            const QString scene = r.ok() ? r.trimmed() : QString();
            m_layerScenes[layer]->setText(scene.isEmpty() ? tr("Empty") : scene);
            if (scene.isEmpty()) {
                m_layerLists[layer]->clear();
                return;
            }
            m_engine->send(QStringLiteral("RENDERER*%1*STAGE GET DIRECTOR_TREE").arg(QLatin1String(kLayerWords[layer])), this, [this, layer](const EngineReply &t) {
                if (!t.ok())
                    return;
                m_seen.directors = true;
                const auto dirs = parseDirectorTree(t.payload);
                QListWidget *l = m_layerLists[layer];
                QStringList selected;
                for (QListWidgetItem *it : l->selectedItems())
                    selected << it->data(Qt::UserRole).toString();
                const bool fresh = l->count() == 0;
                l->clear();
                for (const auto &[handle, name] : dirs) {
                    auto *it = new QListWidgetItem(name, l);
                    it->setData(Qt::UserRole, handle);
                    it->setData(Qt::UserRole + 1, name);
                    // Default selection: every top-level director of the main layer (OA§2.3).
                    it->setSelected(selected.contains(handle) || (fresh && layer == 1));
                }
            });
        });
    }
}

void OnAirPage::pollDirectorStatus()
{
    for (QListWidget *l : m_layerLists)
        for (int i = 0; i < l->count(); ++i) {
            QPointer<QListWidget> list = l;
            const QString handle = l->item(i)->data(Qt::UserRole).toString();
            m_engine->send(QStringLiteral("%1 GET_STATUS").arg(handle), this, [list, handle](const EngineReply &r) {
                if (!list || !r.ok())
                    return;
                for (int k = 0; k < list->count(); ++k)
                    if (list->item(k)->data(Qt::UserRole).toString() == handle)
                        list->item(k)->setText(QStringLiteral("%1   %2").arg(list->item(k)->data(Qt::UserRole + 1).toString(), r.trimmed()));
            });
        }
}

QStringList OnAirPage::selectedDirectors() const
{
    QStringList out;
    for (QListWidget *l : m_layerLists)
        for (QListWidgetItem *it : l->selectedItems())
            out << it->data(Qt::UserRole).toString();
    return out;
}

void OnAirPage::animation(const QString &what)
{
    // OA§2.3: the animation buttons act on the selected directors (default: the main layer's
    // top-level directors); without a director list, on the main layer's stage.
    const QString verb = what == QLatin1String("back") ? QStringLiteral("SHOW 0")
                       : what == QLatin1String("play") ? QStringLiteral("START")
                       : what == QLatin1String("stop") ? QStringLiteral("STOP")
                                                       : QStringLiteral("CONTINUE");
    const QStringList dirs = selectedDirectors();
    if (dirs.isEmpty()) {
        if (what == QLatin1String("back")) {
            for (int i = 0; i < m_layerLists[1]->count(); ++i)
                m_engine->post(m_layerLists[1]->item(i)->data(Qt::UserRole).toString() + QStringLiteral(" SHOW 0"));
            return;
        }
        m_engine->post(QStringLiteral("RENDERER*MAIN_LAYER*STAGE %1").arg(verb));
        return;
    }
    for (const QString &d : dirs)
        m_engine->post(d + u' ' + verb);
}

// --- outputs -----------------------------------------------------------------------------------

void OnAirPage::sendToWindows(const QString &assignment)
{
    for (const QString &id : std::as_const(m_windowOutputs))
        m_engine->send(QStringLiteral("MAIN*OBC_OUTPUTS*%1 SET %2").arg(id, assignment), this, [this](const EngineReply &r) {
            if (!r.ok())
                m_outputDetail->setPlainText(r.errorReason);
            pollOutputs();
        });
}

void OnAirPage::setOverlay(bool on)
{
    sendToWindows(QStringLiteral("overlay=%1").arg(on ? QStringLiteral("performance") : QStringLiteral("none")));
}

void OnAirPage::toggleOutput()
{
    const int row = m_outputs->currentRow();
    if (row < 0 || !m_outputs->item(row, 0))
        return;
    const bool enabled = m_outputs->item(row, 2)->text() == tr("yes");
    m_engine->send(QStringLiteral("MAIN*OBC_OUTPUTS*%1 SET enabled=%2").arg(m_outputs->item(row, 0)->text(), enabled ? QStringLiteral("false") : QStringLiteral("true")),
                   this, [this](const EngineReply &r) {
                       if (!r.ok())
                           m_outputDetail->setPlainText(r.errorReason);
                       pollOutputs();
                   });
}

void OnAirPage::editOutput()
{
    const int row = m_outputs->currentRow();
    if (row < 0 || !m_outputs->item(row, 0))
        return;
    const QString id = m_outputs->item(row, 0)->text();
    bool ok = false;
    const QString text = QInputDialog::getText(this, tr("Edit output %1").arg(id), tr("key=value … (e.g. monitor=DP-2 fullscreen=true)"), QLineEdit::Normal, QString(), &ok);
    if (!ok || text.trimmed().isEmpty())
        return;
    m_engine->send(QStringLiteral("MAIN*OBC_OUTPUTS*%1 SET %2").arg(id, text.trimmed()), this, [this](const EngineReply &r) {
        if (!r.ok())
            QMessageBox::warning(this, tr("Video Output"), r.errorReason);
        pollOutputs();
    });
}

void OnAirPage::addOutput()
{
    bool ok = false;
    const QString id = QInputDialog::getText(this, tr("Add output"), tr("Output id (letters, digits, - and _):"), QLineEdit::Normal, QStringLiteral("window2"), &ok);
    if (!ok || id.trimmed().isEmpty())
        return;
    const QString type = QInputDialog::getItem(this, tr("Add output"), tr("Kind:"), {QStringLiteral("window"), QStringLiteral("ndi"), QStringLiteral("srt"), QStringLiteral("rtmp")}, 0, false, &ok);
    if (!ok)
        return;
    m_engine->send(QStringLiteral("MAIN*OBC_OUTPUTS ADD %1 %2").arg(id.trimmed(), type), this, [this](const EngineReply &r) {
        if (!r.ok())
            QMessageBox::warning(this, tr("Video Output"), r.errorReason);
        pollOutputs();
    });
}

void OnAirPage::removeOutput()
{
    const int row = m_outputs->currentRow();
    if (row < 0 || !m_outputs->item(row, 0))
        return;
    const QString id = m_outputs->item(row, 0)->text();
    if (QMessageBox::question(this, tr("Video Output"), tr("Remove output %1 from the renderer's configuration?").arg(id), QMessageBox::Yes | QMessageBox::Cancel,
                              QMessageBox::Cancel)
        != QMessageBox::Yes)
        return;
    m_engine->send(QStringLiteral("MAIN*OBC_OUTPUTS REMOVE %1").arg(id), this, [this](const EngineReply &r) {
        if (!r.ok())
            QMessageBox::warning(this, tr("Video Output"), r.errorReason);
        pollOutputs();
    });
}

} // namespace obc

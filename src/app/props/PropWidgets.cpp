#include "PropWidgets.h"

#include "DragMime.h"
#include "Theme.h"
#include "docks/TreeIcons.h"
#include "assets/ServerTreeModel.h"
#include "gh/GhRecords.h"
#include "model/PropertyValues.h"
#include "model/SceneTree.h"

#include <QApplication>
#include <QCheckBox>
#include <QColorDialog>
#include <QContextMenuEvent>
#include <QCursor>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMenu>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPointer>
#include <QRegularExpression>
#include <QSettings>
#include <QStyle>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <cmath>
#include <utility>

namespace obc::ui {

namespace {

void repolish(QWidget *w)
{
    w->style()->unpolish(w);
    w->style()->polish(w);
    w->update();
}

QColor toQColor(const QList<double> &c)
{
    QColor q;
    q.setRgbF(float(std::clamp(c.value(0), 0.0, 1.0)), float(std::clamp(c.value(1), 0.0, 1.0)),
              float(std::clamp(c.value(2), 0.0, 1.0)), float(std::clamp(c.value(3, 1.0), 0.0, 1.0)));
    return q;
}

QList<double> fromQColor(const QColor &q)
{
    return {q.redF(), q.greenF(), q.blueF(), q.alphaF()};
}

} // namespace

// ---------------------------------------------------------------------------
// NumberField

NumberField::NumberField(QWidget *parent)
    : QWidget(parent)
{
    setObjectName(QStringLiteral("numberField"));
    auto *lay = new QHBoxLayout(this);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(0);
    m_edit = new QLineEdit(this);
    m_edit->setObjectName(QStringLiteral("numberEdit"));
    m_edit->setReadOnly(true);
    m_edit->setMinimumWidth(36);
    m_edit->setCursor(Qt::SizeHorCursor);
    m_edit->installEventFilter(this);
    connect(m_edit, &QLineEdit::textEdited, this, [this] { emitTyped(); });
    lay->addWidget(m_edit, 1);
    auto *arrows = new QWidget(this);
    arrows->setObjectName(QStringLiteral("numberArrows"));
    arrows->setAttribute(Qt::WA_StyledBackground, true);
    auto *al = new QVBoxLayout(arrows);
    al->setContentsMargins(0, 1, 1, 1);
    al->setSpacing(0);
    m_up = new QToolButton(arrows);
    m_down = new QToolButton(arrows);
    for (QToolButton *b : {m_up, m_down}) {
        b->setObjectName(QStringLiteral("numberArrow"));
        b->setFixedSize(12, 9);
        b->setFocusPolicy(Qt::NoFocus);
        b->setAutoRaise(true);
        al->addWidget(b);
    }
    m_up->setArrowType(Qt::UpArrow);
    m_down->setArrowType(Qt::DownArrow);
    connect(m_up, &QToolButton::clicked, this, [this] { step(+1, QApplication::keyboardModifiers()); });
    connect(m_down, &QToolButton::clicked, this, [this] { step(-1, QApplication::keyboardModifiers()); });
    lay->addWidget(arrows);
    setFixedHeight(22);
    showValue();
}

void NumberField::setFloat(bool isFloat)
{
    m_float = isFloat;
    showValue();
}

void NumberField::setRange(double min, double max)
{
    m_min = min;
    m_max = max;
}

void NumberField::setSuffix(const QString &s)
{
    m_suffix = s;
    showValue();
}

void NumberField::setValue(double v)
{
    if (isEditing())
        return;
    m_mixed = false;
    m_value = v;
    showValue();
}

void NumberField::setMixed()
{
    if (isEditing())
        return;
    m_mixed = true;
    showValue();
}

bool NumberField::isEditing() const
{
    return m_textMode || m_dragging;
}

double NumberField::stepFor(Qt::KeyboardModifiers mods, bool isFloat)
{
    double s = 1.0;
    const bool ctrl = mods & Qt::ControlModifier;
    const bool shift = mods & Qt::ShiftModifier;
    const bool alt = mods & Qt::AltModifier;
    if (ctrl && shift)
        s = 0.01;
    else if (ctrl)
        s = 0.1;
    else if (alt && shift)
        s = 100;
    else if (alt)
        s = 10;
    if (!isFloat)
        s = std::max(1.0, std::round(s));
    return s;
}

double NumberField::clampRound(double v) const
{
    v = std::clamp(v, m_min, m_max);
    if (!m_float)
        v = std::round(v);
    return v;
}

void NumberField::showValue()
{
    if (m_textMode)
        return;
    const bool wasMixed = m_edit->property("mixed").toBool();
    m_edit->setText(m_mixed ? QStringLiteral("-") : pv::displayNumber(m_value, m_float) + m_suffix);
    m_edit->setCursorPosition(0);
    if (wasMixed != m_mixed) {
        m_edit->setProperty("mixed", m_mixed);
        repolish(m_edit);
    }
}

void NumberField::emitTyped()
{
    if (!m_textMode || !m_liveTyping || m_mixed) // a mixed value has nothing to go back to on Esc
        return;
    if (const auto v = pv::evalExpression(m_edit->text())) {
        m_typedLive = true;
        emit typed(clampRound(*v));
    }
}

void NumberField::enterTextMode(const QString &initial)
{
    m_textMode = true;
    m_edit->setReadOnly(false);
    m_edit->setCursor(Qt::IBeamCursor);
    if (initial.isEmpty()) {
        m_edit->setText(m_mixed ? QString() : pv::displayNumber(m_value, m_float));
        m_edit->selectAll();
    } else {
        m_edit->setText(initial);
        m_edit->setCursorPosition(int(initial.size()));
        emitTyped(); // setText() is not an edit, and this was the first keystroke
    }
    m_edit->setFocus(Qt::OtherFocusReason);
}

void NumberField::leaveTextMode(bool commit)
{
    if (!m_textMode)
        return;
    const QString text = m_edit->text();
    const bool typedLive = std::exchange(m_typedLive, false);
    m_textMode = false;
    m_edit->setReadOnly(true);
    m_edit->setCursor(Qt::SizeHorCursor);
    if (commit) {
        const auto v = pv::evalExpression(text);
        if (v) {
            m_value = clampRound(*v);
            m_mixed = false;
            showValue();
            emit committed(m_value);
            return;
        }
    }
    showValue();
    if (typedLive)
        emit typingCancelled(m_value);
}

void NumberField::typeAndCommit(const QString &text)
{
    enterTextMode(text);
    leaveTextMode(true);
}

void NumberField::step(int dir, Qt::KeyboardModifiers mods)
{
    if (!isEnabled())
        return;
    leaveTextMode(false);
    const double base = m_mixed ? 0.0 : m_value;
    m_value = clampRound(base + dir * stepFor(mods, m_float));
    m_mixed = false;
    showValue();
    emit committed(m_value);
}

bool NumberField::eventFilter(QObject *o, QEvent *e)
{
    if (o != m_edit)
        return QWidget::eventFilter(o, e);
    switch (e->type()) {
    case QEvent::MouseButtonPress: {
        if (m_textMode)
            return false;
        auto *me = static_cast<QMouseEvent *>(e);
        if (me->button() != Qt::LeftButton)
            return false;
        m_pressed = true;
        m_dragging = false;
        m_pressGlobal = me->globalPosition().toPoint();
        m_lastGlobal = m_pressGlobal;
        m_dragStart = m_mixed ? 0.0 : m_value;
        m_dragAccum = 0;
        m_edit->setFocus(Qt::MouseFocusReason);
        return true;
    }
    case QEvent::MouseMove: {
        if (!m_pressed || m_textMode)
            return false;
        auto *me = static_cast<QMouseEvent *>(e);
        const QPoint gp = me->globalPosition().toPoint();
        if (!m_dragging) {
            if ((gp - m_pressGlobal).manhattanLength() < 3)
                return true;
            m_dragging = true;
            m_value = m_dragStart;
            QApplication::setOverrideCursor(Qt::BlankCursor);
            emit dragStarted();
        }
        // Horizontal movement, up also counts as "more".
        m_dragAccum += double((gp.x() - m_lastGlobal.x()) - (gp.y() - m_lastGlobal.y()));
        m_lastGlobal = gp;
        double v = m_value;
        while (std::abs(m_dragAccum) >= 4.0) {
            const int dir = m_dragAccum > 0 ? 1 : -1;
            v += dir * stepFor(me->modifiers(), m_float);
            m_dragAccum -= dir * 4.0;
        }
        v = clampRound(v);
        if (v != m_value) {
            m_value = v;
            m_mixed = false;
            showValue();
            emit dragged(v);
        }
        // Keep the (hidden) pointer where the drag started so it never hits
        // the screen edge; this only follows the user's own drag in our widget.
        if ((gp - m_pressGlobal).manhattanLength() > 40) {
            QCursor::setPos(m_pressGlobal);
            m_lastGlobal = m_pressGlobal;
        }
        return true;
    }
    case QEvent::MouseButtonRelease: {
        if (!m_pressed)
            return false;
        m_pressed = false;
        if (m_dragging) {
            m_dragging = false;
            QApplication::restoreOverrideCursor();
            QCursor::setPos(m_pressGlobal);
            emit dragFinished();
        }
        return true;
    }
    case QEvent::MouseButtonDblClick:
        if (!m_textMode)
            enterTextMode();
        return true;
    case QEvent::KeyPress: {
        auto *ke = static_cast<QKeyEvent *>(e);
        if (m_textMode) {
            if (ke->key() == Qt::Key_Return || ke->key() == Qt::Key_Enter) {
                leaveTextMode(true);
                return true;
            }
            if (ke->key() == Qt::Key_Escape) {
                leaveTextMode(false);
                return true;
            }
            return false;
        }
        if (ke->key() == Qt::Key_Return || ke->key() == Qt::Key_Enter) {
            enterTextMode();
            return true;
        }
        if (ke->key() == Qt::Key_Up || ke->key() == Qt::Key_Down) {
            step(ke->key() == Qt::Key_Up ? 1 : -1, ke->modifiers());
            return true;
        }
        const QString t = ke->text();
        if (!t.isEmpty() && (t[0].isDigit() || QStringLiteral("-+.,(").contains(t[0]))
            && !(ke->modifiers() & (Qt::ControlModifier | Qt::AltModifier))) {
            enterTextMode(t);
            return true;
        }
        return false; // Tab, shortcuts …
    }
    case QEvent::FocusOut:
        if (m_textMode)
            leaveTextMode(true);
        return false;
    case QEvent::Wheel: {
        if (!m_edit->hasFocus() || m_textMode)
            return false; // scroll the panel; never change values by accident
        auto *we = static_cast<QWheelEvent *>(e);
        const int dy = we->angleDelta().y();
        if (dy != 0)
            step(dy > 0 ? 1 : -1, we->modifiers());
        return true;
    }
    default:
        return false;
    }
}

// ---------------------------------------------------------------------------
// FieldLabel

FieldLabel::FieldLabel(const QString &text, QWidget *parent)
    : QLabel(text, parent)
    , m_full(text)
{
    setObjectName(QStringLiteral("fieldLabel"));
    setProperty("nonDefault", false);
    setMinimumWidth(0);
}

void FieldLabel::setFullText(const QString &t)
{
    m_full = t;
    updateElision();
}

void FieldLabel::resizeEvent(QResizeEvent *e)
{
    QLabel::resizeEvent(e);
    updateElision();
}

void FieldLabel::updateElision()
{
    const int avail = contentsRect().width();
    const QString shown = avail > 0 ? fontMetrics().elidedText(m_full, Qt::ElideRight, avail) : m_full;
    if (shown != text())
        setText(shown);
    if (!m_nonDefault)
        setToolTip(shown != m_full ? m_full : QString());
}

void FieldLabel::setNonDefault(bool on)
{
    if (on == m_nonDefault)
        return;
    m_nonDefault = on;
    setProperty("nonDefault", on);
    setCursor(on ? Qt::PointingHandCursor : Qt::ArrowCursor);
    setToolTip(on ? m_full + tr(": click to reset to the default value") : QString());
    repolish(this);
}

void FieldLabel::setIndent(int px)
{
    setContentsMargins(px, 0, 0, 0);
    updateElision();
}

void FieldLabel::mousePressEvent(QMouseEvent *e)
{
    if (m_nonDefault && e->button() == Qt::LeftButton && isEnabled()) {
        emit resetRequested();
        return;
    }
    QLabel::mousePressEvent(e);
}

// ---------------------------------------------------------------------------
// ColorWell

ColorWell::ColorWell(QWidget *parent)
    : QWidget(parent)
{
    setObjectName(QStringLiteral("colorWell"));
    setCursor(Qt::PointingHandCursor);
    setFixedHeight(20);
    setMinimumWidth(60);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

void ColorWell::setColor(const QList<double> &rgba)
{
    if (m_dialogOpen)
        return;
    m_mixed = false;
    m_rgba = rgba;
    while (m_rgba.size() < 4)
        m_rgba.append(1.0);
    update();
}

void ColorWell::setMixed()
{
    if (m_dialogOpen)
        return;
    m_mixed = true;
    update();
}

void ColorWell::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    const QRect r = rect().adjusted(0, 0, -1, -1);
    // checkerboard for alpha
    const int s = 5;
    for (int y = 0; y < height(); y += s)
        for (int x = 0; x < width(); x += s)
            p.fillRect(x, y, s, s, ((x / s + y / s) % 2) ? QColor(0x8a, 0x8a, 0x8a) : QColor(0xc8, 0xc8, 0xc8));
    if (m_mixed) {
        p.fillRect(r, QColor(0x23, 0x47, 0x4b));
        p.setPen(QColor(0xd4, 0xd7, 0xdb));
        p.drawText(r, Qt::AlignCenter, QStringLiteral("-"));
    } else {
        QColor c = toQColor(m_rgba);
        if (!m_alpha)
            c.setAlphaF(1.0f);
        p.fillRect(r, c);
    }
    p.setPen(isEnabled() ? QColor(0x4f, 0x53, 0x58) : QColor(0x36, 0x39, 0x3d));
    p.drawRect(r);
}

void ColorWell::mousePressEvent(QMouseEvent *e)
{
    if (e->button() != Qt::LeftButton || !isEnabled())
        return;
    const QList<double> original = m_rgba;
    QColorDialog dlg(toQColor(original), this);
    dlg.setOption(QColorDialog::DontUseNativeDialog, true);
    dlg.setOption(QColorDialog::ShowAlphaChannel, m_alpha);
    dlg.setWindowTitle(tr("Color"));
    connect(&dlg, &QColorDialog::currentColorChanged, this, [this, original](const QColor &c) {
        QList<double> v = fromQColor(c);
        if (!m_alpha)
            v[3] = original.value(3, 1.0);
        m_rgba = v;
        m_mixed = false;
        update();
        emit previewed(v);
    });
    m_dialogOpen = true;
    const int r = dlg.exec();
    m_dialogOpen = false;
    if (r == QDialog::Accepted) {
        QList<double> v = fromQColor(dlg.selectedColor());
        if (!m_alpha)
            v[3] = original.value(3, 1.0);
        m_rgba = v;
        update();
        emit accepted(v);
    } else {
        m_rgba = original;
        update();
        emit cancelled(original);
    }
}

// ---------------------------------------------------------------------------
// Segmented

Segmented::Segmented(const QStringList &labels, QWidget *parent, bool compact)
    : QWidget(parent)
{
    auto *lay = new QHBoxLayout(this);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(compact ? 1 : 2);
    for (int i = 0; i < labels.size(); ++i) {
        auto *b = new QToolButton(this);
        b->setObjectName(compact ? QStringLiteral("segmentSmall") : QStringLiteral("segment"));
        b->setText(labels[i]);
        b->setCheckable(true);
        b->setFocusPolicy(Qt::TabFocus);
        if (!compact)
            b->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        b->setFixedHeight(compact ? 18 : 22);
        connect(b, &QToolButton::clicked, this, [this, i] {
            setCurrent(i);
            emit activated(i);
        });
        lay->addWidget(b, compact ? 0 : 1);
        m_buttons.append(b);
    }
}

void Segmented::setCurrent(int index)
{
    m_current = index;
    for (int i = 0; i < m_buttons.size(); ++i)
        m_buttons[i]->setChecked(i == index);
}

void Segmented::setItemEnabled(int index, bool on)
{
    if (auto *b = m_buttons.value(index))
        b->setEnabled(on);
}

void Segmented::setItemText(int index, const QString &text)
{
    if (auto *b = m_buttons.value(index))
        b->setText(text);
}

void Segmented::setItemToolTip(int index, const QString &tip)
{
    if (auto *b = m_buttons.value(index))
        b->setToolTip(tip);
}

// ---------------------------------------------------------------------------
// Section

Section::Section(const QString &title, const QString &settingsKey, bool collapsedByDefault, QWidget *parent)
    : QWidget(parent)
    , m_title(title)
    , m_key(settingsKey)
{
    auto *lay = new QVBoxLayout(this);
    lay->setContentsMargins(0, 2, 0, 2);
    lay->setSpacing(0);
    m_header = new QWidget(this);
    m_header->setObjectName(QStringLiteral("sectionBar"));
    m_header->setAttribute(Qt::WA_StyledBackground, true);
    m_header->setFixedHeight(24);
    m_headerLayout = new QHBoxLayout(m_header);
    m_headerLayout->setContentsMargins(2, 0, 6, 0);
    m_headerLayout->setSpacing(4);
    m_chevron = new QToolButton(m_header);
    m_chevron->setObjectName(QStringLiteral("sectionChevron"));
    m_chevron->setAutoRaise(true);
    m_chevron->setIconSize(QSize(10, 10));
    m_chevron->setFixedSize(18, 18);
    m_headerLayout->addWidget(m_chevron);
    auto *t = new QLabel(title, m_header);
    t->setObjectName(QStringLiteral("sectionTitle"));
    m_headerLayout->addWidget(t, 1);
    lay->addWidget(m_header);
    m_body = new QWidget(this);
    m_bodyLayout = new QVBoxLayout(m_body);
    m_bodyLayout->setContentsMargins(4, 4, 0, 4);
    m_bodyLayout->setSpacing(3);
    lay->addWidget(m_body);
    connect(m_chevron, &QToolButton::clicked, this, [this] { setCollapsed(!m_collapsed); });
    bool c = collapsedByDefault;
    if (!m_key.isEmpty())
        c = QSettings().value(QStringLiteral("props/collapsed/") + m_key, collapsedByDefault).toBool();
    m_collapsed = !c; // force an update
    setCollapsed(c);
}

QCheckBox *Section::addSwitch()
{
    if (!m_switch) {
        m_switch = new QCheckBox(m_header);
        m_switch->setObjectName(QStringLiteral("sectionSwitch"));
        m_switch->setToolTip(tr("On / off"));
        m_headerLayout->addWidget(m_switch);
    }
    return m_switch;
}

void Section::setCollapsed(bool c)
{
    if (c == m_collapsed)
        return;
    m_collapsed = c;
    m_body->setVisible(!c);
    m_chevron->setIcon(theme::icon(c ? QStringLiteral("arrow-right") : QStringLiteral("arrow-down")));
    if (!m_key.isEmpty())
        QSettings().setValue(QStringLiteral("props/collapsed/") + m_key, c);
}

// ---------------------------------------------------------------------------
// AssetSlot

AssetSlot::AssetSlot(Accept accept, QWidget *parent)
    : QWidget(parent)
    , m_accept(accept)
{
    setAcceptDrops(true);
    auto *lay = new QVBoxLayout(this);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(1);
    m_box = new QFrame(this);
    m_box->setObjectName(QStringLiteral("assetSlot"));
    m_box->setProperty("filled", false);
    m_box->setFixedSize(64, 64);
    auto *bl = new QVBoxLayout(m_box);
    bl->setContentsMargins(4, 4, 4, 4);
    m_icon = new QLabel(m_box);
    m_icon->setAlignment(Qt::AlignCenter);
    bl->addWidget(m_icon);
    lay->addWidget(m_box, 0, Qt::AlignLeft);
    m_name = new QLabel(this);
    m_name->setObjectName(QStringLiteral("assetName"));
    m_info = new QLabel(this);
    m_info->setObjectName(QStringLiteral("assetInfo"));
    m_name->setMaximumWidth(140);
    m_name->setTextFormat(Qt::PlainText);
    lay->addWidget(m_name);
    lay->addWidget(m_info);
    const QString tip = accept == Accept::Container ? tr("Drop a container from the Scene Tree")
                        : accept == Accept::FontFace    ? tr("Drop a font face from the Asset View")
                        : accept == Accept::ClassicFont ? tr("Drop a classic font from the Asset View")
                        : accept == Accept::Font        ? tr("Drop a font from the Asset View")
                                                   : tr("Drop an image from the Asset View");
    m_box->setToolTip(tip + (accept == Accept::Container ? tr("; double-click to select it there; right-click to clear")
                                                          : tr("; double-click to show it there; right-click to clear")));
    setContent({}, {});
}

void AssetSlot::setContent(const QString &name, const QString &info)
{
    m_hasContent = !name.isEmpty();
    m_containerRef.clear();
    m_name->setText(name);
    m_name->setToolTip(name); // a long name is cut
    m_info->setText(info);
    m_name->setVisible(!name.isEmpty());
    m_info->setVisible(!info.isEmpty());
    if (!m_hasContent) {
        m_thumbKey.clear();
        setAssetRef({});
    }
    showIcon();
    m_icon->setText(m_hasContent ? QString() : QStringLiteral("+"));
    m_box->setProperty("filled", m_hasContent);
    repolish(m_box);
}

namespace {
std::function<void(const QString &)> &revealHandler()
{
    static std::function<void(const QString &)> h;
    return h;
}
std::function<void(int)> &containerHandler()
{
    static std::function<void(int)> h;
    return h;
}
QPointer<SceneTreeModel> &sceneTree()
{
    static QPointer<SceneTreeModel> t;
    return t;
}
} // namespace

void AssetSlot::setSceneTree(SceneTreeModel *tree)
{
    sceneTree() = tree;
}

void AssetSlot::setContainerHandler(std::function<void(int handle)> handler)
{
    containerHandler() = std::move(handler);
}

void AssetSlot::mouseDoubleClickEvent(QMouseEvent *e)
{
    const int handle = m_containerRef.startsWith(u'#') ? m_containerRef.section(u' ', 0, 0).mid(1).toInt() : 0;
    if (e->button() == Qt::LeftButton && handle > 0 && m_box->geometry().contains(e->position().toPoint()) && containerHandler()) {
        QMetaObject::invokeMethod(qApp, [handle] {
            if (containerHandler())
                containerHandler()(handle);
        }, Qt::QueuedConnection);
        e->accept();
        return;
    }
    if (e->button() == Qt::LeftButton && m_hasContent && !m_assetRef.isEmpty() && m_box->geometry().contains(e->position().toPoint())
        && revealHandler()) {
        QMetaObject::invokeMethod(qApp, [ref = m_assetRef] {
            if (revealHandler())
                revealHandler()(ref);
        }, Qt::QueuedConnection);
        e->accept();
        return;
    }
    QWidget::mouseDoubleClickEvent(e);
}

void AssetSlot::setContainer(const QString &ref)
{
    SceneTreeModel *tree = sceneTree();
    if (tree && !m_treeConnected) {
        m_treeConnected = true;
        connect(tree, &QAbstractItemModel::dataChanged, this, &AssetSlot::showContainer);
        connect(tree, &QAbstractItemModel::modelReset, this, &AssetSlot::showContainer);
    }
    m_containerRef = ref.trimmed();
    if (m_containerRef.isEmpty())
        setContent({}, {});
    else
        showContainer();
}

void AssetSlot::showContainer()
{
    if (m_containerRef.isEmpty())
        return;
    const QString ref = m_containerRef;
    const QString handle = ref.section(u' ', 0, 0);
    QString name = ref.section(u' ', 1).trimmed();
    if (sceneTree() && handle.startsWith(u'#'))
        if (const SceneTreeRow *r = sceneTree()->row(handle.mid(1).toInt()); r && !r->name.isEmpty())
            name = r->name;
    const QString shown = name.isEmpty() ? ref : name;
    const QString info = name.isEmpty() ? QString() : handle;
    if (m_name->text() != shown || m_info->text() != info || !m_hasContent)
        setContent(shown, info);
    m_containerRef = ref; // setContent forgets it
}

void AssetSlot::setRevealHandler(std::function<void(const QString &ref)> handler)
{
    revealHandler() = std::move(handler);
}

void AssetSlot::setAssetRef(const QString &refIn)
{
    const QString ref = refIn.trimmed();
    const bool uuid = ref.startsWith(u'<') && !ref.startsWith(QLatin1String("<00000000-0000-0000-0000"));
    const bool path = ref.startsWith(QLatin1String("IMAGE*")) && ref.size() > 6 && ref.at(6) != u'#';
    m_assetRef = uuid || path ? ref : QString();
    m_box->setCursor(m_assetRef.isEmpty() ? Qt::ArrowCursor : Qt::PointingHandCursor);
}

void AssetSlot::setThumbnailKey(const QString &key)
{
    m_thumbKey = key;
    EngineIconCache *cache = EngineIconCache::shared();
    if (cache && !m_thumbConnected) {
        m_thumbConnected = true;
        connect(cache, &EngineIconCache::updated, this, &AssetSlot::showIcon);
    }
    showIcon();
}

void AssetSlot::showIcon()
{
    if (!m_hasContent) {
        m_icon->setPixmap(QPixmap());
        return;
    }
    if (EngineIconCache *cache = EngineIconCache::shared(); cache && !m_thumbKey.isEmpty()) {
        const QPixmap pm = cache->get(m_thumbKey);
        if (!pm.isNull()) {
            m_icon->setPixmap(pm.scaled(56, 56, Qt::KeepAspectRatio, Qt::SmoothTransformation));
            return;
        }
    }
    const QString iconName = m_accept == Accept::Container ? QStringLiteral("container")
                             : m_accept == Accept::Image   ? QStringLiteral("texture")
                                                           : QStringLiteral("font");
    m_icon->setPixmap(theme::icon(iconName).pixmap(32, 32));
}

void AssetSlot::setMixed()
{
    setContent(QStringLiteral("-"), {});
    setAssetRef({});
}

void AssetSlot::setDropEnabled(bool on)
{
    m_dropEnabled = on;
    setAcceptDrops(on);
    m_box->setEnabled(on);
}

bool AssetSlot::accepts(Accept accept, int type)
{
    switch (accept) {
    case Accept::Image:
        return type == gh::ObjectType::Image;
    case Accept::Font:
        return type == gh::ObjectType::Font || type == gh::ObjectType::FontFace;
    case Accept::ClassicFont:
        return type == gh::ObjectType::Font;
    case Accept::FontFace:
        return type == gh::ObjectType::FontFace;
    case Accept::Container:
        return false;
    }
    return false;
}

QString AssetSlot::mediaChannel(const QMimeData *m, bool gfx)
{
    if (!m || !m->hasFormat(QString::fromLatin1(kPluginMime)))
        return {};
    static const QRegularExpression re(QStringLiteral("^BUILT_IN\\*IMAGE\\*(LIVE|CLIP|GFX)\\d+$"));
    const QString id = decodePlugin(m->data(QString::fromLatin1(kPluginMime))).id;
    if (!re.match(id).hasMatch() || (!gfx && id.contains(QLatin1String("*GFX"))))
        return {};
    return id;
}

bool AssetSlot::canDrop(const QMimeData *m) const
{
    if (!m_dropEnabled || !m)
        return false;
    if (m_mediaChannels && m_accept == Accept::Image && !mediaChannel(m, true).isEmpty())
        return true;
    if (m_accept == Accept::Container)
        return m->hasFormat(QString::fromLatin1(kContainersMime));
    if (!m->hasFormat(QString::fromLatin1(kAssetMimeType)))
        return false;
    for (const DraggedAsset &a : decodeDraggedAssets(m->data(QString::fromLatin1(kAssetMimeType))))
        if (accepts(m_accept, a.type))
            return true;
    return false;
}

void AssetSlot::dragEnterEvent(QDragEnterEvent *e)
{
    if (canDrop(e->mimeData())) {
        e->setDropAction(Qt::CopyAction);
        e->accept();
    } else {
        e->ignore();
    }
}

// Accept every move explicitly: the Asset View proposes Move as well, and a
// move left to the default handling may be refused over child widgets.
void AssetSlot::dragMoveEvent(QDragMoveEvent *e)
{
    if (canDrop(e->mimeData())) {
        e->setDropAction(Qt::CopyAction);
        e->accept(rect());
    } else {
        e->ignore();
    }
}

void AssetSlot::dropEvent(QDropEvent *e)
{
    const QMimeData *m = e->mimeData();
    if (!canDrop(m)) {
        e->ignore();
        return;
    }
    if (m_mediaChannels && m_accept == Accept::Image) {
        if (const QString id = mediaChannel(m, true); !id.isEmpty()) { // Live, Clip and GFX (GFX§1.5)
            e->setDropAction(Qt::CopyAction);
            e->accept();
            emit assetDropped(id, id.section(u'*', -1));
            return;
        }
    }
    if (m_accept == Accept::Container) {
        const QList<int> h = decodeContainers(m->data(QString::fromLatin1(kContainersMime)));
        if (!h.isEmpty()) {
            e->setDropAction(Qt::CopyAction);
            e->accept();
            emit containerDropped(h.first());
        }
        return;
    }
    for (const DraggedAsset &a : decodeDraggedAssets(m->data(QString::fromLatin1(kAssetMimeType)))) {
        if (accepts(m_accept, a.type)) {
            // Copy, never Move: the Asset View must not treat the asset as moved away.
            e->setDropAction(Qt::CopyAction);
            e->accept();
            emit assetDropped(a.id.toEngineString(), a.name);
            return;
        }
    }
}

void AssetSlot::contextMenuEvent(QContextMenuEvent *e)
{
    QMenu menu(this);
    auto *clear = menu.addAction(tr("Clear"));
    clear->setEnabled(m_hasContent && m_dropEnabled);
    if (menu.exec(e->globalPos()) == clear)
        emit clearRequested();
}

// ---------------------------------------------------------------------------
// OnOffDot

OnOffDot::OnOffDot(QWidget *parent)
    : QWidget(parent)
{
    setFixedSize(12, 12);
    setCursor(Qt::PointingHandCursor);
    setToolTip(tr("On / off"));
}

void OnOffDot::setOn(bool on)
{
    m_on = on;
    update();
}

void OnOffDot::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF r(1.5, 1.5, 9, 9);
    p.setPen(QPen(QColor(0xc9, 0xcd, 0xd2), 1.2));
    p.setBrush(Qt::NoBrush);
    p.drawEllipse(r);
    if (m_on) {
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0xd4, 0xd7, 0xdb));
        p.drawEllipse(r.adjusted(2.5, 2.5, -2.5, -2.5));
    }
}

void OnOffDot::mousePressEvent(QMouseEvent *e)
{
    if (e->button() == Qt::LeftButton && isEnabled())
        emit toggled(!m_on);
}

// ---------------------------------------------------------------------------
// CommitTextEdit

CommitTextEdit::CommitTextEdit(QWidget *parent)
    : QPlainTextEdit(parent)
{
    setObjectName(QStringLiteral("commitText"));
    setTabChangesFocus(true);
    connect(this, &QPlainTextEdit::textChanged, this, [this] {
        if (m_settingText)
            return;
        m_dirty = true;
        emit typed(toPlainText());
    });
}

void CommitTextEdit::setTextIfIdle(const QString &t)
{
    if (hasFocus() || m_dirty)
        return;
    if (toPlainText() == t)
        return;
    m_settingText = true;
    setPlainText(t);
    m_settingText = false;
}

void CommitTextEdit::keyPressEvent(QKeyEvent *e)
{
    if ((e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) && (e->modifiers() & Qt::ControlModifier)) {
        m_dirty = false;
        emit commitRequested(toPlainText());
        return;
    }
    QPlainTextEdit::keyPressEvent(e);
}

void CommitTextEdit::focusOutEvent(QFocusEvent *e)
{
    QPlainTextEdit::focusOutEvent(e);
    if (m_dirty) {
        m_dirty = false;
        emit commitRequested(toPlainText());
    }
}

} // namespace obc::ui

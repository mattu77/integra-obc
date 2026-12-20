#include "OutputFormatsPage.h"

#include "Theme.h"
#include "engine/CommandBackend.h"

#include <QAbstractSpinBox>
#include <QButtonGroup>
#include <QDoubleSpinBox>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QRadioButton>
#include <QSpinBox>
#include <QTableWidget>
#include <QToolButton>
#include <QVBoxLayout>

#include <limits>
#include <memory>

namespace obc {

namespace {

// config-output-formats.md §2.1: the static row texts, keyed by the
// SUPPORTED_FORMATS token.
struct Known {
    const char *token, *name;
    int w, h;
    const char *frequency, *aspect;
};
const Known kKnown[] = {
    {"480I_5994_SMPTE259_NTSC:4ZU3", "NTSC", 720, 486, "59.94", "4:3"},
    {"480I_5994_SMPTE259_NTSC:16ZU9", "NTSC", 720, 486, "59.94", "16:9"},
    {"576I_5000_SMPTE259_PAL:4ZU3", "PAL", 720, 576, "50.00", "4:3"},
    {"576I_5000_SMPTE259_PAL:16ZU9", "PAL", 720, 576, "50.00", "16:9"},
    {"720P_5000_SMPTE296", "720p HD Progressive", 1280, 720, "50.00", "16:9"},
    {"720P_5994_SMPTE296", "720p HD Progressive", 1280, 720, "59.94", "16:9"},
    {"720P_6000_SMPTE296", "720p HD Progressive", 1280, 720, "60.00", "16:9"},
    {"1080I_5000_SMPTE274", "1080i HD Interlaced", 1920, 1080, "50.00", "16:9"},
    {"1080I_5994_SMPTE274", "1080i HD Interlaced", 1920, 1080, "59.94", "16:9"},
    {"1080I_6000_SMPTE274", "1080i HD Interlaced", 1920, 1080, "60.00", "16:9"},
    {"1080P_23976_SMPTE274", "1080p HD", 1920, 1080, "23.976", "16:9"},
    {"1080P_2400_SMPTE274", "1080p HD", 1920, 1080, "24.00", "16:9"},
    {"1080P_2500_SMPTE274", "1080p HD", 1920, 1080, "25.00", "16:9"},
    {"1080P_2997_SMPTE274", "1080p HD", 1920, 1080, "29.97", "16:9"},
    {"1080P_3000_SMPTE274", "1080p HD", 1920, 1080, "30.00", "16:9"},
    {"1080P_5000_SMPTE424M", "1080p HD", 1920, 1080, "50.00", "16:9"},
    {"1080P_5994_SMPTE424M", "1080p HD", 1920, 1080, "59.94", "16:9"},
    {"1080P_6000_SMPTE424M", "1080p HD", 1920, 1080, "60.00", "16:9"},
    {"2160P_2500_UHDTV1", "2160p UHDTV1", 3840, 2160, "25.00", "16:9"},
    {"2160P_2997_UHDTV1", "2160p UHDTV1", 3840, 2160, "29.97", "16:9"},
    {"2160P_3000_UHDTV1", "2160p UHDTV1", 3840, 2160, "30.00", "16:9"},
    {"2160P_5000_SMPTE2036_UHDTV1", "2160p UHDTV1", 3840, 2160, "50.00", "16:9"},
    {"2160P_5994_SMPTE2036_UHDTV1", "2160p UHDTV1", 3840, 2160, "59.94", "16:9"},
    {"2160P_6000_SMPTE2036_UHDTV1", "2160p UHDTV1", 3840, 2160, "60.00", "16:9"},
    {"2160P_5000_SMPTE2036_4K", "2160p 4K", 4096, 2160, "50.00", "256:135"},
    {"2160P_5994_SMPTE2036_4K", "2160p 4K", 4096, 2160, "59.94", "256:135"},
    {"2160P_6000_SMPTE2036_4K", "2160p 4K", 4096, 2160, "60.00", "256:135"},
    {"FULLSCREEN", "Fullscreen", 0, 0, "", ""},
    {"USER_DEFINED", "User Defined", 0, 0, "", ""},
};

double ratio(const QString &a)
{
    const QStringList p = a.split(u':');
    return p.size() == 2 && p[1].toDouble() > 0 ? p[0].toDouble() / p[1].toDouble() : 0;
}

// Up to 6 significant digits (§3.1): 50, 59.94, 1.77778.
QString num(double v)
{
    return QString::number(v, 'g', 6);
}

} // namespace

OutputFormatsPage::OutputFormatsPage(CommandBackend *link, QWidget *parent)
    : QWidget(parent)
    , m_link(link)
{
    m_writable = link && link->capabilities().hasToken(QStringLiteral("output-format"));
    auto *lay = new QVBoxLayout(this);
    m_note = new QLabel(this);
    m_note->setWordWrap(true);
    m_note->setObjectName(QStringLiteral("dimLabel"));
    m_note->setText(m_writable ? tr("The renderer switches to the chosen format at once and keeps it in its configuration file.")
                               : tr("Read only: this Renderer's output format is changed in its own configuration."));
    lay->addWidget(m_note);

    m_table = new QTableWidget(0, 6, this);
    m_table->setObjectName(QStringLiteral("outputFormatTable"));
    m_table->setHorizontalHeaderLabels({QString(), tr("Name"), tr("Specification"), tr("Dimension"), tr("Frequency"), tr("Aspect")});
    m_table->verticalHeader()->hide();
    m_table->setSelectionMode(QAbstractItemView::SingleSelection);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    m_table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Fixed);
    m_table->setColumnWidth(0, 28);
    m_table->setToolTip(tr("Choose the renderer's output format. Video output depends on the hardware; Fullscreen and "
                           "User Defined switch video input and output off."));
    lay->addWidget(m_table, 1);
    m_radios = new QButtonGroup(this);
    m_radios->setExclusive(true);
    connect(m_radios, &QButtonGroup::idClicked, this, [this](int row) { pickRow(row); });
    connect(m_table, &QTableWidget::cellDoubleClicked, this, [this](int row, int) { pickRow(row); });

    // User Defined settings (§2.2).
    m_fields = new QGroupBox(this);
    m_fields->setToolTip(tr("Edit the user-defined settings"));
    auto *g = new QGridLayout(m_fields);
    auto intBox = [this](int min) {
        auto *b = new QSpinBox(m_fields);
        b->setRange(min, std::numeric_limits<int>::max());
        b->setKeyboardTracking(false);
        return b;
    };
    auto realBox = [this](double step) {
        auto *b = new QDoubleSpinBox(m_fields);
        b->setDecimals(4);
        b->setLocale(QLocale::c()); // 50.0000, as the engine writes it
        b->setRange(0.0001, 9999999);
        b->setSingleStep(step);
        b->setKeyboardTracking(false);
        return b;
    };
    m_width = intBox(1);
    m_height = intBox(1);
    m_offX = intBox(std::numeric_limits<int>::min());
    m_offY = intBox(std::numeric_limits<int>::min());
    m_freq = realBox(1.0);
    m_aspectBox = realBox(0.01);
    m_width->setObjectName(QStringLiteral("udWidth"));
    m_height->setObjectName(QStringLiteral("udHeight"));
    m_offX->setObjectName(QStringLiteral("udOffsetX"));
    m_offY->setObjectName(QStringLiteral("udOffsetY"));
    m_freq->setObjectName(QStringLiteral("udFrequency"));
    m_aspectBox->setObjectName(QStringLiteral("udAspect"));
    const struct {
        QAbstractSpinBox *box;
        const char *label;
        int row, col;
    } cells[] = {{m_width, "Width:", 0, 0},   {m_freq, "Frequency:", 0, 1}, {m_offX, "Offset X:", 0, 2},
                 {m_height, "Height:", 1, 0}, {m_aspectBox, "Aspect:", 1, 1}, {m_offY, "Offset Y:", 1, 2}};
    for (const auto &c : cells) {
        g->addWidget(new QLabel(tr(c.label), m_fields), c.row, c.col * 3);
        g->addWidget(c.box, c.row, c.col * 3 + 1);
        auto *reset = new QToolButton(m_fields);
        reset->setIcon(theme::icon(QStringLiteral("restore")));
        reset->setToolTip(tr("Reset"));
        reset->setAutoRaise(true);
        reset->setObjectName(c.box->objectName() + QStringLiteral("Reset"));
        g->addWidget(reset, c.row, c.col * 3 + 2);
        QAbstractSpinBox *box = c.box;
        // Reset = this field's value as last read from the renderer (spec §2.2 [I]); the
        // other fields keep what was typed.
        connect(reset, &QToolButton::clicked, this, [this, box] { resetField(box); });
        connect(box, &QAbstractSpinBox::editingFinished, this, [this, box] {
            if (m_filling || !box->isEnabled())
                return;
            if (box == m_aspectBox) {
                if (std::abs(m_aspectBox->value() - m_aspect) > 0.00005)
                    send({QStringLiteral("CONFIGURATION*VIDEO*ASPECT SET ") + num(m_aspectBox->value())});
                return;
            }
            sendFieldsValue();
        });
    }
    auto *hint = new QLabel(tr("Make sure the graphics card's refresh rate and the video hardware use compatible settings."), m_fields);
    hint->setObjectName(QStringLiteral("dimLabel"));
    hint->setWordWrap(true);
    g->addWidget(hint, 2, 0, 1, 9);
    lay->addWidget(m_fields);

    // Adaptive Scene Design (§2.3).
    auto *ads = new QGroupBox(tr("Adaptive Scene Design"), this);
    auto *al = new QHBoxLayout(ads);
    al->addWidget(new QLabel(tr("Preferred Output Format"), ads));
    m_preferred = new QLineEdit(ads);
    m_preferred->setPlaceholderText(tr("default"));
    m_preferred->setToolTip(tr("The preferred Adaptive Scene Design format; if empty or the scene has no such format, "
                               "the scene's default format is used."));
    al->addWidget(m_preferred, 1);
    lay->addWidget(ads);
    connect(m_preferred, &QLineEdit::editingFinished, this, [this] {
        const QString t = m_preferred->text().trimmed();
        if (t == m_onAir || t.contains(u'"'))
            return;
        send({QStringLiteral("CONFIGURATION*FORMAT*ONAIR SET ") + (t.isEmpty() ? QStringLiteral("\"\"") : t)});
    });

    for (QWidget *w : std::initializer_list<QWidget *>{m_width, m_height, m_offX, m_offY, m_freq, m_aspectBox, m_preferred})
        w->setEnabled(m_writable);
    read();
}

void OutputFormatsPage::read()
{
    if (!m_link)
        return;
    auto pending = std::make_shared<int>(5);
    auto done = [this, pending] {
        if (--*pending == 0)
            fill();
    };
    m_link->send(QStringLiteral("CONFIGURATION*VIDEO*SUPPORTED_FORMATS GET"), this, [this, done](const EngineReply &r) {
        m_rows.clear();
        // Viz.exe and obc-renderer both answer; without it every known row is shown.
        const QStringList tokens = r.ok() && !r.trimmed().isEmpty() ? r.trimmed().split(u' ', Qt::SkipEmptyParts) : QStringList();
        for (const Known &k : kKnown) {
            if (!tokens.isEmpty() && !tokens.contains(QLatin1String(k.token)))
                continue;
            Row row;
            row.token = QLatin1String(k.token);
            row.spec = row.token.section(u':', 0, 0);
            row.name = tr(k.name);
            row.w = k.w;
            row.h = k.h;
            row.frequency = QLatin1String(k.frequency);
            row.aspectText = QLatin1String(k.aspect);
            row.aspect = ratio(row.aspectText);
            m_rows << row;
        }
        done();
    });
    m_link->send(QStringLiteral("CONFIGURATION*VIDEO*OUTPUT GET"), this, [this, done](const EngineReply &r) {
        m_output = r.ok() ? r.trimmed() : QString();
        done();
    });
    m_link->send(QStringLiteral("CONFIGURATION*VIDEO*ASPECT GET"), this, [this, done](const EngineReply &r) {
        m_aspect = r.ok() ? r.trimmed().toDouble() : 0;
        done();
    });
    m_link->send(QStringLiteral("CONFIGURATION*VIDEO*USER_DEFINED GET"), this, [this, done](const EngineReply &r) {
        m_userDefined = r.ok() ? r.trimmed().split(u' ', Qt::SkipEmptyParts) : QStringList();
        done();
    });
    m_link->send(QStringLiteral("CONFIGURATION*FORMAT*ONAIR GET"), this, [this, done](const EngineReply &r) {
        m_onAir = r.ok() ? r.trimmed() : QString();
        done();
    });
}

int OutputFormatsPage::markedRow() const
{
    for (int i = 0; i < m_rows.size(); ++i) {
        const Row &r = m_rows[i];
        if (r.spec.compare(m_output, Qt::CaseInsensitive) != 0)
            continue;
        if (r.token.endsWith(QLatin1String(":16ZU9")) != (m_aspect > 1.7) && r.token.contains(u':'))
            continue; // PAL / NTSC: the aspect picks the row (§2.1)
        return i;
    }
    return -1;
}

void OutputFormatsPage::fill()
{
    m_filling = true;
    const QString w = m_userDefined.value(0), h = m_userDefined.value(1), f = m_userDefined.value(2);
    m_table->setRowCount(int(m_rows.size()));
    for (QAbstractButton *b : m_radios->buttons())
        m_radios->removeButton(b);
    const int marked = markedRow();
    for (int i = 0; i < m_rows.size(); ++i) {
        const Row &r = m_rows[i];
        const bool live = r.w == 0; // Fullscreen / User Defined: the current numbers
        const QString dim = live ? QStringLiteral("%1 x %2").arg(w, h) : QStringLiteral("%1 x %2").arg(r.w).arg(r.h);
        const QString freq = live ? f : r.frequency;
        const QString asp = live ? QString::number(m_aspect, 'f', 4) : r.aspectText;
        const QStringList cells{r.name, r.spec, dim, freq, asp};
        for (int c = 0; c < cells.size(); ++c)
            m_table->setItem(i, c + 1, new QTableWidgetItem(cells[c]));
        auto *radio = new QRadioButton(m_table);
        radio->setToolTip(tr("Turn this output format on"));
        radio->setEnabled(m_writable);
        radio->setChecked(i == marked);
        m_radios->addButton(radio, i);
        auto *holder = new QWidget(m_table);
        auto *hl = new QHBoxLayout(holder);
        hl->setContentsMargins(6, 0, 0, 0);
        hl->addWidget(radio);
        m_table->setCellWidget(i, 0, holder);
    }
    if (marked >= 0)
        m_table->selectRow(marked);
    m_preferred->setText(m_onAir);
    updateFields();
    m_filling = false;
}

void OutputFormatsPage::updateFields()
{
    // §2.2: hidden for a named format; Fullscreen edits Frequency and Aspect.
    const bool full = m_output.compare(QLatin1String("FULLSCREEN"), Qt::CaseInsensitive) == 0;
    const bool user = m_output.compare(QLatin1String("USER_DEFINED"), Qt::CaseInsensitive) == 0;
    m_fields->setVisible(full || user);
    const bool was = m_filling;
    m_filling = true;
    m_width->setValue(m_userDefined.value(0).toInt());
    m_height->setValue(m_userDefined.value(1).toInt());
    m_freq->setValue(m_userDefined.value(2).toDouble());
    m_offX->setValue(m_userDefined.value(3).toInt());
    m_offY->setValue(m_userDefined.value(4).toInt());
    m_aspectBox->setValue(m_aspect);
    m_filling = was;
    for (QAbstractSpinBox *b : std::initializer_list<QAbstractSpinBox *>{m_width, m_height, m_offX, m_offY})
        b->setEnabled(m_writable && user);
    m_freq->setEnabled(m_writable && (user || full));
    m_aspectBox->setEnabled(m_writable && (user || full));
}

void OutputFormatsPage::resetField(QAbstractSpinBox *box)
{
    const bool was = m_filling;
    m_filling = true;
    if (box == m_width)
        m_width->setValue(m_userDefined.value(0).toInt());
    else if (box == m_height)
        m_height->setValue(m_userDefined.value(1).toInt());
    else if (box == m_freq)
        m_freq->setValue(m_userDefined.value(2).toDouble());
    else if (box == m_offX)
        m_offX->setValue(m_userDefined.value(3).toInt());
    else if (box == m_offY)
        m_offY->setValue(m_userDefined.value(4).toInt());
    else if (box == m_aspectBox)
        m_aspectBox->setValue(m_aspect);
    m_filling = was;
}

QString OutputFormatsPage::userDefinedValue() const
{
    return QStringLiteral("USER_DEFINED %1 %2 %3 %4 %5")
        .arg(m_width->value())
        .arg(m_height->value())
        .arg(num(m_freq->value()))
        .arg(m_offX->value())
        .arg(m_offY->value());
}

void OutputFormatsPage::sendFieldsValue()
{
    // §3.2: the whole value is re-sent; an OUTPUT SET resets the aspect.
    const bool full = m_output.compare(QLatin1String("FULLSCREEN"), Qt::CaseInsensitive) == 0;
    QStringList cmds{QStringLiteral("CONFIGURATION*VIDEO*OUTPUT SET ") + (full ? QStringLiteral("FULLSCREEN ") + num(m_freq->value()) : userDefinedValue())};
    // The aspect follows width / height unless one was set apart from it before
    // (the engine's aspect differs from its current width / height).
    const double before = double(m_userDefined.value(0).toInt()) / std::max(1, m_userDefined.value(1).toInt());
    if (!full && std::abs(m_aspect - before) > 0.0005)
        cmds << QStringLiteral("CONFIGURATION*VIDEO*ASPECT SET ") + num(m_aspect);
    send(cmds);
}

void OutputFormatsPage::pickRow(int row)
{
    if (!m_writable || row < 0 || row >= m_rows.size())
        return;
    if (row == markedRow())
        return;
    const Row &r = m_rows[row];
    QStringList cmds;
    if (r.spec == QLatin1String("FULLSCREEN"))
        cmds << QStringLiteral("CONFIGURATION*VIDEO*OUTPUT SET FULLSCREEN ") + num(m_freq->value() > 0 ? m_freq->value() : 50.0);
    else if (r.spec == QLatin1String("USER_DEFINED"))
        cmds << QStringLiteral("CONFIGURATION*VIDEO*OUTPUT SET ") + userDefinedValue();
    else
        cmds << QStringLiteral("CONFIGURATION*VIDEO*OUTPUT SET ") + r.spec << QStringLiteral("CONFIGURATION*VIDEO*ASPECT SET ") + num(r.aspect);
    send(cmds);
}

void OutputFormatsPage::send(const QStringList &commands)
{
    if (!m_writable || !m_link || commands.isEmpty())
        return;
    auto pending = std::make_shared<int>(int(commands.size()));
    auto errors = std::make_shared<QStringList>();
    for (const QString &c : commands)
        m_link->send(c, this, [this, pending, errors](const EngineReply &r) {
            if (!r.ok())
                *errors << (r.errorReason.isEmpty() ? r.trimmed() : r.errorReason);
            if (--*pending > 0)
                return;
            m_note->setText(errors->isEmpty() ? tr("The renderer uses the new format.") : tr("Not applied: %1").arg(errors->join(QStringLiteral("; "))));
            read();
            emit outputFormatChanged();
        });
}

} // namespace obc

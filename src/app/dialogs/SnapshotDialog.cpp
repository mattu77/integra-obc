#include "SnapshotDialog.h"
#include "help/HelpMenu.h"

#include "model/FileImport.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QSettings>
#include <QSpinBox>

namespace obc {

namespace {
const char *kSize = "snapshot/size";     // index into the choices, or "custom"
const char *kCustom = "snapshot/custom"; // "w h"
const char *kFormat = "snapshot/format"; // RGB / RGBA
} // namespace

QList<QSize> SnapshotDialog::sizeChoices(QSize out)
{
    if (out.isEmpty())
        out = QSize(1920, 1080);
    QList<QSize> list;
    for (int div : {1, 2, 4, 8})
        list << QSize(std::max(1, out.width() / div), std::max(1, out.height() / div));
    return list;
}

QImage SnapshotDialog::toStored(const QImage &frame, bool rgba)
{
    if (frame.isNull())
        return {};
    // The frame's bytes are premultiplied RGBA8 whatever its QImage format says.
    QImage pm = frame.convertToFormat(QImage::Format_RGBA8888);
    pm.reinterpretAsFormat(QImage::Format_RGBA8888_Premultiplied);
    if (rgba)
        return pm.convertToFormat(QImage::Format_RGBA8888);
    // Premultiplied colour is the frame over black: drop the alpha.
    QImage rgb = pm.copy();
    rgb.reinterpretAsFormat(QImage::Format_RGBX8888);
    for (int y = 0; y < rgb.height(); ++y) {
        uchar *line = rgb.scanLine(y);
        for (int x = 0; x < rgb.width(); ++x)
            line[4 * x + 3] = 255;
    }
    return rgb.convertToFormat(QImage::Format_RGB888);
}

SnapshotDialog::SnapshotDialog(QSize outputSize, const QString &folder, const QString &defaultName, QWidget *parent)
    : QDialog(parent)
    , m_output(outputSize.isEmpty() ? QSize(1920, 1080) : outputSize)
{
    setWindowTitle(tr("Snapshot"));
    help::setHelpId(this, help::id::EditorSnapshot);
    auto *form = new QFormLayout(this);

    m_name = new QLineEdit(fileimport::sanitizeName(defaultName), this);
    m_name->selectAll();
    form->addRow(tr("Name"), m_name);
    auto *dest = new QLabel(folder, this);
    dest->setTextInteractionFlags(Qt::TextSelectableByMouse);
    form->addRow(tr("Folder"), dest);

    m_size = new QComboBox(this);
    const QStringList labels{tr("Full"), tr("Half"), tr("Quarter"), tr("Eighth")};
    const QList<QSize> sizes = sizeChoices(m_output);
    for (int i = 0; i < sizes.size(); ++i)
        m_size->addItem(QStringLiteral("%1 (%2 × %3)").arg(labels[i]).arg(sizes[i].width()).arg(sizes[i].height()), sizes[i]);
    m_size->addItem(tr("Custom"), QSize());
    form->addRow(tr("Size"), m_size);

    auto *custom = new QWidget(this);
    auto *cl = new QHBoxLayout(custom);
    cl->setContentsMargins(0, 0, 0, 0);
    m_width = new QSpinBox(custom);
    m_height = new QSpinBox(custom);
    for (QSpinBox *s : {m_width, m_height}) {
        s->setRange(1, 8192);
        s->setAccelerated(true);
    }
    cl->addWidget(m_width);
    cl->addWidget(new QLabel(QStringLiteral("×"), custom));
    cl->addWidget(m_height);
    cl->addStretch(1);
    form->addRow(QString(), custom);

    m_format = new QComboBox(this);
    m_format->addItem(tr("RGB"), QStringLiteral("RGB"));
    m_format->addItem(tr("RGBA (key as alpha)"), QStringLiteral("RGBA"));
    form->addRow(tr("Format"), m_format);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    form->addRow(buttons);

    // The last choices (per user).
    QSettings st;
    const QString sz = st.value(QLatin1String(kSize), QStringLiteral("0")).toString();
    const QStringList c = st.value(QLatin1String(kCustom)).toString().split(u' ');
    m_width->setValue(c.size() == 2 && c[0].toInt() > 0 ? c[0].toInt() : m_output.width());
    m_height->setValue(c.size() == 2 && c[1].toInt() > 0 ? c[1].toInt() : m_output.height());
    if (sz == QLatin1String("custom"))
        m_size->setCurrentIndex(m_size->count() - 1);
    else
        m_size->setCurrentIndex(std::clamp(sz.toInt(), 0, int(sizes.size()) - 1));
    m_format->setCurrentIndex(st.value(QLatin1String(kFormat)).toString() == QLatin1String("RGBA") ? 1 : 0);
    connect(m_size, &QComboBox::currentIndexChanged, this, &SnapshotDialog::updateCustom);
    updateCustom();
}

void SnapshotDialog::updateCustom()
{
    const bool custom = m_size->currentData().toSize().isEmpty();
    m_width->setEnabled(custom);
    m_height->setEnabled(custom);
    if (!custom) {
        const QSize s = m_size->currentData().toSize();
        const QSignalBlocker bw(m_width), bh(m_height);
        m_width->setValue(s.width());
        m_height->setValue(s.height());
    }
}

QString SnapshotDialog::name() const
{
    return fileimport::sanitizeName(m_name->text().trimmed());
}

QSize SnapshotDialog::imageSize() const
{
    return QSize(m_width->value(), m_height->value());
}

bool SnapshotDialog::rgba() const
{
    return m_format->currentData().toString() == QLatin1String("RGBA");
}

void SnapshotDialog::accept()
{
    if (name().isEmpty()) {
        QMessageBox::warning(this, windowTitle(), tr("Enter a name for the snapshot."));
        m_name->setFocus();
        return;
    }
    QSettings st;
    const bool custom = m_size->currentData().toSize().isEmpty();
    st.setValue(QLatin1String(kSize), custom ? QStringLiteral("custom") : QString::number(m_size->currentIndex()));
    if (custom)
        st.setValue(QLatin1String(kCustom), QStringLiteral("%1 %2").arg(m_width->value()).arg(m_height->value()));
    st.setValue(QLatin1String(kFormat), rgba() ? QStringLiteral("RGBA") : QStringLiteral("RGB"));
    QDialog::accept();
}

} // namespace obc

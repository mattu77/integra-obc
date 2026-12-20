#include "TemplateFieldsForm.h"

#include "DragValue.h"
#include "ScenePathEdit.h"

#include "gh/GhRecords.h"
#include "help/HelpMenu.h"

#include <QCheckBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPlainTextEdit>
#include <QPointer>
#include <QSpinBox>
#include <QVBoxLayout>

#include <limits>
#include <optional>

namespace obc::control {

namespace {
constexpr double kBig = 1e9;

// ControlText upper_case: ASCII letters only (PCT§3.1).
QString asciiUpper(const QString &s)
{
    QString out = s;
    for (QChar &c : out)
        if (c >= u'a' && c <= u'z')
            c = QChar(c.unicode() - 32);
    return out;
}

QString num(double v)
{
    return QString::number(v, 'g', 12);
}

// "1 2" → {1, 2}; missing / unreadable components → nullopt each.
QList<std::optional<double>> numbers(const QString &text, int n)
{
    const QStringList parts = text.split(u' ', Qt::SkipEmptyParts);
    QList<std::optional<double>> out;
    for (int i = 0; i < n; ++i) {
        bool ok = false;
        const double v = i < parts.size() ? parts.at(i).toDouble(&ok) : 0;
        out << (ok ? std::optional<double>(v) : std::nullopt);
    }
    return out;
}

QDoubleSpinBox *doubleSpin(std::optional<double> min, std::optional<double> max)
{
    auto *s = new QDoubleSpinBox;
    s->setDecimals(4);
    s->setRange(min.value_or(-kBig), max.value_or(kBig));
    if (s->minimum() > s->maximum())
        s->setRange(-kBig, kBig);
    s->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    enableDragValue(s);
    return s;
}
} // namespace

TemplateFieldsForm::TemplateFieldsForm(QWidget *parent)
    : QWidget(parent)
{
    auto *v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    m_empty = new QLabel(QStringLiteral("No fields: Read fields lists the template's fields."));
    m_empty->setWordWrap(true);
    m_empty->setStyleSheet(QStringLiteral("color: #9a9ea3;"));
    v->addWidget(m_empty);
    m_form = new QFormLayout;
    m_form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    v->addLayout(m_form);
}

void TemplateFieldsForm::setCompact(bool on)
{
    m_compact = on;
    if (on) {
        QFont f = font();
        f.setPointSizeF(f.pointSizeF() * 0.85);
        setFont(f);
        m_form->setContentsMargins(0, 0, 0, 0);
        m_form->setHorizontalSpacing(4);
        m_form->setVerticalSpacing(2);
        m_form->setRowWrapPolicy(QFormLayout::DontWrapRows);
        m_form->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        m_empty->setText(QString());
    }
}

void TemplateFieldsForm::setTileChoice(bool on, const QStringList &shown)
{
    m_tileChoice = on;
    m_tileShown = shown;
}

void TemplateFieldsForm::setEmptyText(const QString &text)
{
    m_empty->setText(text);
}

void TemplateFieldsForm::setValue(const QString &id, const QString &value)
{
    const auto set = m_setters.value(id);
    if (!set)
        return;
    const bool was = m_loading;
    m_loading = true;
    set(value);
    m_loading = was;
}

void TemplateFieldsForm::fitHeight(int height)
{
    int y = 0;
    for (const QString &id : std::as_const(m_ids)) {
        QWidget *row = m_rows.value(id);
        QLabel *label = m_labels.value(id);
        if (!row || !label)
            continue;
        // The row's height as the layout gives it (a multi-line field has a fixed height
        // far below its size hint).
        const int h = qMax(row->sizeHint().boundedTo(row->maximumSize()).expandedTo(row->minimumSize()).height(), label->sizeHint().height());
        const bool fits = y + h <= height;
        m_form->setRowVisible(row, fits);
        y += h + m_form->verticalSpacing();
    }
}

void TemplateFieldsForm::setFields(const QList<TemplateField> &fields, const QHash<QString, QString> &values, const QHash<QString, QString> &labels)
{
    m_loading = true;
    while (m_form->rowCount() > 0)
        m_form->removeRow(0);
    m_ids.clear();
    m_editors.clear();
    m_labels.clear();
    m_getters.clear();
    m_setters.clear();
    m_tileBoxes.clear();
    m_rows.clear();
    for (const TemplateField &f : fields) {
        if (m_editors.contains(f.id))
            continue;
        auto *label = new QLabel(labels.value(f.id, f.description.isEmpty() ? f.id : f.description));
        const QString id = f.id;
        if (m_compact) {
            label->setMaximumWidth(64);
            label->setStyleSheet(QStringLiteral("color: #9a9ea3;"));
            label->setToolTip(label->text());
        } else {
            label->setToolTip(QStringLiteral("Field %1 (%2)%3\nRight-click to rename the label")
                                  .arg(f.id, f.type, f.maxchar >= 0 ? QStringLiteral(", at most %1 characters").arg(f.maxchar) : QString()));
            label->setContextMenuPolicy(Qt::CustomContextMenu);
        }
        connect(label, &QLabel::customContextMenuRequested, this, [this, id, label](const QPoint &pos) {
            QMenu menu;
            menu.addAction(QStringLiteral("Rename label…"), this, [this, id, label] {
                QInputDialog d(this);
                d.setWindowTitle(QStringLiteral("Field label"));
                d.setLabelText(QStringLiteral("Label of field %1:").arg(id));
                d.setTextValue(label->text());
                d.setObjectName(QStringLiteral("fieldLabelDialog"));
                help::setHelpId(&d, help::id::ControlTemplates);
                if (d.exec() == QDialog::Accepted)
                    renameLabel(id, d.textValue());
            });
            menu.exec(label->mapToGlobal(pos));
        });
        QWidget *editor = makeEditor(f, values.value(f.id));
        editor->setObjectName(QStringLiteral("field:") + f.id);
        QWidget *row = editor;
        if (m_tileChoice) {
            row = new QWidget;
            auto *h = new QHBoxLayout(row);
            h->setContentsMargins(0, 0, 0, 0);
            h->addWidget(editor, 1);
            auto *box = new QCheckBox(QStringLiteral("Tile"));
            box->setObjectName(QStringLiteral("tile:") + f.id);
            box->setToolTip(QStringLiteral("Show this field on the action's tile (editable there, On Air too)"));
            box->setChecked(m_tileShown.contains(f.id));
            connect(box, &QCheckBox::toggled, this, [this, id](bool on) {
                if (!m_loading)
                    emit tileShownChanged(id, on);
            });
            h->addWidget(box);
            m_tileBoxes.insert(f.id, box);
        }
        m_form->addRow(label, row);
        m_rows.insert(f.id, row);
        m_ids << f.id;
        m_editors.insert(f.id, editor);
        m_labels.insert(f.id, label);
    }
    m_empty->setVisible(m_ids.isEmpty());
    m_loading = false;
}

void TemplateFieldsForm::setReadOnly(bool ro)
{
    for (QWidget *w : std::as_const(m_editors))
        w->setEnabled(!ro);
}

QString TemplateFieldsForm::value(const QString &id) const
{
    const auto g = m_getters.value(id);
    return g ? g() : QString();
}

void TemplateFieldsForm::renameLabel(const QString &id, const QString &text)
{
    QLabel *l = m_labels.value(id);
    if (!l)
        return;
    l->setText(text);
    emit labelEdited(id, text);
}

void TemplateFieldsForm::changed(const QString &id)
{
    if (!m_loading)
        emit valueEdited(id, value(id));
}

QWidget *TemplateFieldsForm::makeEditor(const TemplateField &f, const QString &value)
{
    const QString id = f.id;
    const auto lim = [](const QString &s) {
        bool ok = false;
        const double v = s.toDouble(&ok);
        return ok ? std::optional<double>(v) : std::nullopt;
    };
    if (f.type == QLatin1String("integer")) {
        auto *s = new QSpinBox;
        const auto mn = lim(f.min), mx = lim(f.max);
        const int lo = mn ? int(qBound(double(std::numeric_limits<int>::min()), *mn, double(std::numeric_limits<int>::max()))) : std::numeric_limits<int>::min();
        const int hi = mx ? int(qBound(double(std::numeric_limits<int>::min()), *mx, double(std::numeric_limits<int>::max()))) : std::numeric_limits<int>::max();
        s->setRange(qMin(lo, hi), qMax(lo, hi));
        s->setValue(int(value.trimmed().toDouble()));
        if (m_compact)
            s->setButtonSymbols(QAbstractSpinBox::NoButtons);
        m_getters.insert(id, [s] { return QString::number(s->value()); });
        m_setters.insert(id, [s](const QString &v) { s->setValue(int(v.trimmed().toDouble())); });
        connect(s, &QSpinBox::valueChanged, this, [this, id] { changed(id); });
        enableDragValue(s);
        return s;
    }
    if (f.type == QLatin1String("float")) {
        QDoubleSpinBox *s = doubleSpin(lim(f.min), lim(f.max));
        s->setValue(value.trimmed().toDouble());
        if (m_compact)
            s->setButtonSymbols(QAbstractSpinBox::NoButtons);
        m_getters.insert(id, [s] { return num(s->value()); });
        m_setters.insert(id, [s](const QString &v) { s->setValue(v.trimmed().toDouble()); });
        connect(s, &QDoubleSpinBox::valueChanged, this, [this, id] { changed(id); });
        return s;
    }
    if (f.type == QLatin1String("duplet") || f.type == QLatin1String("triplet")) {
        const int n = f.type == QLatin1String("duplet") ? 2 : 3;
        auto *w = new QWidget;
        auto *h = new QHBoxLayout(w);
        h->setContentsMargins(0, 0, 0, 0);
        const auto mins = numbers(f.min, n), maxs = numbers(f.max, n), vals = numbers(value, n);
        QList<QDoubleSpinBox *> spins;
        for (int i = 0; i < n; ++i) {
            QDoubleSpinBox *s = doubleSpin(mins[i], maxs[i]);
            s->setValue(vals[i].value_or(0));
            if (m_compact) {
                s->setButtonSymbols(QAbstractSpinBox::NoButtons);
                s->setDecimals(2);
            }
            h->addWidget(s);
            spins << s;
            connect(s, &QDoubleSpinBox::valueChanged, this, [this, id] { changed(id); });
        }
        if (m_compact)
            h->setSpacing(1);
        m_getters.insert(id, [spins] {
            QStringList out;
            for (QDoubleSpinBox *s : spins)
                out << num(s->value());
            return out.join(u' ');
        });
        m_setters.insert(id, [spins, n](const QString &v) {
            const auto vs = numbers(v, n);
            for (int i = 0; i < n; ++i)
                spins[i]->setValue(vs[i].value_or(0));
        });
        return w;
    }
    if (f.type == QLatin1String("richtext")) {
        auto *t = new QPlainTextEdit;
        t->setPlainText(value);
        t->setTabChangesFocus(true);
        t->setFixedHeight(t->fontMetrics().lineSpacing() * (m_compact ? 2 : 4) + (m_compact ? 8 : 12));
        m_getters.insert(id, [t] { return t->toPlainText(); });
        m_setters.insert(id, [t](const QString &v) { t->setPlainText(v); });
        connect(t, &QPlainTextEdit::textChanged, this, [this, id] { changed(id); });
        return t;
    }
    if (f.type == QLatin1String("image")) {
        auto *e = new ScenePathEdit;
        e->setAssetType(gh::ObjectType::Image);
        e->setDatabase(m_db);
        e->setPlaceholderText(QStringLiteral("folder/image"));
        e->setText(value);
        m_getters.insert(id, [e] { return e->text(); });
        m_setters.insert(id, [e](const QString &v) { e->setText(v); });
        connect(e, &ScenePathEdit::edited, this, [this, id] { changed(id); });
        return e;
    }
    auto *e = new QLineEdit;
    if (f.type == QLatin1String("geom"))
        e->setPlaceholderText(QStringLiteral("GEOM*folder/name"));
    else if (f.type == QLatin1String("material"))
        e->setPlaceholderText(QStringLiteral("MATERIAL*folder/name"));
    if (f.maxchar >= 0 && (f.type == QLatin1String("text") || f.type.isEmpty()))
        e->setMaxLength(qMax(1, f.maxchar)); // maxchar 0 keeps nothing; a 0 limit would mean "unlimited" to Qt
    e->setText(f.upper ? asciiUpper(value) : value);
    m_getters.insert(id, [e] { return e->text(); });
    const bool upper = f.upper;
    m_setters.insert(id, [e, upper](const QString &v) { e->setText(upper ? asciiUpper(v) : v); });
    QPointer<QLineEdit> pe(e);
    connect(e, &QLineEdit::textEdited, this, [this, id, upper, pe](const QString &t) {
        if (upper && pe) {
            const QString u = asciiUpper(t);
            if (u != t) {
                const int pos = pe->cursorPosition();
                pe->setText(u);
                pe->setCursorPosition(pos);
            }
        }
        changed(id);
    });
    return e;
}

} // namespace obc::control

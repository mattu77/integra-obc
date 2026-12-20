#include "EditorForm.h"

#include <algorithm>

#include "model/AnimFields.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QSettings>
#include <QToolButton>
#include <QVBoxLayout>

namespace obc::ui {

namespace {
constexpr int kLabelWidth = 112;

QList<double> listOf(const QVariant &v)
{
    return v.value<QList<double>>();
}
} // namespace

QString assetName(const props::AssetRef &a)
{
    if (!a.name.isEmpty())
        return a.name;
    if (!a.uuid.isEmpty())
        return a.uuid;
    return a.object;
}

QString imageThumbnailKey(const props::AssetRef &a)
{
    // L§ "Thumbnails": the asset by uuid, else the image object or its pool path.
    if (!a.uuid.isEmpty())
        return a.uuid;
    if (a.object.startsWith(QLatin1String("BUILT_IN*IMAGE*")))
        return a.object; // a Live / Clip channel: its class icon
    if (a.object.startsWith(u'#'))
        return QStringLiteral("IMAGE*") + a.object;
    if (!a.object.isEmpty())
        return a.object.contains(u'*') ? a.object : QStringLiteral("IMAGE*") + a.object;
    return {};
}

QString assetInfo(const props::AssetRef &a)
{
    if (a.size.isValid() && !a.size.isEmpty())
        return QStringLiteral("%1 x %2").arg(a.size.width()).arg(a.size.height());
    return {};
}

EditorForm::EditorForm(props::PropertyModel *model, const QString &settingsKind, QWidget *parent)
    : QWidget(parent)
    , m_model(model)
    , m_kind(settingsKind)
{
    setObjectName(QStringLiteral("editorForm"));
    m_root = new QVBoxLayout(this);
    m_root->setContentsMargins(0, 0, 0, 0);
    m_root->setSpacing(3);
    connect(m_model, &props::PropertyModel::refreshed, this, &EditorForm::updateFromModel);
}

QVBoxLayout *EditorForm::currentLayout() const
{
    return m_layouts.isEmpty() ? m_root : m_layouts.last();
}

Section *EditorForm::beginSection(const QString &title, bool collapsedByDefault)
{
    auto *s = new Section(title, m_kind + u'/' + title, collapsedByDefault, this);
    currentLayout()->addWidget(s);
    m_layouts.append(s->body());
    return s;
}

Section *EditorForm::beginSwitchSection(const QString &title, const QString &switchKey, bool collapsedByDefault)
{
    Section *s = beginSection(title, collapsedByDefault);
    QCheckBox *sw = s->addSwitch();
    m_checks.insert(switchKey, sw);
    connect(sw, &QCheckBox::clicked, this, [this, switchKey](bool on) { commitValue(switchKey, on); });
    bind(switchKey, nullptr, [this, sw, switchKey] {
        const props::FieldValue v = m_model->value(switchKey);
        sw->setVisible(v.available || !m_model->hasData());
        if (v.mixed)
            sw->setCheckState(Qt::PartiallyChecked);
        else
            sw->setChecked(v.value.toBool());
        if (const props::FieldDef *f = m_model->field(switchKey))
            sw->setToolTip(f->label);
    });
    return s;
}

Section *EditorForm::beginSwitchSection(const QString &title, const QString &switchKey, const QString &onValue,
                                        const QString &offValue, bool collapsedByDefault)
{
    Section *s = beginSection(title, collapsedByDefault);
    QCheckBox *sw = s->addSwitch();
    m_checks.insert(switchKey, sw);
    connect(sw, &QCheckBox::clicked, this,
            [this, switchKey, onValue, offValue](bool on) { commitValue(switchKey, on ? onValue : offValue); });
    bind(switchKey, nullptr, [this, sw, switchKey, offValue] {
        const props::FieldValue v = m_model->value(switchKey);
        sw->setVisible(v.available || !m_model->hasData());
        if (v.mixed)
            sw->setCheckState(Qt::PartiallyChecked);
        else
            sw->setChecked(v.value.toString().trimmed() != offValue);
        if (const props::FieldDef *f = m_model->field(switchKey))
            sw->setToolTip(f->label);
    });
    return s;
}

void EditorForm::endSection()
{
    if (!m_layouts.isEmpty())
        m_layouts.removeLast();
}

void EditorForm::beginTabs(const QStringList &titles)
{
    if (m_tabBar)
        return; // one set of tabs per form
    m_tabBar = new Segmented(titles, this);
    m_tabBar->setObjectName(QStringLiteral("editorTabs"));
    currentLayout()->addWidget(m_tabBar);
    for (int i = 0; i < titles.size(); ++i) {
        auto *page = new QWidget(this);
        page->setObjectName(QStringLiteral("editorTabPage"));
        auto *l = new QVBoxLayout(page);
        l->setContentsMargins(0, 2, 0, 0);
        l->setSpacing(3);
        currentLayout()->addWidget(page);
        m_tabPages.append(page);
    }
    connect(m_tabBar, &Segmented::activated, this, [this](int i) {
        setCurrentTab(i);
        QSettings().setValue(QStringLiteral("props/tab/") + m_kind, i);
    });
    setCurrentTab(QSettings().value(QStringLiteral("props/tab/") + m_kind, 0).toInt());
}

void EditorForm::beginTab(int index)
{
    if (QWidget *page = m_tabPages.value(index))
        m_layouts.append(static_cast<QVBoxLayout *>(page->layout()));
}

void EditorForm::endTab()
{
    if (!m_layouts.isEmpty())
        m_layouts.removeLast();
}

void EditorForm::setCurrentTab(int index)
{
    if (!m_tabBar)
        return;
    m_tab = index >= 0 && index < m_tabPages.size() ? index : 0;
    m_tabBar->setCurrent(m_tab);
    for (int i = 0; i < m_tabPages.size(); ++i)
        m_tabPages[i]->setVisible(i == m_tab);
}

void EditorForm::addStretch()
{
    m_root->addStretch(1);
}

QLabel *EditorForm::addNote(const QString &text)
{
    auto *l = new QLabel(text, this);
    l->setObjectName(QStringLiteral("editorNote"));
    l->setWordWrap(true);
    currentLayout()->addWidget(l);
    return l;
}

void EditorForm::addKeyButton(QHBoxLayout *h, FieldLabel *label, const QStringList &keys)
{
    // Only in the application (a stage session is plugged in), ui §8.1.
    if (!KeyButton::stage())
        return;
    QList<const props::FieldDef *> defs;
    for (const QString &k : keys)
        if (const props::FieldDef *f = m_model->field(k); f && f->animatable())
            defs << f;
    if (defs.isEmpty()) {
        h->addSpacing(14 + h->spacing()); // keep the columns aligned
        return;
    }
    props::PropertyModel *model = m_model;
    auto *b = new KeyButton(
        [model, defs] {
            QList<anim::AnimField> out;
            for (const props::Target &t : model->targets())
                for (const anim::AnimField &a : anim::fieldsFor(t, defs))
                    if (!out.contains(a))
                        out << a;
            return out;
        },
        h->parentWidget());
    b->setLabel(label);
    h->addWidget(b, 0, Qt::AlignVCenter);
    for (const QString &k : keys)
        m_keyButtons.insert(k, b);
    connect(m_model, &props::PropertyModel::refreshed, b, &KeyButton::refresh);
}

int EditorForm::labelWidth() const
{
    // Wider forms show the long labels whole: about a third of the width, at most 180 px,
    // and never so wide that the widest row's fields would no longer fit.
    int content = 0;
    for (const auto &[row, label] : m_rowLabels)
        if (row && label && !row->isHidden())
            content = std::max(content, row->minimumSizeHint().width() - label->width());
    return std::clamp(std::min(width() * 36 / 100, width() - content - 8), kLabelWidth, 180);
}

void EditorForm::resizeEvent(QResizeEvent *e)
{
    QWidget::resizeEvent(e);
    const int w = labelWidth();
    for (const auto &[row, label] : std::as_const(m_rowLabels))
        if (label && label->width() != w)
            label->setFixedWidth(w);
}

QWidget *EditorForm::makeRow(const QString &label, const QString &key, QWidget *content, FieldLabel **labelOut,
                             const QStringList &animKeys)
{
    auto *row = new QWidget(this);
    auto *h = new QHBoxLayout(row);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(4);
    auto *l = new FieldLabel(label, row);
    l->setFixedWidth(labelWidth());
    m_rowLabels.append({row, l});
    h->addWidget(l);
    if (content)
        h->addWidget(content, 1);
    addKeyButton(h, l, animKeys.isEmpty() ? (key.isEmpty() ? QStringList() : QStringList{key}) : animKeys);
    if (!key.isEmpty()) {
        connect(l, &FieldLabel::resetRequested, this, [this, key, label] {
            m_model->resetToDefault({key}, QStringLiteral("Reset ") + label);
        });
    }
    if (labelOut)
        *labelOut = l;
    currentLayout()->addWidget(row);
    return row;
}

QWidget *EditorForm::addWidgetRow(const QString &label, QWidget *w, int indent)
{
    FieldLabel *l = nullptr;
    QWidget *row = makeRow(label, QString(), w, &l);
    if (indent)
        l->setIndent(indent);
    return row;
}

QString EditorForm::labelFor(const QString &key, const QString &label) const
{
    if (!label.isEmpty())
        return label;
    const props::FieldDef *f = m_model->field(key);
    return f ? f->label : key;
}

void EditorForm::bind(const QString &key, QWidget *row, std::function<void()> update)
{
    m_bindings.append({key, row, std::move(update)});
}

void EditorForm::setRelative(bool on)
{
    m_relative = on;
    updateFromModel();
}

void EditorForm::enableWhen(QWidget *row, std::function<bool()> pred)
{
    m_enableWhen.append({row, std::move(pred)});
}

void EditorForm::showWhen(QWidget *row, std::function<bool()> pred)
{
    m_showWhen.append({row, std::move(pred)});
}

// --- commit paths -----------------------------------------------------------

void EditorForm::commitValue(const QString &key, const QVariant &v)
{
    const props::FieldDef *f = m_model->field(key);
    if (!f)
        return;
    const bool numeric = f->kind == props::FieldKind::Float || f->kind == props::FieldKind::Int;
    if (m_relative && numeric) {
        m_model->commitRelative(key, v.toDouble(), f->gestureLabel());
    } else {
        QList<Write> writes;
        if (m_mapper)
            writes = m_mapper(key, v);
        else
            writes.append(Write{key, v});
        m_model->commit(writes, f->gestureLabel());
    }
    if (KeyButton *b = m_keyButtons.value(key))
        b->markUnkeyedChange(); // ui §8.4 (a no-op unless animated)
    emit edited();
    updateFromModel();
}

void EditorForm::dragBegin(const QString &key)
{
    m_dragKey = key;
    const props::FieldDef *f = m_model->field(key);
    m_model->beginGesture(f ? f->gestureLabel() : key);
}

void EditorForm::dragValue(const QString &key, const QVariant &v)
{
    const props::FieldDef *f = m_model->field(key);
    const bool numeric = f && (f->kind == props::FieldKind::Float || f->kind == props::FieldKind::Int);
    if (m_relative && numeric)
        m_model->gestureRelative(key, v.toDouble());
    else
    {
        QList<Write> writes;
        if (m_mapper)
            writes = m_mapper(key, v);
        else
            writes.append(Write{key, v});
        m_model->gestureValues(writes);
    }
}

void EditorForm::dragEnd()
{
    const bool changed = m_model->gestureOpened();
    m_model->endGesture();
    if (KeyButton *b = m_keyButtons.value(m_dragKey); b && changed)
        b->markUnkeyedChange();
    emit edited();
}

void EditorForm::connectNumber(NumberField *nf, const QString &key)
{
    nf->setLiveTyping(m_liveTyping);
    connect(nf, &NumberField::committed, this, [this, key](double v) {
        if (m_model->gestureActive()) { // the end of live typing, as addTextEdit
            dragValue(key, v);
            dragEnd();
        } else {
            commitValue(key, v);
        }
    });
    connect(nf, &NumberField::dragStarted, this, [this, key] { dragBegin(key); });
    connect(nf, &NumberField::dragged, this, [this, key](double v) { dragValue(key, v); });
    connect(nf, &NumberField::dragFinished, this, [this] { dragEnd(); });
    connect(nf, &NumberField::typed, this, [this, key](double v) {
        if (!m_model->gestureActive())
            dragBegin(key);
        dragValue(key, v);
    });
    connect(nf, &NumberField::typingCancelled, this, [this, key](double v) {
        dragValue(key, v);
        dragEnd();
    });
}

// --- rows --------------------------------------------------------------------

QWidget *EditorForm::addNumber(const QString &key, const QString &labelIn, const QString &suffix)
{
    const props::FieldDef *f = m_model->field(key);
    auto *nf = new NumberField(this);
    if (f) {
        nf->setFloat(f->kind == props::FieldKind::Float || (f->kind == props::FieldKind::Int && !f->integerDisplay));
        nf->setRange(f->min, f->max);
    }
    nf->setSuffix(suffix);
    m_numbers.insert(key, nf);
    const QString label = labelFor(key, labelIn);
    FieldLabel *l = nullptr;
    QWidget *row = makeRow(label, key, nf, &l);
    connectNumber(nf, key);
    bind(key, row, [this, key, nf, l] {
        const props::FieldValue v = m_model->value(key);
        if (m_relative) {
            nf->setValue(0);
        } else if (v.mixed) {
            nf->setMixed();
        } else if (v.available) {
            nf->setValue(v.value.toDouble());
        }
        l->setNonDefault(!m_relative && m_model->isNonDefault(key));
    });
    return row;
}

NumberField *EditorForm::boundNumber(const QString &key, QWidget *parent)
{
    auto *nf = new NumberField(parent);
    if (const props::FieldDef *f = m_model->field(key)) {
        nf->setFloat(f->kind == props::FieldKind::Float || !f->integerDisplay);
        nf->setRange(f->min, f->max);
    }
    m_numbers.insert(key, nf);
    connectNumber(nf, key);
    bind(QString(), nullptr, [this, key, nf] {
        const props::FieldValue v = m_model->value(key);
        if (m_relative)
            nf->setValue(0);
        else if (v.mixed)
            nf->setMixed();
        else if (v.available)
            nf->setValue(v.value.toDouble());
        nf->setEnabled(v.available || !m_model->hasData());
    });
    return nf;
}

QWidget *EditorForm::addCustomRow(const QString &label, QWidget *content, const QStringList &resetKeys,
                                  const QString &bindKey)
{
    FieldLabel *l = nullptr;
    QWidget *row = makeRow(label, QString(), content, &l, resetKeys);
    if (!resetKeys.isEmpty()) {
        connect(l, &FieldLabel::resetRequested, this, [this, resetKeys, label] {
            m_model->resetToDefault(resetKeys, QStringLiteral("Reset ") + label);
        });
    }
    bind(bindKey, bindKey.isEmpty() ? nullptr : row, [this, resetKeys, l] {
        bool nd = false;
        for (const QString &k : resetKeys)
            nd = nd || m_model->isNonDefault(k);
        l->setNonDefault(!m_relative && nd);
    });
    return row;
}

FieldLabel *EditorForm::axisLabel(const QString &text, const QString &key, QWidget *parent, const QString &resetLabel)
{
    auto *ax = new FieldLabel(text, parent);
    ax->setObjectName(QStringLiteral("axisLabel"));
    ax->setMinimumWidth(ax->sizeHint().width());
    const QString rl = resetLabel.isEmpty() ? QStringLiteral("Reset ") + text : resetLabel;
    connect(ax, &FieldLabel::resetRequested, this, [this, key, rl] { m_model->resetToDefault({key}, rl); });
    onUpdate([this, ax, key] { ax->setNonDefault(!m_relative && m_model->isNonDefault(key)); });
    return ax;
}

QWidget *EditorForm::addNumberRow(const QString &label, const QStringList &keys, const QStringList &axisLabels,
                                  const QString &resetLabel)
{
    auto *content = new QWidget(this);
    auto *h = new QHBoxLayout(content);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(3);
    QList<NumberField *> fields;
    for (int i = 0; i < keys.size(); ++i) {
        const QString key = keys[i];
        if (!axisLabels.value(i).isEmpty())
            h->addWidget(axisLabel(axisLabels[i], key, content, QStringLiteral("Reset %1 %2").arg(label, axisLabels[i])));
        auto *nf = new NumberField(content);
        if (const props::FieldDef *f = m_model->field(key)) {
            nf->setFloat(f->kind == props::FieldKind::Float || !f->integerDisplay);
            nf->setRange(f->min, f->max);
        }
        m_numbers.insert(key, nf);
        fields << nf;
        h->addWidget(nf, 1);
        connectNumber(nf, key);
    }
    FieldLabel *l = nullptr;
    QWidget *row = makeRow(label, QString(), content, &l, keys);
    const QString rl = resetLabel.isEmpty() ? QStringLiteral("Reset ") + label : resetLabel;
    connect(l, &FieldLabel::resetRequested, this, [this, keys, rl] { m_model->resetToDefault(keys, rl); });
    bind(keys.value(0), row, [this, keys, fields, l] {
        bool nonDefault = false;
        for (int i = 0; i < keys.size(); ++i) {
            const props::FieldValue v = m_model->value(keys[i]);
            if (m_relative)
                fields[i]->setValue(0);
            else if (v.mixed)
                fields[i]->setMixed();
            else if (v.available)
                fields[i]->setValue(v.value.toDouble());
            fields[i]->setEnabled(v.available || !m_model->hasData());
            nonDefault = nonDefault || m_model->isNonDefault(keys[i]);
        }
        l->setNonDefault(!m_relative && nonDefault);
    });
    return row;
}

QWidget *EditorForm::addFloats(const QString &key, const QStringList &axisLabels, const QString &labelIn)
{
    const props::FieldDef *f = m_model->field(key);
    const int n = f ? f->components : int(axisLabels.size());
    auto *content = new QWidget(this);
    auto *h = new QHBoxLayout(content);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(3);
    QList<NumberField *> fields;
    for (int i = 0; i < n; ++i) {
        FieldLabel *ax = nullptr;
        if (!axisLabels.value(i).isEmpty()) {
            ax = new FieldLabel(axisLabels[i], content);
            ax->setObjectName(QStringLiteral("axisLabel"));
            ax->setMinimumWidth(ax->sizeHint().width());
            h->addWidget(ax);
        }
        auto *nf = new NumberField(content);
        nf->setObjectName(QStringLiteral("%1[%2]").arg(key).arg(i)); // in-process automation (self-test)
        if (f)
            nf->setRange(f->min, f->max);
        fields << nf;
        h->addWidget(nf, 1);
        auto withComponent = [this, key, i, n](double v) {
            QList<double> cur = listOf(m_model->value(key).value);
            while (cur.size() < n)
                cur.append(0.0);
            cur[i] = v;
            return QVariant::fromValue(cur);
        };
        if (ax && f && f->def.isValid() && i < listOf(f->def).size()) {
            // One component back to its default (the row's label resets them all).
            const double d = listOf(f->def)[i];
            connect(ax, &FieldLabel::resetRequested, this, [this, key, withComponent, d] { commitValue(key, withComponent(d)); });
            onUpdate([this, ax, key, i, d] {
                const props::FieldValue v = m_model->value(key);
                const QList<double> vals = listOf(v.value);
                ax->setNonDefault(v.available && (v.mixed || (i < vals.size() && !qFuzzyCompare(1.0 + vals[i], 1.0 + d))));
            });
        }
        connect(nf, &NumberField::committed, this, [this, key, withComponent](double v) { commitValue(key, withComponent(v)); });
        connect(nf, &NumberField::dragStarted, this, [this, key] { dragBegin(key); });
        connect(nf, &NumberField::dragged, this, [this, key, withComponent](double v) { dragValue(key, withComponent(v)); });
        connect(nf, &NumberField::dragFinished, this, [this] { dragEnd(); });
    }
    if (f && n > 0)
        m_numbers.insert(key, fields.first());
    FieldLabel *l = nullptr;
    QWidget *row = makeRow(labelFor(key, labelIn), key, content, &l);
    bind(key, row, [this, key, fields, l] {
        const props::FieldValue v = m_model->value(key);
        const QList<double> vals = listOf(v.value);
        for (int i = 0; i < fields.size(); ++i) {
            if (v.mixed)
                fields[i]->setMixed();
            else if (i < vals.size())
                fields[i]->setValue(vals[i]);
        }
        l->setNonDefault(m_model->isNonDefault(key));
    });
    return row;
}

QWidget *EditorForm::addBool(const QString &key, const QString &labelIn)
{
    auto *cb = new QCheckBox(this);
    m_checks.insert(key, cb);
    FieldLabel *l = nullptr;
    QWidget *row = makeRow(labelFor(key, labelIn), key, cb, &l);
    connect(cb, &QCheckBox::clicked, this, [this, key, cb] {
        const bool on = cb->checkState() != Qt::Unchecked;
        cb->setTristate(false);
        cb->setChecked(on);
        commitValue(key, on);
    });
    bind(key, row, [this, key, cb, l] {
        const props::FieldValue v = m_model->value(key);
        if (v.mixed) {
            cb->setTristate(true);
            cb->setCheckState(Qt::PartiallyChecked);
        } else {
            cb->setTristate(false);
            cb->setChecked(v.value.toBool());
        }
        l->setNonDefault(m_model->isNonDefault(key));
    });
    return row;
}

QWidget *EditorForm::addLayerSet(const QString &key, const QString &labelIn, int layers)
{
    auto *content = new QWidget(this);
    auto *h = new QHBoxLayout(content);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(2);
    QList<QToolButton *> buttons;
    for (int i = 1; i <= layers; ++i) {
        auto *b = new QToolButton(content);
        b->setObjectName(QStringLiteral("layerToggle"));
        b->setText(QString::number(i));
        b->setToolTip(tr("Layer %1").arg(i));
        b->setCheckable(true);
        b->setFixedSize(20, 18);
        b->setFocusPolicy(Qt::NoFocus);
        h->addWidget(b);
        buttons << b;
    }
    h->addStretch(1);
    FieldLabel *l = nullptr;
    QWidget *row = makeRow(labelFor(key, labelIn), key, content, &l);
    for (QToolButton *b : std::as_const(buttons))
        connect(b, &QToolButton::clicked, this, [this, key, buttons] {
            QStringList on;
            for (int i = 0; i < buttons.size(); ++i)
                if (buttons[i]->isChecked())
                    on << QString::number(i + 1);
            commitValue(key, on.join(u' '));
        });
    bind(key, row, [this, key, buttons, l] {
        const props::FieldValue v = m_model->value(key);
        const QStringList set = v.mixed ? QStringList() : v.value.toString().split(u' ', Qt::SkipEmptyParts);
        for (int i = 0; i < buttons.size(); ++i)
            buttons[i]->setChecked(set.contains(QString::number(i + 1)));
        l->setNonDefault(m_model->isNonDefault(key));
    });
    return row;
}

QWidget *EditorForm::addCombo(const QString &key, const QString &labelIn)
{
    const props::FieldDef *f = m_model->field(key);
    auto *combo = new QComboBox(this);
    combo->setFocusPolicy(Qt::StrongFocus);
    if (f)
        for (const pv::EnumItem &it : f->items)
            combo->addItem(it.label, it.name);
    m_combos.insert(key, combo);
    FieldLabel *l = nullptr;
    QWidget *row = makeRow(labelFor(key, labelIn), key, combo, &l);
    connect(combo, &QComboBox::activated, this, [this, key, combo](int i) {
        commitValue(key, combo->itemData(i).toString());
    });
    bind(key, row, [this, key, combo, l] {
        const props::FieldValue v = m_model->value(key);
        if (combo->view() && combo->view()->isVisible())
            return; // the popup is open
        const QString name = v.value.toString();
        const int index = v.mixed ? -1 : combo->findData(name);
        // A value the list does not offer (a render sequence OBC does not draw): shown by its
        // readable name, and kept until the user picks an item.
        combo->setPlaceholderText(index < 0 && !v.mixed && !name.isEmpty() ? pv::readableEnum({name}).constFirst().label : QString());
        combo->setCurrentIndex(index);
        l->setNonDefault(m_model->isNonDefault(key));
    });
    return row;
}

QWidget *EditorForm::addEnumBool(const QString &key, const QString &onValue, const QString &offValue, const QString &labelIn)
{
    auto *cb = new QCheckBox(this);
    m_checks.insert(key, cb);
    FieldLabel *l = nullptr;
    QWidget *row = makeRow(labelFor(key, labelIn), key, cb, &l);
    connect(cb, &QCheckBox::clicked, this, [this, key, cb, onValue, offValue] {
        const bool on = cb->checkState() != Qt::Unchecked;
        cb->setTristate(false);
        cb->setChecked(on);
        commitValue(key, on ? onValue : offValue);
    });
    bind(key, row, [this, key, cb, l, onValue] {
        const props::FieldValue v = m_model->value(key);
        cb->setTristate(v.mixed);
        if (v.mixed)
            cb->setCheckState(Qt::PartiallyChecked);
        else
            cb->setChecked(v.value.toString() == onValue);
        l->setNonDefault(m_model->isNonDefault(key));
    });
    return row;
}

QWidget *EditorForm::addSegmented(const QString &key, const QString &labelIn)
{
    const props::FieldDef *f = m_model->field(key);
    QStringList labels;
    QStringList names;
    if (f)
        for (const pv::EnumItem &it : f->items) {
            labels << it.label;
            names << it.name;
        }
    auto *seg = new Segmented(labels, this);
    m_segments.insert(key, seg);
    FieldLabel *l = nullptr;
    QWidget *row = makeRow(labelFor(key, labelIn), key, seg, &l);
    connect(seg, &Segmented::activated, this, [this, key, names](int i) { commitValue(key, names.value(i)); });
    bind(key, row, [this, key, seg, names, l] {
        const props::FieldValue v = m_model->value(key);
        seg->setCurrent(v.mixed ? -1 : int(names.indexOf(v.value.toString())));
        l->setNonDefault(m_model->isNonDefault(key));
    });
    return row;
}

void EditorForm::colorGesture(const QString &key, ColorWell *well)
{
    // Live preview from the first change to OK; Cancel sends the original
    // inside the same bracket (P§2.2). The bracket opens at the first change.
    connect(well, &ColorWell::previewed, this, [this, key](const QList<double> &c) {
        if (!m_model->gestureActive()) {
            const props::FieldDef *f = m_model->field(key);
            m_model->beginGesture(f ? f->gestureLabel() : key);
        }
        m_model->gestureValue(key, QVariant::fromValue(c));
    });
    connect(well, &ColorWell::accepted, this, [this, key](const QList<double> &c) {
        if (m_model->gestureActive()) {
            m_model->gestureValue(key, QVariant::fromValue(c));
            m_model->endGesture();
        } else {
            m_model->commit(key, QVariant::fromValue(c));
        }
        emit edited();
    });
    connect(well, &ColorWell::cancelled, this, [this, key](const QList<double> &orig) {
        if (m_model->gestureActive()) {
            if (m_model->gestureOpened())
                m_model->gestureValue(key, QVariant::fromValue(orig));
            m_model->endGesture();
        }
        updateFromModel();
    });
}

QWidget *EditorForm::addColor(const QString &key, const QString &labelIn)
{
    const props::FieldDef *f = m_model->field(key);
    auto *well = new ColorWell(this);
    well->setAlphaEnabled(f ? f->alpha : true);
    m_colors.insert(key, well);
    FieldLabel *l = nullptr;
    QWidget *row = makeRow(labelFor(key, labelIn), key, well, &l);
    colorGesture(key, well);
    bind(key, row, [this, key, well, l] {
        const props::FieldValue v = m_model->value(key);
        if (v.mixed)
            well->setMixed();
        else if (v.available)
            well->setColor(listOf(v.value));
        l->setNonDefault(m_model->isNonDefault(key));
    });
    return row;
}

QWidget *EditorForm::addSwitchColor(const QString &switchKey, const QString &colorKey, const QString &labelIn, bool alpha)
{
    auto *content = new QWidget(this);
    auto *h = new QHBoxLayout(content);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(6);
    auto *cb = new QCheckBox(content);
    auto *well = new ColorWell(content);
    well->setAlphaEnabled(alpha);
    h->addWidget(cb);
    h->addWidget(well, 1);
    m_checks.insert(switchKey, cb);
    m_colors.insert(colorKey, well);
    const QString label = labelFor(colorKey, labelIn);
    FieldLabel *l = nullptr;
    QWidget *row = makeRow(label, QString(), content, &l, {colorKey});
    const QStringList keys{switchKey, colorKey};
    connect(l, &FieldLabel::resetRequested, this, [this, keys, label] { m_model->resetToDefault(keys, QStringLiteral("Reset ") + label); });
    connect(cb, &QCheckBox::clicked, this, [this, switchKey, cb] {
        const bool on = cb->checkState() != Qt::Unchecked;
        cb->setTristate(false);
        cb->setChecked(on);
        commitValue(switchKey, on);
    });
    colorGesture(colorKey, well);
    bind(switchKey, row, [this, switchKey, colorKey, cb, well, l] {
        const props::FieldValue on = m_model->value(switchKey), v = m_model->value(colorKey);
        cb->setTristate(on.mixed);
        if (on.mixed)
            cb->setCheckState(Qt::PartiallyChecked);
        else
            cb->setChecked(on.value.toBool());
        if (v.mixed)
            well->setMixed();
        else if (v.available)
            well->setColor(listOf(v.value));
        well->setEnabled(on.mixed || on.value.toBool());
        l->setNonDefault(m_model->isNonDefault(switchKey) || m_model->isNonDefault(colorKey));
    });
    return row;
}

QWidget *EditorForm::addLine(const QString &key, const QString &labelIn)
{
    auto *le = new QLineEdit(this);
    m_lines.insert(key, le);
    FieldLabel *l = nullptr;
    QWidget *row = makeRow(labelFor(key, labelIn), key, le, &l);
    connect(le, &QLineEdit::editingFinished, this, [this, key, le] {
        const props::FieldValue v = m_model->value(key);
        if (!v.mixed && v.value.toString() == le->text())
            return;
        commitValue(key, le->text());
    });
    bind(key, row, [this, key, le] {
        if (le->hasFocus())
            return;
        const props::FieldValue v = m_model->value(key);
        le->setPlaceholderText(v.mixed ? QStringLiteral("-") : QString());
        le->setText(v.mixed ? QString() : v.value.toString());
    });
    return row;
}

QWidget *EditorForm::addTextEdit(const QString &key, const QString &labelIn, int height)
{
    auto *te = new CommitTextEdit(this);
    te->setFixedHeight(height);
    // A text edit wants to grow; with a fixed height that made its row take every spare pixel
    // of the form, the box centred in a tall empty area. The row is as high as the box.
    te->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    FieldLabel *l = nullptr;
    QWidget *row = makeRow(labelFor(key, labelIn), key, te, &l);
    row->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    // The view follows every keystroke; focus-out or Ctrl+Enter closes the one undo step (P§8).
    connect(te, &CommitTextEdit::typed, this, [this, key](const QString &t) {
        if (!m_model->gestureActive())
            dragBegin(key);
        dragValue(key, t);
    });
    connect(te, &CommitTextEdit::commitRequested, this, [this, key](const QString &t) {
        if (m_model->gestureActive()) {
            dragValue(key, t);
            dragEnd();
        } else {
            commitValue(key, t);
        }
    });
    bind(key, row, [this, key, te] {
        const props::FieldValue v = m_model->value(key);
        te->setPlaceholderText(v.mixed ? QStringLiteral("-") : QString());
        te->setTextIfIdle(v.mixed ? QString() : v.value.toString());
    });
    return row;
}

QWidget *EditorForm::addReadOnly(const QString &key, const QString &labelIn)
{
    auto *lab = new QLabel(this);
    lab->setObjectName(QStringLiteral("readOnlyValue"));
    lab->setTextInteractionFlags(Qt::TextSelectableByMouse);
    lab->setWordWrap(true);
    QWidget *row = makeRow(labelFor(key, labelIn), key, lab, nullptr);
    bind(key, row, [this, key, lab] {
        const props::FieldValue v = m_model->value(key);
        lab->setText(v.mixed ? QStringLiteral("-") : v.value.toString().trimmed());
    });
    return row;
}

QWidget *EditorForm::addSlot(const QString &key, AssetSlot::Accept accept, const QString &labelIn)
{
    const props::FieldDef *f = m_model->field(key);
    const bool track = f && f->kind == props::FieldKind::TrackObject;
    auto *slot = new AssetSlot(accept, this);
    slot->setAcceptMediaChannels(accept == AssetSlot::Accept::Image); // Live / Clip / GFX channels (LI§2.1, GFX§1.5)
    QWidget *row = makeRow(labelFor(key, labelIn), key, slot, nullptr);
    connect(slot, &AssetSlot::assetDropped, this, [this, key](const QString &uuid, const QString &name) {
        props::AssetRef a;
        a.uuid = uuid;
        a.name = name;
        commitValue(key, QVariant::fromValue(a));
    });
    connect(slot, &AssetSlot::containerDropped, this, [this, key](int handle) {
        commitValue(key, QStringLiteral("#%1").arg(handle));
    });
    connect(slot, &AssetSlot::clearRequested, this, [this, key, track] {
        commitValue(key, track ? QVariant(QString()) : QVariant::fromValue(props::AssetRef{}));
    });
    bind(key, row, [this, key, slot, track, accept] {
        const props::FieldValue v = m_model->value(key);
        if (v.mixed) {
            slot->setMixed();
        } else if (track) {
            const QString t = v.value.toString();
            slot->setContent(t.section(u' ', 1).isEmpty() ? t : t.section(u' ', 1), t.section(u' ', 0, 0));
        } else {
            const props::AssetRef a = v.value.value<props::AssetRef>();
            slot->setContent(assetName(a), assetInfo(a));
            if (accept == AssetSlot::Accept::Image)
                slot->setThumbnailKey(imageThumbnailKey(a));
            slot->setAssetUuid(a.uuid);
        }
    });
    return row;
}

// --- update -----------------------------------------------------------------

void EditorForm::updateFromModel()
{
    const bool hasData = m_model->hasData();
    QHash<QWidget *, bool> visible;
    for (const Binding &b : std::as_const(m_bindings)) {
        if (b.row && !b.key.isEmpty()) {
            // Hide fields the engine reported missing (P§1.7).
            const bool v = !hasData || m_model->value(b.key).available;
            visible[b.row.data()] = visible.value(b.row.data(), false) || v;
        }
        if (b.update)
            b.update();
    }
    for (const auto &p : std::as_const(m_showWhen))
        if (p.first)
            visible[p.first.data()] = visible.value(p.first.data(), true) && p.second();
    for (auto it = visible.constBegin(); it != visible.constEnd(); ++it)
        it.key()->setVisible(it.value());
    for (const auto &p : std::as_const(m_enableWhen))
        if (p.first)
            p.first->setEnabled(p.second());
    for (const auto &fn : std::as_const(m_extraUpdates))
        fn();
}

bool EditorForm::isUserEditing() const
{
    if (m_model->gestureActive())
        return true;
    for (NumberField *n : m_numbers)
        if (n->isEditing())
            return true;
    for (ColorWell *c : m_colors)
        if (c->dialogOpen())
            return true;
    QWidget *fw = QApplication::focusWidget();
    if (fw && isAncestorOf(fw)) {
        if (auto *le = qobject_cast<QLineEdit *>(fw))
            return !le->isReadOnly();
        if (qobject_cast<QPlainTextEdit *>(fw))
            return true;
    }
    return false;
}

} // namespace obc::ui

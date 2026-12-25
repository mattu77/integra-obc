#include "ScenePathEdit.h"

#include "AssetPickerDialog.h"
#include "DatabaseSession.h"

#include "gh/GhRecords.h"

#include <QHBoxLayout>
#include <QLineEdit>
#include <QMenu>
#include <QPointer>
#include <QToolButton>

namespace obc::control {

namespace {
QString chooseTip(int type)
{
    return type == gh::ObjectType::Image ? QStringLiteral("Choose the image from the OBC Database")
                                         : QStringLiteral("Choose the scene from the OBC Database");
}
} // namespace

ScenePathEdit::ScenePathEdit(QWidget *parent)
    : QWidget(parent)
    , m_type(gh::ObjectType::Scene)
{
    auto *h = new QHBoxLayout(this);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(2);
    m_edit = new QLineEdit;
    h->addWidget(m_edit, 1);
    m_button = new QToolButton;
    m_button->setText(QStringLiteral("…"));
    m_button->setToolTip(chooseTip(m_type));
    h->addWidget(m_button);
    connect(m_edit, &QLineEdit::textEdited, this, &ScenePathEdit::edited);
    connect(m_edit, &QLineEdit::editingFinished, this, [this] {
        const QString t = m_edit->text().trimmed();
        if (t != m_lastChosen && !t.isEmpty()) {
            m_lastChosen = t;
            emit chosen(t);
        }
    });
    connect(m_button, &QToolButton::clicked, this, [this] {
        if (m_suggestions.isEmpty())
            browse();
    });
    updateButton();
}

void ScenePathEdit::setAssetType(int type)
{
    m_type = type;
    updateButton();
}

QString ScenePathEdit::text() const
{
    return m_edit->text();
}

void ScenePathEdit::setText(const QString &t)
{
    m_edit->setText(t);
    m_lastChosen = t.trimmed();
}

void ScenePathEdit::setPlaceholderText(const QString &t)
{
    m_edit->setPlaceholderText(t);
}

void ScenePathEdit::setSuggestions(const QList<QPair<QString, QString>> &s)
{
    m_suggestions = s;
    updateButton();
}

void ScenePathEdit::updateButton()
{
    if (m_suggestions.isEmpty()) {
        m_button->setMenu(nullptr);
        m_button->setPopupMode(QToolButton::DelayedPopup);
        m_button->setToolTip(chooseTip(m_type));
        return;
    }
    auto *menu = m_button->menu();
    if (!menu) {
        menu = new QMenu(m_button);
        m_button->setMenu(menu);
    }
    menu->clear();
    menu->addAction(QStringLiteral("Browse the database…"), this, &ScenePathEdit::browse);
    menu->addSeparator();
    menu->addSection(QStringLiteral("Scenes of the project's Scene Loaders and templates"));
    for (const auto &[label, scene] : std::as_const(m_suggestions)) {
        const QString path = scene;
        menu->addAction(QStringLiteral("%1 — %2").arg(scene, label), this, [this, path] {
            m_edit->setText(path);
            emit edited(path);
            m_lastChosen = path.trimmed();
            emit chosen(path);
        });
    }
    m_button->setPopupMode(QToolButton::InstantPopup);
    m_button->setToolTip(QStringLiteral("Choose the scene from the OBC Database or from a Scene Loader"));
}

void ScenePathEdit::browse()
{
    QPointer<ScenePathEdit> self(this);
    AssetPickerDialog::pick(m_db, window(), m_type, m_edit->text(), [self](const QString &path) {
        if (!self)
            return;
        self->m_edit->setText(path);
        emit self->edited(path);
        self->m_lastChosen = path.trimmed();
        emit self->chosen(path);
    });
}

} // namespace obc::control

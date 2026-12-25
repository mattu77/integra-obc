// A scene field of the Action editor (specs/control/README.md CT§6): the path is
// typed, or chosen with the "…" button from the OBC Database (AssetPickerDialog,
// logged in like the editor). With suggestions (the scenes of the project's Scene
// Loaders) the button opens a menu: "Browse the database…" and the suggestions.
// One widget for every scene field (Scene Loader, the Director's scene, templates)
// and, with the image type, for image fields (Image actions, template image fields).
#pragma once

#include <QPair>
#include <QWidget>

class QLineEdit;
class QToolButton;

namespace obc::control {

class DatabaseSession;

class ScenePathEdit : public QWidget
{
    Q_OBJECT
public:
    explicit ScenePathEdit(QWidget *parent = nullptr);

    // The database type picked (gh::ObjectType; default Scene).
    void setAssetType(int type);
    int assetType() const { return m_type; }

    QString text() const;
    void setText(const QString &t);
    void setPlaceholderText(const QString &t);
    void setDatabase(DatabaseSession *db) { m_db = db; }
    // {label, scene path} pairs offered in the button's menu.
    void setSuggestions(const QList<QPair<QString, QString>> &s);
    QLineEdit *lineEdit() const { return m_edit; }
    QToolButton *browseButton() const { return m_button; }
    // Opens the database picker (what the button or its first menu entry does).
    void browse();

signals:
    // The user changed the path (typing, the picker, a suggestion).
    void edited(const QString &text);
    // A scene was chosen: from the picker or a suggestion, or the typed path confirmed (Enter,
    // leaving the field) when it changed. Not on every key.
    void chosen(const QString &text);

private:
    QString m_lastChosen;
    void updateButton();

    QLineEdit *m_edit = nullptr;
    QToolButton *m_button = nullptr;
    DatabaseSession *m_db = nullptr;
    int m_type;
    QList<QPair<QString, QString>> m_suggestions;
};

} // namespace obc::control

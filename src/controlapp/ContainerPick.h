// Container paths in the Action editor (specs/control/README.md CT§4 `<C>`, CT§6
// "Container paths"): ContainerPathEdit = the name path typed by hand (`$Group$Title`,
// `Group/Title`) with a *Pick…* button; ContainerPickDialog = the scene's tree read
// from the Preview (else Program) renderer (SceneQueries::readTree), a container
// chosen there fills the path. The path is stored as a list of names.
#pragma once

#include "SceneQueries.h"

#include <QDialog>
#include <QStringList>
#include <QWidget>

class QLabel;
class QLineEdit;
class QPushButton;
class QTreeWidget;
class QTreeWidgetItem;

namespace obc::control {

class ContainerPathEdit : public QWidget
{
    Q_OBJECT
public:
    explicit ContainerPathEdit(QWidget *parent = nullptr);

    QStringList names() const;
    void setNames(const QStringList &names);
    void setPlaceholderText(const QString &t);
    QLineEdit *lineEdit() const { return m_edit; }
    QPushButton *pickButton() const { return m_pick; }

signals:
    void edited();        // typed by the user
    void pickRequested(); // the Pick… button

private:
    QLineEdit *m_edit = nullptr;
    QPushButton *m_pick = nullptr;
};

class ContainerPickDialog : public QDialog
{
    Q_OBJECT
public:
    // `current`: the field's names (selected when found). `markFunction`: containers
    // with this function plugin are shown in bold (a template's ControlObject).
    ContainerPickDialog(const SceneTree &tree, const QStringList &current, const QString &markFunction = {}, QWidget *parent = nullptr);

    QStringList pickedNames() const;
    // Selects the container of this name path; false when it is not in the tree.
    bool selectNames(const QStringList &names);
    QTreeWidget *tree() const { return m_tree; }

private:
    QTreeWidget *m_tree = nullptr;
    QLineEdit *m_filter = nullptr;
    QPushButton *m_ok = nullptr;
};

} // namespace obc::control

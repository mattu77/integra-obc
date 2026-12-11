// Engines & Channels (specs/control/README.md CT§2, §7): the engines (name, host,
// command port, enabled) and the channels (name, role Program / Preview / none,
// the engines that receive its commands).
#pragma once

#include "EngineSetup.h"

#include <QDialog>

class QListWidget;
class QTableWidget;
class QPushButton;

namespace obc::control {

class EnginesDialog : public QDialog
{
    Q_OBJECT
public:
    explicit EnginesDialog(const EngineSetup &setup, QWidget *parent = nullptr);
    EngineSetup setup() const;

private:
    void addEngineRow(const EngineDef &e);
    void addChannelRow(const ChannelDef &c);
    void showChannelEngines();
    void storeChannelEngines();
    void refreshEngineChoices();

    QTableWidget *m_engines = nullptr;
    QTableWidget *m_channels = nullptr;
    QListWidget *m_members = nullptr;
    QList<QStringList> m_channelEngines; // per channel row: engine ids
    int m_shownChannel = -1;
};

} // namespace obc::control

// A loaded class against the recorded catalogue of engine 5.3
// (specs/native/vectors/catalog/catalog-5.3.json; SKT A5): the formatted
// PARAMETER descriptor, DISPLAY_NAME, GUI_TYPE, TABS and the
// GET_BUILT_IN_GROUPS entry (folder, display name, engine tags).
#pragma once

#include "HostTypes.h"

#include <QJsonObject>
#include <QStringList>

namespace obc::pluginhost {

class RecordedCatalog
{
public:
    explicit RecordedCatalog(const QJsonObject &catalog);
    static RecordedCatalog fromFile(const QString &path);
    bool isValid() const { return !m_classes.isEmpty(); }
    bool knows(const ClassRecord &c) const { return m_classes.contains(c.catalogId()); }
    // Differences, one line each; empty when the class conforms or the catalogue does not know it.
    QStringList check(const ClassRecord &c) const;
    // The GET_BUILT_IN_GROUPS entry of a class: folder, display name, engine tags.
    QString groupEntry(const ClassRecord &c) const;
    static QString groupEntryOf(const ClassRecord &c); // the same, formatted from the class

private:
    QJsonObject m_classes;
    QJsonObject m_groups;
};

} // namespace obc::pluginhost

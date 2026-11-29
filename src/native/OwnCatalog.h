// OBC's own plugin catalogue, used when the recorded one is not compiled in
// (OBC_ENGINE_DATA off): the classes of the loaded plugin modules with the
// descriptors the plugin host formats, and a table of the built-in classes
// the native backend implements itself. A plugin OBC does not implement is
// not listed.
#pragma once

#include "Catalog.h"

namespace obc::native::own {

struct CatalogData {
    QList<PluginClass> classes;
    QHash<QString, QString> groups; // GET_BUILT_IN_GROUPS command → reply
    QString mocked;                 // GET_MOCKED_PLUGINS reply
    int moduleClasses = 0;          // how many of `classes` come from plugin modules
    int builtInClasses = 0;         // … and from the own table
};

// The six GET_BUILT_IN_GROUPS commands the catalogue answers, as sent.
QStringList groupCommands();

CatalogData buildCatalog();

} // namespace obc::native::own

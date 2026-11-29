// Developer dumps of the plugin SDK migration (Dumps.cpp).
#pragma once

#include <QStringList>

namespace dumps {
int meshDump(QStringList args);
int stateDump(QStringList args);
int framesDump(QStringList args);
int numericDump(QStringList args);
int passBench(QStringList args);
} // namespace dumps

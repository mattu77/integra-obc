// Where the user manual of Integra OBC is (docs/manual, built by cmake/Manual.cmake):
// the HTML pages with index.html, and the PDF next to them when it was installed.
//
// Looked for, in order: $OBC_MANUAL_DIR; <program>/../share/obc/manual (Linux, the Windows
// installer, the AppImage); <program>/../Resources/manual (a macOS application bundle);
// share/obc/manual in the generic data folders (XDG_DATA_DIRS: /usr/share, /usr/local/share,
// ~/.local/share — the Ubuntu 24.04 bundle package keeps its programs in /opt); the build
// tree's manual/ next to the program or one or two folders up.
#pragma once

#include <QString>
#include <QStringList>

namespace obc::manual {

// The folder holding index.html, or empty when no manual is installed.
QString manualDir();
// The PDF manual (integra-obc-manual*.pdf in the manual folder), or empty.
QString pdfPath();
// The folders manualDir() looks at, in order (for messages and tests).
QStringList candidateDirs();
// Forget the cached answer (tests that change OBC_MANUAL_DIR).
void resetCache();

} // namespace obc::manual

// Context help for the programs of Integra OBC: the help id of a widget (an anchor of the
// manual, HelpIds.h), the F1 key, and the Help menu entries "OBC Manual" and "Manual (PDF)".
#pragma once

#include "help/HelpIds.h"

#include <QString>

class QMenu;
class QWidget;

namespace obc::help {

class HelpViewer;

// The help id of `w` (a dock, a panel, a dialog, a window): one of HelpIds.h, never a
// literal (tests/tst_manual checks the sources).
void setHelpId(QWidget *w, const QString &id);
inline void setHelpId(QWidget *w, const char *id)
{
    setHelpId(w, QString::fromLatin1(id));
}
// The help id of `w` or of the nearest parent that has one; empty when none has.
QString helpIdAt(const QWidget *w);
// The id for F1 now: the focused widget's, else the active window's, else `fallback`.
QString currentHelpId(const QString &fallback);

// True when a manual is installed (ManualLocator).
bool manualAvailable();
// Opens the help viewer (one per program, created on first use) at the anchor `id`.
// False when no manual is installed.
bool open(const QString &id);
// Opens the PDF manual with the system's viewer; false when there is none.
bool openPdf();
// The viewer if it was opened (tests).
HelpViewer *viewer();

// F1 anywhere in the program opens the manual at currentHelpId(fallbackId). Nothing
// happens when no manual is installed, nor (with an empty fallbackId) in windows without
// a help id, such as the renderer's outputs. Call once, after the QApplication exists.
void installF1(const QString &fallbackId);

// Adds "OBC Manual" (F1, at `id`) and, when the PDF is installed, "Manual (PDF)" to
// `menu`. Nothing when no manual is installed (no entries that do nothing). Returns
// the number of entries added.
int addHelpActions(QMenu *menu, const QString &id);
inline int addHelpActions(QMenu *menu, const char *id)
{
    return addHelpActions(menu, QString::fromLatin1(id));
}

} // namespace obc::help

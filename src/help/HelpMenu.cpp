#include "HelpMenu.h"

#include "help/HelpViewer.h"
#include "help/ManualLocator.h"

#include <QApplication>
#include <QDesktopServices>
#include <QKeyEvent>
#include <QMenu>
#include <QPointer>
#include <QUrl>

namespace obc::help {

namespace {

constexpr char kProperty[] = "obcHelpId";

QPointer<HelpViewer> &viewerRef()
{
    static QPointer<HelpViewer> v;
    return v;
}

class F1Filter : public QObject
{
public:
    F1Filter(const QString &fallback, QObject *parent)
        : QObject(parent)
        , m_fallback(fallback)
    {
    }

protected:
    bool eventFilter(QObject *watched, QEvent *e) override
    {
        if (e->type() == QEvent::KeyPress) {
            auto *k = static_cast<QKeyEvent *>(e);
            if (k->key() == Qt::Key_F1 && k->modifiers() == Qt::NoModifier && !QApplication::activePopupWidget()) {
                const QString id = currentHelpId(m_fallback);
                if (!id.isEmpty() && manualAvailable()) {
                    open(id);
                    return true;
                }
            }
        }
        return QObject::eventFilter(watched, e);
    }

private:
    QString m_fallback;
};

} // namespace

void setHelpId(QWidget *w, const QString &id)
{
    if (w)
        w->setProperty(kProperty, id);
}

QString helpIdAt(const QWidget *w)
{
    for (; w; w = w->parentWidget()) {
        const QString id = w->property(kProperty).toString();
        if (!id.isEmpty())
            return id;
    }
    return {};
}

QString currentHelpId(const QString &fallback)
{
    QString id = helpIdAt(QApplication::focusWidget());
    if (id.isEmpty())
        id = helpIdAt(QApplication::activeWindow());
    return id.isEmpty() ? fallback : id;
}

bool manualAvailable()
{
    return !manual::manualDir().isEmpty();
}

bool open(const QString &id)
{
    const QString dir = manual::manualDir();
    if (dir.isEmpty())
        return false;
    QPointer<HelpViewer> &v = viewerRef();
    if (!v) {
        v = new HelpViewer;
        v->setAttribute(Qt::WA_DeleteOnClose, false);
        v->setAttribute(Qt::WA_QuitOnClose, false);
        if (!v->load(dir)) {
            delete v;
            return false;
        }
        // The program's icon for the window too.
        v->setWindowIcon(QApplication::windowIcon());
    }
    v->showAnchor(id);
    v->show();
    v->raise();
    v->activateWindow();
    return true;
}

bool openPdf()
{
    const QString pdf = manual::pdfPath();
    return !pdf.isEmpty() && QDesktopServices::openUrl(QUrl::fromLocalFile(pdf));
}

HelpViewer *viewer()
{
    return viewerRef();
}

void installF1(const QString &fallbackId)
{
    if (!qApp)
        return;
    qApp->installEventFilter(new F1Filter(fallbackId, qApp));
}

int addHelpActions(QMenu *menu, const QString &id)
{
    if (!menu || !manualAvailable())
        return 0;
    int n = 0;
    // F1 itself is the application-wide key of installF1 (context-sensitive); the menu
    // shows it and opens the program's page.
    QAction *manualAction = menu->addAction(QApplication::translate("Help", "OBC Manual") + QStringLiteral("\tF1"));
    manualAction->setObjectName(QStringLiteral("helpManualAction"));
    QObject::connect(manualAction, &QAction::triggered, menu, [id] { open(id); });
    ++n;
    if (!manual::pdfPath().isEmpty()) {
        QAction *pdf = menu->addAction(QApplication::translate("Help", "Manual (PDF)"));
        pdf->setObjectName(QStringLiteral("helpPdfAction"));
        QObject::connect(pdf, &QAction::triggered, menu, [] { openPdf(); });
        ++n;
    }
    return n;
}

} // namespace obc::help

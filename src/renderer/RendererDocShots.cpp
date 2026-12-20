// The pictures of the user manual (docs/manual/images/renderer-*.png): `obc-renderer
// --doc-shots <dir>`, run by tools/manual/shots.sh offscreen with a private configuration.
// The console window is made even on the offscreen platform, a few console commands are
// run in it and the window (a Qt grab of the widget, never a screen capture) is saved
// after each; then the renderer quits.
#include "RendererApp.h"

#include "console/Console.h"
#include "console/ConsoleWindow.h"

#include <QCoreApplication>
#include <QDir>
#include <QKeyEvent>
#include <QPointer>
#include <QTimer>

#include <cstdio>
#include <functional>
#include <memory>

namespace obc::renderer {

void RendererApp::saveDocShots()
{
    const QString dir = m_options.docShots;
    QDir().mkpath(dir);
    QPointer<RendererApp> self = this;
    if (!m_console) {
        std::fprintf(stderr, "doc-shots: no console window\n");
        requestExit();
        return;
    }
    console::ConsoleWindow *w = m_console.get();
    w->resize(w->width(), w->height() * 3 / 4);
    struct Step {
        int delayMs;
        std::function<void()> run;
    };
    auto steps = std::make_shared<QList<Step>>();
    auto save = [dir](const QString &name, QWidget *widget) {
        const QString file = QDir(dir).filePath(name + QStringLiteral(".png"));
        const bool ok = widget && widget->grab().save(file);
        // On stderr only: a log line would show in the next picture.
        std::fprintf(stderr, "doc-shots: %s %s\n", qPrintable(file), ok ? "saved" : "FAILED");
    };
    auto run = [w](const QStringList &lines) {
        for (const QString &l : lines)
            w->commands().execute(l);
    };
    auto type = [w](const QString &text, bool tab) {
        QWidget *input = w->inputLine();
        for (const QChar c : text) {
            QKeyEvent press(QEvent::KeyPress, 0, Qt::NoModifier, QString(c));
            QCoreApplication::sendEvent(input, &press);
        }
        if (tab) {
            // Ctrl+Tab: a plain Tab event sent to the widget would move the focus first.
            QKeyEvent press(QEvent::KeyPress, Qt::Key_Tab, Qt::ControlModifier);
            QCoreApplication::sendEvent(input, &press);
        }
    };
    auto clearInput = [w] {
        QKeyEvent esc(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
        QCoreApplication::sendEvent(w->inputLine(), &esc); // the completion off
        QCoreApplication::sendEvent(w->inputLine(), &esc); // the line empty
    };

    // The window with a few commands sent from it and their answers, one after the other.
    steps->append({0, [] { console::Log::instance().clear(); }});
    for (const char *c : {"send MAIN VERSION", "send MAIN IS_ON_AIR", "send MAIN*STARTUP_MODE GET", "send RENDERER*MAIN_LAYER GET_OBJECT",
                          "clients", "stats"})
        steps->append({300, [run, c] { run({QString::fromLatin1(c)}); }});
    steps->append({1000, [save, w] { save(QStringLiteral("renderer-console"), w); }});
    // The console's own commands (help).
    steps->append({0, [run] {
                       console::Log::instance().clear();
                       run({QStringLiteral("help")});
                   }});
    steps->append({800, [save, w] { save(QStringLiteral("renderer-console-help"), w); }});
    // The completion columns: `send MAIN*` and Tab (the window alone: the platform's notes
    // about the input line's new height are cleared before the picture).
    steps->append({0, [type, w] {
                       w->resize(w->width(), w->height() * 3 / 5);
                       console::Log::instance().clear();
                       type(QStringLiteral("send MAIN*"), true);
                   }});
    steps->append({300, [] { console::Log::instance().clear(); }});
    steps->append({500, [save, w, clearInput] {
                       save(QStringLiteral("renderer-console-completion"), w);
                       clearInput();
                   }});
    // The filter bar alone.
    steps->append({300, [save, w] { save(QStringLiteral("renderer-console-filter-bar"), w->filterBar()); }});

    auto next = std::make_shared<std::function<void(int)>>();
    *next = [self, steps, next](int i) {
        if (!self)
            return;
        if (i >= steps->size()) {
            std::fprintf(stderr, "doc-shots: done\n");
            self->requestExit();
            return;
        }
        QTimer::singleShot((*steps)[i].delayMs, self->m_console.get(), [self, steps, next, i] {
            if (!self)
                return;
            (*steps)[i].run();
            (*next)(i + 1);
        });
    };
    (*next)(0);
}

} // namespace obc::renderer

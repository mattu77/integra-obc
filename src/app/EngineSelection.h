// Which engine the editor uses and how it finds it (specs/native/split/
// lifecycle.md SL§3.1–§3.2): the `engine/` settings (host, port, launch
// policy, renderer binary, instance, extra arguments, auto-restart), the
// command line (`--engine <host>[:<port>] | spawn`) and `OBC_ENGINE`, the
// pre-QApplication probe of the engine with a plain socket (`MAIN VERSION`,
// `MAIN*OBC_CAPABILITIES GET`), and the Qt platform choice that follows from
// it on Linux (an engine without `view=surface` draws into an X11 window the
// editor embeds, so the editor must be an X11 client; otherwise Qt picks its
// native platform). No Qt application object is needed for any of this.
#pragma once

#include <QString>
#include <QStringList>

namespace obc {

struct EngineSelection {
    enum class Launch { Auto, Never, Always };
    enum class Mode { Connect, Spawn, None }; // the decision after the probe

    QString host = QStringLiteral("127.0.0.1");
    quint16 port = 6999;
    quint16 binaryPort = 0;           // 0: port − 1
    Launch launch = Launch::Auto;
    QString renderer;                 // engine/renderer ("" = next to the editor, then PATH)
    int instance = 1;
    QStringList args;                 // engine/args
    QString autoRestart = QStringLiteral("ask"); // ask | once | never (SL§6.3)
    bool ownedExternally = false;     // --renderer-owned-by-me (SL§3.4): we own a renderer we did not spawn
    bool obcOnly = false;             // engine/localRenderer, `--backend native` (SM§3): never Viz.exe
    // SL§3.2 step 2a [U 2026-12-21]: nothing chose the engine (no --engine, --launch, --backend,
    // OBC_ENGINE*, OBC_BACKEND; engine/launch = auto): a renderer that answers is not taken
    // without asking — the editor asks whether to use it or start a new one.
    bool askWhenFound = false;

    // The probe (SL§3.2 step 1).
    bool answered = false;            // something answered MAIN VERSION
    QString version;                  // after "Version: "
    QString capabilities;             // the token line ("" = none / the original engine)
    Mode mode = Mode::Connect;

    // QSettings "Integra"/"OBC Editor" group engine/, then OBC_ENGINE, then the
    // command line values (empty = not given). `launchWord`: auto | never | always.
    static EngineSelection load(const QString &engineTarget, const QString &launchWord);
    // The probe with a plain socket: connect (timeoutMs), `1 MAIN VERSION`,
    // `2 MAIN*OBC_CAPABILITIES GET`, both replies read; fills answered /
    // version / capabilities and decides `mode` from `launch`.
    void probe(int timeoutMs = 1000);
    // The decision after the probe (answered / capabilities / launch / obcOnly → mode).
    void decideMode();
    // SL§3.2 step 1: the Qt platform the probe result asks for on Linux
    // ("xcb" for an engine without view=surface, "" = let Qt pick).
    QString preferredPlatform() const;
    bool hasCapability(const QString &token) const;
    // "0.5" of "0.5.1" (the version check of SL§3.2 step 5).
    static QString majorMinor(const QString &version);
    QString describeMode() const;
    // What answered the probe, for the question of SL§3.2 step 2a: "OBC Renderer 0.1.17" or
    // "Viz Engine 5.3.0" (an engine without OBC capabilities).
    QString describeFound() const;
    // The answer "start a new renderer": a private one on free ports (launch = always).
    void chooseSpawn();
};

} // namespace obc

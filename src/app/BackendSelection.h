// The old engine choice `--backend viz|native` (specs/native/split/
// migration.md SM§3; backend.md NB§2.5 is superseded): the setting
// `backend/kind` (migrated once into the `engine/` group and removed), the
// flag `--backend`, the environment variable OBC_BACKEND (env > flag >
// setting). Since S5 there is one engine path (SA2): `viz` / `engine` means
// "only connect" (engine/launch = never toward the configured engine) and
// `native` means "a local obc-renderer" — connect when an OBC renderer
// answers on the configured port, otherwise spawn one (on free ports when
// another engine holds the port), never Viz.exe — with a one-time
// deprecation note in the log (SA25).
#pragma once

#include <QString>

#include <optional>

class QSettings;

namespace obc {
struct EngineSelection;
}

namespace obc::backendsel {

enum class Choice { ConnectOnly, LocalRenderer };

// "viz" / "engine" → ConnectOnly, "native" → LocalRenderer (any case); anything else → nullopt.
std::optional<Choice> parseChoice(const QString &word);
QString choiceName(Choice choice); // "viz" / "native"

// The precedence rule (env > flag > setting); nullopt: none of them names a choice
// (the default of SL§3.2: probe, else spawn).
std::optional<Choice> choose(const QString &env, const QString &flag, const QString &setting);

// SM§3: the old key `backend/kind` → `engine/localRenderer = true` (native) or
// `engine/launch = never` (viz, unless engine/launch is set); the old key is removed.
// Returns true when something was migrated.
bool migrateSettings(QSettings &settings);

// Applies a choice to the selection before the probe (ConnectOnly: launch never;
// LocalRenderer: obcOnly) and logs the one-time note for LocalRenderer.
void apply(Choice choice, EngineSelection &selection);
// The one-time log line of SA25 (once per process).
void noteDeprecatedNative();

// MAIN VERSION round trip on the engine's text port.
bool engineAnswers(const QString &host = QStringLiteral("127.0.0.1"), quint16 port = 6999, int msecs = 1000);

} // namespace obc::backendsel

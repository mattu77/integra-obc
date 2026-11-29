// The renderer's Live channel sources as configuration keys (specs/render/live-sources.md
// LS§4, an OBC extension): `CONFIGURATION*OBC_LIVEIN*<n>*<KEY>`, `…*OBC_LIVEIN*INACTIVE_MODE`
// and `CONFIGURATION*OBC_LIVEIN_DEVICES`. The interpreter forwards them to the control
// its host installed (obc-renderer: the sources and its configuration file; the
// in-process harness: sources without a file); without one they are not available.
#pragma once

#include <QString>

#include <optional>

namespace obc::native {

class LiveInputControl
{
public:
    virtual ~LiveInputControl() = default;
    // The value of `key` (after "CONFIGURATION*"), nullopt for an unknown key.
    virtual std::optional<QString> get(const QString &key) = 0;
    // Applies (and keeps) a value: empty when done, else the reason.
    virtual QString set(const QString &key, const QString &value) = 0;
};

} // namespace obc::native

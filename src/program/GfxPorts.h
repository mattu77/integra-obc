// The GFX ports (specs/render/gfx-channels.md GFX§4, §8.3): 32 command listeners, port P + n − 1
// for GFX channel n, speaking the 6100 protocol; every command is rewritten by prefix before it
// is executed so that a control application written for a renderer drives GFX channel n of the
// scene in the main layer. User decision 2026-11-20: the ports are on by default from 60000.
#pragma once

#include "server/CommandServer.h"

#include <QString>

namespace obc::program {

// GFX§4.3: the prefix table, first match wins, case-sensitive; the matched prefix is replaced,
// the rest kept. `n` = 1 … 32.
QString gfxPortRewrite(const QString &command, int n);

// The executor of the port of channel n: the rewrite, then the 6100 executor.
class GfxPortExecutor : public server::CommandExecutor
{
public:
    GfxPortExecutor(server::CommandExecutor *inner, int channel) : m_inner(inner), m_channel(channel) {}
    void clientConnected(const server::ClientInfo &i) override { m_inner->clientConnected(i); }
    void clientDisconnected(quint64 c) override { m_inner->clientDisconnected(c); }
    Outcome execute(quint64 client, const QString &command) override { return m_inner->execute(client, gfxPortRewrite(command, m_channel)); }
    void passDone() override { m_inner->passDone(); }
    int channel() const { return m_channel; }

private:
    server::CommandExecutor *m_inner;
    int m_channel;
};

// The default first port and the valid range of `communication.gfxPort` (P + 31 ≤ 65535).
constexpr int GfxPortDefault = 60000;
constexpr int GfxPortMax = 65504;

} // namespace obc::program

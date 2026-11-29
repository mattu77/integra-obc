// A display connector taken from the desktop for the renderer (specs/output/outputs.md
// OO§7): on Linux the Wayland compositor leases it (wp_drm_lease_device_v1) and hands over a
// DRM file descriptor on which the renderer sets the mode and flips frames itself. The
// compositor offers only connectors the kernel marks "non-desktop" (OO§7.2 says how a
// monitor gets that mark). The connection to the compositor is the lease's own (it does not
// depend on the Qt platform plugin, so a headless renderer can lease too).
//
// Other systems and builds without libwayland-client / libdrm: the functions report that
// display outputs are not available here.
#pragma once

#include <QList>
#include <QString>
#include <QStringList>

#include <memory>

namespace obc::output {

struct DisplayConnector {
    QString name;        // "DP-3"
    QString description; // the monitor, when known
    // leasable: offered by the compositor; desktop: connected and part of the desktop;
    // disconnected: nothing plugged in.
    QString state;
};

// Whether this build can lease displays at all.
bool displayLeaseAvailable();
// Every connector of the graphics cards with its state; `error` when the compositor cannot
// be asked (no Wayland session, no lease protocol).
QList<DisplayConnector> displayConnectors(QString *error = nullptr);

class DrmLease
{
public:
    ~DrmLease();
    // Leases `connectors` together (names of displayConnectors() in state leasable, all of one
    // graphics card): one file descriptor that owns them all, so they can be set and flipped in
    // one commit. Null with `error`.
    static std::unique_ptr<DrmLease> acquire(const QStringList &connectors, QString *error);
    int fd() const;
    QStringList connectors() const;
    // The kernel's id of a leased connector (0: not in this lease).
    quint32 connectorId(const QString &connector) const;
    // The connectors of `wanted` the compositor offers now.
    static QStringList offered(const QStringList &wanted);
    // The compositor took the lease back (the display returned to the desktop, was unplugged).
    bool revoked();

    struct Impl;

private:
    DrmLease();
    std::unique_ptr<Impl> m_impl;
};

} // namespace obc::output

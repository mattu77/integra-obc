#include "DrmLease.h"

#include "DisplayWin.h"

#include <QDir>
#include <QFile>
#include <QHash>

#if OBC_HAVE_DRM_LEASE
#include "drm-lease-v1-client.h"

#include <poll.h>
#include <unistd.h>
#include <wayland-client.h>
#endif

#ifndef OBC_HAVE_WIN_DISPLAY
#define OBC_HAVE_WIN_DISPLAY 0
#endif

namespace obc::output {

namespace {

// connector name → connected, from /sys/class/drm/card<N>-<name>/status.
[[maybe_unused]] QList<QPair<QString, bool>> sysfsConnectors()
{
    QList<QPair<QString, bool>> out;
    const QDir dir(QStringLiteral("/sys/class/drm"));
    for (const QString &entry : dir.entryList({QStringLiteral("card*-*")}, QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
        QFile f(dir.filePath(entry) + QStringLiteral("/status"));
        if (!f.open(QIODevice::ReadOnly))
            continue;
        out.append({entry.section(u'-', 1), f.readAll().trimmed() == "connected"});
    }
    return out;
}

} // namespace

#if OBC_HAVE_DRM_LEASE

namespace {

struct Offered {
    wp_drm_lease_connector_v1 *object = nullptr;
    QString name, description;
    quint32 id = 0;
    bool withdrawn = false;
};

// One connection to the compositor with its lease device(s) and their offers.
struct Session {
    wl_display *display = nullptr;
    wl_registry *registry = nullptr;
    QList<wp_drm_lease_device_v1 *> devices;
    QList<Offered *> offers;
    QHash<wp_drm_lease_connector_v1 *, wp_drm_lease_device_v1 *> owner;
    wp_drm_lease_v1 *lease = nullptr;
    int leaseFd = -1;
    bool finished = false;

    ~Session()
    {
        if (leaseFd >= 0)
            ::close(leaseFd);
        if (lease)
            wp_drm_lease_v1_destroy(lease);
        for (Offered *o : std::as_const(offers)) {
            wp_drm_lease_connector_v1_destroy(o->object);
            delete o;
        }
        for (wp_drm_lease_device_v1 *d : std::as_const(devices))
            wp_drm_lease_device_v1_release(d);
        if (registry)
            wl_registry_destroy(registry);
        if (display) {
            wl_display_flush(display);
            wl_display_disconnect(display);
        }
    }
    bool connect(QString *error);
};

void connName(void *data, wp_drm_lease_connector_v1 *, const char *name) { static_cast<Offered *>(data)->name = QString::fromUtf8(name); }
void connDescription(void *data, wp_drm_lease_connector_v1 *, const char *text) { static_cast<Offered *>(data)->description = QString::fromUtf8(text); }
void connId(void *data, wp_drm_lease_connector_v1 *, uint32_t id) { static_cast<Offered *>(data)->id = id; }
void connDone(void *, wp_drm_lease_connector_v1 *) {}
void connWithdrawn(void *data, wp_drm_lease_connector_v1 *) { static_cast<Offered *>(data)->withdrawn = true; }
const wp_drm_lease_connector_v1_listener kConnectorListener = {connName, connDescription, connId, connDone, connWithdrawn};

void devFd(void *, wp_drm_lease_device_v1 *, int32_t fd) { ::close(fd); } // the non-master fd: not needed
void devConnector(void *data, wp_drm_lease_device_v1 *dev, wp_drm_lease_connector_v1 *c)
{
    auto *s = static_cast<Session *>(data);
    auto *o = new Offered;
    o->object = c;
    s->offers << o;
    s->owner.insert(c, dev);
    wp_drm_lease_connector_v1_add_listener(c, &kConnectorListener, o);
}
void devDone(void *, wp_drm_lease_device_v1 *) {}
void devReleased(void *, wp_drm_lease_device_v1 *) {}
const wp_drm_lease_device_v1_listener kDeviceListener = {devFd, devConnector, devDone, devReleased};

void leaseFd(void *data, wp_drm_lease_v1 *, int32_t fd) { static_cast<Session *>(data)->leaseFd = fd; }
void leaseFinished(void *data, wp_drm_lease_v1 *) { static_cast<Session *>(data)->finished = true; }
const wp_drm_lease_v1_listener kLeaseListener = {leaseFd, leaseFinished};

void global(void *data, wl_registry *registry, uint32_t name, const char *interface, uint32_t)
{
    auto *s = static_cast<Session *>(data);
    if (qstrcmp(interface, wp_drm_lease_device_v1_interface.name) == 0) {
        auto *dev = static_cast<wp_drm_lease_device_v1 *>(wl_registry_bind(registry, name, &wp_drm_lease_device_v1_interface, 1));
        wp_drm_lease_device_v1_add_listener(dev, &kDeviceListener, s);
        s->devices << dev;
    }
}
void globalRemove(void *, wl_registry *, uint32_t) {}
const wl_registry_listener kRegistryListener = {global, globalRemove};

bool Session::connect(QString *error)
{
    display = wl_display_connect(nullptr);
    if (!display) {
        if (error)
            *error = QStringLiteral("no Wayland session to lease a display from (WAYLAND_DISPLAY)");
        return false;
    }
    registry = wl_display_get_registry(display);
    wl_registry_add_listener(registry, &kRegistryListener, this);
    // The globals, then the devices' connectors, then the connectors' names.
    for (int i = 0; i < 3; ++i)
        if (wl_display_roundtrip(display) < 0) {
            if (error)
                *error = QStringLiteral("the connection to the Wayland compositor failed");
            return false;
        }
    if (devices.isEmpty()) {
        if (error)
            *error = QStringLiteral("the compositor does not lease displays (no wp_drm_lease_device_v1)");
        return false;
    }
    return true;
}

} // namespace

struct DrmLease::Impl {
    Session session;
    QHash<QString, quint32> ids;
    QStringList names;
};

bool displayLeaseAvailable()
{
    return true;
}

QList<DisplayConnector> displayConnectors(QString *error)
{
    QList<DisplayConnector> out;
    Session s;
    QString e;
    const bool ok = s.connect(&e);
    if (!ok && error)
        *error = e;
    QHash<QString, QString> offered;
    for (const Offered *o : std::as_const(s.offers))
        if (!o->withdrawn)
            offered.insert(o->name, o->description);
    for (const auto &c : sysfsConnectors()) {
        DisplayConnector d;
        d.name = c.first;
        d.description = offered.value(c.first);
        d.state = offered.contains(c.first) ? QStringLiteral("leasable") : c.second ? QStringLiteral("desktop") : QStringLiteral("disconnected");
        out << d;
    }
    return out;
}

DrmLease::DrmLease() : m_impl(std::make_unique<Impl>()) {}
DrmLease::~DrmLease() = default;

QStringList DrmLease::offered(const QStringList &wanted)
{
    QStringList out;
    Session s;
    if (!s.connect(nullptr))
        return out;
    for (const Offered *o : std::as_const(s.offers))
        if (!o->withdrawn && wanted.contains(o->name))
            out << o->name;
    return out;
}

std::unique_ptr<DrmLease> DrmLease::acquire(const QStringList &connectors, QString *error)
{
    std::unique_ptr<DrmLease> lease(new DrmLease);
    Session &s = lease->m_impl->session;
    if (!s.connect(error))
        return {};
    QList<Offered *> want;
    for (const QString &connector : connectors) {
        Offered *found = nullptr;
        for (Offered *o : std::as_const(s.offers))
            if (o->name == connector && !o->withdrawn)
                found = o;
        if (!found) {
            if (error)
                *error = QStringLiteral("%1 is not offered for lease (it is part of the desktop or not connected)").arg(connector);
            return {};
        }
        if (!want.isEmpty() && s.owner.value(found->object) != s.owner.value(want.first()->object)) {
            if (error)
                *error = QStringLiteral("%1 and %2 are on different graphics cards: they cannot be flipped together").arg(want.first()->name, connector);
            return {};
        }
        want << found;
    }
    if (want.isEmpty()) {
        if (error)
            *error = QStringLiteral("no connector to lease");
        return {};
    }
    wp_drm_lease_request_v1 *request = wp_drm_lease_device_v1_create_lease_request(s.owner.value(want.first()->object));
    for (Offered *o : std::as_const(want))
        wp_drm_lease_request_v1_request_connector(request, o->object);
    s.lease = wp_drm_lease_request_v1_submit(request);
    wp_drm_lease_v1_add_listener(s.lease, &kLeaseListener, &s);
    for (int i = 0; i < 5 && s.leaseFd < 0 && !s.finished; ++i)
        if (wl_display_roundtrip(s.display) < 0)
            break;
    if (s.leaseFd < 0) {
        if (error)
            *error = QStringLiteral("the compositor refused the lease of %1 (already leased?)").arg(connectors.join(QStringLiteral(", ")));
        return {};
    }
    for (Offered *o : std::as_const(want)) {
        lease->m_impl->ids.insert(o->name, o->id);
        lease->m_impl->names << o->name;
    }
    return lease;
}

int DrmLease::fd() const
{
    return m_impl->session.leaseFd;
}

QStringList DrmLease::connectors() const
{
    return m_impl->names;
}

quint32 DrmLease::connectorId(const QString &connector) const
{
    return m_impl->ids.value(connector);
}

bool DrmLease::revoked()
{
    Session &s = m_impl->session;
    if (s.finished)
        return true;
    // Pending events without blocking.
    wl_display_flush(s.display);
    if (wl_display_prepare_read(s.display) == 0) {
        pollfd p{wl_display_get_fd(s.display), POLLIN, 0};
        if (::poll(&p, 1, 0) > 0) {
            if (wl_display_read_events(s.display) < 0)
                return true;
        } else {
            wl_display_cancel_read(s.display);
        }
    }
    if (wl_display_dispatch_pending(s.display) < 0)
        return true; // the compositor went away: so did the lease
    return s.finished;
}

#else // !OBC_HAVE_DRM_LEASE

struct DrmLease::Impl {};

#if OBC_HAVE_WIN_DISPLAY
// Windows (OO§7.8): the displays come from DisplayWin; there is no lease object.
bool displayLeaseAvailable()
{
    return true;
}

QList<DisplayConnector> displayConnectors(QString *error)
{
    return winDisplayConnectors(error);
}
#else
bool displayLeaseAvailable()
{
    return false;
}

QList<DisplayConnector> displayConnectors(QString *error)
{
    if (error)
        *error = QStringLiteral("display outputs are not available in this build (Linux with libwayland-client and libdrm)");
    return {};
}
#endif

DrmLease::DrmLease() = default;
DrmLease::~DrmLease() = default;
std::unique_ptr<DrmLease> DrmLease::acquire(const QStringList &, QString *error)
{
    if (error)
        *error = QStringLiteral("display outputs are not available in this build (Linux with libwayland-client and libdrm)");
    return {};
}
int DrmLease::fd() const { return -1; }
QStringList DrmLease::connectors() const { return {}; }
quint32 DrmLease::connectorId(const QString &) const { return 0; }
QStringList DrmLease::offered(const QStringList &) { return {}; }
bool DrmLease::revoked() { return true; }

#endif

} // namespace obc::output

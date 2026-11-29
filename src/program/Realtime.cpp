#include "Realtime.h"

#include <QDir>
#include <QFile>
#include <QtAlgorithms>
#include <QStringList>

#if defined(__linux__)
#include <pthread.h>
#include <sched.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif

#ifdef _WIN32
#include <windows.h>
#include <avrt.h>
#include <devpropdef.h>
#include <setupapi.h>
#endif

namespace obc::program {

namespace {

#if defined(__linux__)
bool setNice(int nice)
{
    const pid_t tid = pid_t(syscall(SYS_gettid));
    return setpriority(PRIO_PROCESS, id_t(tid), nice) == 0;
}

QString readLine(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    return QString::fromLatin1(f.readLine()).trimmed();
}
#endif

#ifdef _WIN32
// The NUMA node of the first present display adapter that reports one; -1 if none does
// (the Microsoft Basic Display Adapter does not).
int gpuNumaNode()
{
    static const GUID displayClass = {0x4d36e968, 0xe325, 0x11ce, {0xbf, 0xc1, 0x08, 0x00, 0x2b, 0xe1, 0x03, 0x18}};
    static const DEVPROPKEY numaNode = {{0x540b947e, 0x8b40, 0x45bc, {0xa8, 0xa2, 0x6a, 0x0b, 0x89, 0x4c, 0xbd, 0xa2}}, 3}; // DEVPKEY_Device_Numa_Node
    const HDEVINFO devices = ::SetupDiGetClassDevsW(&displayClass, nullptr, nullptr, DIGCF_PRESENT);
    if (devices == INVALID_HANDLE_VALUE)
        return -1;
    int node = -1;
    SP_DEVINFO_DATA device{};
    device.cbSize = sizeof device;
    for (DWORD i = 0; node < 0 && ::SetupDiEnumDeviceInfo(devices, i, &device); ++i) {
        DEVPROPTYPE type = 0;
        ULONG value = 0;
        if (::SetupDiGetDevicePropertyW(devices, &device, &numaNode, &type, reinterpret_cast<PBYTE>(&value), sizeof value, nullptr, 0)
            && type == DEVPROP_TYPE_UINT32)
            node = int(value);
    }
    ::SetupDiDestroyDeviceInfoList(devices);
    return node;
}
#endif

} // namespace

QString applyThreadRole(ThreadRole role)
{
#if defined(__linux__)
    switch (role) {
    case ThreadRole::Render: {
        sched_param p{};
        p.sched_priority = 10;
        if (pthread_setschedparam(pthread_self(), SCHED_FIFO, &p) == 0)
            return QStringLiteral("SCHED_FIFO 10");
        if (setNice(-10))
            return QStringLiteral("nice -10 (SCHED_FIFO refused: RLIMIT_RTPRIO / rtkit)");
        return QStringLiteral("normal priority (SCHED_FIFO and nice -10 refused)");
    }
    case ThreadRole::Interpreter:
        return setNice(-5) ? QStringLiteral("nice -5") : QStringLiteral("normal priority (nice -5 refused)");
    case ThreadRole::Io:
        return QStringLiteral("normal priority");
    case ThreadRole::Worker:
        return setNice(5) ? QStringLiteral("nice +5") : QStringLiteral("normal priority");
    case ThreadRole::Background:
        return setNice(10) ? QStringLiteral("nice +10") : QStringLiteral("normal priority");
    }
    return {};
#elif defined(_WIN32)
    const auto set = [](int priority, const char *name) {
        return ::SetThreadPriority(::GetCurrentThread(), priority) ? QString::fromLatin1(name)
                                                                   : QStringLiteral("normal priority (SetThreadPriority refused)");
    };
    switch (role) {
    case ThreadRole::Render: {
        // MMCSS: real-time class without administrator rights; the service keeps a share of
        // the CPU for everything else, so a busy render thread cannot starve the driver.
        DWORD index = 0;
        if (::AvSetMmThreadCharacteristicsW(L"Pro Audio", &index))
            return QStringLiteral("MMCSS Pro Audio");
        return set(THREAD_PRIORITY_HIGHEST, "highest priority (MMCSS refused)");
    }
    case ThreadRole::Interpreter:
        return set(THREAD_PRIORITY_ABOVE_NORMAL, "above normal priority");
    case ThreadRole::Io:
        return QStringLiteral("normal priority");
    case ThreadRole::Worker:
        return set(THREAD_PRIORITY_BELOW_NORMAL, "below normal priority");
    case ThreadRole::Background:
        return set(THREAD_PRIORITY_LOWEST, "lowest priority");
    }
    return {};
#else
    Q_UNUSED(role);
    return QStringLiteral("normal priority (no thread roles on this platform)");
#endif
}

QString pinToGpuNode()
{
#if defined(__linux__)
    const QDir drm(QStringLiteral("/sys/class/drm"));
    const QStringList nodes = drm.entryList({QStringLiteral("renderD*")}, QDir::Dirs | QDir::System, QDir::Name);
    if (nodes.isEmpty())
        return {};
    const QString node = readLine(drm.filePath(nodes.first() + QStringLiteral("/device/numa_node")));
    bool ok = false;
    const int n = node.toInt(&ok);
    if (!ok || n < 0)
        return {};
    const QString list = readLine(QStringLiteral("/sys/devices/system/node/node%1/cpulist").arg(n));
    if (list.isEmpty())
        return {};
    cpu_set_t set;
    CPU_ZERO(&set);
    int count = 0;
    for (const QString &range : list.split(u',', Qt::SkipEmptyParts)) {
        const QStringList ab = range.split(u'-');
        const int a = ab.value(0).toInt(), b = ab.size() > 1 ? ab[1].toInt() : a;
        for (int c = a; c <= b && c < CPU_SETSIZE; ++c) {
            CPU_SET(c, &set);
            ++count;
        }
    }
    if (!count || pthread_setaffinity_np(pthread_self(), sizeof set, &set) != 0)
        return {};
    return QStringLiteral("NUMA node %1 (%2 CPUs: %3)").arg(n).arg(count).arg(list);
#elif defined(_WIN32)
    const int n = gpuNumaNode();
    if (n < 0)
        return {};
    GROUP_AFFINITY node{};
    if (!::GetNumaNodeProcessorMaskEx(USHORT(n), &node) || !node.Mask || !::SetThreadGroupAffinity(::GetCurrentThread(), &node, nullptr))
        return {};
    // Memory needs no call here: Windows allocates on the node of the touching thread.
    return QStringLiteral("NUMA node %1 (%2 CPUs, group %3)").arg(n).arg(qPopulationCount(quint64(node.Mask))).arg(node.Group);
#else
    return {};
#endif
}

} // namespace obc::program

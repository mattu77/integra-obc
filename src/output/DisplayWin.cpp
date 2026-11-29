#include "DisplayWin.h"

#if OBC_HAVE_WIN_DISPLAY

#include <windows.h>

#include <d3d11_4.h>
#include <dxgi1_2.h>
#include <inspectable.h>
#include <unknwn.h>

#include <winrt/Windows.Devices.Display.Core.h>
#include <winrt/Windows.Devices.Display.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Foundation.Numerics.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Graphics.DirectX.Direct3D11.h>
#include <winrt/Windows.Graphics.DirectX.h>
#include <winrt/Windows.Graphics.h>

#include <array>
#include <cmath>
#include <cstring>
#include <vector>

namespace obc::output {

using namespace winrt;
using namespace winrt::Windows::Devices::Display;
using namespace winrt::Windows::Devices::Display::Core;
using namespace winrt::Windows::Graphics;
using namespace winrt::Windows::Graphics::DirectX;

namespace {

// The display device's way to share its pictures and fences with Direct3D
// (Windows.Devices.Display.Core.Interop.h of the Windows SDK; declared here because that
// header is not usable with every compiler).
struct IObcDisplayDeviceInterop : ::IUnknown {
    virtual HRESULT STDMETHODCALLTYPE CreateSharedHandle(::IInspectable *object, const SECURITY_ATTRIBUTES *security, DWORD access, HSTRING name,
                                                         HANDLE *handle) = 0;
    virtual HRESULT STDMETHODCALLTYPE OpenSharedHandle(HANDLE handle, IID iid, void **object) = 0;
};
const GUID kDisplayDeviceInterop = {0x64338358, 0x366a, 0x471b, {0xbd, 0x56, 0xdd, 0x8e, 0xf4, 0x8e, 0x43, 0x9b}};

template<typename T>
struct Com {
    T *p = nullptr;
    Com() = default;
    Com(const Com &) = delete;
    Com &operator=(const Com &) = delete;
    Com(Com &&other) noexcept : p(other.p) { other.p = nullptr; }
    ~Com() { reset(); }
    void reset()
    {
        if (p)
            p->Release();
        p = nullptr;
    }
    T *operator->() const { return p; }
    explicit operator bool() const { return p != nullptr; }
};

// WinRT on this thread for the object's life. A thread that already has another apartment
// (Qt's GUI thread) keeps it.
struct Apartment {
    bool mine = false;
    Apartment()
    {
        try {
            init_apartment(apartment_type::multi_threaded);
            mine = true;
        } catch (const hresult_error &) {
        }
    }
    ~Apartment()
    {
        if (mine)
            uninit_apartment();
    }
};

QString text(const hstring &s)
{
    return QString::fromWCharArray(s.c_str(), int(s.size()));
}

QString hrText(HRESULT hr)
{
    return QStringLiteral("0x%1").arg(quint32(hr), 8, 16, QLatin1Char('0'));
}

QString errorText(const hresult_error &e)
{
    const QString m = text(e.message()).trimmed();
    return m.isEmpty() ? hrText(e.code()) : QStringLiteral("%1 (%2)").arg(m, hrText(e.code()));
}

QString connectorKind(DisplayMonitorPhysicalConnectorKind k)
{
    switch (k) {
    case DisplayMonitorPhysicalConnectorKind::HD15: return QStringLiteral("VGA");
    case DisplayMonitorPhysicalConnectorKind::Dvi: return QStringLiteral("DVI");
    case DisplayMonitorPhysicalConnectorKind::Hdmi: return QStringLiteral("HDMI");
    case DisplayMonitorPhysicalConnectorKind::DisplayPort: return QStringLiteral("DP");
    case DisplayMonitorPhysicalConnectorKind::Sdi: return QStringLiteral("SDI");
    case DisplayMonitorPhysicalConnectorKind::Lvds: return QStringLiteral("LVDS");
    default: return QStringLiteral("OUT");
    }
}

struct Named {
    DisplayTarget target{nullptr};
    DisplayConnector info;
};

QList<Named> listTargets(const DisplayManager &manager)
{
    QList<Named> out;
    QStringList names;
    for (const DisplayTarget &t : manager.GetCurrentTargets()) {
        Named n;
        n.target = t;
        DisplayMonitor monitor{nullptr};
        try {
            monitor = t.TryGetMonitor();
        } catch (const hresult_error &) {
        }
        QString name = QStringLiteral("%1-%2").arg(monitor ? connectorKind(monitor.PhysicalConnector()) : QStringLiteral("OUT")).arg(t.AdapterRelativeId());
        for (int again = 2; names.contains(name); ++again) // the same id on a second graphics card
            name = QStringLiteral("%1-%2-%3").arg(name.section(u'-', 0, 0)).arg(t.AdapterRelativeId()).arg(again);
        names << name;
        n.info.name = name;
        n.info.description = monitor ? text(monitor.DisplayName()) : QString();
        if (!t.IsConnected() || !monitor)
            n.info.state = QStringLiteral("disconnected");
        else
            n.info.state = int(t.UsageKind()) == 0 /* a standard monitor */ ? QStringLiteral("desktop") : QStringLiteral("leasable");
        out << n;
    }
    return out;
}

QString managerError(DisplayManagerResult r, HRESULT extended)
{
    switch (r) {
    case DisplayManagerResult::TargetAccessDenied:
        return QStringLiteral("Windows does not hand the display over (it is part of the desktop, or another program has it)");
    case DisplayManagerResult::TargetStale: return QStringLiteral("the display changed while it was being taken");
    case DisplayManagerResult::RemoteSessionNotSupported: return QStringLiteral("displays cannot be taken in a remote session");
    default: return QStringLiteral("Windows refused the display (%1)").arg(hrText(extended));
    }
}

double rateHz(const DisplayPresentationRate &r)
{
    if (!r.VerticalSyncRate.Denominator)
        return 0;
    return double(r.VerticalSyncRate.Numerator) / double(r.VerticalSyncRate.Denominator) / double(std::max(1, int(r.VerticalSyncsPerPresentation)));
}

struct Head {
    DisplayTarget target{nullptr};
    DisplaySource source{nullptr};
    std::array<DisplaySurface, 2> surfaces{DisplaySurface{nullptr}, DisplaySurface{nullptr}};
    std::array<DisplayScanout, 2> scanouts{DisplayScanout{nullptr}, DisplayScanout{nullptr}};
    std::array<Com<ID3D11Texture2D>, 2> textures;
    bool rgba = false; // the display's format is R8G8B8A8, not B8G8R8A8
    double hz = 0;
};

} // namespace

QList<DisplayConnector> winDisplayConnectors(QString *error)
{
    Apartment apartment;
    QList<DisplayConnector> out;
    try {
        const DisplayManager manager = DisplayManager::Create(DisplayManagerOptions::None);
        for (const Named &n : listTargets(manager))
            out << n.info;
    } catch (const hresult_error &e) {
        if (error)
            *error = QStringLiteral("the displays cannot be listed: ") + errorText(e);
    }
    return out;
}

struct WinDisplays::Impl {
    Apartment apartment;
    DisplayManager manager{nullptr};
    DisplayDevice device{nullptr};
    DisplayTaskPool pool{nullptr};
    DisplayFence fence{nullptr};
    Com<ID3D11Device5> d3d;
    Com<ID3D11DeviceContext4> context;
    Com<ID3D11Fence> d3dFence;
    quint64 fenceValue = 0;
    std::vector<Head> heads;
    QSize size;
    int back = 0;

    ~Impl()
    {
        // The pictures and the device first, then the displays go back to Windows.
        std::vector<DisplayTarget> targets;
        for (Head &h : heads)
            targets.push_back(h.target);
        heads.clear();
        fence = nullptr;
        pool = nullptr;
        d3dFence.reset();
        context.reset();
        d3d.reset();
        device = nullptr;
        for (const DisplayTarget &t : targets)
            try {
                if (manager && t)
                    manager.ReleaseTarget(t);
            } catch (const hresult_error &) {
            }
        manager = nullptr;
    }
};

WinDisplays::WinDisplays() : m_impl(std::make_unique<Impl>()) {}
WinDisplays::~WinDisplays() = default;

double WinDisplays::refreshHz(int index) const
{
    return index >= 0 && size_t(index) < m_impl->heads.size() ? m_impl->heads[size_t(index)].hz : 0;
}

std::unique_ptr<WinDisplays> WinDisplays::acquire(const QStringList &names, QSize size, double hz, QString *error)
{
    QString why;
    auto fail = [&](const QString &m) {
        if (error)
            *error = m;
        return std::unique_ptr<WinDisplays>();
    };
    std::unique_ptr<WinDisplays> d(new WinDisplays);
    Impl &m = *d->m_impl;
    m.size = size;
    try {
        m.manager = DisplayManager::Create(DisplayManagerOptions::None);
        const QList<Named> all = listTargets(m.manager);
        std::vector<DisplayTarget> picked;
        for (const QString &name : names) {
            const Named *found = nullptr;
            for (const Named &n : all)
                if (n.info.name == name)
                    found = &n;
            if (!found || found->info.state != QLatin1String("leasable"))
                return fail(QStringLiteral("%1 is not offered (it is part of the desktop or not connected)").arg(name));
            picked.push_back(found->target);
        }
        if (picked.empty())
            return fail(QStringLiteral("no display"));
        const DisplayAdapter adapter = picked[0].Adapter();
        const DisplayAdapterId adapterId = adapter.Id();
        for (const DisplayTarget &t : picked) {
            const DisplayAdapterId id = t.Adapter().Id();
            if (id.LowPart != adapterId.LowPart || id.HighPart != adapterId.HighPart)
                return fail(QStringLiteral("the displays %1 are not on one graphics card").arg(names.join(QStringLiteral(", "))));
        }
        const auto view = single_threaded_vector<DisplayTarget>(std::vector<DisplayTarget>(picked)).GetView();
        DisplayManagerResultWithState got = m.manager.TryAcquireTargetsAndCreateEmptyState(view);
        if (got.ErrorCode() != DisplayManagerResult::Success || !got.State())
            return fail(managerError(got.ErrorCode(), got.ExtendedErrorCode()));
        for (const DisplayTarget &t : picked) {
            Head h;
            h.target = t;
            m.heads.push_back(std::move(h)); // from here ~Impl gives the displays back
        }
        DisplayState state = got.State();
        // The program format's size, progressive, 8-bit RGB, at its clock rate: the mode whose
        // refresh is nearest, within 0.1 %.
        for (size_t i = 0; i < picked.size(); ++i) {
            const DisplayPath path = state.ConnectTarget(picked[i]);
            DisplayModeInfo best{nullptr};
            double bestDiff = 1e9;
            bool bestBgra = false;
            for (const DisplayModeInfo &mode : path.FindModes(DisplayModeQueryOptions::None)) {
                const SizeInt32 res = mode.SourceResolution();
                const DirectXPixelFormat format = mode.SourcePixelFormat();
                const bool bgra = format == DirectXPixelFormat::B8G8R8A8UIntNormalized;
                if (res.Width != size.width() || res.Height != size.height() || mode.IsInterlaced()
                    || (!bgra && format != DirectXPixelFormat::R8G8B8A8UIntNormalized))
                    continue;
                const double diff = std::abs(rateHz(mode.PresentationRate()) - hz);
                if (diff < bestDiff - 1e-9 || (std::abs(diff - bestDiff) <= 1e-9 && bgra && !bestBgra)) {
                    bestDiff = diff;
                    best = mode;
                    bestBgra = bgra;
                }
            }
            if (!best || bestDiff > hz * 0.001)
                return fail(QStringLiteral("the display on %1 has no %2 x %3 mode at %4 Hz").arg(names.value(int(i))).arg(size.width()).arg(size.height()).arg(hz, 0, 'f', 2));
            path.ApplyPropertiesFromMode(best);
        }
        const DisplayStateOperationResult applied = state.TryApply(DisplayStateApplyOptions::None);
        if (applied.Status() != DisplayStateOperationStatus::Success)
            return fail(QStringLiteral("the modes cannot be set (status %1, %2)").arg(int(applied.Status())).arg(hrText(applied.ExtendedErrorCode())));
        // What Windows really set.
        got = m.manager.TryAcquireTargetsAndReadCurrentState(view);
        if (got.ErrorCode() != DisplayManagerResult::Success || !got.State())
            return fail(managerError(got.ErrorCode(), got.ExtendedErrorCode()));
        state = got.State();

        // Direct3D on the same graphics card: it fills the pictures.
        Com<IDXGIFactory1> factory;
        HRESULT hr = CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void **>(&factory.p));
        if (FAILED(hr))
            return fail(QStringLiteral("no DXGI (%1)").arg(hrText(hr)));
        Com<IDXGIAdapter1> dxgiAdapter;
        for (UINT i = 0;; ++i) {
            Com<IDXGIAdapter1> a;
            if (factory->EnumAdapters1(i, &a.p) != S_OK)
                break;
            DXGI_ADAPTER_DESC1 desc{};
            a->GetDesc1(&desc);
            if (desc.AdapterLuid.LowPart == adapterId.LowPart && desc.AdapterLuid.HighPart == adapterId.HighPart) {
                dxgiAdapter.p = a.p;
                a.p = nullptr;
                break;
            }
        }
        if (!dxgiAdapter)
            return fail(QStringLiteral("the displays' graphics card is not a Direct3D adapter"));
        Com<ID3D11Device> base;
        Com<ID3D11DeviceContext> baseContext;
        const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0};
        hr = D3D11CreateDevice(dxgiAdapter.p, D3D_DRIVER_TYPE_UNKNOWN, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, levels, 2, D3D11_SDK_VERSION, &base.p, nullptr,
                               &baseContext.p);
        if (FAILED(hr))
            return fail(QStringLiteral("no Direct3D device on the displays' graphics card (%1)").arg(hrText(hr)));
        hr = base->QueryInterface(__uuidof(ID3D11Device5), reinterpret_cast<void **>(&m.d3d.p));
        if (SUCCEEDED(hr))
            hr = baseContext->QueryInterface(__uuidof(ID3D11DeviceContext4), reinterpret_cast<void **>(&m.context.p));
        if (FAILED(hr))
            return fail(QStringLiteral("this Direct3D has no fences (%1)").arg(hrText(hr)));

        m.device = m.manager.CreateDisplayDevice(adapter);
        m.pool = m.device.CreateTaskPool();
        Com<IObcDisplayDeviceInterop> interop;
        hr = static_cast<::IUnknown *>(get_abi(m.device))->QueryInterface(kDisplayDeviceInterop, reinterpret_cast<void **>(&interop.p));
        if (FAILED(hr))
            return fail(QStringLiteral("the display device shares nothing with Direct3D (%1)").arg(hrText(hr)));

        for (size_t i = 0; i < m.heads.size(); ++i) {
            Head &h = m.heads[i];
            const DisplayPath path = state.GetPathForTarget(h.target);
            if (!path)
                return fail(QStringLiteral("%1 has no mode after the change").arg(names.value(int(i))));
            const DirectXPixelFormat format = path.SourcePixelFormat();
            h.rgba = format == DirectXPixelFormat::R8G8B8A8UIntNormalized;
            if (!h.rgba && format != DirectXPixelFormat::B8G8R8A8UIntNormalized)
                return fail(QStringLiteral("%1 was set to a pixel format that is not 8-bit RGB").arg(names.value(int(i))));
            const auto rate = path.PresentationRate();
            h.hz = rate ? rateHz(rate.Value()) : hz;
            if (h.hz <= 0)
                h.hz = hz;
            h.source = m.device.CreateScanoutSource(h.target);
            Direct3D11::Direct3DMultisampleDescription samples{};
            samples.Count = 1;
            const DisplayPrimaryDescription description(uint32_t(size.width()), uint32_t(size.height()), format, DirectXColorSpace::RgbFullG22NoneP709, false,
                                                        samples);
            for (size_t b = 0; b < 2; ++b) {
                h.surfaces[b] = m.device.CreatePrimary(h.target, description);
                h.scanouts[b] = m.device.CreateSimpleScanout(h.source, h.surfaces[b], 0, 1);
                HANDLE shared = nullptr;
                hr = interop->CreateSharedHandle(static_cast<::IInspectable *>(get_abi(h.surfaces[b])), nullptr, GENERIC_ALL, nullptr, &shared);
                if (SUCCEEDED(hr)) {
                    hr = m.d3d->OpenSharedResource1(shared, __uuidof(ID3D11Texture2D), reinterpret_cast<void **>(&h.textures[b].p));
                    CloseHandle(shared);
                }
                if (FAILED(hr))
                    return fail(QStringLiteral("a picture of %1 cannot be opened in Direct3D (%2)").arg(names.value(int(i)), hrText(hr)));
            }
        }
        // The fence that tells the display when Direct3D has finished a picture.
        hr = m.d3d->CreateFence(0, D3D11_FENCE_FLAG_SHARED, __uuidof(ID3D11Fence), reinterpret_cast<void **>(&m.d3dFence.p));
        HANDLE sharedFence = nullptr;
        if (SUCCEEDED(hr))
            hr = m.d3dFence->CreateSharedHandle(nullptr, GENERIC_ALL, nullptr, &sharedFence);
        if (SUCCEEDED(hr)) {
            const guid fenceId = guid_of<DisplayFence>();
            IID iid;
            std::memcpy(&iid, &fenceId, sizeof iid);
            hr = interop->OpenSharedHandle(sharedFence, iid, put_abi(m.fence));
            CloseHandle(sharedFence);
        }
        if (FAILED(hr) || !m.fence)
            return fail(QStringLiteral("no fence between Direct3D and the displays (%1)").arg(hrText(hr)));
    } catch (const hresult_error &e) {
        return fail(errorText(e));
    }
    return d;
}

bool WinDisplays::upload(int index, quint32 *xrgb, QString *error)
{
    Impl &m = *m_impl;
    if (index < 0 || size_t(index) >= m.heads.size())
        return false;
    Head &h = m.heads[size_t(index)];
    const int w = m.size.width(), ht = m.size.height();
    if (h.rgba) // 0xXXRRGGBB → 0xXXBBGGRR: R first in memory
        for (qsizetype i = 0, n = qsizetype(w) * ht; i < n; ++i) {
            const quint32 p = xrgb[i];
            xrgb[i] = (p & 0xff00ff00u) | ((p & 0xffu) << 16) | ((p >> 16) & 0xffu);
        }
    ID3D11Texture2D *texture = h.textures[size_t(m.back)].p;
    if (!texture) {
        if (error)
            *error = QStringLiteral("no picture to fill");
        return false;
    }
    m.context->UpdateSubresource(texture, 0, nullptr, xrgb, UINT(w) * 4, 0);
    return true;
}

bool WinDisplays::present(QString *error)
{
    Impl &m = *m_impl;
    try {
        const HRESULT hr = m.context->Signal(m.d3dFence.p, ++m.fenceValue);
        if (FAILED(hr)) {
            if (error)
                *error = QStringLiteral("Direct3D lost its device (%1)").arg(hrText(hr));
            return false;
        }
        m.context->Flush();
        for (Head &h : m.heads) {
            const DisplayTask task = m.pool.CreateTask();
            task.SetScanout(h.scanouts[size_t(m.back)]);
            task.SetWait(m.fence, m.fenceValue);
            m.pool.ExecuteTask(task);
        }
        m.device.WaitForVBlank(m.heads[0].source);
    } catch (const hresult_error &e) {
        if (error)
            *error = errorText(e);
        return false;
    }
    m.back ^= 1;
    return true;
}

} // namespace obc::output

#endif // OBC_HAVE_WIN_DISPLAY

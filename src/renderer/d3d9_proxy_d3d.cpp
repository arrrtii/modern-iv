#include "renderer/d3d9_proxy.hpp"
#include "core/config.hpp"
#include "core/engine_probe.hpp"
#include "core/log.hpp"
#include "engine/render_phases.hpp"
#include "telemetry/profiler.hpp"

#include <algorithm>

namespace modern_iv {

ProxyDirect3D9::ProxyDirect3D9(IDirect3D9* real, IDirect3D9Ex* realEx)
    : m_real(real), m_realEx(realEx)
{
    Logger::Info("ProxyDirect3D9 created (real=0x%p, realEx=0x%p)",
                 static_cast<void*>(real), static_cast<void*>(realEx));
}

ProxyDirect3D9::~ProxyDirect3D9() {
    Profiler::Get().FlushReport("D3D9::Release");
    Logger::Info("ProxyDirect3D9 destroyed");
    if (m_realEx) {
        m_realEx->Release();
        m_realEx = nullptr;
    }
    if (m_real) {
        m_real->Release();
        m_real = nullptr;
    }
}

bool ProxyDirect3D9::BuildFullscreenDisplayModeEx(UINT adapter, const D3DPRESENT_PARAMETERS& pp, D3DDISPLAYMODEEX& outMode) const {
    if (!m_realEx || pp.Windowed) {
        return false;
    }

    // Determine current desktop refresh as fallback when FullScreen_RefreshRateInHz == 0
    UINT preferredRefresh = pp.FullScreen_RefreshRateInHz;
    D3DDISPLAYMODEEX desktopMode{};
    desktopMode.Size = sizeof(D3DDISPLAYMODEEX);
    if (SUCCEEDED(m_realEx->GetAdapterDisplayModeEx(adapter, &desktopMode, nullptr))) {
        if (preferredRefresh == 0) {
            preferredRefresh = desktopMode.RefreshRate;
        }
    }

    // Backbuffer may be A8R8G8B8, while scan-out display mode is typically X8R8G8B8
    const D3DFORMAT candidateFormats[2] = {
        (pp.BackBufferFormat == D3DFMT_A8R8G8B8) ? D3DFMT_X8R8G8B8 : pp.BackBufferFormat,
        pp.BackBufferFormat
    };

    for (D3DFORMAT fmt : candidateFormats) {
        if (fmt == D3DFMT_UNKNOWN) continue;
        D3DDISPLAYMODEFILTER filter{};
        filter.Size = sizeof(D3DDISPLAYMODEFILTER);
        filter.Format = fmt;
        filter.ScanLineOrdering = D3DSCANLINEORDERING_PROGRESSIVE;

        const UINT count = m_realEx->GetAdapterModeCountEx(adapter, &filter);
        D3DDISPLAYMODEEX fallbackMatch{};
        bool hasFallback = false;

        for (UINT i = 0; i < count; ++i) {
            D3DDISPLAYMODEEX mode{};
            mode.Size = sizeof(D3DDISPLAYMODEEX);
            if (FAILED(m_realEx->EnumAdapterModesEx(adapter, &filter, i, &mode))) {
                continue;
            }
            if (mode.Width == pp.BackBufferWidth && mode.Height == pp.BackBufferHeight) {
                if (preferredRefresh == 0 || mode.RefreshRate == preferredRefresh) {
                    outMode = mode;
                    return true;
                }
                if (!hasFallback || mode.RefreshRate > fallbackMatch.RefreshRate) {
                    fallbackMatch = mode;
                    hasFallback = true;
                }
            }
        }
        if (hasFallback && pp.FullScreen_RefreshRateInHz == 0) {
            outMode = fallbackMatch;
            return true;
        }
    }

    return false;
}

HRESULT STDMETHODCALLTYPE ProxyDirect3D9::QueryInterface(REFIID riid, void** ppvObj) {
    if (!ppvObj) return E_POINTER;
    if (riid == __uuidof(IUnknown) || riid == __uuidof(IDirect3D9)) {
        *ppvObj = this;
        AddRef();
        return S_OK;
    }
    // Block raw IDirect3D9Ex escape behind the classic-facing wrapper
    if (riid == __uuidof(IDirect3D9Ex)) {
        *ppvObj = nullptr;
        return E_NOINTERFACE;
    }
    return m_real->QueryInterface(riid, ppvObj);
}

ULONG STDMETHODCALLTYPE ProxyDirect3D9::AddRef() {
    return ++m_refCount;
}

ULONG STDMETHODCALLTYPE ProxyDirect3D9::Release() {
    const ULONG refs = --m_refCount;
    if (refs == 0) {
        delete this;
    }
    return refs;
}

HRESULT STDMETHODCALLTYPE ProxyDirect3D9::RegisterSoftwareDevice(void* pInitializeFunction) {
    return m_real->RegisterSoftwareDevice(pInitializeFunction);
}

UINT STDMETHODCALLTYPE ProxyDirect3D9::GetAdapterCount() {
    return m_real->GetAdapterCount();
}

HRESULT STDMETHODCALLTYPE ProxyDirect3D9::GetAdapterIdentifier(UINT Adapter, DWORD Flags, D3DADAPTER_IDENTIFIER9* pIdentifier) {
    return m_real->GetAdapterIdentifier(Adapter, Flags, pIdentifier);
}

UINT STDMETHODCALLTYPE ProxyDirect3D9::GetAdapterModeCount(UINT Adapter, D3DFORMAT Format) {
    return m_real->GetAdapterModeCount(Adapter, Format);
}

HRESULT STDMETHODCALLTYPE ProxyDirect3D9::EnumAdapterModes(UINT Adapter, D3DFORMAT Format, UINT Mode, D3DDISPLAYMODE* pMode) {
    return m_real->EnumAdapterModes(Adapter, Format, Mode, pMode);
}

HRESULT STDMETHODCALLTYPE ProxyDirect3D9::GetAdapterDisplayMode(UINT Adapter, D3DDISPLAYMODE* pMode) {
    return m_real->GetAdapterDisplayMode(Adapter, pMode);
}

HRESULT STDMETHODCALLTYPE ProxyDirect3D9::CheckDeviceType(UINT Adapter, D3DDEVTYPE DevType, D3DFORMAT AdapterFormat, D3DFORMAT BackBufferFormat, BOOL bWindowed) {
    return m_real->CheckDeviceType(Adapter, DevType, AdapterFormat, BackBufferFormat, bWindowed);
}

HRESULT STDMETHODCALLTYPE ProxyDirect3D9::CheckDeviceFormat(UINT Adapter, D3DDEVTYPE DeviceType, D3DFORMAT AdapterFormat, DWORD Usage, D3DRESOURCETYPE RType, D3DFORMAT CheckFormat) {
    const HRESULT hr = m_real->CheckDeviceFormat(Adapter, DeviceType, AdapterFormat, Usage, RType, CheckFormat);
    if (Config::Get().enableTelemetry) {
        Profiler::Get().RecordCheckDeviceFormat(CheckFormat, Usage, RType, hr);
    }
    return hr;
}

HRESULT STDMETHODCALLTYPE ProxyDirect3D9::CheckDeviceMultiSampleType(UINT Adapter, D3DDEVTYPE DeviceType, D3DFORMAT SurfaceFormat, BOOL Windowed, D3DMULTISAMPLE_TYPE MultiSampleType, DWORD* pQualityLevels) {
    return m_real->CheckDeviceMultiSampleType(Adapter, DeviceType, SurfaceFormat, Windowed, MultiSampleType, pQualityLevels);
}

HRESULT STDMETHODCALLTYPE ProxyDirect3D9::CheckDepthStencilMatch(UINT Adapter, D3DDEVTYPE DeviceType, D3DFORMAT AdapterFormat, D3DFORMAT RenderTargetFormat, D3DFORMAT DepthStencilFormat) {
    return m_real->CheckDepthStencilMatch(Adapter, DeviceType, AdapterFormat, RenderTargetFormat, DepthStencilFormat);
}

HRESULT STDMETHODCALLTYPE ProxyDirect3D9::CheckDeviceFormatConversion(UINT Adapter, D3DDEVTYPE DeviceType, D3DFORMAT SourceFormat, D3DFORMAT TargetFormat) {
    return m_real->CheckDeviceFormatConversion(Adapter, DeviceType, SourceFormat, TargetFormat);
}

HRESULT STDMETHODCALLTYPE ProxyDirect3D9::GetDeviceCaps(UINT Adapter, D3DDEVTYPE DeviceType, D3DCAPS9* pCaps) {
    return m_real->GetDeviceCaps(Adapter, DeviceType, pCaps);
}

HMONITOR STDMETHODCALLTYPE ProxyDirect3D9::GetAdapterMonitor(UINT Adapter) {
    return m_real->GetAdapterMonitor(Adapter);
}

HRESULT STDMETHODCALLTYPE ProxyDirect3D9::CreateDevice(
    UINT Adapter,
    D3DDEVTYPE DeviceType,
    HWND hFocusWindow,
    DWORD BehaviorFlags,
    D3DPRESENT_PARAMETERS* pPresentationParameters,
    IDirect3DDevice9** ppReturnedDeviceInterface)
{
    if (!ppReturnedDeviceInterface) return D3DERR_INVALIDCALL;

    static bool s_probedEngine = false;
    if (!s_probedEngine) {
        s_probedEngine = true;
        EngineInfo info = EngineProbe::InspectCurrentProcess();
        if (Config::Get().enableTelemetry) {
            EngineProbe::ProbeKnown12059RenderPhases(info);
        }
        EngineProbe::Apply12059FramePacerUnlock(info, Config::Get().unlockFramePacer);
        EngineProbe::Apply12059CutsceneCameraFix(info, Config::Get().fixCutsceneCamera);
        RenderPhases::Install(info);
    }

    const auto& cfg = Config::Get();
    const bool isMainHal = (DeviceType == D3DDEVTYPE_HAL) &&
                           ((BehaviorFlags & D3DCREATE_SOFTWARE_VERTEXPROCESSING) == 0);

    if (pPresentationParameters) {
        D3DADAPTER_IDENTIFIER9 ident{};
        if (SUCCEEDED(m_real->GetAdapterIdentifier(Adapter, 0, &ident))) {
            Logger::Info("CreateDevice adapter %u: '%s' (Vendor=0x%04X Device=0x%04X Driver='%s')",
                         Adapter, ident.Description, ident.VendorId, ident.DeviceId, ident.Driver);
        }
        Logger::Info("CreateDevice request: isMainHal=%d Adapter=%u DevType=%d Flags=0x%X %ux%u Windowed=%d SwapEffect=%d Count=%u MSAA=%d PPFlags=0x%X Interval=0x%X",
                     isMainHal ? 1 : 0, Adapter, static_cast<int>(DeviceType), BehaviorFlags,
                     pPresentationParameters->BackBufferWidth, pPresentationParameters->BackBufferHeight,
                     pPresentationParameters->Windowed, static_cast<int>(pPresentationParameters->SwapEffect),
                     pPresentationParameters->BackBufferCount, static_cast<int>(pPresentationParameters->MultiSampleType),
                     pPresentationParameters->Flags, pPresentationParameters->PresentationInterval);
    }

    // Attempt D3D9Ex upgrade ONLY for the main HAL device (keep auxiliary SW_VP dummy devices classic)
    if (isMainHal && cfg.useD3D9Ex && m_realEx && pPresentationParameters) {
        const D3DPRESENT_PARAMETERS origPP = *pPresentationParameters;
        IDirect3DDevice9Ex* realDevEx = nullptr;
        bool usingFlipEx = false;

        // Fullscreen mode struct (nullptr when windowed)
        D3DDISPLAYMODEEX fsMode{};
        D3DDISPLAYMODEEX* pFsMode = nullptr;
        bool fsModeReady = true;
        if (!origPP.Windowed) {
            if (BuildFullscreenDisplayModeEx(Adapter, origPP, fsMode)) {
                pFsMode = &fsMode;
            } else {
                Logger::Warn("D3D9Ex: Could not match fullscreen D3DDISPLAYMODEEX for %ux%u@%uHz; falling back to classic D3D9",
                             origPP.BackBufferWidth, origPP.BackBufferHeight, origPP.FullScreen_RefreshRateInHz);
                fsModeReady = false;
            }
        }

        if (fsModeReady) {
            // Attempt 1: D3D9Ex + Windowed FLIPEX (when eligible)
            const bool flipExEligible = cfg.useFlipEx &&
                                        origPP.Windowed &&
                                        (origPP.MultiSampleType == D3DMULTISAMPLE_NONE) &&
                                        ((origPP.Flags & D3DPRESENTFLAG_LOCKABLE_BACKBUFFER) == 0);
            if (flipExEligible) {
                D3DPRESENT_PARAMETERS ppFlip = origPP;
                ppFlip.SwapEffect = D3DSWAPEFFECT_FLIPEX;
                ppFlip.BackBufferCount = std::max<UINT>(2, origPP.BackBufferCount);
                ppFlip.FullScreen_RefreshRateInHz = 0;

                const HRESULT hrFlip = m_realEx->CreateDeviceEx(
                    Adapter, DeviceType, hFocusWindow, BehaviorFlags, &ppFlip, nullptr, &realDevEx);
                if (SUCCEEDED(hrFlip) && realDevEx) {
                    usingFlipEx = true;
                    *pPresentationParameters = ppFlip;
                    Logger::Info("D3D9Ex: CreateDeviceEx succeeded with FLIPEX (BackBuffers=%u, Interval=0x%X)",
                                 ppFlip.BackBufferCount, ppFlip.PresentationInterval);
                } else {
                    Logger::Warn("D3D9Ex: CreateDeviceEx(FLIPEX) failed (hr=0x%08X); retrying with original SwapEffect=%d",
                                 static_cast<unsigned>(hrFlip), static_cast<int>(origPP.SwapEffect));
                    realDevEx = nullptr;
                }
            }

            // Attempt 2: D3D9Ex + original SwapEffect
            if (!realDevEx) {
                D3DPRESENT_PARAMETERS ppEx = origPP;
                if (pFsMode) {
                    ppEx.FullScreen_RefreshRateInHz = pFsMode->RefreshRate;
                } else if (ppEx.Windowed) {
                    ppEx.FullScreen_RefreshRateInHz = 0;
                }
                const HRESULT hrEx = m_realEx->CreateDeviceEx(
                    Adapter, DeviceType, hFocusWindow, BehaviorFlags, &ppEx, pFsMode, &realDevEx);
                if (SUCCEEDED(hrEx) && realDevEx) {
                    *pPresentationParameters = ppEx;
                    Logger::Info("D3D9Ex: CreateDeviceEx succeeded with SwapEffect=%d (Windowed=%d, Refresh=%uHz)",
                                 static_cast<int>(ppEx.SwapEffect), ppEx.Windowed, ppEx.FullScreen_RefreshRateInHz);
                } else {
                    Logger::Warn("D3D9Ex: CreateDeviceEx failed (hr=0x%08X); falling back to classic D3D9",
                                 static_cast<unsigned>(hrEx));
                    realDevEx = nullptr;
                }
            }
        }

        if (realDevEx) {
            if (cfg.maxFrameLatency > 0) {
                const HRESULT hrLat = realDevEx->SetMaximumFrameLatency(static_cast<UINT>(cfg.maxFrameLatency));
                Logger::Info("D3D9Ex: SetMaximumFrameLatency(%d) -> hr=0x%08X",
                             cfg.maxFrameLatency, static_cast<unsigned>(hrLat));
            }
            Profiler::Get().RecordCreateDevice(Adapter, DeviceType, BehaviorFlags, *pPresentationParameters);
            *ppReturnedDeviceInterface = new ProxyDirect3DDevice9(
                realDevEx, this, realDevEx, Adapter, isMainHal, usingFlipEx);
            return S_OK;
        }
    }

    // Classic D3D9 fallback (and always used for auxiliary SW_VP dummy devices)
    IDirect3DDevice9* realDev = nullptr;
    const HRESULT hr = m_real->CreateDevice(
        Adapter, DeviceType, hFocusWindow, BehaviorFlags, pPresentationParameters, &realDev);

    if (SUCCEEDED(hr) && realDev) {
        if (pPresentationParameters) {
            Profiler::Get().RecordCreateDevice(Adapter, DeviceType, BehaviorFlags, *pPresentationParameters);
        }
        *ppReturnedDeviceInterface = new ProxyDirect3DDevice9(
            realDev, this, nullptr, Adapter, isMainHal, false);
    } else {
        Logger::Error("IDirect3D9::CreateDevice failed (hr=0x%08X)", static_cast<unsigned>(hr));
        *ppReturnedDeviceInterface = nullptr;
    }

    return hr;
}

} // namespace modern_iv

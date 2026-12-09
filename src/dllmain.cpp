#include <windows.h>
#include <d3d9.h>

#include "core/config.hpp"
#include "core/frame_pacer.hpp"
#include "core/intro_skip.hpp"
#include "core/log.hpp"
#include "core/version.hpp"
#include "renderer/d3d9_proxy.hpp"
#include "renderer/sys_d3d9.hpp"
#include "telemetry/profiler.hpp"

#include <mutex>
#include <string>

namespace {
HMODULE g_selfModule = nullptr;
std::once_flag g_initOnce;

std::string GetModuleDirectory(HMODULE mod) {
    char path[MAX_PATH]{};
    const DWORD len = GetModuleFileNameA(mod, path, MAX_PATH);
    if (len == 0 || len >= MAX_PATH) {
        return ".";
    }
    std::string s(path, len);
    const size_t slash = s.find_last_of("\\/");
    return (slash != std::string::npos) ? s.substr(0, slash) : ".";
}

void EnsureInitialized() {
    std::call_once(g_initOnce, []() {
        const std::string dir = GetModuleDirectory(g_selfModule);
        const std::string fallbackDir = modern_iv::Logger::GetFallbackDir();
        modern_iv::Config::Load(dir, fallbackDir);
        modern_iv::Logger::Init(dir, modern_iv::Config::Get().enableLogging);
        modern_iv::Logger::Info("modern-iv v%s (standalone D3D9Ex optimizer) initializing...", MODERN_IV_VERSION_STR);
        modern_iv::Config::LogSummary();
        modern_iv::FramePacer::Init();
        modern_iv::Profiler::Get().Init();
        modern_iv::SystemD3D9::EnsureLoaded(g_selfModule);
        if (modern_iv::Config::Get().skipIntro) {
            modern_iv::IntroSkip::Install();
        }
    });
}
} // namespace

BOOL APIENTRY DllMain(HMODULE hModule, DWORD ul_reason_for_call, LPVOID lpReserved) {
    if (ul_reason_for_call == DLL_PROCESS_ATTACH) {
        // Keep DllMain strictly minimal (avoid loader lock hazards; lazy init on first export call)
        g_selfModule = hModule;
        DisableThreadLibraryCalls(hModule);
    } else if (ul_reason_for_call == DLL_PROCESS_DETACH) {
        if (lpReserved == nullptr) {
            modern_iv::FramePacer::Shutdown();
        }
        modern_iv::Profiler::Get().FlushReport("DLL_PROCESS_DETACH");
        modern_iv::Logger::Shutdown();
    }
    return TRUE;
}

extern "C" {

IDirect3D9* WINAPI ModernIV_Direct3DCreate9(UINT SDKVersion) {
    EnsureInitialized();
    const auto& sys = modern_iv::SystemD3D9::Get();
    if (!sys.Direct3DCreate9) {
        modern_iv::Logger::Error("Direct3DCreate9 called but system d3d9.dll not loaded!");
        return nullptr;
    }
    modern_iv::Logger::Info("Direct3DCreate9(SDKVersion=0x%08X)", SDKVersion);
    IDirect3D9* real = sys.Direct3DCreate9(SDKVersion);
    if (!real) {
        modern_iv::Logger::Error("System Direct3DCreate9 returned nullptr!");
        return nullptr;
    }

    IDirect3D9Ex* realEx = nullptr;
    if (modern_iv::Config::Get().useD3D9Ex && sys.Direct3DCreate9Ex) {
        const HRESULT hrEx = sys.Direct3DCreate9Ex(SDKVersion, &realEx);
        if (SUCCEEDED(hrEx) && realEx) {
            modern_iv::Logger::Info("Direct3DCreate9Ex succeeded (realEx=0x%p)", static_cast<void*>(realEx));
        } else {
            modern_iv::Logger::Warn("Direct3DCreate9Ex failed (hr=0x%08X); falling back to classic D3D9",
                                    static_cast<unsigned>(hrEx));
            realEx = nullptr;
        }
    }

    return new modern_iv::ProxyDirect3D9(real, realEx);
}

HRESULT WINAPI ModernIV_Direct3DCreate9Ex(UINT SDKVersion, IDirect3D9Ex** ppD3D) {
    EnsureInitialized();
    const auto& sys = modern_iv::SystemD3D9::Get();
    if (!sys.Direct3DCreate9Ex) {
        return E_NOTIMPL;
    }
    modern_iv::Logger::Info("Direct3DCreate9Ex(SDKVersion=0x%08X) [pass-through]", SDKVersion);
    return sys.Direct3DCreate9Ex(SDKVersion, ppD3D);
}

int WINAPI ModernIV_D3DPERF_BeginEvent(D3DCOLOR col, LPCWSTR wszName) {
    EnsureInitialized();
    if (modern_iv::Config::Get().enableTelemetry) {
        modern_iv::Profiler::Get().RecordD3DPerfEvent(wszName);
    }
    const auto& sys = modern_iv::SystemD3D9::Get();
    return sys.D3DPERF_BeginEvent ? sys.D3DPERF_BeginEvent(col, wszName) : 0;
}

int WINAPI ModernIV_D3DPERF_EndEvent() {
    EnsureInitialized();
    const auto& sys = modern_iv::SystemD3D9::Get();
    return sys.D3DPERF_EndEvent ? sys.D3DPERF_EndEvent() : 0;
}

void WINAPI ModernIV_D3DPERF_SetMarker(D3DCOLOR col, LPCWSTR wszName) {
    EnsureInitialized();
    if (modern_iv::Config::Get().enableTelemetry) {
        modern_iv::Profiler::Get().RecordD3DPerfEvent(wszName);
    }
    const auto& sys = modern_iv::SystemD3D9::Get();
    if (sys.D3DPERF_SetMarker) {
        sys.D3DPERF_SetMarker(col, wszName);
    }
}

void WINAPI ModernIV_D3DPERF_SetRegion(D3DCOLOR col, LPCWSTR wszName) {
    EnsureInitialized();
    const auto& sys = modern_iv::SystemD3D9::Get();
    if (sys.D3DPERF_SetRegion) {
        sys.D3DPERF_SetRegion(col, wszName);
    }
}

BOOL WINAPI ModernIV_D3DPERF_QueryRepeatFrame() {
    EnsureInitialized();
    const auto& sys = modern_iv::SystemD3D9::Get();
    return sys.D3DPERF_QueryRepeatFrame ? sys.D3DPERF_QueryRepeatFrame() : FALSE;
}

void WINAPI ModernIV_D3DPERF_SetOptions(DWORD dwOptions) {
    EnsureInitialized();
    const auto& sys = modern_iv::SystemD3D9::Get();
    if (sys.D3DPERF_SetOptions) {
        sys.D3DPERF_SetOptions(dwOptions);
    }
}

DWORD WINAPI ModernIV_D3DPERF_GetStatus() {
    EnsureInitialized();
    const auto& sys = modern_iv::SystemD3D9::Get();
    return sys.D3DPERF_GetStatus ? sys.D3DPERF_GetStatus() : 0;
}

} // extern "C"

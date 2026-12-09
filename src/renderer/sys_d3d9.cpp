#include "renderer/sys_d3d9.hpp"
#include "core/log.hpp"

#include <mutex>
#include <string>

namespace modern_iv {

namespace {
std::mutex g_sysMutex;
SystemD3D9 g_sys{};
bool g_loaded = false;
} // namespace

bool SystemD3D9::EnsureLoaded(HMODULE selfModule) {
    std::lock_guard<std::mutex> lock(g_sysMutex);
    if (g_loaded) {
        return g_sys.module != nullptr;
    }

    char sysDir[MAX_PATH]{};
    const UINT len = GetSystemDirectoryA(sysDir, MAX_PATH);
    if (len == 0 || len >= MAX_PATH) {
        Logger::Error("SystemD3D9: GetSystemDirectoryA failed (err=%lu)", GetLastError());
        g_loaded = true;
        return false;
    }

    // Under WoW64 (32-bit process on 64-bit Windows), System32 transparently maps to SysWOW64.
    std::string sysPath = std::string(sysDir) + "\\d3d9.dll";
    HMODULE mod = LoadLibraryA(sysPath.c_str());
    if (!mod) {
        Logger::Error("SystemD3D9: LoadLibraryA('%s') failed (err=%lu)", sysPath.c_str(), GetLastError());
        g_loaded = true;
        return false;
    }

    if (mod == selfModule) {
        Logger::Error("SystemD3D9: Recursion detected! '%s' resolved to self module!", sysPath.c_str());
        FreeLibrary(mod);
        g_loaded = true;
        return false;
    }

    g_sys.module = mod;
    g_sys.Direct3DCreate9          = reinterpret_cast<FnDirect3DCreate9>(GetProcAddress(mod, "Direct3DCreate9"));
    g_sys.Direct3DCreate9Ex        = reinterpret_cast<FnDirect3DCreate9Ex>(GetProcAddress(mod, "Direct3DCreate9Ex"));
    g_sys.D3DPERF_BeginEvent       = reinterpret_cast<FnD3DPERF_BeginEvent>(GetProcAddress(mod, "D3DPERF_BeginEvent"));
    g_sys.D3DPERF_EndEvent         = reinterpret_cast<FnD3DPERF_EndEvent>(GetProcAddress(mod, "D3DPERF_EndEvent"));
    g_sys.D3DPERF_SetMarker        = reinterpret_cast<FnD3DPERF_SetMarker>(GetProcAddress(mod, "D3DPERF_SetMarker"));
    g_sys.D3DPERF_SetRegion        = reinterpret_cast<FnD3DPERF_SetRegion>(GetProcAddress(mod, "D3DPERF_SetRegion"));
    g_sys.D3DPERF_QueryRepeatFrame = reinterpret_cast<FnD3DPERF_QueryRepeatFrame>(GetProcAddress(mod, "D3DPERF_QueryRepeatFrame"));
    g_sys.D3DPERF_SetOptions       = reinterpret_cast<FnD3DPERF_SetOptions>(GetProcAddress(mod, "D3DPERF_SetOptions"));
    g_sys.D3DPERF_GetStatus        = reinterpret_cast<FnD3DPERF_GetStatus>(GetProcAddress(mod, "D3DPERF_GetStatus"));

    Logger::Info("SystemD3D9: Loaded real system d3d9.dll from '%s' (handle=0x%p, Direct3DCreate9=0x%p)",
                 sysPath.c_str(), static_cast<void*>(mod), reinterpret_cast<void*>(g_sys.Direct3DCreate9));

    g_loaded = true;
    return g_sys.Direct3DCreate9 != nullptr;
}

const SystemD3D9& SystemD3D9::Get() {
    return g_sys;
}

} // namespace modern_iv

#include "core/config.hpp"
#include "core/log.hpp"

#include <windows.h>

#include <algorithm>
#include <cstdio>

namespace modern_iv {

namespace {
Config g_cfg{};
std::string g_loadedPath;

constexpr const char* kDefaultIniContent =
    "; modern-iv - Standalone zero-visual-compromise D3D9Ex optimizer for GTA IV\n"
    "; Delete this file to regenerate defaults.\n"
    "\n"
    "[General]\n"
    "; Skip legal/logo intro screens on startup (~20s faster boot, non-destructive)\n"
    "SkipIntro=1\n"
    "; Write startup & diagnostic messages to modern-iv.log (0 = disabled)\n"
    "EnableLogging=1\n"
    "; Advanced: collect per-frame profiling telemetry (writes modern-iv-report.txt & CSV; adds CPU overhead)\n"
    "EnableTelemetry=0\n"
    "\n"
    "[Optimizations]\n"
    "; Unlock GTA IV 1.2.0.59's internal 15.0 ms (66.67 FPS) spin-wait pacing loop\n"
    "UnlockFramePacer=1\n"
    "; SSE2 + bitmask dirty-range coalescing for SetVertexShaderConstantF / SetPixelShaderConstantF\n"
    "CoalesceShaderConstants=1\n"
    "; Filter redundant SetStreamSource / SetIndices calls\n"
    "FilterRedundantBindings=1\n"
    "; Upgrade the main HAL device from classic D3D9 to D3D9Ex (auto-falls back to D3D9 if unsupported)\n"
    "; Set to 0 if you use an older third-party mod that requires D3DPOOL_MANAGED textures\n"
    "UseD3D9Ex=1\n"
    "; Opt-in D3DSWAPEFFECT_FLIPEX in windowed/borderless mode (DWM-paced; saves backbuffer blit bandwidth)\n"
    "UseFlipEx=0\n"
    "; D3D9Ex GPU frame queue depth: 0 = driver default, 1..20 = SetMaximumFrameLatency (try 1-2 for lower input lag)\n"
    "MaxFrameLatency=0\n"
    "; Recycle GPU-idle static DEFAULT vertex/index buffers to cut world-streaming hitches\n"
    "EnableBufferPool=1\n"
    "; Max VRAM (MB) retained by the idle static buffer pool (8..256)\n"
    "BufferPoolMaxMB=64\n"
    "; High-FPS cutscene camera zoom/flicker fix (GTA IV 1.2.0.59)\n"
    "FixCutsceneCamera=1\n"
    "; Press Ctrl+F8 while GTA IV is focused to toggle a 30 FPS safety cap (useful for high-FPS QTEs like helicopter climb)\n"
    "QteSafetyHotkey=1\n"
    "; Precision hybrid sleep+spin FPS cap (0 = uncapped, e.g. 60, 120, 144)\n"
    "CustomFpsLimit=0\n"
    "; Optional override for GetAvailableTextureMem() in MB (0 = driver default, 256..3584)\n"
    "; Useful on older patches or drivers where >4 GB VRAM wraps around and locks graphics settings\n"
    "ReportedVramMB=0\n";

bool FileExists(const std::string& path) {
    const DWORD attrs = GetFileAttributesA(path.c_str());
    return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

bool TryWriteDefaultIni(const std::string& path) {
    FILE* f = std::fopen(path.c_str(), "w");
    if (!f) {
        return false;
    }
    std::fputs(kDefaultIniContent, f);
    std::fclose(f);
    return true;
}
} // namespace

void Config::Load(const std::string& moduleDir, const std::string& fallbackDir) {
    const std::string primaryPath = moduleDir + "\\modern-iv.ini";
    const std::string secondaryPath = (!fallbackDir.empty() && fallbackDir != moduleDir)
                                          ? (fallbackDir + "\\modern-iv.ini")
                                          : std::string();

    std::string path;
    if (FileExists(primaryPath)) {
        path = primaryPath;
    } else if (!secondaryPath.empty() && FileExists(secondaryPath)) {
        path = secondaryPath;
    } else {
        if (TryWriteDefaultIni(primaryPath)) {
            path = primaryPath;
        } else if (!secondaryPath.empty()) {
            CreateDirectoryA(fallbackDir.c_str(), nullptr);
            if (TryWriteDefaultIni(secondaryPath)) {
                path = secondaryPath;
            }
        }
    }

    g_loadedPath = path;
    if (path.empty()) {
        return; // keep safe struct defaults
    }

    g_cfg.skipIntro = GetPrivateProfileIntA("General", "SkipIntro", 1, path.c_str()) != 0;
    g_cfg.enableLogging = GetPrivateProfileIntA("General", "EnableLogging", 1, path.c_str()) != 0;
    g_cfg.enableTelemetry = GetPrivateProfileIntA("General", "EnableTelemetry", 0, path.c_str()) != 0;
    g_cfg.dumpShaders = GetPrivateProfileIntA("General", "DumpShaders", 0, path.c_str()) != 0;

    g_cfg.unlockFramePacer = GetPrivateProfileIntA("Optimizations", "UnlockFramePacer", 1, path.c_str()) != 0;
    g_cfg.coalesceShaderConstants = GetPrivateProfileIntA("Optimizations", "CoalesceShaderConstants", 1, path.c_str()) != 0;
    g_cfg.filterRedundantBindings = GetPrivateProfileIntA("Optimizations", "FilterRedundantBindings", 1, path.c_str()) != 0;
    g_cfg.useD3D9Ex = GetPrivateProfileIntA("Optimizations", "UseD3D9Ex", 1, path.c_str()) != 0;
    g_cfg.useFlipEx = GetPrivateProfileIntA("Optimizations", "UseFlipEx", 0, path.c_str()) != 0;
    g_cfg.maxFrameLatency = std::clamp<int>(GetPrivateProfileIntA("Optimizations", "MaxFrameLatency", 0, path.c_str()), 0, 20);
    g_cfg.enableBufferPool = GetPrivateProfileIntA("Optimizations", "EnableBufferPool", 1, path.c_str()) != 0;
    g_cfg.bufferPoolMaxMB = std::clamp<int>(GetPrivateProfileIntA("Optimizations", "BufferPoolMaxMB", 64, path.c_str()), 8, 256);
    g_cfg.fixCutsceneCamera = GetPrivateProfileIntA("Optimizations", "FixCutsceneCamera", 1, path.c_str()) != 0;
    g_cfg.qteSafetyHotkey = GetPrivateProfileIntA("Optimizations", "QteSafetyHotkey", 1, path.c_str()) != 0;
    g_cfg.customFpsLimit = static_cast<float>(std::max<int>(0, GetPrivateProfileIntA("Optimizations", "CustomFpsLimit", 0, path.c_str())));

    const int rawVram = GetPrivateProfileIntA("Optimizations", "ReportedVramMB", 0, path.c_str());
    g_cfg.reportedVramMB = (rawVram > 0) ? std::clamp<int>(rawVram, 256, 3584) : 0;
}

void Config::LogSummary() {
    Logger::Info("Config loaded from '%s': SkipIntro=%d Log=%d Telemetry=%d UnlockPacer=%d Coalesce=%d FilterBind=%d D3D9Ex=%d FlipEx=%d Lat=%d Pool=%d(%dMB) CamFix=%d QteKey=%d FpsLim=%.0f VramMB=%d",
                 g_loadedPath.empty() ? "<defaults>" : g_loadedPath.c_str(),
                 g_cfg.skipIntro ? 1 : 0, g_cfg.enableLogging ? 1 : 0, g_cfg.enableTelemetry ? 1 : 0,
                 g_cfg.unlockFramePacer ? 1 : 0, g_cfg.coalesceShaderConstants ? 1 : 0,
                 g_cfg.filterRedundantBindings ? 1 : 0,
                 g_cfg.useD3D9Ex ? 1 : 0, g_cfg.useFlipEx ? 1 : 0, g_cfg.maxFrameLatency,
                 g_cfg.enableBufferPool ? 1 : 0, g_cfg.bufferPoolMaxMB,
                 g_cfg.fixCutsceneCamera ? 1 : 0, g_cfg.qteSafetyHotkey ? 1 : 0,
                 g_cfg.customFpsLimit, g_cfg.reportedVramMB);
}

const Config& Config::Get() {
    return g_cfg;
}

} // namespace modern_iv

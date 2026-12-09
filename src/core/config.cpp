#include "core/config.hpp"
#include "core/log.hpp"

#include <windows.h>

#include <algorithm>
#include <cstdio>

namespace modern_iv {

namespace {
Config g_cfg{};
} // namespace

void Config::Load(const std::string& dir) {
    const std::string path = dir + "\\modern-iv.ini";

    if (GetFileAttributesA(path.c_str()) == INVALID_FILE_ATTRIBUTES) {
        if (FILE* f = std::fopen(path.c_str(), "w")) {
            std::fprintf(f,
                "; modern-iv standalone zero-visual-compromise optimization configuration\n"
                "[General]\n"
                "SkipIntro=1\n"
                "EnableTelemetry=0\n"
                "; Set DumpShaders=1 to export unique SM2/3 shader binaries to modern-iv-shaders/ for DX12 work\n"
                "DumpShaders=0\n"
                "\n"
                "[Optimizations]\n"
                "; Unlocks GTA IV 1.2.0.59's internal 15.0ms (66.67 FPS) spin-wait pacing loop\n"
                "UnlockFramePacer=1\n"
                "; SSE2 + bitmask dirty-range coalescing for SetVertexShaderConstantF / SetPixelShaderConstantF\n"
                "CoalesceShaderConstants=1\n"
                "; Filter redundant SetStreamSource / SetIndices calls\n"
                "FilterRedundantBindings=1\n"
                "; Upgrade main HAL device from classic D3D9 to D3D9Ex (auto-falls back to D3D9)\n"
                "UseD3D9Ex=1\n"
                "; Opt-in D3DSWAPEFFECT_FLIPEX in windowed/borderless mode (DWM-paced, saves 14MiB/frm blit)\n"
                "UseFlipEx=0\n"
                "; D3D9Ex GPU frame queue depth: 0 = driver default, 1..20 = SetMaximumFrameLatency\n"
                "MaxFrameLatency=0\n"
                "; Recycle GPU-idle static DEFAULT vertex/index buffers to eliminate streaming creation hitches\n"
                "EnableBufferPool=1\n"
                "; Max VRAM (MB) retained by idle static buffer pool (8..256)\n"
                "BufferPoolMaxMB=64\n"
                "; Standalone high-FPS cutscene camera zoom/flicker fix\n"
                "FixCutsceneCamera=1\n"
                "; Press Ctrl+F8 while GTA IV is focused to toggle 30 FPS safety lock for high-FPS QTEs\n"
                "QteSafetyHotkey=1\n"
                "; Optional precision hybrid sleep+spin FPS cap (0 = uncapped)\n"
                "CustomFpsLimit=0\n");
            std::fclose(f);
        }
    }

    g_cfg.skipIntro = GetPrivateProfileIntA("General", "SkipIntro", 1, path.c_str()) != 0;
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
    g_cfg.customFpsLimit = static_cast<float>(GetPrivateProfileIntA("Optimizations", "CustomFpsLimit", 0, path.c_str()));

    Logger::Info("Config loaded: SkipIntro=%d Telemetry=%d DumpShaders=%d UnlockPacer=%d Coalesce=%d FilterBind=%d D3D9Ex=%d FlipEx=%d Lat=%d Pool=%d(%dMB) CamFix=%d FpsLim=%.0f",
                 g_cfg.skipIntro ? 1 : 0, g_cfg.enableTelemetry ? 1 : 0, g_cfg.dumpShaders ? 1 : 0,
                 g_cfg.unlockFramePacer ? 1 : 0, g_cfg.coalesceShaderConstants ? 1 : 0,
                 g_cfg.filterRedundantBindings ? 1 : 0,
                 g_cfg.useD3D9Ex ? 1 : 0, g_cfg.useFlipEx ? 1 : 0, g_cfg.maxFrameLatency,
                 g_cfg.enableBufferPool ? 1 : 0, g_cfg.bufferPoolMaxMB,
                 g_cfg.fixCutsceneCamera ? 1 : 0, g_cfg.customFpsLimit);
}

const Config& Config::Get() {
    return g_cfg;
}

} // namespace modern_iv

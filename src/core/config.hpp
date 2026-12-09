#pragma once

#include <string>

namespace modern_iv {

struct Config {
    bool skipIntro = true;
    bool enableLogging = true;
    bool enableTelemetry = false;
    bool dumpShaders = false;
    bool unlockFramePacer = true;
    bool coalesceShaderConstants = true;
    bool filterRedundantBindings = true;
    bool useD3D9Ex = true;
    bool useFlipEx = false;
    int  maxFrameLatency = 0;  // 0 = driver default, 1..20 = SetMaximumFrameLatency
    bool enableBufferPool = true;
    int  bufferPoolMaxMB = 64; // 8..256 MB
    bool fixCutsceneCamera = true;
    bool qteSafetyHotkey = true; // Ctrl+F8 (when focused) toggles 30 FPS QTE cap
    float customFpsLimit = 0.0f; // 0 = uncapped
    int  reportedVramMB = 0;     // 0 = driver default, 256..3584 = override GetAvailableTextureMem()

    static void Load(const std::string& moduleDir, const std::string& fallbackDir);
    static void LogSummary();
    static const Config& Get();
};

} // namespace modern_iv

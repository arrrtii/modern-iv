#pragma once

#include <cstdint>
#include <string>

namespace modern_iv {

struct EngineInfo {
    std::string exePath;
    std::string fileVersion;
    uintptr_t imageBase = 0;
    uint32_t sizeOfImage = 0;
    bool largeAddressAware = false;
    bool dynamicBase = false;
    bool is12059 = false;
};

class EngineProbe {
public:
    static EngineInfo InspectCurrentProcess();
    static void ProbeKnown12059RenderPhases(const EngineInfo& info);
    static void Apply12059FramePacerUnlock(const EngineInfo& info, bool unlock);
    static void Apply12059CutsceneCameraFix(const EngineInfo& info, bool enable);
};

} // namespace modern_iv

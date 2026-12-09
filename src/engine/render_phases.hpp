#pragma once

#include "core/engine_probe.hpp"

#include <cstdint>
#include <cstdio>

namespace modern_iv {

enum class PhaseId : uint32_t {
    CascadeShadows = 0,
    WarpShadow,
    Reflection,
    InteriorReflection,
    WaterReflection,
    MirrorReflection,
    SceneToGBuffer,
    LightsToScreen,
    Count
};

class RenderPhases {
public:
    static void Install(const EngineInfo& info);
    static void OnFrameEnd(double frameTimeMs);
    static void WritePhaseReport(FILE* f);
    static const char* PhaseName(PhaseId id);
};

} // namespace modern_iv

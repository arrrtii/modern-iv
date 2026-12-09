#include "engine/render_phases.hpp"
#include "core/config.hpp"
#include "core/log.hpp"

#include <windows.h>

#include <atomic>

namespace modern_iv {

namespace {

using FnBuildDrawList = void(__fastcall*)(void* thisPtr, void* edx);

struct PhaseSlot {
    const char* name;
    uint32_t vtableRva;
    FnBuildDrawList origFn;
    FnBuildDrawList hookFn;

    std::atomic<uint64_t> calls{0};
    std::atomic<int64_t>  totalQpcTicks{0};
};

LARGE_INTEGER g_qpcFreq{};
extern PhaseSlot g_phases[static_cast<size_t>(PhaseId::Count)];

// Strictly read-only profiler hook: never skips or alters any rendered pass.
template <PhaseId ID>
void __fastcall HookedBuildDrawList(void* thisPtr, void* edx) {
    auto& slot = g_phases[static_cast<size_t>(ID)];
    slot.calls.fetch_add(1, std::memory_order_relaxed);
    LARGE_INTEGER t0{}, t1{};
    QueryPerformanceCounter(&t0);
    slot.origFn(thisPtr, edx);
    QueryPerformanceCounter(&t1);
    slot.totalQpcTicks.fetch_add(t1.QuadPart - t0.QuadPart, std::memory_order_relaxed);
}

PhaseSlot g_phases[static_cast<size_t>(PhaseId::Count)] = {
    {"CascadeShadows",     0x00A866AC, nullptr, &HookedBuildDrawList<PhaseId::CascadeShadows>},
    {"WarpShadow",         0x00AEC6C4, nullptr, &HookedBuildDrawList<PhaseId::WarpShadow>},
    {"Reflection",         0x00AE55AC, nullptr, &HookedBuildDrawList<PhaseId::Reflection>},
    {"InteriorReflection", 0x00AE55F4, nullptr, &HookedBuildDrawList<PhaseId::InteriorReflection>},
    {"WaterReflection",    0x00AEC3F4, nullptr, &HookedBuildDrawList<PhaseId::WaterReflection>},
    {"MirrorReflection",   0x00AEC43C, nullptr, &HookedBuildDrawList<PhaseId::MirrorReflection>},
    {"SceneToGBuffer",     0x00AEA144, nullptr, &HookedBuildDrawList<PhaseId::SceneToGBuffer>},
    {"LightsToScreen",     0x00AEA184, nullptr, &HookedBuildDrawList<PhaseId::LightsToScreen>},
};

bool g_installed = false;

} // namespace

const char* RenderPhases::PhaseName(PhaseId id) {
    return g_phases[static_cast<size_t>(id)].name;
}

void RenderPhases::Install(const EngineInfo& info) {
    if (g_installed || !info.is12059 || info.imageBase == 0) {
        return;
    }

    // Only hook CRenderPhase vtables when telemetry is explicitly enabled (zero visual or runtime overhead in production)
    if (!Config::Get().enableTelemetry) {
        return;
    }

    QueryPerformanceFrequency(&g_qpcFreq);

    constexpr size_t kSlot7Index = 7;
    int hookedCount = 0;

    for (auto& slot : g_phases) {
        auto* vt = reinterpret_cast<uint32_t*>(info.imageBase + slot.vtableRva);
        MEMORY_BASIC_INFORMATION mbi{};
        if (VirtualQuery(vt + kSlot7Index, &mbi, sizeof(mbi)) == 0 || mbi.State != MEM_COMMIT) {
            continue;
        }

        const uint32_t origAddr = vt[kSlot7Index];
        if (origAddr < info.imageBase || origAddr >= info.imageBase + info.sizeOfImage) {
            continue;
        }

        DWORD oldProt = 0;
        if (VirtualProtect(vt + kSlot7Index, sizeof(uint32_t), PAGE_READWRITE, &oldProt)) {
            slot.origFn = reinterpret_cast<FnBuildDrawList>(origAddr);
            vt[kSlot7Index] = reinterpret_cast<uint32_t>(slot.hookFn);
            VirtualProtect(vt + kSlot7Index, sizeof(uint32_t), oldProt, &oldProt);
            ++hookedCount;
        }
    }

    g_installed = (hookedCount > 0);
    Logger::Info("RenderPhases: Installed %d/%zu read-only profiling hooks",
                 hookedCount, static_cast<size_t>(PhaseId::Count));
}

void RenderPhases::OnFrameEnd(double /*frameTimeMs*/) {}

void RenderPhases::WritePhaseReport(FILE* f) {
    if (!f || !g_installed) return;
    const double invFreqMs = (g_qpcFreq.QuadPart > 0) ? (1000.0 / static_cast<double>(g_qpcFreq.QuadPart)) : 0.0;
    std::fprintf(f, "\n=== CRenderPhase Slot-7 (BuildDrawList) CPU Profile ===\n");
    std::fprintf(f, "  %-20s %10s %12s %12s\n", "Phase", "Calls", "Total(ms)", "AvgExec(ms)");
    for (const auto& s : g_phases) {
        const uint64_t calls = s.calls.load(std::memory_order_relaxed);
        const double totalMs = static_cast<double>(s.totalQpcTicks.load(std::memory_order_relaxed)) * invFreqMs;
        const double avgMs = calls > 0 ? (totalMs / static_cast<double>(calls)) : 0.0;
        std::fprintf(f, "  %-20s %10llu %12.2f %12.4f\n",
                     s.name, static_cast<unsigned long long>(calls), totalMs, avgMs);
    }
}

} // namespace modern_iv

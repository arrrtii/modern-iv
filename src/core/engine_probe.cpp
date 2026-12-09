#include "core/engine_probe.hpp"
#include "core/log.hpp"

#include <windows.h>
#include <psapi.h>

#include <cstdio>
#include <cstring>
#include <vector>

namespace modern_iv {

namespace {
bool IsReadableRange(uintptr_t addr, size_t size) {
    MEMORY_BASIC_INFORMATION mbi{};
    if (VirtualQuery(reinterpret_cast<LPCVOID>(addr), &mbi, sizeof(mbi)) == 0) {
        return false;
    }
    if (mbi.State != MEM_COMMIT) {
        return false;
    }
    const DWORD prot = mbi.Protect & 0xFF;
    const bool readable = (prot == PAGE_READONLY || prot == PAGE_READWRITE ||
                           prot == PAGE_EXECUTE_READ || prot == PAGE_EXECUTE_READWRITE ||
                           prot == PAGE_WRITECOPY || prot == PAGE_EXECUTE_WRITECOPY);
    if (!readable || (mbi.Protect & PAGE_GUARD)) {
        return false;
    }
    const uintptr_t regionEnd = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
    return (addr + size) <= regionEnd;
}
} // namespace

EngineInfo EngineProbe::InspectCurrentProcess() {
    EngineInfo info{};

    HMODULE hExe = GetModuleHandleA(nullptr);
    info.imageBase = reinterpret_cast<uintptr_t>(hExe);

    char pathBuf[MAX_PATH]{};
    if (GetModuleFileNameA(hExe, pathBuf, MAX_PATH) > 0) {
        info.exePath = pathBuf;
    }

    MODULEINFO modInfo{};
    if (GetModuleInformation(GetCurrentProcess(), hExe, &modInfo, sizeof(modInfo))) {
        info.sizeOfImage = modInfo.SizeOfImage;
    }

    if (info.imageBase && IsReadableRange(info.imageBase, sizeof(IMAGE_DOS_HEADER))) {
        const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(info.imageBase);
        if (dos->e_magic == IMAGE_DOS_SIGNATURE) {
            const uintptr_t ntAddr = info.imageBase + static_cast<uintptr_t>(dos->e_lfanew);
            if (IsReadableRange(ntAddr, sizeof(IMAGE_NT_HEADERS32))) {
                const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS32*>(ntAddr);
                if (nt->Signature == IMAGE_NT_SIGNATURE) {
                    info.largeAddressAware = (nt->FileHeader.Characteristics & IMAGE_FILE_LARGE_ADDRESS_AWARE) != 0;
                    info.dynamicBase = (nt->OptionalHeader.DllCharacteristics & IMAGE_DLLCHARACTERISTICS_DYNAMIC_BASE) != 0;
                }
            }
        }
    }

    if (!info.exePath.empty()) {
        DWORD dummy = 0;
        const DWORD verSize = GetFileVersionInfoSizeA(info.exePath.c_str(), &dummy);
        if (verSize > 0) {
            std::vector<uint8_t> verData(verSize);
            if (GetFileVersionInfoA(info.exePath.c_str(), 0, verSize, verData.data())) {
                VS_FIXEDFILEINFO* ffi = nullptr;
                UINT ffiLen = 0;
                if (VerQueryValueA(verData.data(), "\\", reinterpret_cast<LPVOID*>(&ffi), &ffiLen) && ffi) {
                    char verStr[64]{};
                    std::snprintf(verStr, sizeof(verStr), "%u.%u.%u.%u",
                                  HIWORD(ffi->dwFileVersionMS),
                                  LOWORD(ffi->dwFileVersionMS),
                                  HIWORD(ffi->dwFileVersionLS),
                                  LOWORD(ffi->dwFileVersionLS));
                    info.fileVersion = verStr;
                    info.is12059 = (info.fileVersion == "1.2.0.59");
                }
            }
        }
    }

    Logger::Info("EngineProbe: exe='%s' version='%s' base=0x%08X size=0x%08X LAA=%d ASLR=%d",
                 info.exePath.c_str(),
                 info.fileVersion.empty() ? "unknown" : info.fileVersion.c_str(),
                 static_cast<unsigned>(info.imageBase),
                 static_cast<unsigned>(info.sizeOfImage),
                 info.largeAddressAware ? 1 : 0,
                 info.dynamicBase ? 1 : 0);

    return info;
}

void EngineProbe::ProbeKnown12059RenderPhases(const EngineInfo& info) {
    if (!info.is12059 || info.imageBase == 0) {
        return;
    }

    struct PhaseEntry {
        const char* name;
        uint32_t rttiRva;
        uint32_t vtableRva;
    };

    static constexpr PhaseEntry kPhases[] = {
        {"CRenderPhaseCascadeShadows",                 0x00C36B18, 0x00A866AC},
        {"CRenderPhaseReflection",                     0x00C552D4, 0x00AE55AC},
        {"CRenderPhaseInteriorReflection",             0x00C552FC, 0x00AE55F4},
        {"CRenderPhaseWaterReflection",                0x00C56B5C, 0x00AEC3F4},
        {"CRenderPhaseMirrorReflection",               0x00C56B88, 0x00AEC43C},
        {"CRenderPhaseDeferredLighting_SceneToGBuffer",0x00C5663C, 0x00AEA144},
        {"CRenderPhaseDeferredLighting_LightsToScreen",0x00C56678, 0x00AEA184},
        {"CRenderPhaseWarpShadow",                     0x00C56D14, 0x00AEC6C4},
    };

    Logger::Info("EngineProbe: Verifying live 1.2.0.59 CRenderPhase vtables (read-only):");
    for (const auto& p : kPhases) {
        const uintptr_t rttiAddr = info.imageBase + p.rttiRva;
        const uintptr_t vtAddr = info.imageBase + p.vtableRva;
        bool rttiOk = false;
        if (IsReadableRange(rttiAddr, 32)) {
            const char* s = reinterpret_cast<const char*>(rttiAddr);
            rttiOk = (s[0] == '.' && s[1] == '?' && s[2] == 'A' && s[3] == 'V');
        }
        if (IsReadableRange(vtAddr, 8 * sizeof(uint32_t))) {
            const auto* slots = reinterpret_cast<const uint32_t*>(vtAddr);
            Logger::Info("  %-44s rttiOk=%d vt=0x%08X slots=[+0:0x%08X +1:0x%08X +2:0x%08X +3:0x%08X +4:0x%08X +5:0x%08X]",
                         p.name, rttiOk ? 1 : 0, static_cast<unsigned>(vtAddr),
                         slots[0] - static_cast<uint32_t>(info.imageBase),
                         slots[1] - static_cast<uint32_t>(info.imageBase),
                         slots[2] - static_cast<uint32_t>(info.imageBase),
                         slots[3] - static_cast<uint32_t>(info.imageBase),
                         slots[4] - static_cast<uint32_t>(info.imageBase),
                         slots[5] - static_cast<uint32_t>(info.imageBase));
        } else {
            Logger::Warn("  %-44s vtable RVA 0x%08X not readable", p.name, p.vtableRva);
        }
    }
}

void EngineProbe::Apply12059FramePacerUnlock(const EngineInfo& info, bool unlock) {
    if (!info.is12059 || info.imageBase == 0) {
        return;
    }

    // Verified in GTAIV.exe 1.2.0.59:
    // Routine 0x566A10 computes target frame interval = (float[0xC37950] - 0.1f) * (1/60.0f).
    // Default float[0xC37950] = 1.0f -> 0.9 / 60 = 15.000 ms (66.67 FPS).
    // Setting it to 0.1f yields (0.1f - 0.1f) / 60 = 0.000 ms cleanly with zero code patches.
    constexpr uint32_t kPacerScaleRva = 0x00C37950;
    const uintptr_t addr = info.imageBase + kPacerScaleRva;
    if (!IsReadableRange(addr, sizeof(float))) {
        Logger::Warn("FramePacer: RVA 0x%08X not readable!", kPacerScaleRva);
        return;
    }

    auto* pScale = reinterpret_cast<float*>(addr);
    const float curVal = *pScale;
    Logger::Info("FramePacer: Live float at RVA 0x%08X = %.6f (effective cap=%.2f ms)",
                 kPacerScaleRva, curVal, (curVal - 0.1f) * (1000.0f / 60.0f));

    if (!unlock) {
        return;
    }

    // Sanity check that the field matches expected 1.0f (or close to an integer refresh divisor)
    if (curVal >= 0.5f && curVal <= 4.0f) {
        DWORD oldProt = 0;
        if (VirtualProtect(pScale, sizeof(float), PAGE_READWRITE, &oldProt)) {
            *pScale = 0.1f;
            VirtualProtect(pScale, sizeof(float), oldProt, &oldProt);
            Logger::Info("FramePacer: Unlocked! Set float[0x%08X] = 0.1f (target wait = 0.000 ms)", kPacerScaleRva);
        } else {
            Logger::Error("FramePacer: VirtualProtect failed (err=%lu)", GetLastError());
        }
    } else {
        Logger::Warn("FramePacer: Unexpected value %.6f at 0x%08X; refusing to overwrite!", curVal, kPacerScaleRva);
    }
}

void EngineProbe::Apply12059CutsceneCameraFix(const EngineInfo& info, bool enable) {
    if (!enable || !info.is12059 || info.imageBase == 0) {
        return;
    }

    // Verified 27-byte cutscene camera gate in GTAIV.exe 1.2.0.59 at RVA 0x009534F3..0x0095350E:
    //   83 3D [imageBase+0xDD6FD4] 00   cmp dword ptr [global], 0
    //   0F 8E B1 00 00 00               jle +0xB1 (0x9535B1)
    //   83 FF 02                        cmp edi, 2
    //   0F 94 C1                        sete cl
    //   84 C9                           test cl, cl
    //   0F 84 A3 00 00 00               je  +0xA3 (0x9535B1)
    constexpr uint32_t kPatchRva = 0x009534F3;
    constexpr uint32_t kGlobalRva = 0x00DD6FD4;
    constexpr size_t   kPatchLen = 27;

    const uintptr_t addr = info.imageBase + kPatchRva;
    if (!IsReadableRange(addr, kPatchLen)) {
        Logger::Warn("CutsceneCamFix: RVA 0x%08X not readable", kPatchRva);
        return;
    }

    const auto* code = reinterpret_cast<const uint8_t*>(addr);
    const uint32_t expectedGlobalAddr = static_cast<uint32_t>(info.imageBase + kGlobalRva);
    uint32_t actualGlobalAddr = 0;
    std::memcpy(&actualGlobalAddr, code + 2, sizeof(uint32_t));

    static constexpr uint8_t kTailExpected[21] = {
        0x00,
        0x0F, 0x8E, 0xB1, 0x00, 0x00, 0x00,
        0x83, 0xFF, 0x02,
        0x0F, 0x94, 0xC1,
        0x84, 0xC9,
        0x0F, 0x84, 0xA3, 0x00, 0x00, 0x00
    };

    if (code[0] != 0x83 || code[1] != 0x3D || actualGlobalAddr != expectedGlobalAddr ||
        std::memcmp(code + 6, kTailExpected, sizeof(kTailExpected)) != 0) {
        Logger::Warn("CutsceneCamFix: Signature mismatch at RVA 0x%08X (refusing to patch)", kPatchRva);
        return;
    }

    DWORD oldProt = 0;
    if (VirtualProtect(reinterpret_cast<LPVOID>(addr), kPatchLen, PAGE_EXECUTE_READWRITE, &oldProt)) {
        std::memset(reinterpret_cast<void*>(addr), 0x90, kPatchLen);
        FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<LPCVOID>(addr), kPatchLen);
        VirtualProtect(reinterpret_cast<LPVOID>(addr), kPatchLen, oldProt, &oldProt);
        Logger::Info("CutsceneCamFix: Patched 27-byte high-FPS camera gate at RVA 0x%08X", kPatchRva);
    } else {
        Logger::Error("CutsceneCamFix: VirtualProtect failed (err=%lu)", GetLastError());
    }
}

} // namespace modern_iv

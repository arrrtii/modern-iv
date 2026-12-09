#include "core/intro_skip.hpp"
#include "core/log.hpp"

#include <windows.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <fstream>
#include <mutex>
#include <sstream>
#include <string>

namespace modern_iv {

namespace {
using FnCreateFileA = HANDLE(WINAPI*)(LPCSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE);
FnCreateFileA g_origCreateFileA = nullptr;
std::mutex g_cacheMutex;
std::string g_patchedPath;

std::string ToLowerAscii(std::string s) {
    for (char& c : s) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return s;
}

bool EndsWithCaseInsensitive(const std::string& path, const char* suffix) {
    const std::string low = ToLowerAscii(path);
    const std::string suf = ToLowerAscii(suffix);
    if (low.size() < suf.size()) return false;
    return low.compare(low.size() - suf.size(), suf.size(), suf) == 0;
}

// Rewrites Duration on the startup legal/logo blocks (up through END_INTRO + following blank screen)
// to 1ms in a cached temp copy, leaving the vanilla game file completely untouched on disk.
std::string BuildFastLoadingScreensFile(const char* origPath) {
    std::lock_guard<std::mutex> lock(g_cacheMutex);
    if (!g_patchedPath.empty()) {
        return g_patchedPath;
    }

    std::ifstream in(origPath, std::ios::binary);
    if (!in.is_open()) {
        return {};
    }

    std::ostringstream out;
    std::string line;
    bool inIntroPhase = true;
    bool sawEndIntro = false;
    int postEndIntroBlocksLeft = 0;

    while (std::getline(in, line)) {
        std::string trimmed = line;
        if (!trimmed.empty() && trimmed.back() == '\r') trimmed.pop_back();

        if (trimmed == "[16:9]" || trimmed == "[4:3]") {
            inIntroPhase = true;
            sawEndIntro = false;
            postEndIntroBlocksLeft = 0;
        } else if (trimmed.find("Flag") == 0 && trimmed.find("INITIAL_MAIN") != std::string::npos) {
            inIntroPhase = false;
        } else if (trimmed.find("Flag") == 0 && trimmed.find("END_INTRO") != std::string::npos) {
            sawEndIntro = true;
            postEndIntroBlocksLeft = 1; // also fast-forward the 900ms blank screen right after END_INTRO
        } else if (trimmed == "[END]" && sawEndIntro) {
            if (postEndIntroBlocksLeft > 0) {
                --postEndIntroBlocksLeft;
            } else {
                inIntroPhase = false;
                sawEndIntro = false;
            }
        }

        if (inIntroPhase && trimmed.find("Duration") == 0 && trimmed.find(':') != std::string::npos) {
            out << "Duration : 1\r\n";
        } else if (inIntroPhase && trimmed.find("Fade") == 0 && trimmed.find(':') != std::string::npos) {
            out << "Fade : NONE\r\n";
        } else if (inIntroPhase && trimmed.find("StartTime") == 0 && trimmed.find(':') != std::string::npos) {
            out << "StartTime 1 : 0\r\n";
        } else if (inIntroPhase && trimmed.find("EndTime") == 0 && trimmed.find(':') != std::string::npos) {
            out << "EndTime 1 : 1\r\n";
        } else {
            out << line << '\n';
        }
    }

    const std::string outDir = Logger::GetOutputDir();
    if (outDir.empty()) {
        return {};
    }

    const std::string dstPath = outDir + "\\modern-iv-loadingscreens.dat";
    std::ofstream dst(dstPath, std::ios::binary | std::ios::trunc);
    if (!dst.is_open()) {
        return {};
    }
    const std::string content = out.str();
    dst.write(content.data(), static_cast<std::streamsize>(content.size()));
    dst.close();

    g_patchedPath = dstPath;
    Logger::Info("IntroSkip: Generated zero-intro loadingscreens cache at '%s' from '%s'", dstPath.c_str(), origPath);
    return g_patchedPath;
}

HANDLE WINAPI HookedCreateFileA(
    LPCSTR lpFileName,
    DWORD dwDesiredAccess,
    DWORD dwShareMode,
    LPSECURITY_ATTRIBUTES lpSecurityAttributes,
    DWORD dwCreationDisposition,
    DWORD dwFlagsAndAttributes,
    HANDLE hTemplateFile)
{
    if (lpFileName && (dwDesiredAccess & GENERIC_READ) && !(dwDesiredAccess & GENERIC_WRITE)) {
        const std::string path(lpFileName);
        if (EndsWithCaseInsensitive(path, "loadingscreens_pc.dat") ||
            EndsWithCaseInsensitive(path, "loadingscreens_360.dat")) {
            const std::string fastPath = BuildFastLoadingScreensFile(lpFileName);
            if (!fastPath.empty()) {
                Logger::Info("IntroSkip: Redirecting '%s' -> '%s'", lpFileName, fastPath.c_str());
                return g_origCreateFileA(fastPath.c_str(), dwDesiredAccess, dwShareMode,
                                         lpSecurityAttributes, dwCreationDisposition,
                                         dwFlagsAndAttributes, hTemplateFile);
            }
        }
    }
    return g_origCreateFileA(lpFileName, dwDesiredAccess, dwShareMode, lpSecurityAttributes,
                             dwCreationDisposition, dwFlagsAndAttributes, hTemplateFile);
}

bool PatchIatFunction(HMODULE module, const char* dllName, const char* funcName, void* replacement, void** outOrig) {
    if (!module) return false;
    auto* base = reinterpret_cast<uint8_t*>(module);
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return false;

    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS32*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return false;

    const auto& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (dir.VirtualAddress == 0 || dir.Size == 0) return false;

    auto* imp = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(base + dir.VirtualAddress);
    for (; imp->Name != 0; ++imp) {
        const char* curDll = reinterpret_cast<const char*>(base + imp->Name);
        if (_stricmp(curDll, dllName) != 0) continue;

        auto* origThunk = reinterpret_cast<IMAGE_THUNK_DATA32*>(
            base + (imp->OriginalFirstThunk ? imp->OriginalFirstThunk : imp->FirstThunk));
        auto* iatThunk = reinterpret_cast<IMAGE_THUNK_DATA32*>(base + imp->FirstThunk);

        for (; origThunk->u1.AddressOfData != 0; ++origThunk, ++iatThunk) {
            if (IMAGE_SNAP_BY_ORDINAL32(origThunk->u1.Ordinal)) continue;
            const auto* byName = reinterpret_cast<const IMAGE_IMPORT_BY_NAME*>(base + origThunk->u1.AddressOfData);
            if (std::strcmp(reinterpret_cast<const char*>(byName->Name), funcName) == 0) {
                DWORD oldProt = 0;
                if (VirtualProtect(&iatThunk->u1.Function, sizeof(DWORD), PAGE_READWRITE, &oldProt)) {
                    if (outOrig) {
                        *outOrig = reinterpret_cast<void*>(iatThunk->u1.Function);
                    }
                    iatThunk->u1.Function = reinterpret_cast<DWORD>(replacement);
                    VirtualProtect(&iatThunk->u1.Function, sizeof(DWORD), oldProt, &oldProt);
                    return true;
                }
            }
        }
    }
    return false;
}
} // namespace

void IntroSkip::Install() {
    if (g_origCreateFileA) return;
    HMODULE hExe = GetModuleHandleA(nullptr);
    void* orig = nullptr;
    if (PatchIatFunction(hExe, "KERNEL32.dll", "CreateFileA",
                         reinterpret_cast<void*>(&HookedCreateFileA), &orig)) {
        g_origCreateFileA = reinterpret_cast<FnCreateFileA>(orig);
        Logger::Info("IntroSkip: Hooked GTAIV.exe IAT KERNEL32.dll!CreateFileA (orig=0x%p)", orig);
    } else {
        Logger::Warn("IntroSkip: Failed to locate KERNEL32.dll!CreateFileA in GTAIV.exe IAT");
    }
}

} // namespace modern_iv

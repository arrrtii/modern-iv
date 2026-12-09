#include "core/log.hpp"

#include <windows.h>
#include <shlobj.h>

#include <cstdarg>
#include <cstdio>
#include <mutex>

namespace modern_iv {

namespace {
std::mutex g_logMutex;
FILE* g_logFile = nullptr;
std::string g_outputDir;
LARGE_INTEGER g_qpcFreq{};
LARGE_INTEGER g_qpcStart{};

bool IsDirectoryWritable(const std::string& dir) {
    if (dir.empty()) return false;
    const std::string probe = dir + "\\.modern-iv-write-test.tmp";
    HANDLE h = CreateFileA(probe.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    if (h != INVALID_HANDLE_VALUE) {
        CloseHandle(h);
        return true;
    }
    return false;
}

void WriteLine(const char* level, const char* fmt, va_list args) {
    std::lock_guard<std::mutex> lock(g_logMutex);
    if (!g_logFile) {
        return;
    }

    LARGE_INTEGER now{};
    QueryPerformanceCounter(&now);
    double elapsedSec = 0.0;
    if (g_qpcFreq.QuadPart > 0) {
        elapsedSec = static_cast<double>(now.QuadPart - g_qpcStart.QuadPart) /
                     static_cast<double>(g_qpcFreq.QuadPart);
    }

    std::fprintf(g_logFile, "[%9.4f] [%s] [T:%05lu] ",
                 elapsedSec, level, static_cast<unsigned long>(GetCurrentThreadId()));
    std::vfprintf(g_logFile, fmt, args);
    std::fputc('\n', g_logFile);
    std::fflush(g_logFile);
}
} // namespace

std::string Logger::GetFallbackDir() {
    char localAppData[MAX_PATH]{};
    if (SUCCEEDED(SHGetFolderPathA(nullptr, CSIDL_LOCAL_APPDATA, nullptr, 0, localAppData))) {
        return std::string(localAppData) + "\\modern-iv";
    }
    return {};
}

void Logger::Init(const std::string& baseDir, bool enableFileLog) {
    std::lock_guard<std::mutex> lock(g_logMutex);
    if (!g_outputDir.empty()) {
        return;
    }

    QueryPerformanceFrequency(&g_qpcFreq);
    QueryPerformanceCounter(&g_qpcStart);

    if (enableFileLog) {
        g_outputDir = baseDir;
        std::string logPath = g_outputDir + "\\modern-iv.log";
        g_logFile = std::fopen(logPath.c_str(), "w");

        if (!g_logFile) {
            const std::string fallback = GetFallbackDir();
            if (!fallback.empty()) {
                CreateDirectoryA(fallback.c_str(), nullptr);
                g_outputDir = fallback;
                logPath = g_outputDir + "\\modern-iv.log";
                g_logFile = std::fopen(logPath.c_str(), "w");
            }
        }
    } else {
        // Still resolve a writable output directory (for IntroSkip cache) without creating modern-iv.log
        if (IsDirectoryWritable(baseDir)) {
            g_outputDir = baseDir;
        } else {
            const std::string fallback = GetFallbackDir();
            if (!fallback.empty()) {
                CreateDirectoryA(fallback.c_str(), nullptr);
                g_outputDir = fallback;
            } else {
                g_outputDir = baseDir;
            }
        }
    }
}

void Logger::Shutdown() {
    std::lock_guard<std::mutex> lock(g_logMutex);
    if (g_logFile) {
        std::fflush(g_logFile);
        std::fclose(g_logFile);
        g_logFile = nullptr;
    }
}

void Logger::Info(const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    WriteLine("INFO", fmt, args);
    va_end(args);
}

void Logger::Warn(const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    WriteLine("WARN", fmt, args);
    va_end(args);
}

void Logger::Error(const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    WriteLine("ERR ", fmt, args);
    va_end(args);
}

std::string Logger::GetOutputDir() {
    std::lock_guard<std::mutex> lock(g_logMutex);
    return g_outputDir;
}

} // namespace modern_iv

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

void Logger::Init(const std::string& baseDir) {
    std::lock_guard<std::mutex> lock(g_logMutex);
    if (g_logFile) {
        return;
    }

    QueryPerformanceFrequency(&g_qpcFreq);
    QueryPerformanceCounter(&g_qpcStart);

    g_outputDir = baseDir;
    std::string logPath = g_outputDir + "\\modern-iv.log";
    g_logFile = std::fopen(logPath.c_str(), "w");

    if (!g_logFile) {
        char localAppData[MAX_PATH]{};
        if (SUCCEEDED(SHGetFolderPathA(nullptr, CSIDL_LOCAL_APPDATA, nullptr, 0, localAppData))) {
            g_outputDir = std::string(localAppData) + "\\modern-iv";
            CreateDirectoryA(g_outputDir.c_str(), nullptr);
            logPath = g_outputDir + "\\modern-iv.log";
            g_logFile = std::fopen(logPath.c_str(), "w");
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

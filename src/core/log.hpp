#pragma once

#include <string>

namespace modern_iv {

class Logger {
public:
    static void Init(const std::string& baseDir);
    static void Shutdown();
    static void Info(const char* fmt, ...);
    static void Warn(const char* fmt, ...);
    static void Error(const char* fmt, ...);
    static std::string GetOutputDir();
};

} // namespace modern_iv

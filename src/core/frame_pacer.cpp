#include "core/frame_pacer.hpp"
#include "core/config.hpp"
#include "core/log.hpp"

#include <windows.h>
#include <timeapi.h>

#include <atomic>

namespace modern_iv {

namespace {
LARGE_INTEGER g_freq{};
LARGE_INTEGER g_lastFrame{};
bool g_hasLast = false;
bool g_timerPeriodActive = false;
std::atomic<bool> g_qte30Active{false};
bool g_prevF8Down = false;

void SetHighResTimer(bool active) {
    if (active && !g_timerPeriodActive) {
        if (timeBeginPeriod(1) == TIMERR_NOERROR) {
            g_timerPeriodActive = true;
        }
    } else if (!active && g_timerPeriodActive) {
        timeEndPeriod(1);
        g_timerPeriodActive = false;
    }
}
} // namespace

void FramePacer::Init() {
    QueryPerformanceFrequency(&g_freq);
    QueryPerformanceCounter(&g_lastFrame);
    g_hasLast = false;
}

void FramePacer::Shutdown() {
    SetHighResTimer(false);
}

bool FramePacer::IsQte30FpsActive() {
    return g_qte30Active.load(std::memory_order_relaxed);
}

void FramePacer::WaitForNextFrame() {
    const auto& cfg = Config::Get();

    // Standalone Ctrl+F8 hotkey (only when GTA IV is the foreground window!) toggles 30 FPS QTE cap
    if (cfg.qteSafetyHotkey) {
        DWORD fgPid = 0;
        HWND fg = GetForegroundWindow();
        if (fg) GetWindowThreadProcessId(fg, &fgPid);
        const bool isFocused = (fgPid == GetCurrentProcessId());
        const bool comboDown = isFocused &&
                               ((GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0) &&
                               ((GetAsyncKeyState(VK_F8) & 0x8000) != 0);
        if (comboDown && !g_prevF8Down) {
            const bool next = !g_qte30Active.load(std::memory_order_relaxed);
            g_qte30Active.store(next, std::memory_order_relaxed);
            Logger::Info("FramePacer: Ctrl+F8 QTE 30-FPS safety mode -> %s", next ? "ON (30 FPS)" : "OFF");
        }
        g_prevF8Down = comboDown;
    }

    const float limitFps = g_qte30Active.load(std::memory_order_relaxed) ? 30.0f : cfg.customFpsLimit;
    if (limitFps <= 0.0f || g_freq.QuadPart <= 0) {
        SetHighResTimer(false);
        g_hasLast = false;
        return;
    }

    SetHighResTimer(true);

    LARGE_INTEGER now{};
    QueryPerformanceCounter(&now);
    if (!g_hasLast) {
        g_lastFrame = now;
        g_hasLast = true;
        return;
    }

    const int64_t targetTicks = static_cast<int64_t>(static_cast<double>(g_freq.QuadPart) / static_cast<double>(limitFps));
    const int64_t deadline = g_lastFrame.QuadPart + targetTicks;

    // Coarse Sleep(1) while > 2.0ms remain, then microsecond-accurate spin for flat frame times
    const int64_t spinMargin = g_freq.QuadPart / 500; // 2.0 ms
    while (now.QuadPart + spinMargin < deadline) {
        Sleep(1);
        QueryPerformanceCounter(&now);
    }
    while (now.QuadPart < deadline) {
        YieldProcessor();
        QueryPerformanceCounter(&now);
    }

    // Advance deadline smoothly (reset if we fell > 1 frame behind to avoid burst catch-up)
    if (now.QuadPart - deadline > targetTicks) {
        g_lastFrame = now;
    } else {
        g_lastFrame.QuadPart = deadline;
    }
}

} // namespace modern_iv

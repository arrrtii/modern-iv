#pragma once

namespace modern_iv {

class FramePacer {
public:
    static void Init();
    static void Shutdown();
    static void WaitForNextFrame();
    static bool IsQte30FpsActive();
};

} // namespace modern_iv

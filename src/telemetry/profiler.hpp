#pragma once

#include <windows.h>
#include <d3d9.h>

#include <cstdint>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace modern_iv {

class D3D9BufferPool;

struct FrameStats {
    uint32_t frameIndex = 0;
    double timestampSec = 0.0;
    double frameTimeMs = 0.0;
    double presentTimeMs = 0.0;
    double d3d9DrawTimeMs = 0.0;
    double d3d9ConstTimeMs = 0.0;
    double d3d9StateTimeMs = 0.0;
    double d3d9CreateTimeMs = 0.0;
    uint32_t frameCreateTex = 0;
    uint32_t frameCreateVB = 0;
    uint32_t frameCreateIB = 0;
    uint32_t framePoolHitVB = 0;
    uint32_t framePoolHitIB = 0;
    double betweenBeginEndSceneMs = 0.0;

    uint32_t drawPrimitive = 0;
    uint32_t drawIndexedPrimitive = 0;
    uint32_t drawPrimitiveUP = 0;
    uint32_t drawIndexedPrimitiveUP = 0;
    uint64_t totalPrimitives = 0;

    uint32_t setRenderState = 0;
    uint32_t setRenderStateRedundant = 0;
    uint32_t setSamplerState = 0;
    uint32_t setSamplerStateRedundant = 0;
    uint32_t setTexture = 0;
    uint32_t setTextureRedundant = 0;
    uint32_t setVertexShader = 0;
    uint32_t setVertexShaderRedundant = 0;
    uint32_t setPixelShader = 0;
    uint32_t setPixelShaderRedundant = 0;
    uint32_t setVertexDecl = 0;
    uint32_t setVertexDeclRedundant = 0;
    uint32_t setStreamSource = 0;
    uint32_t setStreamSourceRedundant = 0;
    uint32_t setIndices = 0;
    uint32_t setIndicesRedundant = 0;

    uint32_t setVsConstF = 0;
    uint32_t setVsConstFRedundantCalls = 0;
    uint32_t setVsConstFRegs = 0;
    uint32_t setVsConstFSimFlushes = 0;

    uint32_t setPsConstF = 0;
    uint32_t setPsConstFRedundantCalls = 0;
    uint32_t setPsConstFRegs = 0;
    uint32_t setPsConstFSimFlushes = 0;

    uint32_t setConstIB = 0;

    uint32_t setRenderTarget = 0;
    uint32_t setDepthStencil = 0;
    uint32_t clearCalls = 0;
    uint32_t stretchRect = 0;

    uint32_t stateBlockBegin = 0;
    uint32_t stateBlockApply = 0;

    uint32_t queryIssue = 0;
    uint32_t queryGetData = 0;
    uint32_t queryGetDataNotReady = 0;
    double queryGetDataTimeMs = 0.0;

    uint32_t totalDrawCalls() const {
        return drawPrimitive + drawIndexedPrimitive + drawPrimitiveUP + drawIndexedPrimitiveUP;
    }
};

struct FourCCProbe {
    uint32_t format = 0;
    uint32_t usage = 0;
    uint32_t rtype = 0;
    HRESULT hr = S_OK;
    uint32_t count = 0;
};

class Profiler {
public:
    static Profiler& Get();

    void Init();
    void ResetFrameCounters();

    // Per-frame active counters (render thread hot path)
    FrameStats& CurFrame() { return m_cur; }
    double QpcToMs(int64_t ticks) const {
        return (m_qpcFreq.QuadPart > 0)
                   ? (static_cast<double>(ticks) * (1000.0 / static_cast<double>(m_qpcFreq.QuadPart)))
                   : 0.0;
    }
    void RecordDeviceThread(DWORD tid, const char* callSite);
    void RecordConcurrentOverlap(DWORD tidA, DWORD tidB, const char* callSite);
    void OnBeginScene();
    void OnEndScene();
    void OnPresentBegin();
    void OnPresentEnd();

    // Device & environment events
    void RecordCreateDevice(UINT adapter, D3DDEVTYPE devType, DWORD behaviorFlags, const D3DPRESENT_PARAMETERS& pp);
    void RecordReset(const D3DPRESENT_PARAMETERS& pp, HRESULT hr);
    void RecordCheckDeviceFormat(D3DFORMAT checkFormat, DWORD usage, D3DRESOURCETYPE rtype, HRESULT hr);
    void RecordAvailableTextureMem(UINT bytes);
    void RecordResourceCreate(const char* kind, D3DPOOL pool, DWORD usage, D3DFORMAT fmt, uint32_t width, uint32_t height);
    void RecordShaderCreate(bool isPixel, const DWORD* bytecode);
    void RecordD3DPerfEvent(const wchar_t* name);
    void SetBufferPoolStatsSource(const D3D9BufferPool* pool);

    void FlushReport(const char* reason);

private:
    Profiler() = default;
    static std::string FormatToString(D3DFORMAT fmt);
    static uint64_t HashShaderBytecode(const DWORD* bytecode, uint32_t& outDwords);

    std::mutex m_mutex;
    bool m_initialized = false;
    bool m_flushed = false;
    LARGE_INTEGER m_qpcFreq{};
    LARGE_INTEGER m_qpcOrigin{};
    LARGE_INTEGER m_lastPresentEnd{};
    LARGE_INTEGER m_presentStart{};
    LARGE_INTEGER m_beginSceneTime{};
    bool m_inScene = false;
    bool m_hasPrevFrame = false;

    FrameStats m_cur{};
    std::vector<FrameStats> m_frames;

    // Session diagnostics
    std::string m_deviceSummary;
    uint32_t m_resetCount = 0;
    uint32_t m_availTexMemCalls = 0;
    UINT m_availTexMemFirst = 0;
    UINT m_availTexMemMin = UINT_MAX;
    UINT m_availTexMemMax = 0;

    std::vector<FourCCProbe> m_fourCCProbes;
    std::unordered_map<std::string, uint64_t> m_resourcePoolCounts;
    std::unordered_set<uint64_t> m_vsHashes;
    std::unordered_set<uint64_t> m_psHashes;
    uint64_t m_vsCreateCalls = 0;
    uint64_t m_psCreateCalls = 0;

    uint64_t m_d3dPerfCalls = 0;
    std::unordered_set<std::string> m_d3dPerfSamples;

    DWORD m_primaryRenderTid = 0;
    std::unordered_set<DWORD> m_deviceThreadIds;
    uint64_t m_concurrentOverlaps = 0;
    uint32_t m_consecutiveHeavyFrames = 0;
    LARGE_INTEGER m_lastAutoFlush{};
    const D3D9BufferPool* m_bufferPoolStats = nullptr;
    bool m_shaderDumpDirCreated = false;
};

} // namespace modern_iv

#include "telemetry/profiler.hpp"
#include "core/config.hpp"
#include "core/log.hpp"
#include "core/version.hpp"
#include "engine/render_phases.hpp"
#include "renderer/d3d9_buffer_pool.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <numeric>
#include <sstream>

namespace modern_iv {

namespace {
bool IsFourCCFormat(D3DFORMAT fmt) {
    const uint32_t v = static_cast<uint32_t>(fmt);
    if (v <= 0xFFFF) {
        return false;
    }
    for (int i = 0; i < 4; ++i) {
        const unsigned char c = static_cast<unsigned char>((v >> (i * 8)) & 0xFF);
        if (c < 0x20 || c > 0x7E) {
            return false;
        }
    }
    return true;
}

const char* PoolName(D3DPOOL pool) {
    switch (pool) {
        case D3DPOOL_DEFAULT:   return "DEFAULT";
        case D3DPOOL_MANAGED:   return "MANAGED";
        case D3DPOOL_SYSTEMMEM: return "SYSTEMMEM";
        case D3DPOOL_SCRATCH:   return "SCRATCH";
        default:                return "OTHER";
    }
}

std::string DecodeBehaviorFlags(DWORD flags) {
    std::string out;
    auto add = [&](DWORD bit, const char* name) {
        if (flags & bit) {
            if (!out.empty()) out += "|";
            out += name;
        }
    };
    add(D3DCREATE_FPU_PRESERVE, "FPU_PRESERVE");
    add(D3DCREATE_MULTITHREADED, "MULTITHREADED");
    add(D3DCREATE_PUREDEVICE, "PUREDEVICE");
    add(D3DCREATE_SOFTWARE_VERTEXPROCESSING, "SW_VP");
    add(D3DCREATE_HARDWARE_VERTEXPROCESSING, "HW_VP");
    add(D3DCREATE_MIXED_VERTEXPROCESSING, "MIXED_VP");
    add(D3DCREATE_DISABLE_DRIVER_MANAGEMENT, "DISABLE_DRV_MGMT");
    add(D3DCREATE_ADAPTERGROUP_DEVICE, "ADAPTERGROUP");
    add(D3DCREATE_NOWINDOWCHANGES, "NOWINDOWCHANGES");
    return out.empty() ? "NONE" : out;
}

double Percentile(const std::vector<double>& sorted, double p) {
    if (sorted.empty()) return 0.0;
    const double idx = (p / 100.0) * static_cast<double>(sorted.size() - 1);
    const size_t lo = static_cast<size_t>(std::floor(idx));
    const size_t hi = static_cast<size_t>(std::ceil(idx));
    const double frac = idx - static_cast<double>(lo);
    return sorted[lo] * (1.0 - frac) + sorted[hi] * frac;
}

void WriteAggregateSummary(FILE* f, const char* title, const std::vector<const FrameStats*>& slice) {
    std::fprintf(f, "\n=== %s (N = %zu frames) ===\n", title, slice.size());
    if (slice.empty()) {
        std::fprintf(f, "  (no frames recorded)\n");
        return;
    }

    std::vector<double> ft;
    ft.reserve(slice.size());
    double totalMs = 0.0;
    double totalPresentMs = 0.0;
    double totalSceneMs = 0.0;
    double totalDrawMs = 0.0;
    double totalConstMs = 0.0;
    double totalStateMs = 0.0;
    double totalCreateMs = 0.0;
    uint32_t hitches25 = 0;
    uint32_t hitches50 = 0;

    uint64_t sumDraws = 0, sumDP = 0, sumDIP = 0, sumUP = 0, sumPrims = 0;
    uint64_t sumRS = 0, sumRSRed = 0;
    uint64_t sumSS = 0, sumSSRed = 0;
    uint64_t sumTex = 0, sumTexRed = 0;
    uint64_t sumVS = 0, sumVSRed = 0;
    uint64_t sumPS = 0, sumPSRed = 0;
    uint64_t sumVD = 0, sumVDRed = 0;
    uint64_t sumVB = 0, sumVBRed = 0;
    uint64_t sumIB = 0, sumIBRed = 0;
    uint64_t sumVsCF = 0, sumVsCFRed = 0, sumVsCFRegs = 0, sumVsCFSim = 0;
    uint64_t sumPsCF = 0, sumPsCFRed = 0, sumPsCFRegs = 0, sumPsCFSim = 0;
    uint64_t sumConstIB = 0;
    uint64_t sumRT = 0, sumDS = 0, sumClear = 0, sumStretch = 0;
    uint64_t sumSBBegin = 0, sumSBApply = 0;
    uint64_t sumQIssue = 0, sumQGet = 0, sumQNotReady = 0;
    double sumQTimeMs = 0.0;

    for (const auto* s : slice) {
        if (s->frameTimeMs > 0.0) {
            ft.push_back(s->frameTimeMs);
            totalMs += s->frameTimeMs;
            if (s->frameTimeMs > 25.0) ++hitches25;
            if (s->frameTimeMs > 50.0) ++hitches50;
        }
        totalPresentMs += s->presentTimeMs;
        totalSceneMs += s->betweenBeginEndSceneMs;
        totalDrawMs += s->d3d9DrawTimeMs;
        totalConstMs += s->d3d9ConstTimeMs;
        totalStateMs += s->d3d9StateTimeMs;
        totalCreateMs += s->d3d9CreateTimeMs;
        sumDraws += s->totalDrawCalls();
        sumDP += s->drawPrimitive;
        sumDIP += s->drawIndexedPrimitive;
        sumUP += s->drawPrimitiveUP + s->drawIndexedPrimitiveUP;
        sumPrims += s->totalPrimitives;

        sumRS += s->setRenderState;       sumRSRed += s->setRenderStateRedundant;
        sumSS += s->setSamplerState;      sumSSRed += s->setSamplerStateRedundant;
        sumTex += s->setTexture;          sumTexRed += s->setTextureRedundant;
        sumVS += s->setVertexShader;      sumVSRed += s->setVertexShaderRedundant;
        sumPS += s->setPixelShader;       sumPSRed += s->setPixelShaderRedundant;
        sumVD += s->setVertexDecl;        sumVDRed += s->setVertexDeclRedundant;
        sumVB += s->setStreamSource;      sumVBRed += s->setStreamSourceRedundant;
        sumIB += s->setIndices;           sumIBRed += s->setIndicesRedundant;

        sumVsCF += s->setVsConstF;        sumVsCFRed += s->setVsConstFRedundantCalls;
        sumVsCFRegs += s->setVsConstFRegs; sumVsCFSim += s->setVsConstFSimFlushes;
        sumPsCF += s->setPsConstF;        sumPsCFRed += s->setPsConstFRedundantCalls;
        sumPsCFRegs += s->setPsConstFRegs; sumPsCFSim += s->setPsConstFSimFlushes;
        sumConstIB += s->setConstIB;

        sumRT += s->setRenderTarget;      sumDS += s->setDepthStencil;
        sumClear += s->clearCalls;        sumStretch += s->stretchRect;
        sumSBBegin += s->stateBlockBegin; sumSBApply += s->stateBlockApply;
        sumQIssue += s->queryIssue;       sumQGet += s->queryGetData;
        sumQNotReady += s->queryGetDataNotReady;
        sumQTimeMs += s->queryGetDataTimeMs;
    }

    const double n = static_cast<double>(slice.size());
    std::sort(ft.begin(), ft.end());
    const double avgMs = ft.empty() ? 0.0 : (totalMs / static_cast<double>(ft.size()));
    const double avgFps = avgMs > 0.0 ? (1000.0 / avgMs) : 0.0;
    const double p50 = Percentile(ft, 50.0);
    const double p95 = Percentile(ft, 95.0);
    const double p99 = Percentile(ft, 99.0);
    const double p999 = Percentile(ft, 99.9);
    const double low1Fps = p99 > 0.0 ? (1000.0 / p99) : 0.0;
    const double low01Fps = p999 > 0.0 ? (1000.0 / p999) : 0.0;

    auto pct = [](uint64_t num, uint64_t den) -> double {
        return den > 0 ? (100.0 * static_cast<double>(num) / static_cast<double>(den)) : 0.0;
    };

    std::fprintf(f, "  Duration:        %.2f sec\n", totalMs / 1000.0);
    std::fprintf(f, "  Avg FPS:         %.2f (avg %.2f ms | median %.2f ms)\n", avgFps, avgMs, p50);
    std::fprintf(f, "  1%% Low FPS:      %.2f (p99 %.2f ms | p95 %.2f ms)\n", low1Fps, p99, p95);
    std::fprintf(f, "  0.1%% Low FPS:    %.2f (p99.9 %.2f ms)\n", low01Fps, p999);
    std::fprintf(f, "  Hitches:         >25ms: %u | >50ms: %u\n", hitches25, hitches50);
    std::fprintf(f, "  Avg Present():   %.2f ms (%.1f%% of frame time)\n",
                 totalPresentMs / n, avgMs > 0.0 ? (100.0 * (totalPresentMs / n) / avgMs) : 0.0);
    std::fprintf(f, "  Timing Split:    Begin..EndScene=%.2f ms (%.1f%%) | OutsideScene=%.2f ms\n",
                 totalSceneMs / n, avgMs > 0.0 ? (100.0 * (totalSceneMs / n) / avgMs) : 0.0,
                 std::max(0.0, avgMs - (totalSceneMs / n) - (totalPresentMs / n)));
    std::fprintf(f, "  D3D9 API Split:  Draw*=%.2f ms | ConstF=%.2f ms | State/Bind/RT=%.2f ms | CreateRes=%.2f ms | TotalAPI=%.2f ms (%.1f%% of frame)\n",
                 totalDrawMs / n, totalConstMs / n, totalStateMs / n, totalCreateMs / n,
                 (totalDrawMs + totalConstMs + totalStateMs + totalCreateMs + totalPresentMs) / n,
                 avgMs > 0.0 ? (100.0 * ((totalDrawMs + totalConstMs + totalStateMs + totalCreateMs + totalPresentMs) / n) / avgMs) : 0.0);

    std::fprintf(f, "  Draw Calls/frm:  %.1f total (DIP=%.1f, DP=%.1f, UP=%.1f) | Prims/frm=%.0f\n",
                 sumDraws / n, sumDIP / n, sumDP / n, sumUP / n, sumPrims / n);
    std::fprintf(f, "  RT/DS/Clear/Str: SetRT=%.1f | SetDS=%.1f | Clear=%.1f | StretchRect=%.1f\n",
                 sumRT / n, sumDS / n, sumClear / n, sumStretch / n);
    std::fprintf(f, "  State Redundancy (per frame):\n");
    std::fprintf(f, "    SetRenderState:  %7.1f (%5.1f%% redundant)\n", sumRS / n, pct(sumRSRed, sumRS));
    std::fprintf(f, "    SetSamplerState: %7.1f (%5.1f%% redundant)\n", sumSS / n, pct(sumSSRed, sumSS));
    std::fprintf(f, "    SetTexture:      %7.1f (%5.1f%% redundant)\n", sumTex / n, pct(sumTexRed, sumTex));
    std::fprintf(f, "    SetVertexShader: %7.1f (%5.1f%% redundant)\n", sumVS / n, pct(sumVSRed, sumVS));
    std::fprintf(f, "    SetPixelShader:  %7.1f (%5.1f%% redundant)\n", sumPS / n, pct(sumPSRed, sumPS));
    std::fprintf(f, "    SetVertexDecl:   %7.1f (%5.1f%% redundant)\n", sumVD / n, pct(sumVDRed, sumVD));
    std::fprintf(f, "    SetStreamSource: %7.1f (%5.1f%% redundant)\n", sumVB / n, pct(sumVBRed, sumVB));
    std::fprintf(f, "    SetIndices:      %7.1f (%5.1f%% redundant)\n", sumIB / n, pct(sumIBRed, sumIB));
    std::fprintf(f, "  Shader Constants (per frame):\n");
    std::fprintf(f, "    SetVSConstF:     %7.1f calls (%.1f%% redundant) | %.0f vec4s | sim batched flushes=%.1f (%.1f%% call reduction)\n",
                 sumVsCF / n, pct(sumVsCFRed, sumVsCF), sumVsCFRegs / n, sumVsCFSim / n,
                 sumVsCF > 0 ? (100.0 * (1.0 - static_cast<double>(sumVsCFSim) / static_cast<double>(sumVsCF))) : 0.0);
    std::fprintf(f, "    SetPSConstF:     %7.1f calls (%.1f%% redundant) | %.0f vec4s | sim batched flushes=%.1f (%.1f%% call reduction)\n",
                 sumPsCF / n, pct(sumPsCFRed, sumPsCF), sumPsCFRegs / n, sumPsCFSim / n,
                 sumPsCF > 0 ? (100.0 * (1.0 - static_cast<double>(sumPsCFSim) / static_cast<double>(sumPsCF))) : 0.0);
    std::fprintf(f, "    SetConstI/B:     %7.1f calls\n", sumConstIB / n);
    std::fprintf(f, "  StateBlocks:       Begin=%.2f/frm | Apply=%.2f/frm\n", sumSBBegin / n, sumSBApply / n);
    std::fprintf(f, "  Queries:           Issue=%.2f/frm | GetData=%.2f/frm (S_FALSE=%.2f/frm, %.3f ms/frm)\n",
                 sumQIssue / n, sumQGet / n, sumQNotReady / n, sumQTimeMs / n);
}
} // namespace

Profiler& Profiler::Get() {
    static Profiler instance;
    return instance;
}

void Profiler::Init() {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_initialized) return;
    QueryPerformanceFrequency(&m_qpcFreq);
    QueryPerformanceCounter(&m_qpcOrigin);
    if (Config::Get().enableTelemetry) {
        m_frames.reserve(32768);
    }
    m_initialized = true;

    if (Config::Get().enableTelemetry) {
        using FnNtQueryTimerResolution = LONG(NTAPI*)(PULONG, PULONG, PULONG);
        if (HMODULE ntdll = GetModuleHandleA("ntdll.dll")) {
            auto fn = reinterpret_cast<FnNtQueryTimerResolution>(GetProcAddress(ntdll, "NtQueryTimerResolution"));
            if (fn) {
                ULONG minRes = 0, maxRes = 0, curRes = 0;
                if (fn(&minRes, &maxRes, &curRes) == 0) {
                    Logger::Info("TimerResolution: current=%.3f ms (min=%.3f ms, max=%.3f ms)",
                                 curRes / 10000.0, minRes / 10000.0, maxRes / 10000.0);
                }
            }
        }
    }
}

void Profiler::ResetFrameCounters() {
    m_cur = FrameStats{};
}

void Profiler::RecordDeviceThread(DWORD tid, const char* callSite) {
    if (m_primaryRenderTid == tid) {
        return; // lock-free fast path on primary render thread
    }
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_primaryRenderTid == 0) {
        m_primaryRenderTid = tid;
    }
    if (m_deviceThreadIds.insert(tid).second) {
        Logger::Info("DeviceThread observed: TID=%lu first seen at %s", static_cast<unsigned long>(tid), callSite);
    }
}

void Profiler::RecordConcurrentOverlap(DWORD tidA, DWORD tidB, const char* callSite) {
    std::lock_guard<std::mutex> lock(m_mutex);
    ++m_concurrentOverlaps;
    if (m_concurrentOverlaps <= 16) {
        Logger::Warn("DeviceConcurrency: OVERLAP #%llu between TID=%lu and TID=%lu at %s!",
                     static_cast<unsigned long long>(m_concurrentOverlaps),
                     static_cast<unsigned long>(tidA), static_cast<unsigned long>(tidB), callSite);
    }
}

void Profiler::OnBeginScene() {
    QueryPerformanceCounter(&m_beginSceneTime);
    m_inScene = true;
}

void Profiler::OnEndScene() {
    if (!m_inScene) return;
    LARGE_INTEGER now{};
    QueryPerformanceCounter(&now);
    m_cur.betweenBeginEndSceneMs += QpcToMs(now.QuadPart - m_beginSceneTime.QuadPart);
    m_inScene = false;
}

void Profiler::OnPresentBegin() {
    QueryPerformanceCounter(&m_presentStart);
}

void Profiler::OnPresentEnd() {
    LARGE_INTEGER now{};
    QueryPerformanceCounter(&now);

    const double invFreqMs = (m_qpcFreq.QuadPart > 0) ? (1000.0 / static_cast<double>(m_qpcFreq.QuadPart)) : 0.0;
    m_cur.presentTimeMs = static_cast<double>(now.QuadPart - m_presentStart.QuadPart) * invFreqMs;
    m_cur.timestampSec = static_cast<double>(now.QuadPart - m_qpcOrigin.QuadPart) * (invFreqMs / 1000.0);

    if (m_hasPrevFrame) {
        m_cur.frameTimeMs = static_cast<double>(now.QuadPart - m_lastPresentEnd.QuadPart) * invFreqMs;
    } else {
        m_cur.frameTimeMs = 0.0;
        m_hasPrevFrame = true;
    }
    m_lastPresentEnd = now;

    const uint32_t dc = m_cur.totalDrawCalls();
    if (dc >= 100 && m_cur.frameTimeMs >= 20.0) {
        const double outsideMs = std::max(0.0, m_cur.frameTimeMs - m_cur.betweenBeginEndSceneMs - m_cur.presentTimeMs);
        Logger::Warn("HITCH t=%.2fs total=%.2fms | Scene=%.2fms Outside=%.2fms Present=%.2fms | Draw=%.2fms Const=%.2fms State=%.2fms Create=%.2fms (Tex=%u VB=%u[hit=%u] IB=%u[hit=%u]) draws=%u",
                     m_cur.timestampSec, m_cur.frameTimeMs,
                     m_cur.betweenBeginEndSceneMs, outsideMs, m_cur.presentTimeMs,
                     m_cur.d3d9DrawTimeMs, m_cur.d3d9ConstTimeMs, m_cur.d3d9StateTimeMs, m_cur.d3d9CreateTimeMs,
                     m_cur.frameCreateTex, m_cur.frameCreateVB, m_cur.framePoolHitVB,
                     m_cur.frameCreateIB, m_cur.framePoolHitIB, dc);
    }
    if (dc >= 100 && m_cur.frameTimeMs > 0.0) {
        RenderPhases::OnFrameEnd(m_cur.frameTimeMs);
    }
    bool triggerFlush = false;
    const char* flushReason = nullptr;

    {
        std::lock_guard<std::mutex> lock(m_mutex);
        // Avoid filling the 200k telemetry buffer with 10,000 FPS loading-screen blank frames
        if ((dc >= 50 || m_frames.size() < 2000) && m_frames.size() < 200000) {
            m_cur.frameIndex = static_cast<uint32_t>(m_frames.size());
            m_frames.push_back(m_cur);
        }

        if (dc >= 200) {
            ++m_consecutiveHeavyFrames;
        } else {
            if (m_consecutiveHeavyFrames >= 600) {
                triggerFlush = true;
                flushReason = "Heavy3DSegmentEnded";
            }
            m_consecutiveHeavyFrames = 0;
        }
    }

    m_cur = FrameStats{};

    if (triggerFlush) {
        FlushReport(flushReason);
    }
}

std::string Profiler::FormatToString(D3DFORMAT fmt) {
    if (IsFourCCFormat(fmt)) {
        const uint32_t v = static_cast<uint32_t>(fmt);
        char s[5] = {
            static_cast<char>(v & 0xFF),
            static_cast<char>((v >> 8) & 0xFF),
            static_cast<char>((v >> 16) & 0xFF),
            static_cast<char>((v >> 24) & 0xFF),
            '\0'
        };
        return std::string("FourCC('") + s + "')";
    }
    char buf[32]{};
    std::snprintf(buf, sizeof(buf), "0x%08X", static_cast<unsigned>(fmt));
    return buf;
}

uint64_t Profiler::HashShaderBytecode(const DWORD* bytecode, uint32_t& outDwords) {
    outDwords = 0;
    if (!bytecode) return 0;
    uint64_t h = 14695981039346656037ULL;
    // D3D9 shader bytecode terminates with 0x0000FFFF (D3DSIO_END)
    for (uint32_t i = 0; i < 65536; ++i) {
        const DWORD tok = bytecode[i];
        h ^= static_cast<uint64_t>(tok);
        h *= 1099511628211ULL;
        outDwords = i + 1;
        if (tok == 0x0000FFFF) {
            break;
        }
    }
    return h;
}

void Profiler::RecordCreateDevice(UINT adapter, D3DDEVTYPE devType, DWORD behaviorFlags, const D3DPRESENT_PARAMETERS& pp) {
    std::ostringstream oss;
    oss << "Adapter=" << adapter
        << " DevType=" << static_cast<int>(devType)
        << " BehaviorFlags=0x" << std::hex << behaviorFlags << std::dec
        << " (" << DecodeBehaviorFlags(behaviorFlags) << ")"
        << " BackBuffer=" << pp.BackBufferWidth << "x" << pp.BackBufferHeight
        << " Fmt=" << FormatToString(pp.BackBufferFormat)
        << " Count=" << pp.BackBufferCount
        << " SwapEffect=" << static_cast<int>(pp.SwapEffect)
        << " Windowed=" << pp.Windowed
        << " AutoDS=" << pp.EnableAutoDepthStencil
        << " DSFmt=" << FormatToString(pp.AutoDepthStencilFormat)
        << " RefreshHz=" << pp.FullScreen_RefreshRateInHz
        << " PresentInterval=0x" << std::hex << pp.PresentationInterval << std::dec;

    std::lock_guard<std::mutex> lock(m_mutex);
    // Do not let auxiliary SW_VP dummy devices (e.g., 120x61) overwrite the main HAL device summary
    if (m_deviceSummary.empty() || !(behaviorFlags & D3DCREATE_SOFTWARE_VERTEXPROCESSING)) {
        m_deviceSummary = oss.str();
    }
    Logger::Info("CreateDevice: %s", oss.str().c_str());
}

void Profiler::RecordReset(const D3DPRESENT_PARAMETERS& pp, HRESULT hr) {
    std::lock_guard<std::mutex> lock(m_mutex);
    ++m_resetCount;
    Logger::Info("Device::Reset #%u -> hr=0x%08X (%ux%u Windowed=%d SwapEffect=%d Interval=0x%X)",
                 m_resetCount, static_cast<unsigned>(hr),
                 pp.BackBufferWidth, pp.BackBufferHeight, pp.Windowed,
                 static_cast<int>(pp.SwapEffect), pp.PresentationInterval);
}

void Profiler::RecordCheckDeviceFormat(D3DFORMAT checkFormat, DWORD usage, D3DRESOURCETYPE rtype, HRESULT hr) {
    if (!IsFourCCFormat(checkFormat)) {
        return;
    }
    std::lock_guard<std::mutex> lock(m_mutex);
    for (auto& p : m_fourCCProbes) {
        if (p.format == static_cast<uint32_t>(checkFormat) && p.usage == usage && p.rtype == static_cast<uint32_t>(rtype) && p.hr == hr) {
            ++p.count;
            return;
        }
    }
    m_fourCCProbes.push_back({static_cast<uint32_t>(checkFormat), usage, static_cast<uint32_t>(rtype), hr, 1});
}

void Profiler::RecordAvailableTextureMem(UINT bytes) {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_availTexMemCalls == 0) {
        m_availTexMemFirst = bytes;
    }
    ++m_availTexMemCalls;
    m_availTexMemMin = std::min(m_availTexMemMin, bytes);
    m_availTexMemMax = std::max(m_availTexMemMax, bytes);
}

void Profiler::RecordResourceCreate(const char* kind, D3DPOOL pool, DWORD /*usage*/, D3DFORMAT /*fmt*/, uint32_t /*width*/, uint32_t /*height*/) {
    std::lock_guard<std::mutex> lock(m_mutex);
    std::string key = std::string(kind) + ":" + PoolName(pool);
    m_resourcePoolCounts[key]++;
}

void Profiler::RecordShaderCreate(bool isPixel, const DWORD* bytecode) {
    uint32_t dwords = 0;
    const uint64_t h = HashShaderBytecode(bytecode, dwords);
    bool isNew = false;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (isPixel) {
            ++m_psCreateCalls;
            if (h) isNew = m_psHashes.insert(h).second;
        } else {
            ++m_vsCreateCalls;
            if (h) isNew = m_vsHashes.insert(h).second;
        }
    }

    if (isNew && bytecode && dwords > 0 && Config::Get().dumpShaders) {
        const std::string outDir = Logger::GetOutputDir();
        if (!outDir.empty()) {
            const std::string shaderDir = outDir + "\\modern-iv-shaders";
            if (!m_shaderDumpDirCreated) {
                CreateDirectoryA(shaderDir.c_str(), nullptr);
                m_shaderDumpDirCreated = true;
            }
            char fname[64]{};
            std::snprintf(fname, sizeof(fname), "\\%s_%016llx.bin",
                          isPixel ? "ps" : "vs",
                          static_cast<unsigned long long>(h));
            const std::string fullPath = shaderDir + fname;
            if (FILE* sf = std::fopen(fullPath.c_str(), "wb")) {
                std::fwrite(bytecode, sizeof(DWORD), dwords, sf);
                std::fclose(sf);
            }
        }
    }
}

void Profiler::SetBufferPoolStatsSource(const D3D9BufferPool* pool) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_bufferPoolStats = pool;
}

void Profiler::RecordD3DPerfEvent(const wchar_t* name) {
    std::lock_guard<std::mutex> lock(m_mutex);
    ++m_d3dPerfCalls;
    if (name && m_d3dPerfSamples.size() < 64) {
        char buf[128]{};
        WideCharToMultiByte(CP_UTF8, 0, name, -1, buf, sizeof(buf) - 1, nullptr, nullptr);
        if (buf[0]) {
            m_d3dPerfSamples.insert(buf);
        }
    }
}

void Profiler::FlushReport(const char* reason) {
    if (!Config::Get().enableTelemetry) {
        return;
    }
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_frames.empty()) {
        Logger::Warn("Profiler::FlushReport(%s): 0 frames recorded (curFrame draws=%u, DIP=%u, SetRS=%u, VS=%llu, PS=%llu, AvailMemCalls=%u)",
                     reason, m_cur.totalDrawCalls(), m_cur.drawIndexedPrimitive, m_cur.setRenderState,
                     static_cast<unsigned long long>(m_vsCreateCalls),
                     static_cast<unsigned long long>(m_psCreateCalls),
                     m_availTexMemCalls);
        return;
    }

    const std::string outDir = Logger::GetOutputDir();
    if (outDir.empty()) {
        return;
    }

    const std::string reportPath = outDir + "\\modern-iv-report.txt";
    FILE* f = std::fopen(reportPath.c_str(), "w");
    if (!f) {
        Logger::Error("Profiler: Failed to open '%s' for writing", reportPath.c_str());
        return;
    }

    std::fprintf(f, "modern-iv v%s Telemetry Report (flush reason: %s)\n", MODERN_IV_VERSION_STR, reason);
    std::fprintf(f, "=====================================================\n");
    std::fprintf(f, "Device: %s\n", m_deviceSummary.c_str());
    std::fprintf(f, "Device Resets: %u\n", m_resetCount);
    std::fprintf(f, "Device Calling Threads: %zu (primary TID=%lu) | Concurrent Overlaps: %llu\n",
                 m_deviceThreadIds.size(), static_cast<unsigned long>(m_primaryRenderTid),
                 static_cast<unsigned long long>(m_concurrentOverlaps));
    std::fprintf(f, "GetAvailableTextureMem: calls=%u | first=%u MB | min=%u MB | max=%u MB\n",
                 m_availTexMemCalls,
                 m_availTexMemFirst / (1024 * 1024),
                 m_availTexMemCalls ? (m_availTexMemMin / (1024 * 1024)) : 0,
                 m_availTexMemMax / (1024 * 1024));
    std::fprintf(f, "Shaders Created: VS=%llu (%zu unique) | PS=%llu (%zu unique)\n",
                 static_cast<unsigned long long>(m_vsCreateCalls), m_vsHashes.size(),
                 static_cast<unsigned long long>(m_psCreateCalls), m_psHashes.size());
    std::fprintf(f, "D3DPERF Events: %llu calls (%zu unique names)\n",
                 static_cast<unsigned long long>(m_d3dPerfCalls), m_d3dPerfSamples.size());
    if (!m_d3dPerfSamples.empty()) {
        std::fprintf(f, "  Sample D3DPERF markers:\n");
        for (const auto& s : m_d3dPerfSamples) {
            std::fprintf(f, "    - %s\n", s.c_str());
        }
    }

    std::fprintf(f, "\nResource Creations by Type:Pool:\n");
    std::vector<std::pair<std::string, uint64_t>> sortedRes(m_resourcePoolCounts.begin(), m_resourcePoolCounts.end());
    std::sort(sortedRes.begin(), sortedRes.end());
    for (const auto& kv : sortedRes) {
        std::fprintf(f, "  %-28s : %llu\n", kv.first.c_str(), static_cast<unsigned long long>(kv.second));
    }

    std::fprintf(f, "\nFourCC CheckDeviceFormat Probes:\n");
    for (const auto& p : m_fourCCProbes) {
        std::fprintf(f, "  %-16s usage=0x%08X rtype=%u hr=0x%08X (x%u)\n",
                     FormatToString(static_cast<D3DFORMAT>(p.format)).c_str(),
                     p.usage, p.rtype, static_cast<unsigned>(p.hr), p.count);
    }

    // Build slices: All frames, Active 3D frames (>= 100 draws), and Longest Contiguous Heavy 3D Segment (>= 200 draws)
    std::vector<const FrameStats*> allFrames;
    std::vector<const FrameStats*> active3D;
    allFrames.reserve(m_frames.size());
    active3D.reserve(m_frames.size());

    size_t bestStart = 0, bestLen = 0;
    size_t curStart = 0, curLen = 0;

    for (size_t i = 0; i < m_frames.size(); ++i) {
        const auto& s = m_frames[i];
        allFrames.push_back(&s);
        const uint32_t dc = s.totalDrawCalls();
        if (dc >= 100) {
            active3D.push_back(&s);
        }
        if (dc >= 200) {
            if (curLen == 0) curStart = i;
            ++curLen;
            if (curLen > bestLen) {
                bestLen = curLen;
                bestStart = curStart;
            }
        } else {
            curLen = 0;
        }
    }

    std::vector<const FrameStats*> longestHeavy;
    longestHeavy.reserve(bestLen);
    for (size_t i = bestStart; i < bestStart + bestLen; ++i) {
        longestHeavy.push_back(&m_frames[i]);
    }

    WriteAggregateSummary(f, "ALL FRAMES", allFrames);
    WriteAggregateSummary(f, "ACTIVE 3D FRAMES (>= 100 draw calls)", active3D);
    WriteAggregateSummary(f, "LONGEST HEAVY 3D SEGMENT (>= 200 draw calls, e.g. Benchmark)", longestHeavy);
    RenderPhases::WritePhaseReport(f);
    if (m_bufferPoolStats) {
        m_bufferPoolStats->WriteStats(f);
    }

    std::fclose(f);

    // Also write per-frame CSV
    const std::string csvPath = outDir + "\\modern-iv-frames.csv";
    FILE* cf = std::fopen(csvPath.c_str(), "w");
    if (cf) {
        std::fprintf(cf, "frame,timestamp_s,frame_ms,present_ms,scene_ms,draw_api_ms,const_api_ms,state_api_ms,create_api_ms,c_tex,c_vb,c_ib,draws,dip,dp,up,prims,rs,rs_red,ss,ss_red,tex,tex_red,vs,vs_red,ps,ps_red,vscf,vscf_red,vscf_sim,pscf,pscf_red,pscf_sim,rt,ds,clear,q_get,q_miss,q_ms\n");
        for (const auto& s : m_frames) {
            std::fprintf(cf, "%u,%.4f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%u,%u,%u,%u,%u,%u,%u,%llu,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%.3f\n",
                         s.frameIndex, s.timestampSec, s.frameTimeMs, s.presentTimeMs,
                         s.betweenBeginEndSceneMs, s.d3d9DrawTimeMs, s.d3d9ConstTimeMs,
                         s.d3d9StateTimeMs, s.d3d9CreateTimeMs,
                         s.frameCreateTex, s.frameCreateVB, s.frameCreateIB,
                         s.totalDrawCalls(), s.drawIndexedPrimitive, s.drawPrimitive,
                         s.drawPrimitiveUP + s.drawIndexedPrimitiveUP,
                         static_cast<unsigned long long>(s.totalPrimitives),
                         s.setRenderState, s.setRenderStateRedundant,
                         s.setSamplerState, s.setSamplerStateRedundant,
                         s.setTexture, s.setTextureRedundant,
                         s.setVertexShader, s.setVertexShaderRedundant,
                         s.setPixelShader, s.setPixelShaderRedundant,
                         s.setVsConstF, s.setVsConstFRedundantCalls, s.setVsConstFSimFlushes,
                         s.setPsConstF, s.setPsConstFRedundantCalls, s.setPsConstFSimFlushes,
                         s.setRenderTarget, s.setDepthStencil, s.clearCalls,
                         s.queryGetData, s.queryGetDataNotReady, s.queryGetDataTimeMs);
        }
        std::fclose(cf);
    }

    m_flushed = true;
    Logger::Info("Profiler: Wrote report to '%s' (%zu frames)", reportPath.c_str(), m_frames.size());
}

} // namespace modern_iv

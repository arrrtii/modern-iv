#include "renderer/d3d9_proxy.hpp"
#include "renderer/d3d9_buffer_pool.hpp"
#include "core/config.hpp"
#include "core/frame_pacer.hpp"
#include "core/log.hpp"
#include "telemetry/profiler.hpp"

#include <emmintrin.h>
#include <intrin.h>

#include <algorithm>
#include <bit>
#include <cstring>

namespace {
struct ScopedConcurrencyGuard {
    std::atomic<DWORD>& activeTid;
    DWORD selfTid;
    bool enabled;
    ScopedConcurrencyGuard(std::atomic<DWORD>& atom, bool en, const char* site)
        : activeTid(atom), selfTid(0), enabled(en)
    {
        if (!enabled) return;
        selfTid = GetCurrentThreadId();
        DWORD expected = 0;
        if (!activeTid.compare_exchange_strong(expected, selfTid, std::memory_order_acquire)) {
            if (expected != selfTid) {
                modern_iv::Profiler::Get().RecordConcurrentOverlap(expected, selfTid, site);
            }
        }
    }
    ~ScopedConcurrencyGuard() {
        if (!enabled) return;
        DWORD expected = selfTid;
        activeTid.compare_exchange_strong(expected, 0, std::memory_order_release);
    }
};
} // namespace

namespace modern_iv {

// -----------------------------------------------------------------------------
// ProxyQuery9
// -----------------------------------------------------------------------------
ProxyQuery9::ProxyQuery9(IDirect3DQuery9* real, ProxyDirect3DDevice9* device)
    : m_real(real), m_device(device)
{
    if (m_device) m_device->AddRef();
    QueryPerformanceFrequency(&m_qpcFreq);
}

ProxyQuery9::~ProxyQuery9() {
    if (m_real) {
        m_real->Release();
        m_real = nullptr;
    }
    if (m_device) {
        m_device->Release();
        m_device = nullptr;
    }
}

HRESULT STDMETHODCALLTYPE ProxyQuery9::QueryInterface(REFIID riid, void** ppvObj) {
    if (!ppvObj) return E_POINTER;
    if (riid == __uuidof(IUnknown) || riid == __uuidof(IDirect3DQuery9)) {
        *ppvObj = this;
        AddRef();
        return S_OK;
    }
    return m_real->QueryInterface(riid, ppvObj);
}

ULONG STDMETHODCALLTYPE ProxyQuery9::AddRef() {
    return ++m_refCount;
}

ULONG STDMETHODCALLTYPE ProxyQuery9::Release() {
    const ULONG refs = --m_refCount;
    if (refs == 0) {
        delete this;
    }
    return refs;
}

HRESULT STDMETHODCALLTYPE ProxyQuery9::GetDevice(IDirect3DDevice9** ppDevice) {
    if (!ppDevice) return D3DERR_INVALIDCALL;
    *ppDevice = m_device;
    if (m_device) m_device->AddRef();
    return S_OK;
}

D3DQUERYTYPE STDMETHODCALLTYPE ProxyQuery9::GetType() {
    return m_real->GetType();
}

DWORD STDMETHODCALLTYPE ProxyQuery9::GetDataSize() {
    return m_real->GetDataSize();
}

HRESULT STDMETHODCALLTYPE ProxyQuery9::Issue(DWORD dwIssueFlags) {
    ++Profiler::Get().CurFrame().queryIssue;
    return m_real->Issue(dwIssueFlags);
}

HRESULT STDMETHODCALLTYPE ProxyQuery9::GetData(void* pData, DWORD dwSize, DWORD dwGetDataFlags) {
    LARGE_INTEGER t0{}, t1{};
    QueryPerformanceCounter(&t0);
    const HRESULT hr = m_real->GetData(pData, dwSize, dwGetDataFlags);
    QueryPerformanceCounter(&t1);

    auto& f = Profiler::Get().CurFrame();
    ++f.queryGetData;
    if (hr == S_FALSE) {
        ++f.queryGetDataNotReady;
    }
    if (m_qpcFreq.QuadPart > 0) {
        f.queryGetDataTimeMs += static_cast<double>(t1.QuadPart - t0.QuadPart) *
                                (1000.0 / static_cast<double>(m_qpcFreq.QuadPart));
    }
    return hr;
}

// -----------------------------------------------------------------------------
// ProxyStateBlock9
// -----------------------------------------------------------------------------
ProxyStateBlock9::ProxyStateBlock9(IDirect3DStateBlock9* real, ProxyDirect3DDevice9* device)
    : m_real(real), m_device(device)
{
    if (m_device) m_device->AddRef();
}

ProxyStateBlock9::~ProxyStateBlock9() {
    if (m_real) {
        m_real->Release();
        m_real = nullptr;
    }
    if (m_device) {
        m_device->Release();
        m_device = nullptr;
    }
}

HRESULT STDMETHODCALLTYPE ProxyStateBlock9::QueryInterface(REFIID riid, void** ppvObj) {
    if (!ppvObj) return E_POINTER;
    if (riid == __uuidof(IUnknown) || riid == __uuidof(IDirect3DStateBlock9)) {
        *ppvObj = this;
        AddRef();
        return S_OK;
    }
    return m_real->QueryInterface(riid, ppvObj);
}

ULONG STDMETHODCALLTYPE ProxyStateBlock9::AddRef() {
    return ++m_refCount;
}

ULONG STDMETHODCALLTYPE ProxyStateBlock9::Release() {
    const ULONG refs = --m_refCount;
    if (refs == 0) {
        delete this;
    }
    return refs;
}

HRESULT STDMETHODCALLTYPE ProxyStateBlock9::GetDevice(IDirect3DDevice9** ppDevice) {
    if (!ppDevice) return D3DERR_INVALIDCALL;
    *ppDevice = m_device;
    if (m_device) m_device->AddRef();
    return S_OK;
}

HRESULT STDMETHODCALLTYPE ProxyStateBlock9::Capture() {
    if (m_device) {
        m_device->FlushDirtyConstants();
    }
    return m_real->Capture();
}

HRESULT STDMETHODCALLTYPE ProxyStateBlock9::Apply() {
    if (m_device && m_device->IsTelemetryEnabled()) {
        ++Profiler::Get().CurFrame().stateBlockApply;
    }
    const HRESULT hr = m_real->Apply();
    if (m_device) {
        m_device->InvalidateShadowState();
    }
    return hr;
}

// -----------------------------------------------------------------------------
// ProxySwapChain9
// -----------------------------------------------------------------------------
ProxySwapChain9::ProxySwapChain9(IDirect3DSwapChain9* real, ProxyDirect3DDevice9* device, bool isImplicit)
    : m_real(real), m_device(device), m_isImplicit(isImplicit)
{
    if (m_device) m_device->AddRef();
    Logger::Info("ProxySwapChain9 created (real=0x%p, implicit=%d)", static_cast<void*>(real), isImplicit ? 1 : 0);
}

ProxySwapChain9::~ProxySwapChain9() {
    if (m_isImplicit && m_device) {
        m_device->OnImplicitSwapChainDestroyed(this);
    }
    if (m_real) {
        m_real->Release();
        m_real = nullptr;
    }
    if (m_device) {
        m_device->Release();
        m_device = nullptr;
    }
}

void ProxySwapChain9::DetachImplicit() {
    m_isImplicit = false;
}

HRESULT STDMETHODCALLTYPE ProxySwapChain9::QueryInterface(REFIID riid, void** ppvObj) {
    if (!ppvObj) return E_POINTER;
    if (riid == __uuidof(IUnknown) || riid == __uuidof(IDirect3DSwapChain9)) {
        *ppvObj = this;
        AddRef();
        return S_OK;
    }
    if (riid == __uuidof(IDirect3DSwapChain9Ex)) {
        *ppvObj = nullptr;
        return E_NOINTERFACE;
    }
    return m_real->QueryInterface(riid, ppvObj);
}

ULONG STDMETHODCALLTYPE ProxySwapChain9::AddRef() {
    return ++m_refCount;
}

ULONG STDMETHODCALLTYPE ProxySwapChain9::Release() {
    const ULONG refs = --m_refCount;
    if (refs == 0) {
        delete this;
    }
    return refs;
}

HRESULT STDMETHODCALLTYPE ProxySwapChain9::Present(CONST RECT* pSourceRect, CONST RECT* pDestRect, HWND hDestWindowOverride, CONST RGNDATA* pDirtyRegion, DWORD dwFlags) {
    const bool telemetry = m_device && m_device->IsTelemetryEnabled();
    if (telemetry) {
        auto& prof = Profiler::Get();
        prof.RecordDeviceThread(GetCurrentThreadId(), "SwapChain::Present");
        prof.OnPresentBegin();
    }
    const HRESULT hr = m_real->Present(pSourceRect, pDestRect, hDestWindowOverride, pDirtyRegion, dwFlags);
    if (telemetry) {
        Profiler::Get().OnPresentEnd();
    }
    if (m_device) m_device->OnPresentTick();
    FramePacer::WaitForNextFrame();
    return (hr == S_PRESENT_OCCLUDED) ? S_OK : hr;
}

HRESULT STDMETHODCALLTYPE ProxySwapChain9::GetFrontBufferData(IDirect3DSurface9* pDestSurface) {
    return m_real->GetFrontBufferData(pDestSurface);
}

HRESULT STDMETHODCALLTYPE ProxySwapChain9::GetBackBuffer(UINT iBackBuffer, D3DBACKBUFFER_TYPE Type, IDirect3DSurface9** ppBackBuffer) {
    return m_real->GetBackBuffer(iBackBuffer, Type, ppBackBuffer);
}

HRESULT STDMETHODCALLTYPE ProxySwapChain9::GetRasterStatus(D3DRASTER_STATUS* pRasterStatus) {
    return m_real->GetRasterStatus(pRasterStatus);
}

HRESULT STDMETHODCALLTYPE ProxySwapChain9::GetDisplayMode(D3DDISPLAYMODE* pMode) {
    return m_real->GetDisplayMode(pMode);
}

HRESULT STDMETHODCALLTYPE ProxySwapChain9::GetDevice(IDirect3DDevice9** ppDevice) {
    if (!ppDevice) return D3DERR_INVALIDCALL;
    *ppDevice = m_device;
    if (m_device) m_device->AddRef();
    return S_OK;
}

HRESULT STDMETHODCALLTYPE ProxySwapChain9::GetPresentParameters(D3DPRESENT_PARAMETERS* pPresentationParameters) {
    return m_real->GetPresentParameters(pPresentationParameters);
}

// -----------------------------------------------------------------------------
// ProxyManagedVertexBuffer9 (D3DPOOL_MANAGED emulation for D3D9Ex)
// -----------------------------------------------------------------------------
namespace {
std::atomic<const void*> g_managedVbVptr{nullptr};
} // namespace

const void* ProxyManagedVertexBuffer9::GetVptr() {
    return g_managedVbVptr.load(std::memory_order_relaxed);
}

ProxyManagedVertexBuffer9::ProxyManagedVertexBuffer9(
    IDirect3DVertexBuffer9* realDefaultVB, ProxyDirect3DDevice9* device,
    UINT length, DWORD origUsage, DWORD fvf)
    : m_real(realDefaultVB), m_device(device), m_length(length), m_origUsage(origUsage), m_fvf(fvf),
      m_cpuShadow(length, 0)
{
    if (!g_managedVbVptr.load(std::memory_order_relaxed)) {
        g_managedVbVptr.store(*reinterpret_cast<void* const*>(this), std::memory_order_relaxed);
    }
    if (m_device) m_device->AddRef();
}

ProxyManagedVertexBuffer9::~ProxyManagedVertexBuffer9() {
    if (m_device) {
        m_device->OnManagedVertexBufferDestroyed(this);
    }
    if (m_real) {
        m_real->Release();
        m_real = nullptr;
    }
    if (m_device) {
        m_device->Release();
        m_device = nullptr;
    }
}

void ProxyManagedVertexBuffer9::SyncToGpuIfDirty() {
    if (!m_dirty || !m_real || m_cpuShadow.empty()) return;
    void* dst = nullptr;
    if (SUCCEEDED(m_real->Lock(0, m_length, &dst, D3DLOCK_DISCARD)) && dst) {
        std::memcpy(dst, m_cpuShadow.data(), m_length);
        m_real->Unlock();
        m_dirty = false;
    }
}

HRESULT STDMETHODCALLTYPE ProxyManagedVertexBuffer9::QueryInterface(REFIID riid, void** ppvObj) {
    if (!ppvObj) return E_POINTER;
    if (riid == __uuidof(IUnknown) || riid == __uuidof(IDirect3DResource9) || riid == __uuidof(IDirect3DVertexBuffer9)) {
        *ppvObj = this;
        AddRef();
        return S_OK;
    }
    return m_real->QueryInterface(riid, ppvObj);
}

ULONG STDMETHODCALLTYPE ProxyManagedVertexBuffer9::AddRef() { return ++m_refCount; }

ULONG STDMETHODCALLTYPE ProxyManagedVertexBuffer9::Release() {
    const ULONG refs = --m_refCount;
    if (refs == 0) {
        delete this;
    }
    return refs;
}

HRESULT STDMETHODCALLTYPE ProxyManagedVertexBuffer9::GetDevice(IDirect3DDevice9** ppDevice) {
    if (!ppDevice) return D3DERR_INVALIDCALL;
    *ppDevice = m_device;
    if (m_device) m_device->AddRef();
    return S_OK;
}

HRESULT STDMETHODCALLTYPE ProxyManagedVertexBuffer9::SetPrivateData(REFGUID refguid, CONST void* pData, DWORD SizeOfData, DWORD Flags) {
    return m_real->SetPrivateData(refguid, pData, SizeOfData, Flags);
}
HRESULT STDMETHODCALLTYPE ProxyManagedVertexBuffer9::GetPrivateData(REFGUID refguid, void* pData, DWORD* pSizeOfData) {
    return m_real->GetPrivateData(refguid, pData, pSizeOfData);
}
HRESULT STDMETHODCALLTYPE ProxyManagedVertexBuffer9::FreePrivateData(REFGUID refguid) {
    return m_real->FreePrivateData(refguid);
}
DWORD STDMETHODCALLTYPE ProxyManagedVertexBuffer9::SetPriority(DWORD PriorityNew) {
    return m_real->SetPriority(PriorityNew);
}
DWORD STDMETHODCALLTYPE ProxyManagedVertexBuffer9::GetPriority() {
    return m_real->GetPriority();
}
void STDMETHODCALLTYPE ProxyManagedVertexBuffer9::PreLoad() {
    SyncToGpuIfDirty();
    m_real->PreLoad();
}
D3DRESOURCETYPE STDMETHODCALLTYPE ProxyManagedVertexBuffer9::GetType() {
    return D3DRTYPE_VERTEXBUFFER;
}

HRESULT STDMETHODCALLTYPE ProxyManagedVertexBuffer9::Lock(UINT OffsetToLock, UINT SizeToLock, void** ppbData, DWORD Flags) {
    if (!ppbData || OffsetToLock > m_length) return D3DERR_INVALIDCALL;
    const UINT effectiveSize = (SizeToLock == 0) ? (m_length - OffsetToLock) : SizeToLock;
    if (OffsetToLock + effectiveSize > m_length) return D3DERR_INVALIDCALL;
    *ppbData = m_cpuShadow.data() + OffsetToLock;
    m_lockReadOnly = (Flags & D3DLOCK_READONLY) != 0;
    return S_OK;
}

HRESULT STDMETHODCALLTYPE ProxyManagedVertexBuffer9::Unlock() {
    if (!m_lockReadOnly) {
        m_dirty = true;
        SyncToGpuIfDirty();
    }
    return S_OK;
}

HRESULT STDMETHODCALLTYPE ProxyManagedVertexBuffer9::GetDesc(D3DVERTEXBUFFER_DESC* pDesc) {
    if (!pDesc) return D3DERR_INVALIDCALL;
    const HRESULT hr = m_real->GetDesc(pDesc);
    if (SUCCEEDED(hr)) {
        pDesc->Pool = D3DPOOL_MANAGED;
        pDesc->Usage = m_origUsage;
        pDesc->FVF = m_fvf;
        pDesc->Size = m_length;
    }
    return hr;
}

// -----------------------------------------------------------------------------
// ProxyManagedIndexBuffer9 (D3DPOOL_MANAGED emulation for D3D9Ex)
// -----------------------------------------------------------------------------
namespace {
std::atomic<const void*> g_managedIbVptr{nullptr};
} // namespace

const void* ProxyManagedIndexBuffer9::GetVptr() {
    return g_managedIbVptr.load(std::memory_order_relaxed);
}

ProxyManagedIndexBuffer9::ProxyManagedIndexBuffer9(
    IDirect3DIndexBuffer9* realDefaultIB, ProxyDirect3DDevice9* device,
    UINT length, DWORD origUsage, D3DFORMAT format)
    : m_real(realDefaultIB), m_device(device), m_length(length), m_origUsage(origUsage), m_format(format),
      m_cpuShadow(length, 0)
{
    if (!g_managedIbVptr.load(std::memory_order_relaxed)) {
        g_managedIbVptr.store(*reinterpret_cast<void* const*>(this), std::memory_order_relaxed);
    }
    if (m_device) m_device->AddRef();
}

ProxyManagedIndexBuffer9::~ProxyManagedIndexBuffer9() {
    if (m_device) {
        m_device->OnManagedIndexBufferDestroyed(this);
    }
    if (m_real) {
        m_real->Release();
        m_real = nullptr;
    }
    if (m_device) {
        m_device->Release();
        m_device = nullptr;
    }
}

void ProxyManagedIndexBuffer9::SyncToGpuIfDirty() {
    if (!m_dirty || !m_real || m_cpuShadow.empty()) return;
    void* dst = nullptr;
    if (SUCCEEDED(m_real->Lock(0, m_length, &dst, D3DLOCK_DISCARD)) && dst) {
        std::memcpy(dst, m_cpuShadow.data(), m_length);
        m_real->Unlock();
        m_dirty = false;
    }
}

HRESULT STDMETHODCALLTYPE ProxyManagedIndexBuffer9::QueryInterface(REFIID riid, void** ppvObj) {
    if (!ppvObj) return E_POINTER;
    if (riid == __uuidof(IUnknown) || riid == __uuidof(IDirect3DResource9) || riid == __uuidof(IDirect3DIndexBuffer9)) {
        *ppvObj = this;
        AddRef();
        return S_OK;
    }
    return m_real->QueryInterface(riid, ppvObj);
}

ULONG STDMETHODCALLTYPE ProxyManagedIndexBuffer9::AddRef() { return ++m_refCount; }

ULONG STDMETHODCALLTYPE ProxyManagedIndexBuffer9::Release() {
    const ULONG refs = --m_refCount;
    if (refs == 0) {
        delete this;
    }
    return refs;
}

HRESULT STDMETHODCALLTYPE ProxyManagedIndexBuffer9::GetDevice(IDirect3DDevice9** ppDevice) {
    if (!ppDevice) return D3DERR_INVALIDCALL;
    *ppDevice = m_device;
    if (m_device) m_device->AddRef();
    return S_OK;
}

HRESULT STDMETHODCALLTYPE ProxyManagedIndexBuffer9::SetPrivateData(REFGUID refguid, CONST void* pData, DWORD SizeOfData, DWORD Flags) {
    return m_real->SetPrivateData(refguid, pData, SizeOfData, Flags);
}
HRESULT STDMETHODCALLTYPE ProxyManagedIndexBuffer9::GetPrivateData(REFGUID refguid, void* pData, DWORD* pSizeOfData) {
    return m_real->GetPrivateData(refguid, pData, pSizeOfData);
}
HRESULT STDMETHODCALLTYPE ProxyManagedIndexBuffer9::FreePrivateData(REFGUID refguid) {
    return m_real->FreePrivateData(refguid);
}
DWORD STDMETHODCALLTYPE ProxyManagedIndexBuffer9::SetPriority(DWORD PriorityNew) {
    return m_real->SetPriority(PriorityNew);
}
DWORD STDMETHODCALLTYPE ProxyManagedIndexBuffer9::GetPriority() {
    return m_real->GetPriority();
}
void STDMETHODCALLTYPE ProxyManagedIndexBuffer9::PreLoad() {
    SyncToGpuIfDirty();
    m_real->PreLoad();
}
D3DRESOURCETYPE STDMETHODCALLTYPE ProxyManagedIndexBuffer9::GetType() {
    return D3DRTYPE_INDEXBUFFER;
}

HRESULT STDMETHODCALLTYPE ProxyManagedIndexBuffer9::Lock(UINT OffsetToLock, UINT SizeToLock, void** ppbData, DWORD Flags) {
    if (!ppbData || OffsetToLock > m_length) return D3DERR_INVALIDCALL;
    const UINT effectiveSize = (SizeToLock == 0) ? (m_length - OffsetToLock) : SizeToLock;
    if (OffsetToLock + effectiveSize > m_length) return D3DERR_INVALIDCALL;
    *ppbData = m_cpuShadow.data() + OffsetToLock;
    m_lockReadOnly = (Flags & D3DLOCK_READONLY) != 0;
    return S_OK;
}

HRESULT STDMETHODCALLTYPE ProxyManagedIndexBuffer9::Unlock() {
    if (!m_lockReadOnly) {
        m_dirty = true;
        SyncToGpuIfDirty();
    }
    return S_OK;
}

HRESULT STDMETHODCALLTYPE ProxyManagedIndexBuffer9::GetDesc(D3DINDEXBUFFER_DESC* pDesc) {
    if (!pDesc) return D3DERR_INVALIDCALL;
    const HRESULT hr = m_real->GetDesc(pDesc);
    if (SUCCEEDED(hr)) {
        pDesc->Pool = D3DPOOL_MANAGED;
        pDesc->Usage = m_origUsage;
        pDesc->Format = m_format;
        pDesc->Size = m_length;
    }
    return hr;
}

// -----------------------------------------------------------------------------
// ProxyDirect3DDevice9
// -----------------------------------------------------------------------------
ProxyDirect3DDevice9::ProxyDirect3DDevice9(
    IDirect3DDevice9* real, ProxyDirect3D9* parent,
    IDirect3DDevice9Ex* realEx, UINT adapter, bool isMainHal, bool usingFlipEx)
    : m_real(real), m_realEx(realEx), m_parent(parent),
      m_adapter(adapter), m_isMainHal(isMainHal), m_usingFlipEx(usingFlipEx)
{
    if (m_parent) m_parent->AddRef();
    const auto& cfg = Config::Get();
    m_coalesceConst = cfg.coalesceShaderConstants;
    m_filterBindings = cfg.filterRedundantBindings;
    m_telemetry = cfg.enableTelemetry;
    if (m_isMainHal && cfg.enableBufferPool) {
        const size_t maxBytes = static_cast<size_t>(cfg.bufferPoolMaxMB) * 1024ULL * 1024ULL;
        m_bufferPool = std::make_unique<D3D9BufferPool>(m_real, maxBytes);
        Profiler::Get().SetBufferPoolStatsSource(m_bufferPool.get());
    }
    InvalidateShadowState();
    Logger::Info("ProxyDirect3DDevice9 created (real=0x%p, isEx=%d, flipEx=%d, mainHal=%d, coalesce=%d, filterBindings=%d, pool=%d(%dMB), telemetry=%d)",
                 static_cast<void*>(real), m_realEx ? 1 : 0, m_usingFlipEx ? 1 : 0, m_isMainHal ? 1 : 0,
                 m_coalesceConst ? 1 : 0, m_filterBindings ? 1 : 0,
                 m_bufferPool ? 1 : 0, cfg.bufferPoolMaxMB, m_telemetry ? 1 : 0);
}

ProxyDirect3DDevice9::~ProxyDirect3DDevice9() {
    Profiler::Get().FlushReport("Device::Release");
    if (m_bufferPool) {
        Profiler::Get().SetBufferPoolStatsSource(nullptr);
        m_bufferPool->ReleaseAll();
        m_bufferPool.reset();
    }
    Logger::Info("ProxyDirect3DDevice9 destroyed (isEx=%d, mainHal=%d)", m_realEx ? 1 : 0, m_isMainHal ? 1 : 0);
    {
        std::lock_guard<std::mutex> lock(m_auxMutex);
        if (m_implicitSwapChain) {
            m_implicitSwapChain->DetachImplicit();
            m_implicitSwapChain = nullptr;
        }
    }
    if (m_real) {
        m_real->Release();
        m_real = nullptr;
        m_realEx = nullptr;
    }
    if (m_parent) {
        m_parent->Release();
        m_parent = nullptr;
    }
}

void ProxyDirect3DDevice9::OnManagedVertexBufferDestroyed(ProxyManagedVertexBuffer9* vb) {
    std::lock_guard<std::mutex> lock(m_auxMutex);
    m_managedByProxy.erase(vb);
    if (vb && vb->GetRealVB()) {
        m_managedByReal.erase(vb->GetRealVB());
    }
    m_hasManagedVBs.store(!m_managedByProxy.empty(), std::memory_order_relaxed);
}

void ProxyDirect3DDevice9::OnManagedIndexBufferDestroyed(ProxyManagedIndexBuffer9* ib) {
    std::lock_guard<std::mutex> lock(m_auxMutex);
    m_managedIbByProxy.erase(ib);
    if (ib && ib->GetRealIB()) {
        m_managedIbByReal.erase(ib->GetRealIB());
    }
    m_hasManagedIBs.store(!m_managedIbByProxy.empty(), std::memory_order_relaxed);
}

void ProxyDirect3DDevice9::OnPooledVertexBufferDestroyed(PooledVertexBuffer9* vb) {
    if (!vb || !vb->GetReal()) return;
    std::lock_guard<std::mutex> lock(m_auxMutex);
    auto it = m_pooledVbByReal.find(vb->GetReal());
    if (it != m_pooledVbByReal.end() && it->second == vb) {
        m_pooledVbByReal.erase(it);
    }
    m_hasPooledVBs.store(!m_pooledVbByReal.empty(), std::memory_order_relaxed);
}

void ProxyDirect3DDevice9::OnPooledIndexBufferDestroyed(PooledIndexBuffer9* ib) {
    if (!ib || !ib->GetReal()) return;
    std::lock_guard<std::mutex> lock(m_auxMutex);
    auto it = m_pooledIbByReal.find(ib->GetReal());
    if (it != m_pooledIbByReal.end() && it->second == ib) {
        m_pooledIbByReal.erase(it);
    }
    m_hasPooledIBs.store(!m_pooledIbByReal.empty(), std::memory_order_relaxed);
}

void ProxyDirect3DDevice9::OnImplicitSwapChainDestroyed(ProxySwapChain9* sc) {
    std::lock_guard<std::mutex> lock(m_auxMutex);
    if (m_implicitSwapChain == sc) {
        m_implicitSwapChain = nullptr;
    }
}

void ProxyDirect3DDevice9::OnPresentTick() {
    if (m_bufferPool) {
        m_bufferPool->OnPresentTick();
    }
}

IDirect3DVertexBuffer9* ProxyDirect3DDevice9::UnwrapVertexBuffer(IDirect3DVertexBuffer9* vb) {
    if (!vb) return nullptr;
    const void* vptr = *reinterpret_cast<void* const*>(vb);
    if (vptr == PooledVertexBuffer9::GetVptr() && vptr != nullptr) {
        return static_cast<PooledVertexBuffer9*>(vb)->GetReal();
    }
    if (vptr == ProxyManagedVertexBuffer9::GetVptr() && vptr != nullptr) {
        auto* managed = static_cast<ProxyManagedVertexBuffer9*>(vb);
        managed->SyncToGpuIfDirty();
        return managed->GetRealVB();
    }
    return vb;
}

IDirect3DVertexBuffer9* ProxyDirect3DDevice9::WrapVertexBufferIfProxied(IDirect3DVertexBuffer9* realVb) {
    if (!realVb) return nullptr;
    const bool hasAny = m_hasPooledVBs.load(std::memory_order_relaxed) ||
                        m_hasManagedVBs.load(std::memory_order_relaxed);
    if (!hasAny) return realVb;
    std::lock_guard<std::mutex> lock(m_auxMutex);
    auto pit = m_pooledVbByReal.find(realVb);
    if (pit != m_pooledVbByReal.end()) {
        realVb->Release();
        pit->second->AddRef();
        return pit->second;
    }
    auto mit = m_managedByReal.find(realVb);
    if (mit != m_managedByReal.end()) {
        realVb->Release();
        mit->second->AddRef();
        return mit->second;
    }
    return realVb;
}

IDirect3DIndexBuffer9* ProxyDirect3DDevice9::UnwrapIndexBuffer(IDirect3DIndexBuffer9* ib) {
    if (!ib) return nullptr;
    const void* vptr = *reinterpret_cast<void* const*>(ib);
    if (vptr == PooledIndexBuffer9::GetVptr() && vptr != nullptr) {
        return static_cast<PooledIndexBuffer9*>(ib)->GetReal();
    }
    if (vptr == ProxyManagedIndexBuffer9::GetVptr() && vptr != nullptr) {
        auto* managed = static_cast<ProxyManagedIndexBuffer9*>(ib);
        managed->SyncToGpuIfDirty();
        return managed->GetRealIB();
    }
    return ib;
}

IDirect3DIndexBuffer9* ProxyDirect3DDevice9::WrapIndexBufferIfProxied(IDirect3DIndexBuffer9* realIb) {
    if (!realIb) return nullptr;
    const bool hasAny = m_hasPooledIBs.load(std::memory_order_relaxed) ||
                        m_hasManagedIBs.load(std::memory_order_relaxed);
    if (!hasAny) {
        return realIb;
    }
    std::lock_guard<std::mutex> lock(m_auxMutex);
    auto it = m_pooledIbByReal.find(realIb);
    if (it != m_pooledIbByReal.end()) {
        realIb->Release();
        it->second->AddRef();
        return it->second;
    }
    auto mit = m_managedIbByReal.find(realIb);
    if (mit != m_managedIbByReal.end()) {
        realIb->Release();
        mit->second->AddRef();
        return mit->second;
    }
    return realIb;
}

void ProxyDirect3DDevice9::LogManagedAllocation(const char* kind, uint32_t lengthOrW, uint32_t h, DWORD usage, DWORD fvfOrFmt, void* retAddr) {
    if (!m_telemetry && m_managedAllocLogCount.fetch_add(1, std::memory_order_relaxed) >= 8) {
        return;
    }
    HMODULE mod = nullptr;
    char modName[MAX_PATH] = "unknown";
    uintptr_t rva = 0;
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCSTR>(retAddr), &mod) && mod) {
        GetModuleFileNameA(mod, modName, MAX_PATH);
        rva = reinterpret_cast<uintptr_t>(retAddr) - reinterpret_cast<uintptr_t>(mod);
    }
    Logger::Info("MANAGED resource requested: kind=%s device=%s isEx=%d size=%ux%u usage=0x%X fmt/fvf=0x%X caller='%s'+0x%X",
                 kind, m_isMainHal ? "MainHAL" : "AuxSW", m_realEx ? 1 : 0,
                 lengthOrW, h, usage, fvfOrFmt, modName, static_cast<unsigned>(rva));
}

void ProxyDirect3DDevice9::InvalidateShadowState() {
    std::memset(m_rsValid, 0, sizeof(m_rsValid));
    std::memset(m_ssValid, 0, sizeof(m_ssValid));
    std::memset(m_texValid, 0, sizeof(m_texValid));
    m_vsValid = false;
    m_psValid = false;
    m_vdValid = false;
    for (auto& s : m_streams) s.valid = false;
    m_ibValid = false;
    std::memset(m_vsConstFValidMask, 0, sizeof(m_vsConstFValidMask));
    std::memset(m_vsConstFDirtyMask, 0, sizeof(m_vsConstFDirtyMask));
    std::memset(m_psConstFValidMask, 0, sizeof(m_psConstFValidMask));
    std::memset(m_psConstFDirtyMask, 0, sizeof(m_psConstFDirtyMask));
}

int ProxyDirect3DDevice9::MapSamplerSlot(DWORD sampler) {
    if (sampler < 16) return static_cast<int>(sampler);
    if (sampler == D3DDMAPSAMPLER) return 16;
    if (sampler >= D3DVERTEXTEXTURESAMPLER0 && sampler <= D3DVERTEXTEXTURESAMPLER3) {
        return 17 + static_cast<int>(sampler - D3DVERTEXTEXTURESAMPLER0);
    }
    return -1;
}

void ProxyDirect3DDevice9::FlushConstantStage(bool isPixel) {
    uint64_t* dirtyMask = isPixel ? m_psConstFDirtyMask : m_vsConstFDirtyMask;
    if ((dirtyMask[0] | dirtyMask[1] | dirtyMask[2] | dirtyMask[3]) == 0) {
        return;
    }

    const float* data = isPixel ? m_psConstF : m_vsConstF;
    auto& prof = Profiler::Get();
    auto& f = prof.CurFrame();
    uint32_t flushes = 0;

    int spanStart = -1;
    uint32_t spanLen = 0;

    auto emitSpan = [&]() {
        if (spanStart < 0) return;
        ++flushes;
        if (m_coalesceConst) {
            LARGE_INTEGER t0{}, t1{};
            if (m_telemetry) QueryPerformanceCounter(&t0);
            if (isPixel) {
                m_real->SetPixelShaderConstantF(static_cast<UINT>(spanStart), data + (spanStart * 4), spanLen);
            } else {
                m_real->SetVertexShaderConstantF(static_cast<UINT>(spanStart), data + (spanStart * 4), spanLen);
            }
            if (m_telemetry) {
                QueryPerformanceCounter(&t1);
                f.d3d9ConstTimeMs += prof.QpcToMs(t1.QuadPart - t0.QuadPart);
            }
        }
        spanStart = -1;
        spanLen = 0;
    };

    for (uint32_t w = 0; w < 4; ++w) {
        uint64_t bits = dirtyMask[w];
        dirtyMask[w] = 0;
        while (bits) {
            const uint32_t bit = static_cast<uint32_t>(std::countr_zero(bits));
            // Find length of contiguous 1-bits starting at 'bit'
            const uint64_t shifted = bits >> bit;
            const uint32_t runLen = static_cast<uint32_t>(std::countr_one(shifted));
            const int regStart = static_cast<int>((w << 6) + bit);

            if (spanStart >= 0 && (spanStart + static_cast<int>(spanLen)) == regStart) {
                spanLen += runLen; // merge across 64-bit word boundary!
            } else {
                emitSpan();
                spanStart = regStart;
                spanLen = runLen;
            }

            if (bit + runLen >= 64) {
                bits = 0;
            } else {
                bits &= ~(((1ULL << runLen) - 1ULL) << bit);
            }
        }
    }
    emitSpan();

    if (m_telemetry) {
        if (isPixel) f.setPsConstFSimFlushes += flushes;
        else f.setVsConstFSimFlushes += flushes;
    }
}

void ProxyDirect3DDevice9::FlushDirtyConstants() {
    FlushConstantStage(false);
    FlushConstantStage(true);
}

// IUnknown
HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::QueryInterface(REFIID riid, void** ppvObj) {
    if (!ppvObj) return E_POINTER;
    if (riid == __uuidof(IUnknown) || riid == __uuidof(IDirect3DDevice9)) {
        *ppvObj = this;
        AddRef();
        return S_OK;
    }
    // Block raw IDirect3DDevice9Ex escape behind our classic-facing wrapper
    if (riid == __uuidof(IDirect3DDevice9Ex)) {
        *ppvObj = nullptr;
        return E_NOINTERFACE;
    }
    const HRESULT hr = m_real->QueryInterface(riid, ppvObj);
    Logger::Warn("Device::QueryInterface fallback GUID={%08lX-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X} -> hr=0x%08X",
                 riid.Data1, riid.Data2, riid.Data3,
                 riid.Data4[0], riid.Data4[1], riid.Data4[2], riid.Data4[3],
                 riid.Data4[4], riid.Data4[5], riid.Data4[6], riid.Data4[7],
                 static_cast<unsigned>(hr));
    return hr;
}

ULONG STDMETHODCALLTYPE ProxyDirect3DDevice9::AddRef() {
    return ++m_refCount;
}

ULONG STDMETHODCALLTYPE ProxyDirect3DDevice9::Release() {
    const ULONG refs = --m_refCount;
    if (refs == 0) {
        delete this;
    }
    return refs;
}

// IDirect3DDevice9
HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::TestCooperativeLevel() {
    return m_real->TestCooperativeLevel();
}

UINT STDMETHODCALLTYPE ProxyDirect3DDevice9::GetAvailableTextureMem() {
    const int overrideMB = Config::Get().reportedVramMB;
    const UINT mem = (overrideMB > 0)
                         ? (static_cast<UINT>(overrideMB) * 1024u * 1024u)
                         : m_real->GetAvailableTextureMem();
    if (m_telemetry) {
        Profiler::Get().RecordAvailableTextureMem(mem);
    }
    return mem;
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::EvictManagedResources() {
    return m_real->EvictManagedResources();
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::GetDirect3D(IDirect3D9** ppD3D9) {
    if (!ppD3D9) return D3DERR_INVALIDCALL;
    *ppD3D9 = m_parent;
    if (m_parent) m_parent->AddRef();
    return S_OK;
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::GetDeviceCaps(D3DCAPS9* pCaps) {
    return m_real->GetDeviceCaps(pCaps);
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::GetDisplayMode(UINT iSwapChain, D3DDISPLAYMODE* pMode) {
    return m_real->GetDisplayMode(iSwapChain, pMode);
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::GetCreationParameters(D3DDEVICE_CREATION_PARAMETERS* pParameters) {
    return m_real->GetCreationParameters(pParameters);
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::SetCursorProperties(UINT XHotSpot, UINT YHotSpot, IDirect3DSurface9* pCursorBitmap) {
    return m_real->SetCursorProperties(XHotSpot, YHotSpot, pCursorBitmap);
}

void STDMETHODCALLTYPE ProxyDirect3DDevice9::SetCursorPosition(int X, int Y, DWORD Flags) {
    m_real->SetCursorPosition(X, Y, Flags);
}

BOOL STDMETHODCALLTYPE ProxyDirect3DDevice9::ShowCursor(BOOL bShow) {
    return m_real->ShowCursor(bShow);
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::CreateAdditionalSwapChain(D3DPRESENT_PARAMETERS* pPresentationParameters, IDirect3DSwapChain9** pSwapChain) {
    if (!pSwapChain) return D3DERR_INVALIDCALL;
    IDirect3DSwapChain9* realSC = nullptr;
    const HRESULT hr = m_real->CreateAdditionalSwapChain(pPresentationParameters, &realSC);
    if (SUCCEEDED(hr) && realSC) {
        *pSwapChain = new ProxySwapChain9(realSC, this, false);
    } else {
        *pSwapChain = nullptr;
    }
    return hr;
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::GetSwapChain(UINT iSwapChain, IDirect3DSwapChain9** pSwapChain) {
    if (!pSwapChain) return D3DERR_INVALIDCALL;
    if (iSwapChain == 0) {
        std::lock_guard<std::mutex> lock(m_auxMutex);
        if (m_implicitSwapChain) {
            m_implicitSwapChain->AddRef();
            *pSwapChain = m_implicitSwapChain;
            return S_OK;
        }
        IDirect3DSwapChain9* realSC = nullptr;
        const HRESULT hr = m_real->GetSwapChain(0, &realSC);
        if (SUCCEEDED(hr) && realSC) {
            m_implicitSwapChain = new ProxySwapChain9(realSC, this, true);
            *pSwapChain = m_implicitSwapChain;
        } else {
            *pSwapChain = nullptr;
        }
        return hr;
    }
    IDirect3DSwapChain9* realSC = nullptr;
    const HRESULT hr = m_real->GetSwapChain(iSwapChain, &realSC);
    if (SUCCEEDED(hr) && realSC) {
        *pSwapChain = new ProxySwapChain9(realSC, this, false);
    } else {
        *pSwapChain = nullptr;
    }
    return hr;
}

UINT STDMETHODCALLTYPE ProxyDirect3DDevice9::GetNumberOfSwapChains() {
    return m_real->GetNumberOfSwapChains();
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::Reset(D3DPRESENT_PARAMETERS* pPresentationParameters) {
    Profiler::Get().FlushReport("Device::Reset");
    if (m_bufferPool) {
        m_bufferPool->ReleaseAll();
    }
    InvalidateShadowState();
    m_inStateBlock = false;
    {
        std::lock_guard<std::mutex> lock(m_auxMutex);
        if (m_implicitSwapChain) {
            m_implicitSwapChain->DetachImplicit();
            m_implicitSwapChain = nullptr;
        }
    }

    HRESULT hr = D3DERR_INVALIDCALL;
    if (m_realEx && pPresentationParameters) {
        const auto& cfg = Config::Get();
        const D3DPRESENT_PARAMETERS origPP = *pPresentationParameters;

        D3DDISPLAYMODEEX fsMode{};
        D3DDISPLAYMODEEX* pFsMode = nullptr;
        if (!origPP.Windowed && m_parent && m_parent->BuildFullscreenDisplayModeEx(m_adapter, origPP, fsMode)) {
            pFsMode = &fsMode;
        }

        bool succeeded = false;
        const bool flipExEligible = cfg.useFlipEx &&
                                    origPP.Windowed &&
                                    (origPP.MultiSampleType == D3DMULTISAMPLE_NONE) &&
                                    ((origPP.Flags & D3DPRESENTFLAG_LOCKABLE_BACKBUFFER) == 0);
        if (flipExEligible) {
            D3DPRESENT_PARAMETERS ppFlip = origPP;
            ppFlip.SwapEffect = D3DSWAPEFFECT_FLIPEX;
            ppFlip.BackBufferCount = std::max<UINT>(2, origPP.BackBufferCount);
            ppFlip.FullScreen_RefreshRateInHz = 0;

            hr = m_realEx->ResetEx(&ppFlip, nullptr);
            if (SUCCEEDED(hr)) {
                m_usingFlipEx = true;
                *pPresentationParameters = ppFlip;
                succeeded = true;
                Logger::Info("D3D9Ex: ResetEx succeeded with FLIPEX (%ux%u BackBuffers=%u Interval=0x%X)",
                             ppFlip.BackBufferWidth, ppFlip.BackBufferHeight,
                             ppFlip.BackBufferCount, ppFlip.PresentationInterval);
            } else {
                Logger::Warn("D3D9Ex: ResetEx(FLIPEX) failed (hr=0x%08X); retrying with original SwapEffect=%d",
                             static_cast<unsigned>(hr), static_cast<int>(origPP.SwapEffect));
            }
        }

        if (!succeeded) {
            D3DPRESENT_PARAMETERS ppEx = origPP;
            if (pFsMode) {
                ppEx.FullScreen_RefreshRateInHz = pFsMode->RefreshRate;
            } else if (ppEx.Windowed) {
                ppEx.FullScreen_RefreshRateInHz = 0;
            }
            hr = m_realEx->ResetEx(&ppEx, pFsMode);
            if (SUCCEEDED(hr)) {
                m_usingFlipEx = false;
                *pPresentationParameters = ppEx;
                Logger::Info("D3D9Ex: ResetEx succeeded with SwapEffect=%d (%ux%u Windowed=%d Interval=0x%X)",
                             static_cast<int>(ppEx.SwapEffect), ppEx.BackBufferWidth, ppEx.BackBufferHeight,
                             ppEx.Windowed, ppEx.PresentationInterval);
            }
        }

        if (SUCCEEDED(hr) && cfg.maxFrameLatency > 0) {
            m_realEx->SetMaximumFrameLatency(static_cast<UINT>(cfg.maxFrameLatency));
        }
    } else {
        hr = m_real->Reset(pPresentationParameters);
    }

    if (pPresentationParameters) {
        Profiler::Get().RecordReset(*pPresentationParameters, hr);
    }
    return hr;
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::Present(CONST RECT* pSourceRect, CONST RECT* pDestRect, HWND hDestWindowOverride, CONST RGNDATA* pDirtyRegion) {
    if (m_telemetry) {
        auto& prof = Profiler::Get();
        prof.RecordDeviceThread(GetCurrentThreadId(), "Device::Present");
        prof.OnPresentBegin();
    }
    const HRESULT hr = m_real->Present(pSourceRect, pDestRect, hDestWindowOverride, pDirtyRegion);
    if (m_telemetry) {
        Profiler::Get().OnPresentEnd();
    }
    OnPresentTick();
    FramePacer::WaitForNextFrame();
    return (hr == S_PRESENT_OCCLUDED) ? S_OK : hr;
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::GetBackBuffer(UINT iSwapChain, UINT iBackBuffer, D3DBACKBUFFER_TYPE Type, IDirect3DSurface9** ppBackBuffer) {
    return m_real->GetBackBuffer(iSwapChain, iBackBuffer, Type, ppBackBuffer);
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::GetRasterStatus(UINT iSwapChain, D3DRASTER_STATUS* pRasterStatus) {
    return m_real->GetRasterStatus(iSwapChain, pRasterStatus);
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::SetDialogBoxMode(BOOL bEnableDialogs) {
    return m_real->SetDialogBoxMode(bEnableDialogs);
}

void STDMETHODCALLTYPE ProxyDirect3DDevice9::SetGammaRamp(UINT iSwapChain, DWORD Flags, CONST D3DGAMMARAMP* pRamp) {
    m_real->SetGammaRamp(iSwapChain, Flags, pRamp);
}

void STDMETHODCALLTYPE ProxyDirect3DDevice9::GetGammaRamp(UINT iSwapChain, D3DGAMMARAMP* pRamp) {
    m_real->GetGammaRamp(iSwapChain, pRamp);
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::CreateTexture(UINT Width, UINT Height, UINT Levels, DWORD Usage, D3DFORMAT Format, D3DPOOL Pool, IDirect3DTexture9** ppTexture, HANDLE* pSharedHandle) {
    if (Pool == D3DPOOL_MANAGED) {
        LogManagedAllocation("Texture", Width, Height, Usage, static_cast<DWORD>(Format), _ReturnAddress());
        if (m_realEx && !m_warnedManagedTexEx.exchange(true, std::memory_order_relaxed)) {
            Logger::Warn("D3D9Ex: A caller requested a D3DPOOL_MANAGED texture (%ux%u). If a third-party mod requires managed textures, set UseD3D9Ex=0 in modern-iv.ini.", Width, Height);
        }
    }
    if (!m_telemetry) {
        return m_real->CreateTexture(Width, Height, Levels, Usage, Format, Pool, ppTexture, pSharedHandle);
    }
    ScopedConcurrencyGuard cg(m_activeDeviceTid, m_isMainHal, "CreateTexture");
    Profiler::Get().RecordDeviceThread(GetCurrentThreadId(), "CreateTexture");
    LARGE_INTEGER t0{}, t1{};
    QueryPerformanceCounter(&t0);
    const HRESULT hr = m_real->CreateTexture(Width, Height, Levels, Usage, Format, Pool, ppTexture, pSharedHandle);
    QueryPerformanceCounter(&t1);
    auto& prof = Profiler::Get();
    prof.CurFrame().d3d9CreateTimeMs += prof.QpcToMs(t1.QuadPart - t0.QuadPart);
    ++prof.CurFrame().frameCreateTex;
    if (SUCCEEDED(hr)) {
        prof.RecordResourceCreate("Texture", Pool, Usage, Format, Width, Height);
    }
    return hr;
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::CreateVolumeTexture(UINT Width, UINT Height, UINT Depth, UINT Levels, DWORD Usage, D3DFORMAT Format, D3DPOOL Pool, IDirect3DVolumeTexture9** ppVolumeTexture, HANDLE* pSharedHandle) {
    if (Pool == D3DPOOL_MANAGED) {
        LogManagedAllocation("VolumeTexture", Width, Height, Usage, static_cast<DWORD>(Format), _ReturnAddress());
    }
    const HRESULT hr = m_real->CreateVolumeTexture(Width, Height, Depth, Levels, Usage, Format, Pool, ppVolumeTexture, pSharedHandle);
    if (m_telemetry && SUCCEEDED(hr)) {
        Profiler::Get().RecordResourceCreate("VolumeTexture", Pool, Usage, Format, Width, Height);
    }
    return hr;
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::CreateCubeTexture(UINT EdgeLength, UINT Levels, DWORD Usage, D3DFORMAT Format, D3DPOOL Pool, IDirect3DCubeTexture9** ppCubeTexture, HANDLE* pSharedHandle) {
    if (Pool == D3DPOOL_MANAGED) {
        LogManagedAllocation("CubeTexture", EdgeLength, EdgeLength, Usage, static_cast<DWORD>(Format), _ReturnAddress());
    }
    const HRESULT hr = m_real->CreateCubeTexture(EdgeLength, Levels, Usage, Format, Pool, ppCubeTexture, pSharedHandle);
    if (m_telemetry && SUCCEEDED(hr)) {
        Profiler::Get().RecordResourceCreate("CubeTexture", Pool, Usage, Format, EdgeLength, EdgeLength);
    }
    return hr;
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::CreateVertexBuffer(UINT Length, DWORD Usage, DWORD FVF, D3DPOOL Pool, IDirect3DVertexBuffer9** ppVertexBuffer, HANDLE* pSharedHandle) {
    ScopedConcurrencyGuard cg(m_activeDeviceTid, m_telemetry && m_isMainHal, "CreateVertexBuffer");
    if (m_telemetry) Profiler::Get().RecordDeviceThread(GetCurrentThreadId(), "CreateVertexBuffer");
    if (Pool == D3DPOOL_MANAGED) {
        LogManagedAllocation("VertexBuffer", Length, 1, Usage, FVF, _ReturnAddress());
        if (m_realEx && ppVertexBuffer) {
            IDirect3DVertexBuffer9* realVB = nullptr;
            const DWORD defaultUsage = (Usage | D3DUSAGE_DYNAMIC) & ~D3DUSAGE_WRITEONLY;
            const HRESULT hr = m_real->CreateVertexBuffer(Length, defaultUsage, FVF, D3DPOOL_DEFAULT, &realVB, pSharedHandle);
            if (SUCCEEDED(hr) && realVB) {
                auto* proxyVB = new ProxyManagedVertexBuffer9(realVB, this, Length, Usage, FVF);
                {
                    std::lock_guard<std::mutex> lock(m_auxMutex);
                    m_managedByProxy[proxyVB] = proxyVB;
                    m_managedByReal[realVB] = proxyVB;
                    m_hasManagedVBs.store(true, std::memory_order_relaxed);
                }
                *ppVertexBuffer = proxyVB;
                if (m_telemetry) Profiler::Get().RecordResourceCreate("VertexBuffer", Pool, Usage, D3DFMT_UNKNOWN, Length, 1);
            } else {
                *ppVertexBuffer = nullptr;
            }
            return hr;
        }
    }

    const bool poolEligible = m_bufferPool && ppVertexBuffer &&
                              (Pool == D3DPOOL_DEFAULT) && !pSharedHandle &&
                              ((Usage & D3DUSAGE_DYNAMIC) == 0) &&
                              Length > 0 && Length <= (4 * 1024 * 1024);
    if (poolEligible) {
        LARGE_INTEGER t0{}, t1{};
        if (m_telemetry) QueryPerformanceCounter(&t0);

        IDirect3DVertexBuffer9* realVB = m_bufferPool->TryAcquireVB(Length, Usage, FVF);
        const bool poolHit = (realVB != nullptr);
        HRESULT hr = S_OK;
        if (!poolHit) {
            hr = m_real->CreateVertexBuffer(Length, Usage, FVF, Pool, &realVB, nullptr);
        }
        if (SUCCEEDED(hr) && realVB) {
            auto* pooled = new PooledVertexBuffer9(realVB, this, m_bufferPool.get(), Length, Usage, FVF);
            {
                std::lock_guard<std::mutex> lock(m_auxMutex);
                m_pooledVbByReal[realVB] = pooled;
                m_hasPooledVBs.store(true, std::memory_order_relaxed);
            }
            *ppVertexBuffer = pooled;
        } else {
            *ppVertexBuffer = nullptr;
        }

        if (m_telemetry) {
            QueryPerformanceCounter(&t1);
            auto& prof = Profiler::Get();
            prof.CurFrame().d3d9CreateTimeMs += prof.QpcToMs(t1.QuadPart - t0.QuadPart);
            ++prof.CurFrame().frameCreateVB;
            if (poolHit) ++prof.CurFrame().framePoolHitVB;
            if (SUCCEEDED(hr)) {
                prof.RecordResourceCreate("VertexBuffer", Pool, Usage, D3DFMT_UNKNOWN, Length, 1);
            }
        }
        return hr;
    }

    if (!m_telemetry) {
        return m_real->CreateVertexBuffer(Length, Usage, FVF, Pool, ppVertexBuffer, pSharedHandle);
    }
    LARGE_INTEGER t0{}, t1{};
    QueryPerformanceCounter(&t0);
    const HRESULT hr = m_real->CreateVertexBuffer(Length, Usage, FVF, Pool, ppVertexBuffer, pSharedHandle);
    QueryPerformanceCounter(&t1);
    auto& prof = Profiler::Get();
    prof.CurFrame().d3d9CreateTimeMs += prof.QpcToMs(t1.QuadPart - t0.QuadPart);
    ++prof.CurFrame().frameCreateVB;
    if (SUCCEEDED(hr)) {
        prof.RecordResourceCreate("VertexBuffer", Pool, Usage, D3DFMT_UNKNOWN, Length, 1);
    }
    return hr;
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::CreateIndexBuffer(UINT Length, DWORD Usage, D3DFORMAT Format, D3DPOOL Pool, IDirect3DIndexBuffer9** ppIndexBuffer, HANDLE* pSharedHandle) {
    if (Pool == D3DPOOL_MANAGED) {
        LogManagedAllocation("IndexBuffer", Length, 1, Usage, static_cast<DWORD>(Format), _ReturnAddress());
        if (m_realEx && ppIndexBuffer) {
            IDirect3DIndexBuffer9* realIB = nullptr;
            const DWORD defaultUsage = (Usage | D3DUSAGE_DYNAMIC) & ~D3DUSAGE_WRITEONLY;
            const HRESULT hr = m_real->CreateIndexBuffer(Length, defaultUsage, Format, D3DPOOL_DEFAULT, &realIB, pSharedHandle);
            if (SUCCEEDED(hr) && realIB) {
                auto* proxyIB = new ProxyManagedIndexBuffer9(realIB, this, Length, Usage, Format);
                {
                    std::lock_guard<std::mutex> lock(m_auxMutex);
                    m_managedIbByProxy[proxyIB] = proxyIB;
                    m_managedIbByReal[realIB] = proxyIB;
                    m_hasManagedIBs.store(true, std::memory_order_relaxed);
                }
                *ppIndexBuffer = proxyIB;
                if (m_telemetry) Profiler::Get().RecordResourceCreate("IndexBuffer", Pool, Usage, Format, Length, 1);
            } else {
                *ppIndexBuffer = nullptr;
            }
            return hr;
        }
    }

    const bool poolEligible = m_bufferPool && ppIndexBuffer &&
                              (Pool == D3DPOOL_DEFAULT) && !pSharedHandle &&
                              ((Usage & D3DUSAGE_DYNAMIC) == 0) &&
                              Length > 0 && Length <= (4 * 1024 * 1024);
    if (poolEligible) {
        ScopedConcurrencyGuard cg(m_activeDeviceTid, m_telemetry && m_isMainHal, "CreateIndexBuffer");
        if (m_telemetry) Profiler::Get().RecordDeviceThread(GetCurrentThreadId(), "CreateIndexBuffer");

        LARGE_INTEGER t0{}, t1{};
        if (m_telemetry) QueryPerformanceCounter(&t0);

        IDirect3DIndexBuffer9* realIB = m_bufferPool->TryAcquireIB(Length, Usage, Format);
        const bool poolHit = (realIB != nullptr);
        HRESULT hr = S_OK;
        if (!poolHit) {
            hr = m_real->CreateIndexBuffer(Length, Usage, Format, Pool, &realIB, nullptr);
        }
        if (SUCCEEDED(hr) && realIB) {
            auto* pooled = new PooledIndexBuffer9(realIB, this, m_bufferPool.get(), Length, Usage, Format);
            {
                std::lock_guard<std::mutex> lock(m_auxMutex);
                m_pooledIbByReal[realIB] = pooled;
                m_hasPooledIBs.store(true, std::memory_order_relaxed);
            }
            *ppIndexBuffer = pooled;
        } else {
            *ppIndexBuffer = nullptr;
        }

        if (m_telemetry) {
            QueryPerformanceCounter(&t1);
            auto& prof = Profiler::Get();
            prof.CurFrame().d3d9CreateTimeMs += prof.QpcToMs(t1.QuadPart - t0.QuadPart);
            ++prof.CurFrame().frameCreateIB;
            if (poolHit) ++prof.CurFrame().framePoolHitIB;
            if (SUCCEEDED(hr)) {
                prof.RecordResourceCreate("IndexBuffer", Pool, Usage, Format, Length, 1);
            }
        }
        return hr;
    }

    if (!m_telemetry) {
        return m_real->CreateIndexBuffer(Length, Usage, Format, Pool, ppIndexBuffer, pSharedHandle);
    }
    ScopedConcurrencyGuard cg(m_activeDeviceTid, m_isMainHal, "CreateIndexBuffer");
    Profiler::Get().RecordDeviceThread(GetCurrentThreadId(), "CreateIndexBuffer");
    LARGE_INTEGER t0{}, t1{};
    QueryPerformanceCounter(&t0);
    const HRESULT hr = m_real->CreateIndexBuffer(Length, Usage, Format, Pool, ppIndexBuffer, pSharedHandle);
    QueryPerformanceCounter(&t1);
    auto& prof = Profiler::Get();
    prof.CurFrame().d3d9CreateTimeMs += prof.QpcToMs(t1.QuadPart - t0.QuadPart);
    ++prof.CurFrame().frameCreateIB;
    if (SUCCEEDED(hr)) {
        prof.RecordResourceCreate("IndexBuffer", Pool, Usage, Format, Length, 1);
    }
    return hr;
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::CreateRenderTarget(UINT Width, UINT Height, D3DFORMAT Format, D3DMULTISAMPLE_TYPE MultiSample, DWORD MultisampleQuality, BOOL Lockable, IDirect3DSurface9** ppSurface, HANDLE* pSharedHandle) {
    const HRESULT hr = m_real->CreateRenderTarget(Width, Height, Format, MultiSample, MultisampleQuality, Lockable, ppSurface, pSharedHandle);
    if (m_telemetry && SUCCEEDED(hr)) {
        Profiler::Get().RecordResourceCreate("RenderTarget", D3DPOOL_DEFAULT, D3DUSAGE_RENDERTARGET, Format, Width, Height);
    }
    return hr;
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::CreateDepthStencilSurface(UINT Width, UINT Height, D3DFORMAT Format, D3DMULTISAMPLE_TYPE MultiSample, DWORD MultisampleQuality, BOOL Discard, IDirect3DSurface9** ppSurface, HANDLE* pSharedHandle) {
    const HRESULT hr = m_real->CreateDepthStencilSurface(Width, Height, Format, MultiSample, MultisampleQuality, Discard, ppSurface, pSharedHandle);
    if (m_telemetry && SUCCEEDED(hr)) {
        Profiler::Get().RecordResourceCreate("DepthStencil", D3DPOOL_DEFAULT, D3DUSAGE_DEPTHSTENCIL, Format, Width, Height);
    }
    return hr;
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::UpdateSurface(IDirect3DSurface9* pSourceSurface, CONST RECT* pSourceRect, IDirect3DSurface9* pDestinationSurface, CONST POINT* pDestPoint) {
    return m_real->UpdateSurface(pSourceSurface, pSourceRect, pDestinationSurface, pDestPoint);
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::UpdateTexture(IDirect3DBaseTexture9* pSourceTexture, IDirect3DBaseTexture9* pDestinationTexture) {
    return m_real->UpdateTexture(pSourceTexture, pDestinationTexture);
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::GetRenderTargetData(IDirect3DSurface9* pRenderTarget, IDirect3DSurface9* pDestSurface) {
    return m_real->GetRenderTargetData(pRenderTarget, pDestSurface);
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::GetFrontBufferData(UINT iSwapChain, IDirect3DSurface9* pDestSurface) {
    return m_real->GetFrontBufferData(iSwapChain, pDestSurface);
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::StretchRect(IDirect3DSurface9* pSourceSurface, CONST RECT* pSourceRect, IDirect3DSurface9* pDestSurface, CONST RECT* pDestRect, D3DTEXTUREFILTERTYPE Filter) {
    if (m_telemetry) ++Profiler::Get().CurFrame().stretchRect;
    return m_real->StretchRect(pSourceSurface, pSourceRect, pDestSurface, pDestRect, Filter);
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::ColorFill(IDirect3DSurface9* pSurface, CONST RECT* pRect, D3DCOLOR color) {
    return m_real->ColorFill(pSurface, pRect, color);
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::CreateOffscreenPlainSurface(UINT Width, UINT Height, D3DFORMAT Format, D3DPOOL Pool, IDirect3DSurface9** ppSurface, HANDLE* pSharedHandle) {
    const HRESULT hr = m_real->CreateOffscreenPlainSurface(Width, Height, Format, Pool, ppSurface, pSharedHandle);
    if (m_telemetry && SUCCEEDED(hr)) {
        Profiler::Get().RecordResourceCreate("OffscreenSurface", Pool, 0, Format, Width, Height);
    }
    return hr;
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::SetRenderTarget(DWORD RenderTargetIndex, IDirect3DSurface9* pRenderTarget) {
    if (!m_telemetry) return m_real->SetRenderTarget(RenderTargetIndex, pRenderTarget);
    auto& prof = Profiler::Get();
    ++prof.CurFrame().setRenderTarget;
    LARGE_INTEGER t0{}, t1{};
    QueryPerformanceCounter(&t0);
    const HRESULT hr = m_real->SetRenderTarget(RenderTargetIndex, pRenderTarget);
    QueryPerformanceCounter(&t1);
    prof.CurFrame().d3d9StateTimeMs += prof.QpcToMs(t1.QuadPart - t0.QuadPart);
    return hr;
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::GetRenderTarget(DWORD RenderTargetIndex, IDirect3DSurface9** ppRenderTarget) {
    return m_real->GetRenderTarget(RenderTargetIndex, ppRenderTarget);
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::SetDepthStencilSurface(IDirect3DSurface9* pNewZStencil) {
    if (!m_telemetry) return m_real->SetDepthStencilSurface(pNewZStencil);
    auto& prof = Profiler::Get();
    ++prof.CurFrame().setDepthStencil;
    LARGE_INTEGER t0{}, t1{};
    QueryPerformanceCounter(&t0);
    const HRESULT hr = m_real->SetDepthStencilSurface(pNewZStencil);
    QueryPerformanceCounter(&t1);
    prof.CurFrame().d3d9StateTimeMs += prof.QpcToMs(t1.QuadPart - t0.QuadPart);
    return hr;
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::GetDepthStencilSurface(IDirect3DSurface9** ppZStencilSurface) {
    return m_real->GetDepthStencilSurface(ppZStencilSurface);
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::BeginScene() {
    if (!m_telemetry) return m_real->BeginScene();
    Profiler::Get().OnBeginScene();
    return m_real->BeginScene();
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::EndScene() {
    if (!m_telemetry) return m_real->EndScene();
    const HRESULT hr = m_real->EndScene();
    Profiler::Get().OnEndScene();
    return hr;
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::Clear(DWORD Count, CONST D3DRECT* pRects, DWORD Flags, D3DCOLOR Color, float Z, DWORD Stencil) {
    if (!m_telemetry) return m_real->Clear(Count, pRects, Flags, Color, Z, Stencil);
    auto& prof = Profiler::Get();
    ++prof.CurFrame().clearCalls;
    LARGE_INTEGER t0{}, t1{};
    QueryPerformanceCounter(&t0);
    const HRESULT hr = m_real->Clear(Count, pRects, Flags, Color, Z, Stencil);
    QueryPerformanceCounter(&t1);
    prof.CurFrame().d3d9StateTimeMs += prof.QpcToMs(t1.QuadPart - t0.QuadPart);
    return hr;
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::SetTransform(D3DTRANSFORMSTATETYPE State, CONST D3DMATRIX* pMatrix) {
    return m_real->SetTransform(State, pMatrix);
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::GetTransform(D3DTRANSFORMSTATETYPE State, D3DMATRIX* pMatrix) {
    return m_real->GetTransform(State, pMatrix);
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::MultiplyTransform(D3DTRANSFORMSTATETYPE State, CONST D3DMATRIX* pMatrix) {
    return m_real->MultiplyTransform(State, pMatrix);
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::SetViewport(CONST D3DVIEWPORT9* pViewport) {
    return m_real->SetViewport(pViewport);
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::GetViewport(D3DVIEWPORT9* pViewport) {
    return m_real->GetViewport(pViewport);
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::SetMaterial(CONST D3DMATERIAL9* pMaterial) {
    return m_real->SetMaterial(pMaterial);
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::GetMaterial(D3DMATERIAL9* pMaterial) {
    return m_real->GetMaterial(pMaterial);
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::SetLight(DWORD Index, CONST D3DLIGHT9* pLight) {
    return m_real->SetLight(Index, pLight);
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::GetLight(DWORD Index, D3DLIGHT9* pLight) {
    return m_real->GetLight(Index, pLight);
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::LightEnable(DWORD Index, BOOL Enable) {
    return m_real->LightEnable(Index, Enable);
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::GetLightEnable(DWORD Index, BOOL* pEnable) {
    return m_real->GetLightEnable(Index, pEnable);
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::SetClipPlane(DWORD Index, CONST float* pPlane) {
    return m_real->SetClipPlane(Index, pPlane);
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::GetClipPlane(DWORD Index, float* pPlane) {
    return m_real->GetClipPlane(Index, pPlane);
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::SetRenderState(D3DRENDERSTATETYPE State, DWORD Value) {
    if (!m_telemetry) return m_real->SetRenderState(State, Value);
    auto& prof = Profiler::Get();
    auto& f = prof.CurFrame();
    ++f.setRenderState;
    const uint32_t s = static_cast<uint32_t>(State);
    if (!m_inStateBlock && s < kMaxRS) {
        if (m_rsValid[s] && m_rsVal[s] == Value) {
            ++f.setRenderStateRedundant;
        } else {
            m_rsValid[s] = true;
            m_rsVal[s] = Value;
        }
    }
    LARGE_INTEGER t0{}, t1{};
    QueryPerformanceCounter(&t0);
    const HRESULT hr = m_real->SetRenderState(State, Value);
    QueryPerformanceCounter(&t1);
    f.d3d9StateTimeMs += prof.QpcToMs(t1.QuadPart - t0.QuadPart);
    return hr;
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::GetRenderState(D3DRENDERSTATETYPE State, DWORD* pValue) {
    return m_real->GetRenderState(State, pValue);
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::CreateStateBlock(D3DSTATEBLOCKTYPE Type, IDirect3DStateBlock9** ppSB) {
    if (!ppSB) return D3DERR_INVALIDCALL;
    FlushDirtyConstants();
    IDirect3DStateBlock9* realSB = nullptr;
    const HRESULT hr = m_real->CreateStateBlock(Type, &realSB);
    if (SUCCEEDED(hr) && realSB) {
        *ppSB = new ProxyStateBlock9(realSB, this);
    } else {
        *ppSB = nullptr;
    }
    return hr;
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::BeginStateBlock() {
    FlushDirtyConstants();
    if (m_telemetry) ++Profiler::Get().CurFrame().stateBlockBegin;
    m_inStateBlock = true;
    return m_real->BeginStateBlock();
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::EndStateBlock(IDirect3DStateBlock9** ppSB) {
    m_inStateBlock = false;
    if (!ppSB) return D3DERR_INVALIDCALL;
    IDirect3DStateBlock9* realSB = nullptr;
    const HRESULT hr = m_real->EndStateBlock(&realSB);
    if (SUCCEEDED(hr) && realSB) {
        *ppSB = new ProxyStateBlock9(realSB, this);
    } else {
        *ppSB = nullptr;
    }
    return hr;
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::SetClipStatus(CONST D3DCLIPSTATUS9* pClipStatus) {
    return m_real->SetClipStatus(pClipStatus);
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::GetClipStatus(D3DCLIPSTATUS9* pClipStatus) {
    return m_real->GetClipStatus(pClipStatus);
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::GetTexture(DWORD Stage, IDirect3DBaseTexture9** ppTexture) {
    return m_real->GetTexture(Stage, ppTexture);
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::SetTexture(DWORD Stage, IDirect3DBaseTexture9* pTexture) {
    if (!m_telemetry) return m_real->SetTexture(Stage, pTexture);
    auto& prof = Profiler::Get();
    auto& f = prof.CurFrame();
    ++f.setTexture;
    const int slot = MapSamplerSlot(Stage);
    if (!m_inStateBlock && slot >= 0) {
        if (m_texValid[slot] && m_texVal[slot] == pTexture) {
            ++f.setTextureRedundant;
        } else {
            m_texValid[slot] = true;
            m_texVal[slot] = pTexture;
        }
    }
    LARGE_INTEGER t0{}, t1{};
    QueryPerformanceCounter(&t0);
    const HRESULT hr = m_real->SetTexture(Stage, pTexture);
    QueryPerformanceCounter(&t1);
    f.d3d9StateTimeMs += prof.QpcToMs(t1.QuadPart - t0.QuadPart);
    return hr;
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::GetTextureStageState(DWORD Stage, D3DTEXTURESTAGESTATETYPE Type, DWORD* pValue) {
    return m_real->GetTextureStageState(Stage, Type, pValue);
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::SetTextureStageState(DWORD Stage, D3DTEXTURESTAGESTATETYPE Type, DWORD Value) {
    return m_real->SetTextureStageState(Stage, Type, Value);
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::GetSamplerState(DWORD Sampler, D3DSAMPLERSTATETYPE Type, DWORD* pValue) {
    return m_real->GetSamplerState(Sampler, Type, pValue);
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::SetSamplerState(DWORD Sampler, D3DSAMPLERSTATETYPE Type, DWORD Value) {
    if (!m_telemetry) return m_real->SetSamplerState(Sampler, Type, Value);
    auto& prof = Profiler::Get();
    auto& f = prof.CurFrame();
    ++f.setSamplerState;
    const int slot = MapSamplerSlot(Sampler);
    const uint32_t t = static_cast<uint32_t>(Type);
    if (!m_inStateBlock && slot >= 0 && t < kMaxSamplerTypes) {
        if (m_ssValid[slot][t] && m_ssVal[slot][t] == Value) {
            ++f.setSamplerStateRedundant;
        } else {
            m_ssValid[slot][t] = true;
            m_ssVal[slot][t] = Value;
        }
    }
    LARGE_INTEGER t0{}, t1{};
    QueryPerformanceCounter(&t0);
    const HRESULT hr = m_real->SetSamplerState(Sampler, Type, Value);
    QueryPerformanceCounter(&t1);
    f.d3d9StateTimeMs += prof.QpcToMs(t1.QuadPart - t0.QuadPart);
    return hr;
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::ValidateDevice(DWORD* pNumPasses) {
    return m_real->ValidateDevice(pNumPasses);
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::SetPaletteEntries(UINT PaletteNumber, CONST PALETTEENTRY* pEntries) {
    return m_real->SetPaletteEntries(PaletteNumber, pEntries);
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::GetPaletteEntries(UINT PaletteNumber, PALETTEENTRY* pEntries) {
    return m_real->GetPaletteEntries(PaletteNumber, pEntries);
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::SetCurrentTexturePalette(UINT PaletteNumber) {
    return m_real->SetCurrentTexturePalette(PaletteNumber);
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::GetCurrentTexturePalette(UINT* pPaletteNumber) {
    return m_real->GetCurrentTexturePalette(pPaletteNumber);
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::SetScissorRect(CONST RECT* pRect) {
    return m_real->SetScissorRect(pRect);
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::GetScissorRect(RECT* pRect) {
    return m_real->GetScissorRect(pRect);
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::SetSoftwareVertexProcessing(BOOL bSoftware) {
    return m_real->SetSoftwareVertexProcessing(bSoftware);
}

BOOL STDMETHODCALLTYPE ProxyDirect3DDevice9::GetSoftwareVertexProcessing() {
    return m_real->GetSoftwareVertexProcessing();
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::SetNPatchMode(float nSegments) {
    return m_real->SetNPatchMode(nSegments);
}

float STDMETHODCALLTYPE ProxyDirect3DDevice9::GetNPatchMode() {
    return m_real->GetNPatchMode();
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::DrawPrimitive(D3DPRIMITIVETYPE PrimitiveType, UINT StartVertex, UINT PrimitiveCount) {
    FlushDirtyConstants();
    if (!m_telemetry) {
        return m_real->DrawPrimitive(PrimitiveType, StartVertex, PrimitiveCount);
    }
    auto& prof = Profiler::Get();
    auto& f = prof.CurFrame();
    ++f.drawPrimitive;
    f.totalPrimitives += PrimitiveCount;
    LARGE_INTEGER t0{}, t1{};
    QueryPerformanceCounter(&t0);
    const HRESULT hr = m_real->DrawPrimitive(PrimitiveType, StartVertex, PrimitiveCount);
    QueryPerformanceCounter(&t1);
    f.d3d9DrawTimeMs += prof.QpcToMs(t1.QuadPart - t0.QuadPart);
    return hr;
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::DrawIndexedPrimitive(D3DPRIMITIVETYPE PrimitiveType, INT BaseVertexIndex, UINT MinVertexIndex, UINT NumVertices, UINT startIndex, UINT primCount) {
    FlushDirtyConstants();
    if (!m_telemetry) {
        return m_real->DrawIndexedPrimitive(PrimitiveType, BaseVertexIndex, MinVertexIndex, NumVertices, startIndex, primCount);
    }
    ScopedConcurrencyGuard cg(m_activeDeviceTid, m_isMainHal, "DrawIndexedPrimitive");
    auto& prof = Profiler::Get();
    prof.RecordDeviceThread(GetCurrentThreadId(), "DrawIndexedPrimitive");
    auto& f = prof.CurFrame();
    ++f.drawIndexedPrimitive;
    f.totalPrimitives += primCount;
    LARGE_INTEGER t0{}, t1{};
    QueryPerformanceCounter(&t0);
    const HRESULT hr = m_real->DrawIndexedPrimitive(PrimitiveType, BaseVertexIndex, MinVertexIndex, NumVertices, startIndex, primCount);
    QueryPerformanceCounter(&t1);
    f.d3d9DrawTimeMs += prof.QpcToMs(t1.QuadPart - t0.QuadPart);
    return hr;
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::DrawPrimitiveUP(D3DPRIMITIVETYPE PrimitiveType, UINT PrimitiveCount, CONST void* pVertexStreamZeroData, UINT VertexStreamZeroStride) {
    FlushDirtyConstants();
    m_streams[0].valid = false; // D3D9 spec: DrawPrimitiveUP clears stream 0 binding
    if (m_telemetry) {
        auto& f = Profiler::Get().CurFrame();
        ++f.drawPrimitiveUP;
        f.totalPrimitives += PrimitiveCount;
    }
    return m_real->DrawPrimitiveUP(PrimitiveType, PrimitiveCount, pVertexStreamZeroData, VertexStreamZeroStride);
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::DrawIndexedPrimitiveUP(D3DPRIMITIVETYPE PrimitiveType, UINT MinVertexIndex, UINT NumVertices, UINT PrimitiveCount, CONST void* pIndexData, D3DFORMAT IndexDataFormat, CONST void* pVertexStreamZeroData, UINT VertexStreamZeroStride) {
    FlushDirtyConstants();
    m_streams[0].valid = false; // D3D9 spec: clears stream 0 and index buffer
    m_ibValid = false;
    if (m_telemetry) {
        auto& f = Profiler::Get().CurFrame();
        ++f.drawIndexedPrimitiveUP;
        f.totalPrimitives += PrimitiveCount;
    }
    return m_real->DrawIndexedPrimitiveUP(PrimitiveType, MinVertexIndex, NumVertices, PrimitiveCount, pIndexData, IndexDataFormat, pVertexStreamZeroData, VertexStreamZeroStride);
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::ProcessVertices(UINT SrcStartIndex, UINT DestIndex, UINT VertexCount, IDirect3DVertexBuffer9* pDestBuffer, IDirect3DVertexDeclaration9* pVertexDecl, DWORD Flags) {
    return m_real->ProcessVertices(SrcStartIndex, DestIndex, VertexCount, UnwrapVertexBuffer(pDestBuffer), pVertexDecl, Flags);
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::CreateVertexDeclaration(CONST D3DVERTEXELEMENT9* pVertexElements, IDirect3DVertexDeclaration9** ppDecl) {
    return m_real->CreateVertexDeclaration(pVertexElements, ppDecl);
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::SetVertexDeclaration(IDirect3DVertexDeclaration9* pDecl) {
    if (!m_telemetry) return m_real->SetVertexDeclaration(pDecl);
    auto& prof = Profiler::Get();
    auto& f = prof.CurFrame();
    ++f.setVertexDecl;
    if (!m_inStateBlock) {
        if (m_vdValid && m_vdVal == pDecl) {
            ++f.setVertexDeclRedundant;
        } else {
            m_vdValid = true;
            m_vdVal = pDecl;
        }
    }
    LARGE_INTEGER t0{}, t1{};
    QueryPerformanceCounter(&t0);
    const HRESULT hr = m_real->SetVertexDeclaration(pDecl);
    QueryPerformanceCounter(&t1);
    f.d3d9StateTimeMs += prof.QpcToMs(t1.QuadPart - t0.QuadPart);
    return hr;
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::GetVertexDeclaration(IDirect3DVertexDeclaration9** ppDecl) {
    return m_real->GetVertexDeclaration(ppDecl);
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::SetFVF(DWORD FVF) {
    m_vdValid = false;
    return m_real->SetFVF(FVF);
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::GetFVF(DWORD* pFVF) {
    return m_real->GetFVF(pFVF);
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::CreateVertexShader(CONST DWORD* pFunction, IDirect3DVertexShader9** ppShader) {
    const HRESULT hr = m_real->CreateVertexShader(pFunction, ppShader);
    if (SUCCEEDED(hr) && (m_telemetry || Config::Get().dumpShaders)) {
        Profiler::Get().RecordShaderCreate(false, pFunction);
    }
    return hr;
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::SetVertexShader(IDirect3DVertexShader9* pShader) {
    if (!m_telemetry) return m_real->SetVertexShader(pShader);
    auto& prof = Profiler::Get();
    auto& f = prof.CurFrame();
    ++f.setVertexShader;
    if (!m_inStateBlock) {
        if (m_vsValid && m_vsVal == pShader) {
            ++f.setVertexShaderRedundant;
        } else {
            m_vsValid = true;
            m_vsVal = pShader;
        }
    }
    LARGE_INTEGER t0{}, t1{};
    QueryPerformanceCounter(&t0);
    const HRESULT hr = m_real->SetVertexShader(pShader);
    QueryPerformanceCounter(&t1);
    f.d3d9StateTimeMs += prof.QpcToMs(t1.QuadPart - t0.QuadPart);
    return hr;
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::GetVertexShader(IDirect3DVertexShader9** ppShader) {
    return m_real->GetVertexShader(ppShader);
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::SetVertexShaderConstantF(UINT StartRegister, CONST float* pConstantData, UINT Vector4fCount) {
    if (!m_telemetry) {
        if (m_coalesceConst && !m_inStateBlock && pConstantData && Vector4fCount > 0 && StartRegister + Vector4fCount <= kMaxVsConstF) {
            const float* src = pConstantData;
            float* dst = m_vsConstF + (StartRegister * 4);
            for (UINT i = 0; i < Vector4fCount; ++i, src += 4, dst += 4) {
                const UINT reg = StartRegister + i;
                const uint32_t w = reg >> 6;
                const uint64_t bit = 1ULL << (reg & 63);
                const __m128i s = _mm_loadu_si128(reinterpret_cast<const __m128i*>(src));
                const __m128i d = _mm_loadu_si128(reinterpret_cast<const __m128i*>(dst));
                const int eq = _mm_movemask_epi8(_mm_cmpeq_epi32(s, d));
                if (eq != 0xFFFF || !(m_vsConstFValidMask[w] & bit)) {
                    _mm_storeu_si128(reinterpret_cast<__m128i*>(dst), s);
                    m_vsConstFValidMask[w] |= bit;
                    m_vsConstFDirtyMask[w] |= bit;
                }
            }
            return S_OK;
        }
        return m_real->SetVertexShaderConstantF(StartRegister, pConstantData, Vector4fCount);
    }

    auto& f = Profiler::Get().CurFrame();
    ++f.setVsConstF;
    f.setVsConstFRegs += Vector4fCount;

    if ((m_coalesceConst || m_telemetry) && !m_inStateBlock && pConstantData && Vector4fCount > 0 && StartRegister + Vector4fCount <= kMaxVsConstF) {
        bool allSame = true;
        const float* src = pConstantData;
        float* dst = m_vsConstF + (StartRegister * 4);
        for (UINT i = 0; i < Vector4fCount; ++i, src += 4, dst += 4) {
            const UINT reg = StartRegister + i;
            const uint32_t w = reg >> 6;
            const uint64_t bit = 1ULL << (reg & 63);
            const __m128i s = _mm_loadu_si128(reinterpret_cast<const __m128i*>(src));
            const __m128i d = _mm_loadu_si128(reinterpret_cast<const __m128i*>(dst));
            const int eq = _mm_movemask_epi8(_mm_cmpeq_epi32(s, d));
            if (eq != 0xFFFF || !(m_vsConstFValidMask[w] & bit)) {
                _mm_storeu_si128(reinterpret_cast<__m128i*>(dst), s);
                m_vsConstFValidMask[w] |= bit;
                m_vsConstFDirtyMask[w] |= bit;
                allSame = false;
            }
        }
        if (allSame) {
            ++f.setVsConstFRedundantCalls;
        }
        if (m_coalesceConst) {
            return S_OK;
        }
    }

    LARGE_INTEGER t0{}, t1{};
    QueryPerformanceCounter(&t0);
    const HRESULT hr = m_real->SetVertexShaderConstantF(StartRegister, pConstantData, Vector4fCount);
    QueryPerformanceCounter(&t1);
    f.d3d9ConstTimeMs += Profiler::Get().QpcToMs(t1.QuadPart - t0.QuadPart);
    return hr;
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::GetVertexShaderConstantF(UINT StartRegister, float* pConstantData, UINT Vector4fCount) {
    FlushConstantStage(false);
    return m_real->GetVertexShaderConstantF(StartRegister, pConstantData, Vector4fCount);
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::SetVertexShaderConstantI(UINT StartRegister, CONST int* pConstantData, UINT Vector4iCount) {
    if (m_telemetry) ++Profiler::Get().CurFrame().setConstIB;
    return m_real->SetVertexShaderConstantI(StartRegister, pConstantData, Vector4iCount);
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::GetVertexShaderConstantI(UINT StartRegister, int* pConstantData, UINT Vector4iCount) {
    return m_real->GetVertexShaderConstantI(StartRegister, pConstantData, Vector4iCount);
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::SetVertexShaderConstantB(UINT StartRegister, CONST BOOL* pConstantData, UINT BoolCount) {
    if (m_telemetry) ++Profiler::Get().CurFrame().setConstIB;
    return m_real->SetVertexShaderConstantB(StartRegister, pConstantData, BoolCount);
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::GetVertexShaderConstantB(UINT StartRegister, BOOL* pConstantData, UINT BoolCount) {
    return m_real->GetVertexShaderConstantB(StartRegister, pConstantData, BoolCount);
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::SetStreamSource(UINT StreamNumber, IDirect3DVertexBuffer9* pStreamData, UINT OffsetInBytes, UINT Stride) {
    IDirect3DVertexBuffer9* realVB = UnwrapVertexBuffer(pStreamData);
    auto& f = Profiler::Get().CurFrame();
    if (m_telemetry) ++f.setStreamSource;
    if ((m_filterBindings || m_telemetry) && !m_inStateBlock && StreamNumber < kMaxStreams) {
        auto& s = m_streams[StreamNumber];
        if (s.valid && s.vb == realVB && s.offset == OffsetInBytes && s.stride == Stride) {
            if (m_telemetry) ++f.setStreamSourceRedundant;
            if (m_filterBindings) return S_OK;
        } else {
            s.vb = realVB;
            s.offset = OffsetInBytes;
            s.stride = Stride;
            s.valid = true;
        }
    }
    return m_real->SetStreamSource(StreamNumber, realVB, OffsetInBytes, Stride);
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::GetStreamSource(UINT StreamNumber, IDirect3DVertexBuffer9** ppStreamData, UINT* pOffsetInBytes, UINT* pStride) {
    const HRESULT hr = m_real->GetStreamSource(StreamNumber, ppStreamData, pOffsetInBytes, pStride);
    if (SUCCEEDED(hr) && ppStreamData && *ppStreamData) {
        *ppStreamData = WrapVertexBufferIfProxied(*ppStreamData);
    }
    return hr;
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::SetStreamSourceFreq(UINT StreamNumber, UINT Setting) {
    return m_real->SetStreamSourceFreq(StreamNumber, Setting);
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::GetStreamSourceFreq(UINT StreamNumber, UINT* pSetting) {
    return m_real->GetStreamSourceFreq(StreamNumber, pSetting);
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::SetIndices(IDirect3DIndexBuffer9* pIndexData) {
    IDirect3DIndexBuffer9* realIB = UnwrapIndexBuffer(pIndexData);
    auto& f = Profiler::Get().CurFrame();
    if (m_telemetry) ++f.setIndices;
    if ((m_filterBindings || m_telemetry) && !m_inStateBlock) {
        if (m_ibValid && m_ibVal == realIB) {
            if (m_telemetry) ++f.setIndicesRedundant;
            if (m_filterBindings) return S_OK;
        } else {
            m_ibValid = true;
            m_ibVal = realIB;
        }
    }
    return m_real->SetIndices(realIB);
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::GetIndices(IDirect3DIndexBuffer9** ppIndexData) {
    const HRESULT hr = m_real->GetIndices(ppIndexData);
    if (SUCCEEDED(hr) && ppIndexData && *ppIndexData) {
        *ppIndexData = WrapIndexBufferIfProxied(*ppIndexData);
    }
    return hr;
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::CreatePixelShader(CONST DWORD* pFunction, IDirect3DPixelShader9** ppShader) {
    const HRESULT hr = m_real->CreatePixelShader(pFunction, ppShader);
    if (SUCCEEDED(hr) && (m_telemetry || Config::Get().dumpShaders)) {
        Profiler::Get().RecordShaderCreate(true, pFunction);
    }
    return hr;
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::SetPixelShader(IDirect3DPixelShader9* pShader) {
    if (!m_telemetry) return m_real->SetPixelShader(pShader);
    auto& prof = Profiler::Get();
    auto& f = prof.CurFrame();
    ++f.setPixelShader;
    if (!m_inStateBlock) {
        if (m_psValid && m_psVal == pShader) {
            ++f.setPixelShaderRedundant;
        } else {
            m_psValid = true;
            m_psVal = pShader;
        }
    }
    LARGE_INTEGER t0{}, t1{};
    QueryPerformanceCounter(&t0);
    const HRESULT hr = m_real->SetPixelShader(pShader);
    QueryPerformanceCounter(&t1);
    f.d3d9StateTimeMs += prof.QpcToMs(t1.QuadPart - t0.QuadPart);
    return hr;
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::GetPixelShader(IDirect3DPixelShader9** ppShader) {
    return m_real->GetPixelShader(ppShader);
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::SetPixelShaderConstantF(UINT StartRegister, CONST float* pConstantData, UINT Vector4fCount) {
    if (!m_telemetry) {
        if (m_coalesceConst && !m_inStateBlock && pConstantData && Vector4fCount > 0 && StartRegister + Vector4fCount <= kMaxPsConstF) {
            const float* src = pConstantData;
            float* dst = m_psConstF + (StartRegister * 4);
            for (UINT i = 0; i < Vector4fCount; ++i, src += 4, dst += 4) {
                const UINT reg = StartRegister + i;
                const uint32_t w = reg >> 6;
                const uint64_t bit = 1ULL << (reg & 63);
                const __m128i s = _mm_loadu_si128(reinterpret_cast<const __m128i*>(src));
                const __m128i d = _mm_loadu_si128(reinterpret_cast<const __m128i*>(dst));
                const int eq = _mm_movemask_epi8(_mm_cmpeq_epi32(s, d));
                if (eq != 0xFFFF || !(m_psConstFValidMask[w] & bit)) {
                    _mm_storeu_si128(reinterpret_cast<__m128i*>(dst), s);
                    m_psConstFValidMask[w] |= bit;
                    m_psConstFDirtyMask[w] |= bit;
                }
            }
            return S_OK;
        }
        return m_real->SetPixelShaderConstantF(StartRegister, pConstantData, Vector4fCount);
    }

    auto& f = Profiler::Get().CurFrame();
    ++f.setPsConstF;
    f.setPsConstFRegs += Vector4fCount;

    if ((m_coalesceConst || m_telemetry) && !m_inStateBlock && pConstantData && Vector4fCount > 0 && StartRegister + Vector4fCount <= kMaxPsConstF) {
        bool allSame = true;
        const float* src = pConstantData;
        float* dst = m_psConstF + (StartRegister * 4);
        for (UINT i = 0; i < Vector4fCount; ++i, src += 4, dst += 4) {
            const UINT reg = StartRegister + i;
            const uint32_t w = reg >> 6;
            const uint64_t bit = 1ULL << (reg & 63);
            const __m128i s = _mm_loadu_si128(reinterpret_cast<const __m128i*>(src));
            const __m128i d = _mm_loadu_si128(reinterpret_cast<const __m128i*>(dst));
            const int eq = _mm_movemask_epi8(_mm_cmpeq_epi32(s, d));
            if (eq != 0xFFFF || !(m_psConstFValidMask[w] & bit)) {
                _mm_storeu_si128(reinterpret_cast<__m128i*>(dst), s);
                m_psConstFValidMask[w] |= bit;
                m_psConstFDirtyMask[w] |= bit;
                allSame = false;
            }
        }
        if (allSame) {
            ++f.setPsConstFRedundantCalls;
        }
        if (m_coalesceConst) {
            return S_OK;
        }
    }

    LARGE_INTEGER t0{}, t1{};
    QueryPerformanceCounter(&t0);
    const HRESULT hr = m_real->SetPixelShaderConstantF(StartRegister, pConstantData, Vector4fCount);
    QueryPerformanceCounter(&t1);
    f.d3d9ConstTimeMs += Profiler::Get().QpcToMs(t1.QuadPart - t0.QuadPart);
    return hr;
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::GetPixelShaderConstantF(UINT StartRegister, float* pConstantData, UINT Vector4fCount) {
    FlushConstantStage(true);
    return m_real->GetPixelShaderConstantF(StartRegister, pConstantData, Vector4fCount);
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::SetPixelShaderConstantI(UINT StartRegister, CONST int* pConstantData, UINT Vector4iCount) {
    if (m_telemetry) ++Profiler::Get().CurFrame().setConstIB;
    return m_real->SetPixelShaderConstantI(StartRegister, pConstantData, Vector4iCount);
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::GetPixelShaderConstantI(UINT StartRegister, int* pConstantData, UINT Vector4iCount) {
    return m_real->GetPixelShaderConstantI(StartRegister, pConstantData, Vector4iCount);
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::SetPixelShaderConstantB(UINT StartRegister, CONST BOOL* pConstantData, UINT BoolCount) {
    if (m_telemetry) ++Profiler::Get().CurFrame().setConstIB;
    return m_real->SetPixelShaderConstantB(StartRegister, pConstantData, BoolCount);
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::GetPixelShaderConstantB(UINT StartRegister, BOOL* pConstantData, UINT BoolCount) {
    return m_real->GetPixelShaderConstantB(StartRegister, pConstantData, BoolCount);
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::DrawRectPatch(UINT Handle, CONST float* pNumSegs, CONST D3DRECTPATCH_INFO* pRectPatchInfo) {
    return m_real->DrawRectPatch(Handle, pNumSegs, pRectPatchInfo);
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::DrawTriPatch(UINT Handle, CONST float* pNumSegs, CONST D3DTRIPATCH_INFO* pTriPatchInfo) {
    return m_real->DrawTriPatch(Handle, pNumSegs, pTriPatchInfo);
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::DeletePatch(UINT Handle) {
    return m_real->DeletePatch(Handle);
}

HRESULT STDMETHODCALLTYPE ProxyDirect3DDevice9::CreateQuery(D3DQUERYTYPE Type, IDirect3DQuery9** ppQuery) {
    if (!m_telemetry || !ppQuery) {
        return m_real->CreateQuery(Type, ppQuery);
    }
    IDirect3DQuery9* realQuery = nullptr;
    const HRESULT hr = m_real->CreateQuery(Type, &realQuery);
    if (SUCCEEDED(hr) && realQuery) {
        *ppQuery = new ProxyQuery9(realQuery, this);
    } else {
        *ppQuery = nullptr;
    }
    return hr;
}

} // namespace modern_iv

#include "renderer/d3d9_buffer_pool.hpp"
#include "renderer/d3d9_proxy.hpp"
#include "core/log.hpp"

#include <algorithm>

namespace modern_iv {

// -----------------------------------------------------------------------------
// D3D9BufferPool
// -----------------------------------------------------------------------------
D3D9BufferPool::D3D9BufferPool(IDirect3DDevice9* realDevice, size_t maxRetainedBytes)
    : m_realDevice(realDevice), m_maxRetainedBytes(maxRetainedBytes)
{
    m_pendingQuarantine.reserve(256);
}

D3D9BufferPool::~D3D9BufferPool() {
    ReleaseAll();
}

IDirect3DVertexBuffer9* D3D9BufferPool::TryAcquireVB(UINT length, DWORD usage, DWORD fvf) {
    const BufferKey key{length, usage, fvf, false};
    std::lock_guard<std::mutex> lock(m_mutex);
    auto it = m_freeLists.find(key);
    if (it != m_freeLists.end() && !it->second.empty()) {
        auto* vb = static_cast<IDirect3DVertexBuffer9*>(it->second.back());
        it->second.pop_back();
        if (m_retainedBytes >= length) m_retainedBytes -= length;
        else m_retainedBytes = 0;
        ++m_vbHits;
        return vb;
    }
    ++m_vbMisses;
    return nullptr;
}

IDirect3DIndexBuffer9* D3D9BufferPool::TryAcquireIB(UINT length, DWORD usage, D3DFORMAT fmt) {
    const BufferKey key{length, usage, static_cast<uint32_t>(fmt), true};
    std::lock_guard<std::mutex> lock(m_mutex);
    auto it = m_freeLists.find(key);
    if (it != m_freeLists.end() && !it->second.empty()) {
        auto* ib = static_cast<IDirect3DIndexBuffer9*>(it->second.back());
        it->second.pop_back();
        if (m_retainedBytes >= length) m_retainedBytes -= length;
        else m_retainedBytes = 0;
        ++m_ibHits;
        return ib;
    }
    ++m_ibMisses;
    return nullptr;
}

void D3D9BufferPool::RecycleVB(IDirect3DVertexBuffer9* realVB, UINT length, DWORD usage, DWORD fvf) {
    if (!realVB) return;
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_retainedBytes + length > m_maxRetainedBytes) {
        TrimIfOverBudgetLocked(length);
    }
    if (m_retainedBytes + length > m_maxRetainedBytes) {
        realVB->Release();
        ++m_evictedCount;
        return;
    }
    m_pendingQuarantine.push_back({BufferKey{length, usage, fvf, false}, realVB});
    m_retainedBytes += length;
    m_peakRetainedBytes = std::max(m_peakRetainedBytes, m_retainedBytes);
    ++m_recycledCount;
}

void D3D9BufferPool::RecycleIB(IDirect3DIndexBuffer9* realIB, UINT length, DWORD usage, D3DFORMAT fmt) {
    if (!realIB) return;
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_retainedBytes + length > m_maxRetainedBytes) {
        TrimIfOverBudgetLocked(length);
    }
    if (m_retainedBytes + length > m_maxRetainedBytes) {
        realIB->Release();
        ++m_evictedCount;
        return;
    }
    m_pendingQuarantine.push_back({BufferKey{length, usage, static_cast<uint32_t>(fmt), true}, realIB});
    m_retainedBytes += length;
    m_peakRetainedBytes = std::max(m_peakRetainedBytes, m_retainedBytes);
    ++m_recycledCount;
}

void D3D9BufferPool::TrimIfOverBudgetLocked(size_t reserveBytes) {
    const size_t targetBytes = (m_maxRetainedBytes > reserveBytes) ? (m_maxRetainedBytes - reserveBytes) : 0;
    while (m_retainedBytes > targetBytes && !m_freeLists.empty()) {
        bool removedAny = false;
        for (auto it = m_freeLists.begin(); it != m_freeLists.end(); ) {
            if (!it->second.empty()) {
                IUnknown* res = it->second.back();
                it->second.pop_back();
                res->Release();
                if (m_retainedBytes >= it->first.length) m_retainedBytes -= it->first.length;
                else m_retainedBytes = 0;
                ++m_evictedCount;
                removedAny = true;
                if (m_retainedBytes <= targetBytes) break;
            }
            if (it->second.empty()) {
                it = m_freeLists.erase(it);
            } else {
                ++it;
            }
        }
        if (!removedAny) break;
    }
}

void D3D9BufferPool::OnPresentTick() {
    std::vector<PooledEntry> toFence;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (!m_pendingQuarantine.empty()) {
            toFence.swap(m_pendingQuarantine);
        }
    }

    // Issue ONE D3DQUERYTYPE_EVENT for all buffers released since last Present
    if (!toFence.empty() && m_realDevice) {
        IDirect3DQuery9* q = nullptr;
        if (SUCCEEDED(m_realDevice->CreateQuery(D3DQUERYTYPE_EVENT, &q)) && q) {
            q->Issue(D3DISSUE_END);
            std::lock_guard<std::mutex> lock(m_mutex);
            m_inFlight.push_back({q, std::move(toFence)});
        } else {
            // Fallback if event query unavailable: release immediately rather than risk in-flight hazard
            std::lock_guard<std::mutex> lock(m_mutex);
            for (auto& e : toFence) {
                if (e.resource) e.resource->Release();
                if (m_retainedBytes >= e.key.length) m_retainedBytes -= e.key.length;
                else m_retainedBytes = 0;
                ++m_evictedCount;
            }
        }
    }

    // Non-blocking poll of oldest in-flight batches; transfer completed GPU-idle buffers to free lists
    while (true) {
        IDirect3DQuery9* frontQuery = nullptr;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            if (m_inFlight.empty()) break;
            frontQuery = m_inFlight.front().eventQuery;
        }
        if (!frontQuery) break;

        // Poll without D3DGETDATA_FLUSH (never stall render thread!)
        const HRESULT hr = frontQuery->GetData(nullptr, 0, 0);
        if (hr == S_FALSE) {
            break; // Still in-flight on GPU
        }

        // S_OK (completed) or device-lost error: retire batch
        InFlightBatch batch{};
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            if (m_inFlight.empty()) break;
            batch = std::move(m_inFlight.front());
            m_inFlight.pop_front();

            if (hr == S_OK) {
                for (auto& e : batch.entries) {
                    m_freeLists[e.key].push_back(e.resource);
                }
                TrimIfOverBudgetLocked();
            } else {
                for (auto& e : batch.entries) {
                    if (e.resource) e.resource->Release();
                    if (m_retainedBytes >= e.key.length) m_retainedBytes -= e.key.length;
                    else m_retainedBytes = 0;
                }
            }
        }
        if (batch.eventQuery) {
            batch.eventQuery->Release();
        }
    }
}

void D3D9BufferPool::ReleaseAll() {
    std::lock_guard<std::mutex> lock(m_mutex);
    for (auto& e : m_pendingQuarantine) {
        if (e.resource) e.resource->Release();
    }
    m_pendingQuarantine.clear();

    for (auto& b : m_inFlight) {
        if (b.eventQuery) b.eventQuery->Release();
        for (auto& e : b.entries) {
            if (e.resource) e.resource->Release();
        }
    }
    m_inFlight.clear();

    for (auto& kv : m_freeLists) {
        for (IUnknown* res : kv.second) {
            if (res) res->Release();
        }
    }
    m_freeLists.clear();
    m_retainedBytes = 0;
}

void D3D9BufferPool::WriteStats(FILE* f) const {
    if (!f) return;
    std::lock_guard<std::mutex> lock(m_mutex);
    const uint64_t vbTot = m_vbHits + m_vbMisses;
    const uint64_t ibTot = m_ibHits + m_ibMisses;
    std::fprintf(f, "\n=== D3D9Ex Static Buffer Pool Stats ===\n");
    std::fprintf(f, "  VB Pool: hits=%llu / %llu (%.1f%%)\n",
                 static_cast<unsigned long long>(m_vbHits),
                 static_cast<unsigned long long>(vbTot),
                 vbTot ? (100.0 * static_cast<double>(m_vbHits) / static_cast<double>(vbTot)) : 0.0);
    std::fprintf(f, "  IB Pool: hits=%llu / %llu (%.1f%%)\n",
                 static_cast<unsigned long long>(m_ibHits),
                 static_cast<unsigned long long>(ibTot),
                 ibTot ? (100.0 * static_cast<double>(m_ibHits) / static_cast<double>(ibTot)) : 0.0);
    std::fprintf(f, "  Recycled=%llu | Evicted=%llu | PeakRetained=%.2f MB (cap=%.1f MB)\n",
                 static_cast<unsigned long long>(m_recycledCount),
                 static_cast<unsigned long long>(m_evictedCount),
                 static_cast<double>(m_peakRetainedBytes) / (1024.0 * 1024.0),
                 static_cast<double>(m_maxRetainedBytes) / (1024.0 * 1024.0));
}

// -----------------------------------------------------------------------------
// PooledVertexBuffer9
// -----------------------------------------------------------------------------
namespace {
std::atomic<const void*> g_pooledVbVptr{nullptr};
std::atomic<const void*> g_pooledIbVptr{nullptr};
} // namespace

const void* PooledVertexBuffer9::GetVptr() {
    return g_pooledVbVptr.load(std::memory_order_relaxed);
}

PooledVertexBuffer9::PooledVertexBuffer9(
    IDirect3DVertexBuffer9* realVB, ProxyDirect3DDevice9* device, D3D9BufferPool* pool,
    UINT length, DWORD usage, DWORD fvf)
    : m_real(realVB), m_device(device), m_pool(pool), m_length(length), m_usage(usage), m_fvf(fvf)
{
    if (!g_pooledVbVptr.load(std::memory_order_relaxed)) {
        g_pooledVbVptr.store(*reinterpret_cast<void* const*>(this), std::memory_order_relaxed);
    }
    if (m_device) m_device->AddRef();
}

PooledVertexBuffer9::~PooledVertexBuffer9() {
    if (m_device) {
        m_device->OnPooledVertexBufferDestroyed(this);
    }
    if (m_real) {
        if (m_pool) {
            m_pool->RecycleVB(m_real, m_length, m_usage, m_fvf);
        } else {
            m_real->Release();
        }
        m_real = nullptr;
    }
    if (m_device) {
        m_device->Release();
        m_device = nullptr;
    }
}

HRESULT STDMETHODCALLTYPE PooledVertexBuffer9::QueryInterface(REFIID riid, void** ppvObj) {
    if (!ppvObj) return E_POINTER;
    if (riid == __uuidof(IUnknown) || riid == __uuidof(IDirect3DResource9) || riid == __uuidof(IDirect3DVertexBuffer9)) {
        *ppvObj = this;
        AddRef();
        return S_OK;
    }
    return m_real->QueryInterface(riid, ppvObj);
}
ULONG STDMETHODCALLTYPE PooledVertexBuffer9::AddRef() { return ++m_refCount; }
ULONG STDMETHODCALLTYPE PooledVertexBuffer9::Release() {
    const ULONG refs = --m_refCount;
    if (refs == 0) delete this;
    return refs;
}
HRESULT STDMETHODCALLTYPE PooledVertexBuffer9::GetDevice(IDirect3DDevice9** ppDevice) {
    if (!ppDevice) return D3DERR_INVALIDCALL;
    *ppDevice = m_device;
    if (m_device) m_device->AddRef();
    return S_OK;
}
HRESULT STDMETHODCALLTYPE PooledVertexBuffer9::SetPrivateData(REFGUID refguid, CONST void* pData, DWORD SizeOfData, DWORD Flags) {
    return m_real->SetPrivateData(refguid, pData, SizeOfData, Flags);
}
HRESULT STDMETHODCALLTYPE PooledVertexBuffer9::GetPrivateData(REFGUID refguid, void* pData, DWORD* pSizeOfData) {
    return m_real->GetPrivateData(refguid, pData, pSizeOfData);
}
HRESULT STDMETHODCALLTYPE PooledVertexBuffer9::FreePrivateData(REFGUID refguid) {
    return m_real->FreePrivateData(refguid);
}
DWORD STDMETHODCALLTYPE PooledVertexBuffer9::SetPriority(DWORD PriorityNew) { return m_real->SetPriority(PriorityNew); }
DWORD STDMETHODCALLTYPE PooledVertexBuffer9::GetPriority() { return m_real->GetPriority(); }
void STDMETHODCALLTYPE PooledVertexBuffer9::PreLoad() { m_real->PreLoad(); }
D3DRESOURCETYPE STDMETHODCALLTYPE PooledVertexBuffer9::GetType() { return D3DRTYPE_VERTEXBUFFER; }
HRESULT STDMETHODCALLTYPE PooledVertexBuffer9::Lock(UINT OffsetToLock, UINT SizeToLock, void** ppbData, DWORD Flags) {
    return m_real->Lock(OffsetToLock, SizeToLock, ppbData, Flags);
}
HRESULT STDMETHODCALLTYPE PooledVertexBuffer9::Unlock() { return m_real->Unlock(); }
HRESULT STDMETHODCALLTYPE PooledVertexBuffer9::GetDesc(D3DVERTEXBUFFER_DESC* pDesc) { return m_real->GetDesc(pDesc); }

// -----------------------------------------------------------------------------
// PooledIndexBuffer9
// -----------------------------------------------------------------------------
const void* PooledIndexBuffer9::GetVptr() {
    return g_pooledIbVptr.load(std::memory_order_relaxed);
}

PooledIndexBuffer9::PooledIndexBuffer9(
    IDirect3DIndexBuffer9* realIB, ProxyDirect3DDevice9* device, D3D9BufferPool* pool,
    UINT length, DWORD usage, D3DFORMAT fmt)
    : m_real(realIB), m_device(device), m_pool(pool), m_length(length), m_usage(usage), m_fmt(fmt)
{
    if (!g_pooledIbVptr.load(std::memory_order_relaxed)) {
        g_pooledIbVptr.store(*reinterpret_cast<void* const*>(this), std::memory_order_relaxed);
    }
    if (m_device) m_device->AddRef();
}

PooledIndexBuffer9::~PooledIndexBuffer9() {
    if (m_device) {
        m_device->OnPooledIndexBufferDestroyed(this);
    }
    if (m_real) {
        if (m_pool) {
            m_pool->RecycleIB(m_real, m_length, m_usage, m_fmt);
        } else {
            m_real->Release();
        }
        m_real = nullptr;
    }
    if (m_device) {
        m_device->Release();
        m_device = nullptr;
    }
}

HRESULT STDMETHODCALLTYPE PooledIndexBuffer9::QueryInterface(REFIID riid, void** ppvObj) {
    if (!ppvObj) return E_POINTER;
    if (riid == __uuidof(IUnknown) || riid == __uuidof(IDirect3DResource9) || riid == __uuidof(IDirect3DIndexBuffer9)) {
        *ppvObj = this;
        AddRef();
        return S_OK;
    }
    return m_real->QueryInterface(riid, ppvObj);
}
ULONG STDMETHODCALLTYPE PooledIndexBuffer9::AddRef() { return ++m_refCount; }
ULONG STDMETHODCALLTYPE PooledIndexBuffer9::Release() {
    const ULONG refs = --m_refCount;
    if (refs == 0) delete this;
    return refs;
}
HRESULT STDMETHODCALLTYPE PooledIndexBuffer9::GetDevice(IDirect3DDevice9** ppDevice) {
    if (!ppDevice) return D3DERR_INVALIDCALL;
    *ppDevice = m_device;
    if (m_device) m_device->AddRef();
    return S_OK;
}
HRESULT STDMETHODCALLTYPE PooledIndexBuffer9::SetPrivateData(REFGUID refguid, CONST void* pData, DWORD SizeOfData, DWORD Flags) {
    return m_real->SetPrivateData(refguid, pData, SizeOfData, Flags);
}
HRESULT STDMETHODCALLTYPE PooledIndexBuffer9::GetPrivateData(REFGUID refguid, void* pData, DWORD* pSizeOfData) {
    return m_real->GetPrivateData(refguid, pData, pSizeOfData);
}
HRESULT STDMETHODCALLTYPE PooledIndexBuffer9::FreePrivateData(REFGUID refguid) {
    return m_real->FreePrivateData(refguid);
}
DWORD STDMETHODCALLTYPE PooledIndexBuffer9::SetPriority(DWORD PriorityNew) { return m_real->SetPriority(PriorityNew); }
DWORD STDMETHODCALLTYPE PooledIndexBuffer9::GetPriority() { return m_real->GetPriority(); }
void STDMETHODCALLTYPE PooledIndexBuffer9::PreLoad() { m_real->PreLoad(); }
D3DRESOURCETYPE STDMETHODCALLTYPE PooledIndexBuffer9::GetType() { return D3DRTYPE_INDEXBUFFER; }
HRESULT STDMETHODCALLTYPE PooledIndexBuffer9::Lock(UINT OffsetToLock, UINT SizeToLock, void** ppbData, DWORD Flags) {
    return m_real->Lock(OffsetToLock, SizeToLock, ppbData, Flags);
}
HRESULT STDMETHODCALLTYPE PooledIndexBuffer9::Unlock() { return m_real->Unlock(); }
HRESULT STDMETHODCALLTYPE PooledIndexBuffer9::GetDesc(D3DINDEXBUFFER_DESC* pDesc) { return m_real->GetDesc(pDesc); }

} // namespace modern_iv

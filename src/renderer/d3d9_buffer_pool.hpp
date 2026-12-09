#pragma once

#include <windows.h>
#include <d3d9.h>

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace modern_iv {

class ProxyDirect3DDevice9;

struct BufferKey {
    uint32_t length = 0;
    uint32_t usage = 0;
    uint32_t fvfOrFmt = 0;
    bool isIndex = false;

    bool operator==(const BufferKey& o) const {
        return length == o.length && usage == o.usage &&
               fvfOrFmt == o.fvfOrFmt && isIndex == o.isIndex;
    }
};

struct BufferKeyHash {
    size_t operator()(const BufferKey& k) const {
        uint64_t h = k.length;
        h = (h * 1315423911ULL) ^ k.usage;
        h = (h * 1315423911ULL) ^ k.fvfOrFmt;
        h = (h * 1315423911ULL) ^ (k.isIndex ? 1ULL : 0ULL);
        return static_cast<size_t>(h ^ (h >> 32));
    }
};

class D3D9BufferPool {
public:
    explicit D3D9BufferPool(IDirect3DDevice9* realDevice, size_t maxRetainedBytes = 64 * 1024 * 1024);
    ~D3D9BufferPool();

    IDirect3DVertexBuffer9* TryAcquireVB(UINT length, DWORD usage, DWORD fvf);
    IDirect3DIndexBuffer9*  TryAcquireIB(UINT length, DWORD usage, D3DFORMAT fmt);

    void RecycleVB(IDirect3DVertexBuffer9* realVB, UINT length, DWORD usage, DWORD fvf);
    void RecycleIB(IDirect3DIndexBuffer9* realIB, UINT length, DWORD usage, D3DFORMAT fmt);

    // Call once per Present() on the render thread to fence-quarantine and retire GPU-idle buffers
    void OnPresentTick();

    // Must be called before Device::Reset() / Device destruction to release all DEFAULT pool objects
    void ReleaseAll();

    void WriteStats(FILE* f) const;

private:
    struct PooledEntry {
        BufferKey key{};
        IUnknown* resource = nullptr;
    };

    struct InFlightBatch {
        IDirect3DQuery9* eventQuery = nullptr;
        std::vector<PooledEntry> entries;
    };

    void TrimIfOverBudgetLocked(size_t reserveBytes = 0);

    IDirect3DDevice9* m_realDevice = nullptr;
    size_t m_maxRetainedBytes = 64 * 1024 * 1024;

    mutable std::mutex m_mutex;
    std::vector<PooledEntry> m_pendingQuarantine;
    std::deque<InFlightBatch> m_inFlight;
    std::unordered_map<BufferKey, std::vector<IUnknown*>, BufferKeyHash> m_freeLists;
    size_t m_retainedBytes = 0;
    size_t m_peakRetainedBytes = 0;

    uint64_t m_vbHits = 0;
    uint64_t m_vbMisses = 0;
    uint64_t m_ibHits = 0;
    uint64_t m_ibMisses = 0;
    uint64_t m_recycledCount = 0;
    uint64_t m_evictedCount = 0;
};

// Lightweight logical wrapper so Release() returns the backing DEFAULT VB to D3D9BufferPool
class PooledVertexBuffer9 final : public IDirect3DVertexBuffer9 {
public:
    PooledVertexBuffer9(IDirect3DVertexBuffer9* realVB, ProxyDirect3DDevice9* device, D3D9BufferPool* pool,
                        UINT length, DWORD usage, DWORD fvf);
    ~PooledVertexBuffer9();

    IDirect3DVertexBuffer9* GetReal() const { return m_real; }
    static const void* GetVptr();

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppvObj) override;
    ULONG   STDMETHODCALLTYPE AddRef() override;
    ULONG   STDMETHODCALLTYPE Release() override;

    HRESULT         STDMETHODCALLTYPE GetDevice(IDirect3DDevice9** ppDevice) override;
    HRESULT         STDMETHODCALLTYPE SetPrivateData(REFGUID refguid, CONST void* pData, DWORD SizeOfData, DWORD Flags) override;
    HRESULT         STDMETHODCALLTYPE GetPrivateData(REFGUID refguid, void* pData, DWORD* pSizeOfData) override;
    HRESULT         STDMETHODCALLTYPE FreePrivateData(REFGUID refguid) override;
    DWORD           STDMETHODCALLTYPE SetPriority(DWORD PriorityNew) override;
    DWORD           STDMETHODCALLTYPE GetPriority() override;
    void            STDMETHODCALLTYPE PreLoad() override;
    D3DRESOURCETYPE STDMETHODCALLTYPE GetType() override;

    HRESULT STDMETHODCALLTYPE Lock(UINT OffsetToLock, UINT SizeToLock, void** ppbData, DWORD Flags) override;
    HRESULT STDMETHODCALLTYPE Unlock() override;
    HRESULT STDMETHODCALLTYPE GetDesc(D3DVERTEXBUFFER_DESC* pDesc) override;

private:
    IDirect3DVertexBuffer9* m_real = nullptr;
    ProxyDirect3DDevice9* m_device = nullptr;
    D3D9BufferPool* m_pool = nullptr;
    UINT m_length = 0;
    DWORD m_usage = 0;
    DWORD m_fvf = 0;
    std::atomic<ULONG> m_refCount{1};
};

class PooledIndexBuffer9 final : public IDirect3DIndexBuffer9 {
public:
    PooledIndexBuffer9(IDirect3DIndexBuffer9* realIB, ProxyDirect3DDevice9* device, D3D9BufferPool* pool,
                       UINT length, DWORD usage, D3DFORMAT fmt);
    ~PooledIndexBuffer9();

    IDirect3DIndexBuffer9* GetReal() const { return m_real; }
    static const void* GetVptr();

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppvObj) override;
    ULONG   STDMETHODCALLTYPE AddRef() override;
    ULONG   STDMETHODCALLTYPE Release() override;

    HRESULT         STDMETHODCALLTYPE GetDevice(IDirect3DDevice9** ppDevice) override;
    HRESULT         STDMETHODCALLTYPE SetPrivateData(REFGUID refguid, CONST void* pData, DWORD SizeOfData, DWORD Flags) override;
    HRESULT         STDMETHODCALLTYPE GetPrivateData(REFGUID refguid, void* pData, DWORD* pSizeOfData) override;
    HRESULT         STDMETHODCALLTYPE FreePrivateData(REFGUID refguid) override;
    DWORD           STDMETHODCALLTYPE SetPriority(DWORD PriorityNew) override;
    DWORD           STDMETHODCALLTYPE GetPriority() override;
    void            STDMETHODCALLTYPE PreLoad() override;
    D3DRESOURCETYPE STDMETHODCALLTYPE GetType() override;

    HRESULT STDMETHODCALLTYPE Lock(UINT OffsetToLock, UINT SizeToLock, void** ppbData, DWORD Flags) override;
    HRESULT STDMETHODCALLTYPE Unlock() override;
    HRESULT STDMETHODCALLTYPE GetDesc(D3DINDEXBUFFER_DESC* pDesc) override;

private:
    IDirect3DIndexBuffer9* m_real = nullptr;
    ProxyDirect3DDevice9* m_device = nullptr;
    D3D9BufferPool* m_pool = nullptr;
    UINT m_length = 0;
    DWORD m_usage = 0;
    D3DFORMAT m_fmt = D3DFMT_INDEX16;
    std::atomic<ULONG> m_refCount{1};
};

} // namespace modern_iv

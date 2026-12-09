#pragma once

#include <windows.h>
#include <d3d9.h>

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace modern_iv {

class ProxyDirect3DDevice9;
class ProxySwapChain9;
class D3D9BufferPool;
class PooledVertexBuffer9;
class PooledIndexBuffer9;

class ProxyDirect3D9 final : public IDirect3D9 {
public:
    ProxyDirect3D9(IDirect3D9* real, IDirect3D9Ex* realEx = nullptr);
    ~ProxyDirect3D9();

    IDirect3D9Ex* GetRealEx() const { return m_realEx; }
    bool BuildFullscreenDisplayModeEx(UINT adapter, const D3DPRESENT_PARAMETERS& pp, D3DDISPLAYMODEEX& outMode) const;

    // IUnknown
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppvObj) override;
    ULONG   STDMETHODCALLTYPE AddRef() override;
    ULONG   STDMETHODCALLTYPE Release() override;

    // IDirect3D9
    HRESULT  STDMETHODCALLTYPE RegisterSoftwareDevice(void* pInitializeFunction) override;
    UINT     STDMETHODCALLTYPE GetAdapterCount() override;
    HRESULT  STDMETHODCALLTYPE GetAdapterIdentifier(UINT Adapter, DWORD Flags, D3DADAPTER_IDENTIFIER9* pIdentifier) override;
    UINT     STDMETHODCALLTYPE GetAdapterModeCount(UINT Adapter, D3DFORMAT Format) override;
    HRESULT  STDMETHODCALLTYPE EnumAdapterModes(UINT Adapter, D3DFORMAT Format, UINT Mode, D3DDISPLAYMODE* pMode) override;
    HRESULT  STDMETHODCALLTYPE GetAdapterDisplayMode(UINT Adapter, D3DDISPLAYMODE* pMode) override;
    HRESULT  STDMETHODCALLTYPE CheckDeviceType(UINT Adapter, D3DDEVTYPE DevType, D3DFORMAT AdapterFormat, D3DFORMAT BackBufferFormat, BOOL bWindowed) override;
    HRESULT  STDMETHODCALLTYPE CheckDeviceFormat(UINT Adapter, D3DDEVTYPE DeviceType, D3DFORMAT AdapterFormat, DWORD Usage, D3DRESOURCETYPE RType, D3DFORMAT CheckFormat) override;
    HRESULT  STDMETHODCALLTYPE CheckDeviceMultiSampleType(UINT Adapter, D3DDEVTYPE DeviceType, D3DFORMAT SurfaceFormat, BOOL Windowed, D3DMULTISAMPLE_TYPE MultiSampleType, DWORD* pQualityLevels) override;
    HRESULT  STDMETHODCALLTYPE CheckDepthStencilMatch(UINT Adapter, D3DDEVTYPE DeviceType, D3DFORMAT AdapterFormat, D3DFORMAT RenderTargetFormat, D3DFORMAT DepthStencilFormat) override;
    HRESULT  STDMETHODCALLTYPE CheckDeviceFormatConversion(UINT Adapter, D3DDEVTYPE DeviceType, D3DFORMAT SourceFormat, D3DFORMAT TargetFormat) override;
    HRESULT  STDMETHODCALLTYPE GetDeviceCaps(UINT Adapter, D3DDEVTYPE DeviceType, D3DCAPS9* pCaps) override;
    HMONITOR STDMETHODCALLTYPE GetAdapterMonitor(UINT Adapter) override;
    HRESULT  STDMETHODCALLTYPE CreateDevice(UINT Adapter, D3DDEVTYPE DeviceType, HWND hFocusWindow, DWORD BehaviorFlags, D3DPRESENT_PARAMETERS* pPresentationParameters, IDirect3DDevice9** ppReturnedDeviceInterface) override;

private:
    IDirect3D9* m_real = nullptr;
    IDirect3D9Ex* m_realEx = nullptr;
    std::atomic<ULONG> m_refCount{1};
};

class ProxyQuery9 final : public IDirect3DQuery9 {
public:
    ProxyQuery9(IDirect3DQuery9* real, ProxyDirect3DDevice9* device);
    ~ProxyQuery9();

    HRESULT      STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppvObj) override;
    ULONG        STDMETHODCALLTYPE AddRef() override;
    ULONG        STDMETHODCALLTYPE Release() override;
    HRESULT      STDMETHODCALLTYPE GetDevice(IDirect3DDevice9** ppDevice) override;
    D3DQUERYTYPE STDMETHODCALLTYPE GetType() override;
    DWORD        STDMETHODCALLTYPE GetDataSize() override;
    HRESULT      STDMETHODCALLTYPE Issue(DWORD dwIssueFlags) override;
    HRESULT      STDMETHODCALLTYPE GetData(void* pData, DWORD dwSize, DWORD dwGetDataFlags) override;

private:
    IDirect3DQuery9* m_real = nullptr;
    ProxyDirect3DDevice9* m_device = nullptr;
    std::atomic<ULONG> m_refCount{1};
    LARGE_INTEGER m_qpcFreq{};
};

class ProxyStateBlock9 final : public IDirect3DStateBlock9 {
public:
    ProxyStateBlock9(IDirect3DStateBlock9* real, ProxyDirect3DDevice9* device);
    ~ProxyStateBlock9();

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppvObj) override;
    ULONG   STDMETHODCALLTYPE AddRef() override;
    ULONG   STDMETHODCALLTYPE Release() override;
    HRESULT STDMETHODCALLTYPE GetDevice(IDirect3DDevice9** ppDevice) override;
    HRESULT STDMETHODCALLTYPE Capture() override;
    HRESULT STDMETHODCALLTYPE Apply() override;

private:
    IDirect3DStateBlock9* m_real = nullptr;
    ProxyDirect3DDevice9* m_device = nullptr;
    std::atomic<ULONG> m_refCount{1};
};

class ProxySwapChain9 final : public IDirect3DSwapChain9 {
public:
    ProxySwapChain9(IDirect3DSwapChain9* real, ProxyDirect3DDevice9* device, bool isImplicit);
    ~ProxySwapChain9();

    void DetachImplicit();

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppvObj) override;
    ULONG   STDMETHODCALLTYPE AddRef() override;
    ULONG   STDMETHODCALLTYPE Release() override;
    HRESULT STDMETHODCALLTYPE Present(CONST RECT* pSourceRect, CONST RECT* pDestRect, HWND hDestWindowOverride, CONST RGNDATA* pDirtyRegion, DWORD dwFlags) override;
    HRESULT STDMETHODCALLTYPE GetFrontBufferData(IDirect3DSurface9* pDestSurface) override;
    HRESULT STDMETHODCALLTYPE GetBackBuffer(UINT iBackBuffer, D3DBACKBUFFER_TYPE Type, IDirect3DSurface9** ppBackBuffer) override;
    HRESULT STDMETHODCALLTYPE GetRasterStatus(D3DRASTER_STATUS* pRasterStatus) override;
    HRESULT STDMETHODCALLTYPE GetDisplayMode(D3DDISPLAYMODE* pMode) override;
    HRESULT STDMETHODCALLTYPE GetDevice(IDirect3DDevice9** ppDevice) override;
    HRESULT STDMETHODCALLTYPE GetPresentParameters(D3DPRESENT_PARAMETERS* pPresentationParameters) override;

private:
    IDirect3DSwapChain9* m_real = nullptr;
    ProxyDirect3DDevice9* m_device = nullptr;
    bool m_isImplicit = false;
    std::atomic<ULONG> m_refCount{1};
};

// Transparent D3DPOOL_MANAGED VertexBuffer emulation for D3D9Ex
class ProxyManagedVertexBuffer9 final : public IDirect3DVertexBuffer9 {
public:
    ProxyManagedVertexBuffer9(IDirect3DVertexBuffer9* realDefaultVB, ProxyDirect3DDevice9* device,
                              UINT length, DWORD origUsage, DWORD fvf);
    ~ProxyManagedVertexBuffer9();

    IDirect3DVertexBuffer9* GetRealVB() const { return m_real; }
    static const void* GetVptr();
    void SyncToGpuIfDirty();

    // IUnknown
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppvObj) override;
    ULONG   STDMETHODCALLTYPE AddRef() override;
    ULONG   STDMETHODCALLTYPE Release() override;
    // IDirect3DResource9
    HRESULT         STDMETHODCALLTYPE GetDevice(IDirect3DDevice9** ppDevice) override;
    HRESULT         STDMETHODCALLTYPE SetPrivateData(REFGUID refguid, CONST void* pData, DWORD SizeOfData, DWORD Flags) override;
    HRESULT         STDMETHODCALLTYPE GetPrivateData(REFGUID refguid, void* pData, DWORD* pSizeOfData) override;
    HRESULT         STDMETHODCALLTYPE FreePrivateData(REFGUID refguid) override;
    DWORD           STDMETHODCALLTYPE SetPriority(DWORD PriorityNew) override;
    DWORD           STDMETHODCALLTYPE GetPriority() override;
    void            STDMETHODCALLTYPE PreLoad() override;
    D3DRESOURCETYPE STDMETHODCALLTYPE GetType() override;
    // IDirect3DVertexBuffer9
    HRESULT STDMETHODCALLTYPE Lock(UINT OffsetToLock, UINT SizeToLock, void** ppbData, DWORD Flags) override;
    HRESULT STDMETHODCALLTYPE Unlock() override;
    HRESULT STDMETHODCALLTYPE GetDesc(D3DVERTEXBUFFER_DESC* pDesc) override;

private:
    IDirect3DVertexBuffer9* m_real = nullptr;
    ProxyDirect3DDevice9* m_device = nullptr;
    UINT m_length = 0;
    DWORD m_origUsage = 0;
    DWORD m_fvf = 0;
    std::vector<uint8_t> m_cpuShadow;
    bool m_dirty = false;
    bool m_lockReadOnly = false;
    std::atomic<ULONG> m_refCount{1};
};

// Transparent D3DPOOL_MANAGED IndexBuffer emulation for D3D9Ex (protects mods & older patches)
class ProxyManagedIndexBuffer9 final : public IDirect3DIndexBuffer9 {
public:
    ProxyManagedIndexBuffer9(IDirect3DIndexBuffer9* realDefaultIB, ProxyDirect3DDevice9* device,
                             UINT length, DWORD origUsage, D3DFORMAT format);
    ~ProxyManagedIndexBuffer9();

    IDirect3DIndexBuffer9* GetRealIB() const { return m_real; }
    static const void* GetVptr();
    void SyncToGpuIfDirty();

    // IUnknown
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppvObj) override;
    ULONG   STDMETHODCALLTYPE AddRef() override;
    ULONG   STDMETHODCALLTYPE Release() override;
    // IDirect3DResource9
    HRESULT         STDMETHODCALLTYPE GetDevice(IDirect3DDevice9** ppDevice) override;
    HRESULT         STDMETHODCALLTYPE SetPrivateData(REFGUID refguid, CONST void* pData, DWORD SizeOfData, DWORD Flags) override;
    HRESULT         STDMETHODCALLTYPE GetPrivateData(REFGUID refguid, void* pData, DWORD* pSizeOfData) override;
    HRESULT         STDMETHODCALLTYPE FreePrivateData(REFGUID refguid) override;
    DWORD           STDMETHODCALLTYPE SetPriority(DWORD PriorityNew) override;
    DWORD           STDMETHODCALLTYPE GetPriority() override;
    void            STDMETHODCALLTYPE PreLoad() override;
    D3DRESOURCETYPE STDMETHODCALLTYPE GetType() override;
    // IDirect3DIndexBuffer9
    HRESULT STDMETHODCALLTYPE Lock(UINT OffsetToLock, UINT SizeToLock, void** ppbData, DWORD Flags) override;
    HRESULT STDMETHODCALLTYPE Unlock() override;
    HRESULT STDMETHODCALLTYPE GetDesc(D3DINDEXBUFFER_DESC* pDesc) override;

private:
    IDirect3DIndexBuffer9* m_real = nullptr;
    ProxyDirect3DDevice9* m_device = nullptr;
    UINT m_length = 0;
    DWORD m_origUsage = 0;
    D3DFORMAT m_format = D3DFMT_INDEX16;
    std::vector<uint8_t> m_cpuShadow;
    bool m_dirty = false;
    bool m_lockReadOnly = false;
    std::atomic<ULONG> m_refCount{1};
};

class ProxyDirect3DDevice9 final : public IDirect3DDevice9 {
public:
    ProxyDirect3DDevice9(IDirect3DDevice9* real, ProxyDirect3D9* parent,
                         IDirect3DDevice9Ex* realEx, UINT adapter, bool isMainHal, bool usingFlipEx);
    ~ProxyDirect3DDevice9();

    void InvalidateShadowState();
    void FlushDirtyConstants();
    bool IsEx() const { return m_realEx != nullptr; }
    bool IsMainHal() const { return m_isMainHal; }
    bool IsTelemetryEnabled() const { return m_telemetry; }
    void OnManagedVertexBufferDestroyed(ProxyManagedVertexBuffer9* vb);
    void OnManagedIndexBufferDestroyed(ProxyManagedIndexBuffer9* ib);
    void OnPooledVertexBufferDestroyed(PooledVertexBuffer9* vb);
    void OnPooledIndexBufferDestroyed(PooledIndexBuffer9* ib);
    void OnImplicitSwapChainDestroyed(ProxySwapChain9* sc);
    void OnPresentTick();

    // IUnknown
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppvObj) override;
    ULONG   STDMETHODCALLTYPE AddRef() override;
    ULONG   STDMETHODCALLTYPE Release() override;

    // IDirect3DDevice9
    HRESULT STDMETHODCALLTYPE TestCooperativeLevel() override;
    UINT    STDMETHODCALLTYPE GetAvailableTextureMem() override;
    HRESULT STDMETHODCALLTYPE EvictManagedResources() override;
    HRESULT STDMETHODCALLTYPE GetDirect3D(IDirect3D9** ppD3D9) override;
    HRESULT STDMETHODCALLTYPE GetDeviceCaps(D3DCAPS9* pCaps) override;
    HRESULT STDMETHODCALLTYPE GetDisplayMode(UINT iSwapChain, D3DDISPLAYMODE* pMode) override;
    HRESULT STDMETHODCALLTYPE GetCreationParameters(D3DDEVICE_CREATION_PARAMETERS* pParameters) override;
    HRESULT STDMETHODCALLTYPE SetCursorProperties(UINT XHotSpot, UINT YHotSpot, IDirect3DSurface9* pCursorBitmap) override;
    void    STDMETHODCALLTYPE SetCursorPosition(int X, int Y, DWORD Flags) override;
    BOOL    STDMETHODCALLTYPE ShowCursor(BOOL bShow) override;
    HRESULT STDMETHODCALLTYPE CreateAdditionalSwapChain(D3DPRESENT_PARAMETERS* pPresentationParameters, IDirect3DSwapChain9** pSwapChain) override;
    HRESULT STDMETHODCALLTYPE GetSwapChain(UINT iSwapChain, IDirect3DSwapChain9** pSwapChain) override;
    UINT    STDMETHODCALLTYPE GetNumberOfSwapChains() override;
    HRESULT STDMETHODCALLTYPE Reset(D3DPRESENT_PARAMETERS* pPresentationParameters) override;
    HRESULT STDMETHODCALLTYPE Present(CONST RECT* pSourceRect, CONST RECT* pDestRect, HWND hDestWindowOverride, CONST RGNDATA* pDirtyRegion) override;
    HRESULT STDMETHODCALLTYPE GetBackBuffer(UINT iSwapChain, UINT iBackBuffer, D3DBACKBUFFER_TYPE Type, IDirect3DSurface9** ppBackBuffer) override;
    HRESULT STDMETHODCALLTYPE GetRasterStatus(UINT iSwapChain, D3DRASTER_STATUS* pRasterStatus) override;
    HRESULT STDMETHODCALLTYPE SetDialogBoxMode(BOOL bEnableDialogs) override;
    void    STDMETHODCALLTYPE SetGammaRamp(UINT iSwapChain, DWORD Flags, CONST D3DGAMMARAMP* pRamp) override;
    void    STDMETHODCALLTYPE GetGammaRamp(UINT iSwapChain, D3DGAMMARAMP* pRamp) override;
    HRESULT STDMETHODCALLTYPE CreateTexture(UINT Width, UINT Height, UINT Levels, DWORD Usage, D3DFORMAT Format, D3DPOOL Pool, IDirect3DTexture9** ppTexture, HANDLE* pSharedHandle) override;
    HRESULT STDMETHODCALLTYPE CreateVolumeTexture(UINT Width, UINT Height, UINT Depth, UINT Levels, DWORD Usage, D3DFORMAT Format, D3DPOOL Pool, IDirect3DVolumeTexture9** ppVolumeTexture, HANDLE* pSharedHandle) override;
    HRESULT STDMETHODCALLTYPE CreateCubeTexture(UINT EdgeLength, UINT Levels, DWORD Usage, D3DFORMAT Format, D3DPOOL Pool, IDirect3DCubeTexture9** ppCubeTexture, HANDLE* pSharedHandle) override;
    HRESULT STDMETHODCALLTYPE CreateVertexBuffer(UINT Length, DWORD Usage, DWORD FVF, D3DPOOL Pool, IDirect3DVertexBuffer9** ppVertexBuffer, HANDLE* pSharedHandle) override;
    HRESULT STDMETHODCALLTYPE CreateIndexBuffer(UINT Length, DWORD Usage, D3DFORMAT Format, D3DPOOL Pool, IDirect3DIndexBuffer9** ppIndexBuffer, HANDLE* pSharedHandle) override;
    HRESULT STDMETHODCALLTYPE CreateRenderTarget(UINT Width, UINT Height, D3DFORMAT Format, D3DMULTISAMPLE_TYPE MultiSample, DWORD MultisampleQuality, BOOL Lockable, IDirect3DSurface9** ppSurface, HANDLE* pSharedHandle) override;
    HRESULT STDMETHODCALLTYPE CreateDepthStencilSurface(UINT Width, UINT Height, D3DFORMAT Format, D3DMULTISAMPLE_TYPE MultiSample, DWORD MultisampleQuality, BOOL Discard, IDirect3DSurface9** ppSurface, HANDLE* pSharedHandle) override;
    HRESULT STDMETHODCALLTYPE UpdateSurface(IDirect3DSurface9* pSourceSurface, CONST RECT* pSourceRect, IDirect3DSurface9* pDestinationSurface, CONST POINT* pDestPoint) override;
    HRESULT STDMETHODCALLTYPE UpdateTexture(IDirect3DBaseTexture9* pSourceTexture, IDirect3DBaseTexture9* pDestinationTexture) override;
    HRESULT STDMETHODCALLTYPE GetRenderTargetData(IDirect3DSurface9* pRenderTarget, IDirect3DSurface9* pDestSurface) override;
    HRESULT STDMETHODCALLTYPE GetFrontBufferData(UINT iSwapChain, IDirect3DSurface9* pDestSurface) override;
    HRESULT STDMETHODCALLTYPE StretchRect(IDirect3DSurface9* pSourceSurface, CONST RECT* pSourceRect, IDirect3DSurface9* pDestSurface, CONST RECT* pDestRect, D3DTEXTUREFILTERTYPE Filter) override;
    HRESULT STDMETHODCALLTYPE ColorFill(IDirect3DSurface9* pSurface, CONST RECT* pRect, D3DCOLOR color) override;
    HRESULT STDMETHODCALLTYPE CreateOffscreenPlainSurface(UINT Width, UINT Height, D3DFORMAT Format, D3DPOOL Pool, IDirect3DSurface9** ppSurface, HANDLE* pSharedHandle) override;
    HRESULT STDMETHODCALLTYPE SetRenderTarget(DWORD RenderTargetIndex, IDirect3DSurface9* pRenderTarget) override;
    HRESULT STDMETHODCALLTYPE GetRenderTarget(DWORD RenderTargetIndex, IDirect3DSurface9** ppRenderTarget) override;
    HRESULT STDMETHODCALLTYPE SetDepthStencilSurface(IDirect3DSurface9* pNewZStencil) override;
    HRESULT STDMETHODCALLTYPE GetDepthStencilSurface(IDirect3DSurface9** ppZStencilSurface) override;
    HRESULT STDMETHODCALLTYPE BeginScene() override;
    HRESULT STDMETHODCALLTYPE EndScene() override;
    HRESULT STDMETHODCALLTYPE Clear(DWORD Count, CONST D3DRECT* pRects, DWORD Flags, D3DCOLOR Color, float Z, DWORD Stencil) override;
    HRESULT STDMETHODCALLTYPE SetTransform(D3DTRANSFORMSTATETYPE State, CONST D3DMATRIX* pMatrix) override;
    HRESULT STDMETHODCALLTYPE GetTransform(D3DTRANSFORMSTATETYPE State, D3DMATRIX* pMatrix) override;
    HRESULT STDMETHODCALLTYPE MultiplyTransform(D3DTRANSFORMSTATETYPE State, CONST D3DMATRIX* pMatrix) override;
    HRESULT STDMETHODCALLTYPE SetViewport(CONST D3DVIEWPORT9* pViewport) override;
    HRESULT STDMETHODCALLTYPE GetViewport(D3DVIEWPORT9* pViewport) override;
    HRESULT STDMETHODCALLTYPE SetMaterial(CONST D3DMATERIAL9* pMaterial) override;
    HRESULT STDMETHODCALLTYPE GetMaterial(D3DMATERIAL9* pMaterial) override;
    HRESULT STDMETHODCALLTYPE SetLight(DWORD Index, CONST D3DLIGHT9* pLight) override;
    HRESULT STDMETHODCALLTYPE GetLight(DWORD Index, D3DLIGHT9* pLight) override;
    HRESULT STDMETHODCALLTYPE LightEnable(DWORD Index, BOOL Enable) override;
    HRESULT STDMETHODCALLTYPE GetLightEnable(DWORD Index, BOOL* pEnable) override;
    HRESULT STDMETHODCALLTYPE SetClipPlane(DWORD Index, CONST float* pPlane) override;
    HRESULT STDMETHODCALLTYPE GetClipPlane(DWORD Index, float* pPlane) override;
    HRESULT STDMETHODCALLTYPE SetRenderState(D3DRENDERSTATETYPE State, DWORD Value) override;
    HRESULT STDMETHODCALLTYPE GetRenderState(D3DRENDERSTATETYPE State, DWORD* pValue) override;
    HRESULT STDMETHODCALLTYPE CreateStateBlock(D3DSTATEBLOCKTYPE Type, IDirect3DStateBlock9** ppSB) override;
    HRESULT STDMETHODCALLTYPE BeginStateBlock() override;
    HRESULT STDMETHODCALLTYPE EndStateBlock(IDirect3DStateBlock9** ppSB) override;
    HRESULT STDMETHODCALLTYPE SetClipStatus(CONST D3DCLIPSTATUS9* pClipStatus) override;
    HRESULT STDMETHODCALLTYPE GetClipStatus(D3DCLIPSTATUS9* pClipStatus) override;
    HRESULT STDMETHODCALLTYPE GetTexture(DWORD Stage, IDirect3DBaseTexture9** ppTexture) override;
    HRESULT STDMETHODCALLTYPE SetTexture(DWORD Stage, IDirect3DBaseTexture9* pTexture) override;
    HRESULT STDMETHODCALLTYPE GetTextureStageState(DWORD Stage, D3DTEXTURESTAGESTATETYPE Type, DWORD* pValue) override;
    HRESULT STDMETHODCALLTYPE SetTextureStageState(DWORD Stage, D3DTEXTURESTAGESTATETYPE Type, DWORD Value) override;
    HRESULT STDMETHODCALLTYPE GetSamplerState(DWORD Sampler, D3DSAMPLERSTATETYPE Type, DWORD* pValue) override;
    HRESULT STDMETHODCALLTYPE SetSamplerState(DWORD Sampler, D3DSAMPLERSTATETYPE Type, DWORD Value) override;
    HRESULT STDMETHODCALLTYPE ValidateDevice(DWORD* pNumPasses) override;
    HRESULT STDMETHODCALLTYPE SetPaletteEntries(UINT PaletteNumber, CONST PALETTEENTRY* pEntries) override;
    HRESULT STDMETHODCALLTYPE GetPaletteEntries(UINT PaletteNumber, PALETTEENTRY* pEntries) override;
    HRESULT STDMETHODCALLTYPE SetCurrentTexturePalette(UINT PaletteNumber) override;
    HRESULT STDMETHODCALLTYPE GetCurrentTexturePalette(UINT* pPaletteNumber) override;
    HRESULT STDMETHODCALLTYPE SetScissorRect(CONST RECT* pRect) override;
    HRESULT STDMETHODCALLTYPE GetScissorRect(RECT* pRect) override;
    HRESULT STDMETHODCALLTYPE SetSoftwareVertexProcessing(BOOL bSoftware) override;
    BOOL    STDMETHODCALLTYPE GetSoftwareVertexProcessing() override;
    HRESULT STDMETHODCALLTYPE SetNPatchMode(float nSegments) override;
    float   STDMETHODCALLTYPE GetNPatchMode() override;
    HRESULT STDMETHODCALLTYPE DrawPrimitive(D3DPRIMITIVETYPE PrimitiveType, UINT StartVertex, UINT PrimitiveCount) override;
    HRESULT STDMETHODCALLTYPE DrawIndexedPrimitive(D3DPRIMITIVETYPE PrimitiveType, INT BaseVertexIndex, UINT MinVertexIndex, UINT NumVertices, UINT startIndex, UINT primCount) override;
    HRESULT STDMETHODCALLTYPE DrawPrimitiveUP(D3DPRIMITIVETYPE PrimitiveType, UINT PrimitiveCount, CONST void* pVertexStreamZeroData, UINT VertexStreamZeroStride) override;
    HRESULT STDMETHODCALLTYPE DrawIndexedPrimitiveUP(D3DPRIMITIVETYPE PrimitiveType, UINT MinVertexIndex, UINT NumVertices, UINT PrimitiveCount, CONST void* pIndexData, D3DFORMAT IndexDataFormat, CONST void* pVertexStreamZeroData, UINT VertexStreamZeroStride) override;
    HRESULT STDMETHODCALLTYPE ProcessVertices(UINT SrcStartIndex, UINT DestIndex, UINT VertexCount, IDirect3DVertexBuffer9* pDestBuffer, IDirect3DVertexDeclaration9* pVertexDecl, DWORD Flags) override;
    HRESULT STDMETHODCALLTYPE CreateVertexDeclaration(CONST D3DVERTEXELEMENT9* pVertexElements, IDirect3DVertexDeclaration9** ppDecl) override;
    HRESULT STDMETHODCALLTYPE SetVertexDeclaration(IDirect3DVertexDeclaration9* pDecl) override;
    HRESULT STDMETHODCALLTYPE GetVertexDeclaration(IDirect3DVertexDeclaration9** ppDecl) override;
    HRESULT STDMETHODCALLTYPE SetFVF(DWORD FVF) override;
    HRESULT STDMETHODCALLTYPE GetFVF(DWORD* pFVF) override;
    HRESULT STDMETHODCALLTYPE CreateVertexShader(CONST DWORD* pFunction, IDirect3DVertexShader9** ppShader) override;
    HRESULT STDMETHODCALLTYPE SetVertexShader(IDirect3DVertexShader9* pShader) override;
    HRESULT STDMETHODCALLTYPE GetVertexShader(IDirect3DVertexShader9** ppShader) override;
    HRESULT STDMETHODCALLTYPE SetVertexShaderConstantF(UINT StartRegister, CONST float* pConstantData, UINT Vector4fCount) override;
    HRESULT STDMETHODCALLTYPE GetVertexShaderConstantF(UINT StartRegister, float* pConstantData, UINT Vector4fCount) override;
    HRESULT STDMETHODCALLTYPE SetVertexShaderConstantI(UINT StartRegister, CONST int* pConstantData, UINT Vector4iCount) override;
    HRESULT STDMETHODCALLTYPE GetVertexShaderConstantI(UINT StartRegister, int* pConstantData, UINT Vector4iCount) override;
    HRESULT STDMETHODCALLTYPE SetVertexShaderConstantB(UINT StartRegister, CONST BOOL* pConstantData, UINT BoolCount) override;
    HRESULT STDMETHODCALLTYPE GetVertexShaderConstantB(UINT StartRegister, BOOL* pConstantData, UINT BoolCount) override;
    HRESULT STDMETHODCALLTYPE SetStreamSource(UINT StreamNumber, IDirect3DVertexBuffer9* pStreamData, UINT OffsetInBytes, UINT Stride) override;
    HRESULT STDMETHODCALLTYPE GetStreamSource(UINT StreamNumber, IDirect3DVertexBuffer9** ppStreamData, UINT* pOffsetInBytes, UINT* pStride) override;
    HRESULT STDMETHODCALLTYPE SetStreamSourceFreq(UINT StreamNumber, UINT Setting) override;
    HRESULT STDMETHODCALLTYPE GetStreamSourceFreq(UINT StreamNumber, UINT* pSetting) override;
    HRESULT STDMETHODCALLTYPE SetIndices(IDirect3DIndexBuffer9* pIndexData) override;
    HRESULT STDMETHODCALLTYPE GetIndices(IDirect3DIndexBuffer9** ppIndexData) override;
    HRESULT STDMETHODCALLTYPE CreatePixelShader(CONST DWORD* pFunction, IDirect3DPixelShader9** ppShader) override;
    HRESULT STDMETHODCALLTYPE SetPixelShader(IDirect3DPixelShader9* pShader) override;
    HRESULT STDMETHODCALLTYPE GetPixelShader(IDirect3DPixelShader9** ppShader) override;
    HRESULT STDMETHODCALLTYPE SetPixelShaderConstantF(UINT StartRegister, CONST float* pConstantData, UINT Vector4fCount) override;
    HRESULT STDMETHODCALLTYPE GetPixelShaderConstantF(UINT StartRegister, float* pConstantData, UINT Vector4fCount) override;
    HRESULT STDMETHODCALLTYPE SetPixelShaderConstantI(UINT StartRegister, CONST int* pConstantData, UINT Vector4iCount) override;
    HRESULT STDMETHODCALLTYPE GetPixelShaderConstantI(UINT StartRegister, int* pConstantData, UINT Vector4iCount) override;
    HRESULT STDMETHODCALLTYPE SetPixelShaderConstantB(UINT StartRegister, CONST BOOL* pConstantData, UINT BoolCount) override;
    HRESULT STDMETHODCALLTYPE GetPixelShaderConstantB(UINT StartRegister, BOOL* pConstantData, UINT BoolCount) override;
    HRESULT STDMETHODCALLTYPE DrawRectPatch(UINT Handle, CONST float* pNumSegs, CONST D3DRECTPATCH_INFO* pRectPatchInfo) override;
    HRESULT STDMETHODCALLTYPE DrawTriPatch(UINT Handle, CONST float* pNumSegs, CONST D3DTRIPATCH_INFO* pTriPatchInfo) override;
    HRESULT STDMETHODCALLTYPE DeletePatch(UINT Handle) override;
    HRESULT STDMETHODCALLTYPE CreateQuery(D3DQUERYTYPE Type, IDirect3DQuery9** ppQuery) override;

private:
    static int MapSamplerSlot(DWORD sampler);
    void FlushConstantStage(bool isPixel);
    IDirect3DVertexBuffer9* UnwrapVertexBuffer(IDirect3DVertexBuffer9* vb);
    IDirect3DVertexBuffer9* WrapVertexBufferIfProxied(IDirect3DVertexBuffer9* realVb);
    IDirect3DIndexBuffer9*  UnwrapIndexBuffer(IDirect3DIndexBuffer9* ib);
    IDirect3DIndexBuffer9*  WrapIndexBufferIfProxied(IDirect3DIndexBuffer9* realIb);
    void LogManagedAllocation(const char* kind, uint32_t lengthOrW, uint32_t h, DWORD usage, DWORD fvfOrFmt, void* retAddr);

    IDirect3DDevice9* m_real = nullptr;
    IDirect3DDevice9Ex* m_realEx = nullptr;
    ProxyDirect3D9* m_parent = nullptr;
    UINT m_adapter = D3DADAPTER_DEFAULT;
    bool m_isMainHal = false;
    bool m_usingFlipEx = false;
    std::atomic<ULONG> m_refCount{1};
    bool m_inStateBlock = false;
    bool m_coalesceConst = false;
    bool m_filterBindings = false;
    bool m_telemetry = true;

    std::mutex m_auxMutex;
    ProxySwapChain9* m_implicitSwapChain = nullptr;
    std::unique_ptr<D3D9BufferPool> m_bufferPool;
    std::atomic<DWORD> m_activeDeviceTid{0};
    std::atomic<bool> m_hasManagedVBs{false};
    std::atomic<bool> m_hasManagedIBs{false};
    std::atomic<bool> m_hasPooledVBs{false};
    std::atomic<bool> m_hasPooledIBs{false};
    std::unordered_map<IDirect3DVertexBuffer9*, ProxyManagedVertexBuffer9*> m_managedByProxy;
    std::unordered_map<IDirect3DVertexBuffer9*, ProxyManagedVertexBuffer9*> m_managedByReal;
    std::unordered_map<IDirect3DIndexBuffer9*, ProxyManagedIndexBuffer9*> m_managedIbByProxy;
    std::unordered_map<IDirect3DIndexBuffer9*, ProxyManagedIndexBuffer9*> m_managedIbByReal;
    std::unordered_map<IDirect3DVertexBuffer9*, PooledVertexBuffer9*> m_pooledVbByReal;
    std::unordered_map<IDirect3DIndexBuffer9*, PooledIndexBuffer9*> m_pooledIbByReal;
    std::atomic<uint32_t> m_managedAllocLogCount{0};
    std::atomic<bool> m_warnedManagedTexEx{false};

    // Shadow state (read-only telemetry simulation / optimization cache)
    static constexpr uint32_t kMaxRS = 256;
    static constexpr uint32_t kMaxSamplerSlots = 21;
    static constexpr uint32_t kMaxSamplerTypes = 16;
    static constexpr uint32_t kMaxStreams = 16;
    static constexpr uint32_t kMaxVsConstF = 256;
    static constexpr uint32_t kMaxPsConstF = 224;

    bool m_rsValid[kMaxRS]{};
    DWORD m_rsVal[kMaxRS]{};

    bool m_ssValid[kMaxSamplerSlots][kMaxSamplerTypes]{};
    DWORD m_ssVal[kMaxSamplerSlots][kMaxSamplerTypes]{};

    bool m_texValid[kMaxSamplerSlots]{};
    IDirect3DBaseTexture9* m_texVal[kMaxSamplerSlots]{};

    bool m_vsValid = false;
    IDirect3DVertexShader9* m_vsVal = nullptr;

    bool m_psValid = false;
    IDirect3DPixelShader9* m_psVal = nullptr;

    bool m_vdValid = false;
    IDirect3DVertexDeclaration9* m_vdVal = nullptr;

    struct StreamBinding {
        IDirect3DVertexBuffer9* vb = nullptr;
        UINT offset = 0;
        UINT stride = 0;
        bool valid = false;
    };
    StreamBinding m_streams[kMaxStreams]{};

    bool m_ibValid = false;
    IDirect3DIndexBuffer9* m_ibVal = nullptr;

    float    m_vsConstF[kMaxVsConstF * 4]{};
    uint64_t m_vsConstFValidMask[4]{};
    uint64_t m_vsConstFDirtyMask[4]{};

    float    m_psConstF[kMaxPsConstF * 4]{};
    uint64_t m_psConstFValidMask[4]{};
    uint64_t m_psConstFDirtyMask[4]{};
};

} // namespace modern_iv

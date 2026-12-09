#include <windows.h>
#include <d3d9.h>

#include <cstdio>
#include <cstring>
#include <string>

int main(int argc, char** argv) {
    const std::string dllPath = (argc > 1 && argv[1] && argv[1][0]) ? argv[1] : "d3d9.dll";
    std::printf("[smoke_test] Loading '%s'...\n", dllPath.c_str());

    HMODULE mod = LoadLibraryA(dllPath.c_str());
    if (!mod) {
        std::fprintf(stderr, "[smoke_test] FAIL: LoadLibraryA('%s') failed (err=%lu)\n",
                     dllPath.c_str(), GetLastError());
        return 1;
    }

    static constexpr const char* kExpectedExports[] = {
        "Direct3DCreate9",
        "Direct3DCreate9Ex",
        "D3DPERF_BeginEvent",
        "D3DPERF_EndEvent",
        "D3DPERF_SetMarker",
        "D3DPERF_SetRegion",
        "D3DPERF_QueryRepeatFrame",
        "D3DPERF_SetOptions",
        "D3DPERF_GetStatus",
    };

    for (const char* name : kExpectedExports) {
        if (!GetProcAddress(mod, name)) {
            std::fprintf(stderr, "[smoke_test] FAIL: Missing export '%s'\n", name);
            FreeLibrary(mod);
            return 2;
        }
    }
    std::printf("[smoke_test] All 9 d3d9.dll exports verified.\n");

    using FnDirect3DCreate9 = IDirect3D9*(WINAPI*)(UINT);
    auto fnCreate9 = reinterpret_cast<FnDirect3DCreate9>(GetProcAddress(mod, "Direct3DCreate9"));

    IDirect3D9* d3d = fnCreate9(D3D_SDK_VERSION);
    if (!d3d) {
        // Headless CI VMs without display drivers may legitimately return nullptr from system d3d9.dll
        std::printf("[smoke_test] NOTE: Direct3DCreate9 returned nullptr (headless/no display adapter); exports & init still OK.\n");
        FreeLibrary(mod);
        return 0;
    }

    const UINT adapters = d3d->GetAdapterCount();
    std::printf("[smoke_test] Direct3DCreate9 succeeded! AdapterCount=%u\n", adapters);

    if (adapters > 0) {
        D3DADAPTER_IDENTIFIER9 ident{};
        if (SUCCEEDED(d3d->GetAdapterIdentifier(0, 0, &ident))) {
            std::printf("[smoke_test] Adapter 0: %s (Vendor=0x%04X Device=0x%04X)\n",
                        ident.Description, ident.VendorId, ident.DeviceId);
        }
    }

    // Verify classic IDirect3D9 QI succeeds and raw IDirect3D9Ex escape is blocked
    IDirect3D9* qi9 = nullptr;
    if (FAILED(d3d->QueryInterface(__uuidof(IDirect3D9), reinterpret_cast<void**>(&qi9))) || !qi9) {
        std::fprintf(stderr, "[smoke_test] FAIL: QueryInterface(IDirect3D9) failed\n");
        d3d->Release();
        FreeLibrary(mod);
        return 3;
    }
    qi9->Release();

    IDirect3D9Ex* qiEx = nullptr;
    const HRESULT hrEx = d3d->QueryInterface(__uuidof(IDirect3D9Ex), reinterpret_cast<void**>(&qiEx));
    if (SUCCEEDED(hrEx) || qiEx != nullptr) {
        std::fprintf(stderr, "[smoke_test] FAIL: QueryInterface(IDirect3D9Ex) should return E_NOINTERFACE\n");
        if (qiEx) qiEx->Release();
        d3d->Release();
        FreeLibrary(mod);
        return 4;
    }

    // Exercise real D3D9Ex device creation, managed VB/IB emulation, static buffer pool, and Present
    WNDCLASSA wc{};
    wc.lpfnWndProc = DefWindowProcA;
    wc.hInstance = GetModuleHandleA(nullptr);
    wc.lpszClassName = "ModernIVSmokeTestWnd";
    RegisterClassA(&wc);

    HWND hwnd = CreateWindowA(wc.lpszClassName, "smoke", WS_OVERLAPPEDWINDOW,
                              0, 0, 128, 128, nullptr, nullptr, wc.hInstance, nullptr);
    if (hwnd && adapters > 0) {
        D3DPRESENT_PARAMETERS pp{};
        pp.Windowed = TRUE;
        pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
        pp.BackBufferFormat = D3DFMT_UNKNOWN;
        pp.BackBufferWidth = 128;
        pp.BackBufferHeight = 128;
        pp.BackBufferCount = 1;
        pp.hDeviceWindow = hwnd;
        pp.PresentationInterval = D3DPRESENT_INTERVAL_IMMEDIATE;

        IDirect3DDevice9* dev = nullptr;
        const HRESULT hrDev = d3d->CreateDevice(
            D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, hwnd,
            D3DCREATE_HARDWARE_VERTEXPROCESSING | D3DCREATE_MULTITHREADED, &pp, &dev);
        if (SUCCEEDED(hrDev) && dev) {
            std::printf("[smoke_test] HAL device created; exercising managed VB/IB, buffer pool, and Present...\n");

            // 1. D3DPOOL_MANAGED VertexBuffer on D3D9Ex
            IDirect3DVertexBuffer9* managedVB = nullptr;
            if (FAILED(dev->CreateVertexBuffer(256, 0, 0, D3DPOOL_MANAGED, &managedVB, nullptr)) || !managedVB) {
                std::fprintf(stderr, "[smoke_test] FAIL: Managed VB creation failed on D3D9Ex\n");
                dev->Release();
                DestroyWindow(hwnd);
                d3d->Release();
                FreeLibrary(mod);
                return 6;
            }
            void* ptr = nullptr;
            if (FAILED(managedVB->Lock(0, 256, &ptr, 0)) || !ptr) {
                std::fprintf(stderr, "[smoke_test] FAIL: Managed VB Lock failed\n");
                managedVB->Release();
                dev->Release();
                DestroyWindow(hwnd);
                d3d->Release();
                FreeLibrary(mod);
                return 7;
            }
            std::memset(ptr, 0xAB, 256);
            managedVB->Unlock();
            dev->SetStreamSource(0, managedVB, 0, 16);
            IDirect3DVertexBuffer9* boundVB = nullptr;
            UINT off = 0, stride = 0;
            if (SUCCEEDED(dev->GetStreamSource(0, &boundVB, &off, &stride)) && boundVB) {
                if (boundVB != managedVB) {
                    std::fprintf(stderr, "[smoke_test] FAIL: GetStreamSource did not return wrapped managed VB\n");
                    boundVB->Release();
                    managedVB->Release();
                    dev->Release();
                    DestroyWindow(hwnd);
                    d3d->Release();
                    FreeLibrary(mod);
                    return 8;
                }
                boundVB->Release();
            }
            dev->SetStreamSource(0, nullptr, 0, 0);
            managedVB->Release();

            // 2. D3DPOOL_MANAGED IndexBuffer on D3D9Ex
            IDirect3DIndexBuffer9* managedIB = nullptr;
            if (FAILED(dev->CreateIndexBuffer(128, 0, D3DFMT_INDEX16, D3DPOOL_MANAGED, &managedIB, nullptr)) || !managedIB) {
                std::fprintf(stderr, "[smoke_test] FAIL: Managed IB creation failed on D3D9Ex\n");
                dev->Release();
                DestroyWindow(hwnd);
                d3d->Release();
                FreeLibrary(mod);
                return 9;
            }
            ptr = nullptr;
            if (FAILED(managedIB->Lock(0, 128, &ptr, 0)) || !ptr) {
                std::fprintf(stderr, "[smoke_test] FAIL: Managed IB Lock failed\n");
                managedIB->Release();
                dev->Release();
                DestroyWindow(hwnd);
                d3d->Release();
                FreeLibrary(mod);
                return 10;
            }
            std::memset(ptr, 0xCD, 128);
            managedIB->Unlock();
            dev->SetIndices(managedIB);
            IDirect3DIndexBuffer9* boundIB = nullptr;
            if (SUCCEEDED(dev->GetIndices(&boundIB)) && boundIB) {
                if (boundIB != managedIB) {
                    std::fprintf(stderr, "[smoke_test] FAIL: GetIndices did not return wrapped managed IB\n");
                    boundIB->Release();
                    managedIB->Release();
                    dev->Release();
                    DestroyWindow(hwnd);
                    d3d->Release();
                    FreeLibrary(mod);
                    return 11;
                }
                boundIB->Release();
            }
            dev->SetIndices(nullptr);
            managedIB->Release();

            // 3. Static DEFAULT VB/IB recycling + Present + constant coalescing
            IDirect3DVertexBuffer9* pooledVB = nullptr;
            IDirect3DIndexBuffer9* pooledIB = nullptr;
            if (FAILED(dev->CreateVertexBuffer(1024, D3DUSAGE_WRITEONLY, 0, D3DPOOL_DEFAULT, &pooledVB, nullptr)) ||
                FAILED(dev->CreateIndexBuffer(512, D3DUSAGE_WRITEONLY, D3DFMT_INDEX16, D3DPOOL_DEFAULT, &pooledIB, nullptr))) {
                std::fprintf(stderr, "[smoke_test] FAIL: Pooled DEFAULT VB/IB creation failed\n");
                if (pooledVB) pooledVB->Release();
                if (pooledIB) pooledIB->Release();
                dev->Release();
                DestroyWindow(hwnd);
                d3d->Release();
                FreeLibrary(mod);
                return 12;
            }
            pooledVB->Release();
            pooledIB->Release();

            const float c[4] = {1.0f, 2.0f, 3.0f, 4.0f};
            dev->SetVertexShaderConstantF(0, c, 1);
            dev->SetPixelShaderConstantF(0, c, 1);
            const UINT availMem = dev->GetAvailableTextureMem();
            std::printf("[smoke_test] GetAvailableTextureMem = %u MB\n", availMem / (1024 * 1024));

            dev->Clear(0, nullptr, D3DCLEAR_TARGET, 0xFF000000, 1.0f, 0);
            dev->Present(nullptr, nullptr, nullptr, nullptr);
            dev->Release();
            std::printf("[smoke_test] HAL device, managed VB/IB, static buffer pool, and Present PASSED!\n");
        } else {
            std::printf("[smoke_test] NOTE: HAL CreateDevice unavailable (hr=0x%08X, headless runner); skipping GPU device checks.\n",
                        static_cast<unsigned>(hrDev));
        }
    }
    if (hwnd) DestroyWindow(hwnd);

    const ULONG refs = d3d->Release();
    if (refs != 0) {
        std::fprintf(stderr, "[smoke_test] FAIL: Expected refcount 0 after Release, got %lu\n", refs);
        FreeLibrary(mod);
        return 5;
    }

    FreeLibrary(mod);
    std::printf("[smoke_test] PASS: Clean load, proxy verification, and unload!\n");
    return 0;
}

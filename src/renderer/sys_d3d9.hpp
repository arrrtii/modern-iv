#pragma once

#include <windows.h>
#include <d3d9.h>

namespace modern_iv {

using FnDirect3DCreate9 = IDirect3D9* (WINAPI*)(UINT);
using FnDirect3DCreate9Ex = HRESULT (WINAPI*)(UINT, IDirect3D9Ex**);
using FnD3DPERF_BeginEvent = int (WINAPI*)(D3DCOLOR, LPCWSTR);
using FnD3DPERF_EndEvent = int (WINAPI*)();
using FnD3DPERF_SetMarker = void (WINAPI*)(D3DCOLOR, LPCWSTR);
using FnD3DPERF_SetRegion = void (WINAPI*)(D3DCOLOR, LPCWSTR);
using FnD3DPERF_QueryRepeatFrame = BOOL (WINAPI*)();
using FnD3DPERF_SetOptions = void (WINAPI*)(DWORD);
using FnD3DPERF_GetStatus = DWORD (WINAPI*)();

struct SystemD3D9 {
    HMODULE module = nullptr;
    FnDirect3DCreate9 Direct3DCreate9 = nullptr;
    FnDirect3DCreate9Ex Direct3DCreate9Ex = nullptr;
    FnD3DPERF_BeginEvent D3DPERF_BeginEvent = nullptr;
    FnD3DPERF_EndEvent D3DPERF_EndEvent = nullptr;
    FnD3DPERF_SetMarker D3DPERF_SetMarker = nullptr;
    FnD3DPERF_SetRegion D3DPERF_SetRegion = nullptr;
    FnD3DPERF_QueryRepeatFrame D3DPERF_QueryRepeatFrame = nullptr;
    FnD3DPERF_SetOptions D3DPERF_SetOptions = nullptr;
    FnD3DPERF_GetStatus D3DPERF_GetStatus = nullptr;

    static bool EnsureLoaded(HMODULE selfModule);
    static const SystemD3D9& Get();
};

} // namespace modern_iv

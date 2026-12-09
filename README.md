<img src="assets/icon.svg" width="64" height="64" alt="">

# modern-iv

Standalone, from-scratch C++20 `d3d9.dll` optimization and modernization mod for **Grand Theft Auto IV: The Complete Edition (Steam, v1.2.0.59)** — zero external mods, loaders, or runtime DLL dependencies.

## Philosophy
- **100% standalone:** Single drop-in 32-bit `d3d9.dll` (static CRT `/MT`). No ASI loader, FusionFix, DXVK, or ZolikaPatch required.
- **Zero visual compromises:** Every optimization preserves 100% pixel-identical visuals.
- **Dual-backend architecture:**
  - **D3D9Ex backend (`v0.1-d3d9ex`):** Validated zero-visual-change native D3D9Ex engine for maximum compatibility on older GPUs.
  - **Direct3D 12 backend (in progress):** Standalone from-scratch D3D9 → D3D12 renderer with SM2/3→SM5.0 shader translation, sub-allocated geometry/texture heaps, and PSO caching.

## Verified Maxed 1440p Benchmark Results (100% Pixel-Identical)

| System & Configuration | Avg FPS | CPU Usage | Notes |
|---|---:|---:|---|
| **RTX 5070 Ti + 7800X3D** — Vanilla Maxed | 65.39 | 30% | Stuck on hidden 15.0 ms (66.67 FPS) engine spin-wait loop |
| **RTX 5070 Ti + 7800X3D** — `modern-iv` D3D9Ex Production | **232.46** | **14%** | **3.55× vanilla FPS**, half the CPU usage |
| **2-CU AMD Radeon iGPU** — Vanilla Maxed | 35.41 | 30% | 100% GPU-bound |
| **2-CU AMD Radeon iGPU** — `modern-iv` D3D9Ex (`FLIPEX`) | **35.64** | 30% | Zero regression + DWM blit savings |

## Features (`v0.1-d3d9ex`)
- **Engine Frame-Pacer Unlock (`UnlockFramePacer=1`):** Unlocks GTA IV 1.2.0.59's hidden 15.0 ms (`(1.0 - 0.1)/60`) spin-wait pacing loop with zero code patches.
- **SSE2 + Bitmask Dirty-Range Shader Constant Coalescer (`CoalesceShaderConstants=1`):** Batches redundant/adjacent `SetVertexShaderConstantF` / `SetPixelShaderConstantF` calls (~25–37% call reduction).
- **Redundant Binding Filter (`FilterRedundantBindings=1`):** Filters redundant `SetStreamSource` / `SetIndices` calls.
- **Native D3D9Ex Upgrade (`UseD3D9Ex=1`):** Upgrades the main HAL device to `IDirect3DDevice9Ex` with automatic `D3DPOOL_MANAGED` emulation (`ProxyManagedVertexBuffer9`) and classic D3D9 fallback.
- **Static `D3DPOOL_DEFAULT` VB/IB Recycling Pool (`EnableBufferPool=1`):** Fence-quarantines GPU-idle static vertex/index buffers via `D3DQUERYTYPE_EVENT` and reuses exact-size buffers to cut streaming hitches (`392 ms → 260 ms` on worst burst).
- **High-FPS Cutscene Camera Fix (`FixCutsceneCamera=1`):** Standalone 1.2.0.59 fix for high-FPS cutscene camera zoom/flicker, plus focused `Ctrl+F8` 30 FPS QTE safety toggle (`QteSafetyHotkey=1`).
- **Non-Destructive Intro Skip (`SkipIntro=1`):** Skips legal/logo screens (~23s faster startup) without modifying game files on disk.

## Build Instructions (Win32 x86)
```powershell
cmake -B build -A Win32
cmake --build build --config Release
```
Copy `build\Release\d3d9.dll` next to `GTAIV.exe`.

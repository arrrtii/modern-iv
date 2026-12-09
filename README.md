<p align="center">
  <img src="assets/icon.svg" width="72" height="72" alt="modern-iv">
</p>

<h1 align="center">modern-iv</h1>

<p align="center">
  <strong>Standalone, zero-visual-compromise Direct3D 9 / D3D9Ex performance optimizer for Grand Theft Auto IV.</strong><br>
  Drop in a single <code>d3d9.dll</code> — no ASI loader, no VC++ Redistributable, no modified game files.
</p>

<p align="center">
  <a href="https://github.com/arrrtii/modern-iv/releases/latest"><img src="https://img.shields.io/github/v/release/arrrtii/modern-iv?label=Latest%20Release" alt="Latest Release"></a>
  <a href="https://github.com/arrrtii/modern-iv/actions/workflows/ci.yml"><img src="https://github.com/arrrtii/modern-iv/actions/workflows/ci.yml/badge.svg" alt="Build Status"></a>
  <a href="LICENSE"><img src="https://img.shields.io/badge/License-MIT-blue.svg" alt="MIT License"></a>
</p>

---

## Highlights

- **100% Standalone Drop-In:** Single 32-bit `d3d9.dll` compiled with static CRT (`/MT`) and baseline SSE2 — zero external mods, loaders, or runtime DLLs required.
- **100% Pixel-Identical Visuals:** Every optimization preserves the exact original rendering, shadows, reflections, and post-processing.
- **Runs on Virtually Any PC:** Works on Windows 7 / 8.1 / 10 / 11 (NVIDIA, AMD, Intel dGPUs & integrated GPUs), plus Linux / Steam Deck via Proton. Automatically falls back to classic Direct3D 9 if D3D9Ex is unavailable.
- **Non-Destructive:** Never alters game archives or executables on disk. Delete `d3d9.dll` and `modern-iv.ini` to uninstall completely.

## Verified Benchmarks (Maxed 1440p, 100% Pixel-Identical)

| Hardware | Configuration | Avg FPS | CPU Usage | Gain vs Vanilla |
| :--- | :--- | ---: | ---: | ---: |
| **RTX 5070 Ti + Ryzen 7 7800X3D** | Vanilla Steam `1.2.0.59` (Maxed 1440p) | 65.39 | 30% | 1.00× *(stuck on hidden 15 ms spin-wait)* |
| **RTX 5070 Ti + Ryzen 7 7800X3D** | **`modern-iv` D3D9Ex** | **232.46** | **14%** | **3.55× (+255.5%)** |
| **2-CU AMD Radeon iGPU** *(7800X3D integrated)* | Vanilla Steam `1.2.0.59` (Maxed 1440p) | 35.41 | 30% | 1.00× *(100% GPU-bound)* |
| **2-CU AMD Radeon iGPU** *(7800X3D integrated)* | **`modern-iv` D3D9Ex (`UseFlipEx=1`)** | **35.64** | **30%** | **Zero regression + DWM blit savings** |

## Installation

1. Download the latest `modern-iv-vX.Y.Z-dx9-win32.zip` from [**GitHub Releases**](https://github.com/arrrtii/modern-iv/releases/latest).
2. Extract **`d3d9.dll`** and **`modern-iv.ini`** into your GTA IV folder next to `GTAIV.exe` — for example:
   ```text
   C:\Program Files (x86)\Steam\steamapps\common\Grand Theft Auto IV\GTAIV\
   ```
3. Launch the game normally.

### Steam Deck / Linux (Proton)
Add the following to GTA IV's **Steam Launch Options** so Proton loads the drop-in `d3d9.dll`:
```bash
WINEDLLOVERRIDES="d3d9=n,b" %command%
```

### Uninstall
Delete `d3d9.dll`, `modern-iv.ini`, and (if created) `modern-iv.log` / `modern-iv-loadingscreens.dat` from your GTA IV folder. No game files are ever modified.

## What's Inside (`v0.1.0` — D3D9Ex Backend)

| Feature | Setting | Description |
| :--- | :--- | :--- |
| **Engine Frame-Pacer Unlock** | `UnlockFramePacer=1` | Unlocks GTA IV `1.2.0.59`'s hidden 15.0 ms (`(1.0 - 0.1) / 60` = 66.67 FPS) spin-wait pacing loop cleanly with zero code patches. |
| **SSE2 Shader Constant Coalescer** | `CoalesceShaderConstants=1` | Bitmask + SSE2 dirty-range batching for `SetVertexShaderConstantF` / `SetPixelShaderConstantF` (~25–37% fewer D3D9 constant uploads per frame). |
| **Redundant Binding Filter** | `FilterRedundantBindings=1` | Eliminates redundant `SetStreamSource` and `SetIndices` calls on the hot render path. |
| **Native D3D9Ex Upgrade** | `UseD3D9Ex=1` | Upgrades the main HAL device to `IDirect3DDevice9Ex` with transparent `D3DPOOL_MANAGED` VB/IB emulation (`ProxyManagedVertexBuffer9` / `ProxyManagedIndexBuffer9`) and automatic classic D3D9 fallback. |
| **Static Buffer Recycling Pool** | `EnableBufferPool=1` | Fence-quarantines GPU-idle static `D3DPOOL_DEFAULT` vertex & index buffers via `D3DQUERYTYPE_EVENT` and reuses exact-size allocations to reduce streaming hitches. |
| **High-FPS Cutscene Camera Fix** | `FixCutsceneCamera=1` | Standalone `1.2.0.59` fix for high-FPS cutscene camera zoom/flicker glitches. |
| **QTE 30 FPS Safety Hotkey** | `QteSafetyHotkey=1` | Press **`Ctrl+F8`** while GTA IV is focused to toggle a precision 30 FPS lock for frame-rate-sensitive QTEs (such as the finale helicopter climb). |
| **Precision FPS Limiter** | `CustomFpsLimit=0` | Optional hybrid `Sleep(1)` + spin-wait frame limiter (with 1 ms Windows timer resolution) for flat frame times. Set to `60`, `120`, `144`, etc., or `0` for uncapped. |
| **Non-Destructive Intro Skip** | `SkipIntro=1` | Skips legal/logo intro screens (~20s faster boot) via in-memory `CreateFileA` redirection without touching original game files. |
| **Optional VRAM Override** | `ReportedVramMB=0` | Optional `GetAvailableTextureMem()` override (`256..3584` MB) for older game patches or drivers affected by the >4 GB VRAM wraparound bug. |

## Game Version Compatibility

- **GTA IV: The Complete Edition (Steam `v1.2.0.59`):** Full support — all D3D9Ex optimizations plus Frame-Pacer Unlock and Cutscene Camera Fix.
- **Other GTA IV versions (`1.0.7.0`, `1.0.8.0`, other `1.2.0.x` builds):** Safe to use — version-specific patches verify exact signatures before touching memory and automatically skip on non-`1.2.0.59` binaries, while all universal D3D9Ex, shader constant coalescing, binding filter, static buffer pool, intro skip, FPS limiter, and `Ctrl+F8` QTE features remain active.

## Configuration (`modern-iv.ini`)

If `modern-iv.ini` is missing, `modern-iv` automatically creates one with recommended defaults (in the game folder, or `%LOCALAPPDATA%\modern-iv` if the game folder is read-only).

### Useful Tips & Troubleshooting
- **Windowed / Borderless performance (especially on iGPUs/laptops):** Try setting `UseFlipEx=1` to enable `D3DSWAPEFFECT_FLIPEX`, eliminating the extra DWM backbuffer copy.
- **Lower input latency:** Try `MaxFrameLatency=1` or `2` (or pair with `CustomFpsLimit` slightly below your monitor refresh rate).
- **Compatibility with older third-party mods / overlays:** If another mod fails when creating `D3DPOOL_MANAGED` textures, set `UseD3D9Ex=0` in `modern-iv.ini` — all other optimizations stay enabled.
- **Not compatible with another `d3d9.dll` wrapper (such as DXVK) in the same folder** since both occupy the `d3d9.dll` slot.
- **Logs:** Startup diagnostics are written to `modern-iv.log` (or `%LOCALAPPDATA%\modern-iv\modern-iv.log` if `Program Files` is read-only). Set `EnableLogging=0` to disable logging.

## Building from Source (Windows x86 / Win32)

Requires Visual Studio 2022 (Desktop development with C++) and CMake 3.20+.

```powershell
cmake -B build -A Win32 -DMODERN_IV_BUILD_TESTS=ON
cmake --build build --config Release
.\build\Release\modern_iv_smoke_test.exe .\build\Release\d3d9.dll
```

Output DLL: `build\Release\d3d9.dll` (32-bit x86, static CRT `/MT`).

## Roadmap

- **`v0.1.x` (Current):** Rock-solid, zero-visual-compromise standalone **D3D9Ex** optimizer for universal compatibility on all PCs (including older & integrated GPUs).
- **Next (in development):** Custom from-scratch **Direct3D 12** backend (`D3D9 → D3D12`) with SM2/3→SM5.0 shader translation, sub-allocated VRAM heaps, PSO caching, and automatic D3D9Ex fallback for older hardware.

## License

Licensed under the [MIT License](LICENSE).

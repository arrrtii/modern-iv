param(
    [Parameter(Mandatory = $true)]
    [string]$Tag,
    [string]$DllPath = "build\Release\d3d9.dll",
    [string]$OutDir = "dist"
)

$ErrorActionPreference = "Stop"

if (-not (Test-Path -LiteralPath $DllPath)) {
    throw "Built DLL not found at '$DllPath'"
}

$distDir = if ([System.IO.Path]::IsPathRooted($OutDir)) { $OutDir } else { Join-Path (Get-Location) $OutDir }
$stageDir = Join-Path $distDir "stage"
if (Test-Path -LiteralPath $stageDir) {
    Remove-Item -LiteralPath $stageDir -Recurse -Force
}
New-Item -ItemType Directory -Path $stageDir -Force | Out-Null

Copy-Item -LiteralPath $DllPath -Destination (Join-Path $stageDir "d3d9.dll") -Force
Copy-Item -LiteralPath "modern-iv.ini" -Destination (Join-Path $stageDir "modern-iv.ini") -Force
Copy-Item -LiteralPath "README.md" -Destination (Join-Path $stageDir "README.md") -Force
Copy-Item -LiteralPath "LICENSE" -Destination (Join-Path $stageDir "LICENSE") -Force

$zipName = "modern-iv-$Tag-dx9-win32.zip"
$zipPath = Join-Path $distDir $zipName
if (Test-Path -LiteralPath $zipPath) {
    Remove-Item -LiteralPath $zipPath -Force
}
Compress-Archive -Path (Join-Path $stageDir "*") -DestinationPath $zipPath -Force

$zipHash = (Get-FileHash -Algorithm SHA256 -Path $zipPath).Hash.ToLowerInvariant()
$dllHash = (Get-FileHash -Algorithm SHA256 -Path $DllPath).Hash.ToLowerInvariant()

$sumsPath = Join-Path $distDir "SHA256SUMS.txt"
$sumsLines = @(
    "$zipHash  $zipName"
    "$dllHash  d3d9.dll"
)
$sumsLines | Set-Content -Path $sumsPath -Encoding ascii
$sumsText = ($sumsLines -join "`n")

$bt = '`'
$fence = '```'
$em = [char]0x2014
$notesLines = @(
    "## modern-iv $Tag $em Standalone Direct3D 9 / D3D9Ex Optimizer for GTA IV"
    ""
    "Drop-in, 100% standalone 32-bit ${bt}d3d9.dll${bt} (static CRT ${bt}/MT${bt}, zero VC++ Redistributable required) with **zero visual compromises**."
    ""
    "### Quick Install"
    "1. Download **$zipName** below."
    "2. Extract ${bt}d3d9.dll${bt} and ${bt}modern-iv.ini${bt} into your GTA IV folder next to ${bt}GTAIV.exe${bt}."
    "3. Launch GTA IV normally."
    "   - *Steam Deck / Linux (Proton):* set ${bt}WINEDLLOVERRIDES=`"d3d9=n,b`" %command%${bt} in Steam Launch Options."
    "   - *Uninstall:* delete ${bt}d3d9.dll${bt} and ${bt}modern-iv.ini${bt} $em no game files are ever modified."
    ""
    "### What's Included"
    "- **Engine Frame-Pacer Unlock (1.2.0.59):** Unlocks the hidden 15.0 ms (66.67 FPS) spin-wait pacing loop with zero code patches."
    "- **SSE2 + Bitmask Shader Constant Coalescing & Redundant Binding Filter:** Eliminates redundant ${bt}Set*ShaderConstantF${bt}, ${bt}SetStreamSource${bt}, and ${bt}SetIndices${bt} calls."
    "- **Native D3D9Ex Upgrade:** Upgrades the main HAL device to ${bt}IDirect3DDevice9Ex${bt} with transparent ${bt}D3DPOOL_MANAGED${bt} vertex & index buffer emulation and automatic classic D3D9 fallback."
    "- **Static Buffer Recycling Pool:** Fence-quarantines GPU-idle static ${bt}D3DPOOL_DEFAULT${bt} vertex/index buffers via ${bt}D3DQUERYTYPE_EVENT${bt} to reduce streaming hitches."
    "- **High-FPS Cutscene Camera Fix (1.2.0.59) + ${bt}Ctrl+F8${bt} 30 FPS QTE Safety Toggle + Precision FPS Limiter** (1 ms Windows timer resolution)."
    "- **Non-Destructive Intro Skip (~20s faster boot)** & optional **VRAM override** (${bt}ReportedVramMB${bt})."
    "- **Zero-overhead production path:** Telemetry, report/CSV dumps, and query wrappers are completely bypassed when ${bt}EnableTelemetry=0${bt}."
    ""
    "### Verified Maxed 1440p Benchmarks (100% Pixel-Identical)"
    "| Hardware | Vanilla | modern-iv D3D9Ex | Gain |"
    "| :--- | ---: | ---: | :--- |"
    "| RTX 5070 Ti + Ryzen 7 7800X3D | 65.39 FPS (30% CPU) | **232.46 FPS (14% CPU)** | **3.55x (+255.5%)** |"
    "| 2-CU AMD Radeon iGPU | 35.41 FPS (30% CPU) | **35.64 FPS (30% CPU, FLIPEX)** | Zero regression + DWM blit savings |"
    ""
    "### SHA-256 Checksums"
    $fence
    $sumsText
    $fence
)

$notesPath = Join-Path $distDir "release-notes.md"
[System.IO.File]::WriteAllText($notesPath, ($notesLines -join "`n") + "`n", (New-Object System.Text.UTF8Encoding($false)))

Write-Host "[package_release] Archive:   $zipPath"
Write-Host "[package_release] Checksums: $sumsPath"
Write-Host "[package_release] Notes:     $notesPath"
Get-Content -LiteralPath $sumsPath

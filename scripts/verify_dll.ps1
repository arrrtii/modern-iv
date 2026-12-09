param(
    [Parameter(Mandatory = $true)]
    [string]$DllPath
)

$ErrorActionPreference = "Stop"

if (-not (Test-Path -LiteralPath $DllPath)) {
    throw "DLL not found: $DllPath"
}

$fullPath = (Resolve-Path -LiteralPath $DllPath).Path
Write-Host "[verify_dll] Inspecting: $fullPath"

# 1. Verify 32-bit x86 PE header (Machine == 0x014C)
$bytes = [System.IO.File]::ReadAllBytes($fullPath)
if ($bytes.Length -lt 0x100) {
    throw "File too small to be a valid PE: $($bytes.Length) bytes"
}
if ($bytes[0] -ne 0x4D -or $bytes[1] -ne 0x5A) {
    throw "Invalid DOS header (missing MZ signature)"
}
$peOffset = [BitConverter]::ToInt32($bytes, 0x3C)
if ($bytes[$peOffset] -ne 0x50 -or $bytes[$peOffset + 1] -ne 0x45 -or
    $bytes[$peOffset + 2] -ne 0x00 -or $bytes[$peOffset + 3] -ne 0x00) {
    throw "Invalid PE signature at offset $peOffset"
}
$machine = [BitConverter]::ToUInt16($bytes, $peOffset + 4)
if ($machine -ne 0x014C) {
    throw ("Expected x86 (0x014C) PE image, got 0x{0:X4}" -f $machine)
}
Write-Host "[verify_dll] Architecture OK: x86 (32-bit, 0x014C), Size: $($bytes.Length) bytes"

# 2. Verify Windows VERSIONINFO resource metadata
$verInfo = (Get-Item -LiteralPath $fullPath).VersionInfo
if ($verInfo.ProductName -ne "modern-iv") {
    throw "Expected ProductName 'modern-iv', got '$($verInfo.ProductName)'"
}
Write-Host "[verify_dll] VersionInfo OK: Product='$($verInfo.ProductName)' FileVersion='$($verInfo.FileVersion)' Desc='$($verInfo.FileDescription)'"

# 3. Locate dumpbin.exe via vswhere.exe
$dumpbin = $null
$vswhere = Join-Path ${env:ProgramFiles(x86)} "Microsoft Visual Studio\Installer\vswhere.exe"
if (Test-Path -LiteralPath $vswhere) {
    $vsInstall = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if ($vsInstall) {
        $candidate = Get-ChildItem -Path (Join-Path $vsInstall "VC\Tools\MSVC") -Recurse -Filter "dumpbin.exe" -ErrorAction SilentlyContinue |
            Where-Object { $_.FullName -match "Hostx64\\x64|Hostx86\\x86" } |
            Select-Object -First 1
        if ($candidate) {
            $dumpbin = $candidate.FullName
        }
    }
}

if (-not $dumpbin) {
    $cmd = Get-Command dumpbin.exe -ErrorAction SilentlyContinue
    if ($cmd) { $dumpbin = $cmd.Source }
}

if (-not $dumpbin) {
    throw "Could not locate dumpbin.exe to verify exports and static CRT imports!"
}
Write-Host "[verify_dll] Using dumpbin: $dumpbin"

# 4. Verify all 9 required d3d9.dll exports
$exportsOut = (& $dumpbin /NOLOGO /EXPORTS $fullPath | Out-String)
$expectedExports = @(
    "Direct3DCreate9",
    "Direct3DCreate9Ex",
    "D3DPERF_BeginEvent",
    "D3DPERF_EndEvent",
    "D3DPERF_SetMarker",
    "D3DPERF_SetRegion",
    "D3DPERF_QueryRepeatFrame",
    "D3DPERF_SetOptions",
    "D3DPERF_GetStatus"
)
foreach ($exp in $expectedExports) {
    if ($exportsOut -notmatch "\b$exp\b") {
        throw "Missing required export '$exp' in $fullPath"
    }
}
Write-Host "[verify_dll] Exports OK: all 9 d3d9.dll entry points present."

# 5. Verify zero dynamic VC++/UCRT runtime dependencies (static CRT /MT check)
$depsOut = (& $dumpbin /NOLOGO /DEPENDENTS $fullPath | Out-String)
$dllDeps = @()
foreach ($line in ($depsOut -split "`r?`n")) {
    if ($line -match "^\s+([A-Za-z0-9_\-\.]+\.dll)\s*$") {
        $dllDeps += $Matches[1]
    }
}
if ($dllDeps.Count -eq 0) {
    throw "Failed to parse DLL dependencies from dumpbin output"
}
Write-Host "[verify_dll] Imported DLLs: $($dllDeps -join ', ')"

$forbiddenPatterns = @(
    "^VCRUNTIME",
    "^MSVCP",
    "^MSVCR",
    "^UCRTBASE",
    "^api-ms-win-crt",
    "^d3d9\.dll$"
)
foreach ($dep in $dllDeps) {
    foreach ($pat in $forbiddenPatterns) {
        if ($dep -imatch $pat) {
            throw "Forbidden dynamic dependency detected: '$dep' (matched '$pat'). Static CRT /MT must be enforced and d3d9.dll must not import itself!"
        }
    }
}

Write-Host "[verify_dll] Static CRT & dependency check PASSED!"

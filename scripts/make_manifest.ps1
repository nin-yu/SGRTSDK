# ============================================================
# make_manifest.ps1 - build manifest.json for the SGRTSdk package
#
# Version policy:
#   - package version  : parsed from include/sgrt/sgrt_version.h (single source)
#   - component version: read from each DLL's own VERSIONINFO resource
#     (never from .pro files, so the manifest cannot drift from the binaries)
#
# Also produces out/releases/SGRTSdk-<version>.zip for keeping old builds.
# ============================================================
param(
    [Parameter(Mandatory = $true)][string]$Dest,
    [Parameter(Mandatory = $true)][string]$Root,
    [string]$ReleaseDir
)

$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'   # keeps Compress-Archive from flooding the batch log

# ---------- 1. package version ----------
$verHeader = Join-Path $Root 'include\sgrt\sgrt_version.h'
if (-not (Test-Path $verHeader)) { throw "version header not found: $verHeader" }
$verText = Get-Content $verHeader -Raw

function Get-VersionField([string]$name) {
    if ($verText -match "$name\s+(\d+)") { return [int]$Matches[1] }
    throw "cannot parse $name from $verHeader"
}

$major = Get-VersionField 'SGRTSDK_VERSION_MAJOR'
$minor = Get-VersionField 'SGRTSDK_VERSION_MINOR'
$patch = Get-VersionField 'SGRTSDK_VERSION_PATCH'
$abi = Get-VersionField 'SGRTSDK_ABI_VERSION'
$pkgVersion = "$major.$minor.$patch"

# ---------- 1b. 各模块 ABI 版本 ----------
# 与 sgrt_version.h 的公共 abiVersion 不同：BPS / Registration 的 layout 版本
# 分别由各自 C 头的 BPS_ABI_VERSION / REG_ABI_VERSION 单独维护。
function Get-AbiField([string]$header, [string]$name) {
    if (-not (Test-Path $header)) { throw "ABI header not found: $header" }
    $text = Get-Content $header -Raw
    if ($text -match "$name\s+(\d+)") { return [int]$Matches[1] }
    throw "cannot parse $name from $header"
}

$bpsAbiHeader = Join-Path $Root 'include\sgrt\bps\bps_c_api.h'
$bpsAbi = Get-AbiField $bpsAbiHeader 'BPS_ABI_VERSION'

# RegistrationDLL 的公共 C 头不在本仓库维护（由 package_sdk.bat 从 Mono-BPS 收集），
# 优先读仓库 include 树，缺失时回退到交付产物 out\SGRTSdk\include 树。
$regAbiHeader = Join-Path $Root 'include\sgrt\registration\registration_c_api.h'
if (-not (Test-Path $regAbiHeader)) {
    $regAbiHeader = Join-Path $Root 'out\SGRTSdk\include\sgrt\registration\registration_c_api.h'
}
$regAbi = Get-AbiField $regAbiHeader 'REG_ABI_VERSION'

# ---------- 2. component versions ----------
$components = New-Object System.Collections.Generic.List[object]
$layerCount = @{ core = 0; driver = 0 }
$unversioned = New-Object System.Collections.Generic.List[string]

foreach ($layer in @('core', 'driver')) {
    $dir = Join-Path $Dest "bin\$layer"
    if (-not (Test-Path $dir)) { continue }
    Get-ChildItem -Path $dir -Filter *.dll | Sort-Object Name | ForEach-Object {
        $vi = $_.VersionInfo
        $fileVer = if ($vi.FileVersion) { $vi.FileVersion } else { $null }
        if (-not $fileVer -and $_.Name -match '^(BPSSDK|ReconDLL|RegistrationDLL|CameraControlDLL|ProjectorControlDLL|PointCloudQualityDLL)') {
            $unversioned.Add("$layer/$($_.Name)")
        }
        $components.Add([pscustomobject]@{
            file       = $_.Name
            layer      = $layer
            version    = $fileVer
            product    = $vi.ProductName
            sizeBytes  = $_.Length
            sha256     = (Get-FileHash -Path $_.FullName -Algorithm SHA256).Hash
        })
        $layerCount[$layer] = $layerCount[$layer] + 1
    }
}

# ---------- 3. source commits ----------
function Get-Commit([string]$repo) {
    if ([string]::IsNullOrWhiteSpace($repo)) { return $null }
    if (-not (Test-Path (Join-Path $repo '.git'))) { return $null }
    try {
        $c = & git -C $repo rev-parse --short HEAD 2>$null
        if ($LASTEXITCODE -eq 0) { return $c.Trim() }
        return $null
    } catch { return $null }
}

# ---------- 4. write manifest ----------
$manifest = [ordered]@{
    package    = 'SGRTSdk'
    version    = $pkgVersion
    abiVersion = $abi
    bpsAbiVersion = $bpsAbi
    regAbiVersion = $regAbi
    builtAt    = (Get-Date).ToString('yyyy-MM-ddTHH:mm:ssK')
    layers     = [ordered]@{ core = $layerCount['core']; driver = $layerCount['driver'] }
    sources    = [ordered]@{
        sgrtsdk = Get-Commit $Root
        monobps = Get-Commit $env:SGRT_MONOBPS_ROOT
    }
    components = $components
}

$manifestPath = Join-Path $Dest 'manifest.json'
$json = $manifest | ConvertTo-Json -Depth 6
# UTF8 without BOM: keeps jq / node / dotnet System.Text.Json happy
[System.IO.File]::WriteAllText($manifestPath, $json, (New-Object System.Text.UTF8Encoding($false)))
Write-Host "  manifest : $manifestPath"

# keep the human-readable VERSION.txt in sync with the parsed package version
$verTxt = Join-Path $Dest 'VERSION.txt'
if (Test-Path $verTxt) {
    Add-Content -Path $verTxt -Value "package: SGRTSdk $pkgVersion (abi $abi)" -Encoding UTF8
    Add-Content -Path $verTxt -Value "bps abi: $bpsAbi" -Encoding UTF8
    Add-Content -Path $verTxt -Value "reg abi: $regAbi" -Encoding UTF8
}

# ---------- 5. release archive ----------
if ($ReleaseDir) {
    if (-not (Test-Path $ReleaseDir)) { New-Item -ItemType Directory -Path $ReleaseDir -Force | Out-Null }
    $zipPath = Join-Path $ReleaseDir "SGRTSdk-$pkgVersion.zip"
    if (Test-Path $zipPath) { Remove-Item $zipPath -Force }

    # Windows built-in bsdtar: works without Add-Type (blocked in hardened env)
    # and without Compress-Archive's progress spam.
    $tar = Join-Path $env:SystemRoot 'System32\tar.exe'
    if (-not (Test-Path $tar)) { throw "tar.exe not found: $tar" }

    Push-Location $Dest
    try {
        & $tar -a -c -f $zipPath *
        if ($LASTEXITCODE -ne 0) { throw "tar failed with exit code $LASTEXITCODE" }
    } finally {
        Pop-Location
    }

    $archiveHash = (Get-FileHash -Path $zipPath -Algorithm SHA256).Hash
    [System.IO.File]::WriteAllText("$zipPath.sha256", "$archiveHash  $([System.IO.Path]::GetFileName($zipPath))`r`n", (New-Object System.Text.UTF8Encoding($false)))
    $zipMb = [math]::Round((Get-Item $zipPath).Length / 1MB, 1)
    Write-Host "  archive  : $zipPath ($zipMb MB)"
    Write-Host "  sha256   : $archiveHash"
}

Write-Host "  version  : $pkgVersion (abi $abi), core $($layerCount['core']) / driver $($layerCount['driver'])"

if ($unversioned.Count -gt 0) {
    Write-Host ""
    Write-Host "  [ERROR] self-built DLLs without VERSIONINFO:" -ForegroundColor Red
    foreach ($name in $unversioned) { Write-Host "          $name" -ForegroundColor Red }
    Write-Host "          fix: add <TARGET>.rc next to the .pro and set RC_FILE (see docs\dependencies.md)"
    Write-Host ""
    exit 1
}

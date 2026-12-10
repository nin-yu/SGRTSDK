param(
    [Parameter(Mandatory = $true)][string]$Dest,
    [string]$Archive,
    [switch]$SelfTest
)
$ErrorActionPreference = 'Stop'
$manifestPath = Join-Path $Dest 'manifest.json'
if (-not (Test-Path $manifestPath)) { throw "manifest missing: $manifestPath" }
$manifest = Get-Content $manifestPath -Raw | ConvertFrom-Json
function Get-HeaderDefine([string]$Path, [string]$Name) {
    if (-not (Test-Path $Path)) { throw "header missing: $Path" }
    $text = Get-Content $Path -Raw
    $match = [regex]::Match($text, "#define\s+$Name\s+(\d+)")
    if (-not $match.Success) { throw "define missing: $Name in $Path" }
    return [int]$match.Groups[1].Value
}
$versionHeader = Join-Path $Dest 'include\sgrt\sgrt_version.h'
$expectedVersion = '{0}.{1}.{2}' -f (Get-HeaderDefine $versionHeader 'SGRTSDK_VERSION_MAJOR'),
    (Get-HeaderDefine $versionHeader 'SGRTSDK_VERSION_MINOR'),
    (Get-HeaderDefine $versionHeader 'SGRTSDK_VERSION_PATCH')
$expectedAbi = Get-HeaderDefine $versionHeader 'SGRTSDK_ABI_VERSION'
$expectedBpsAbi = Get-HeaderDefine (Join-Path $Dest 'include\sgrt\bps\bps_c_api.h') 'BPS_ABI_VERSION'
$expectedRegAbi = Get-HeaderDefine (Join-Path $Dest 'include\sgrt\registration\registration_c_api.h') 'REG_ABI_VERSION'
if ($manifest.version -ne $expectedVersion -or $manifest.abiVersion -ne $expectedAbi -or
    $manifest.bpsAbiVersion -ne $expectedBpsAbi -or $manifest.regAbiVersion -ne $expectedRegAbi) {
    throw "unexpected version/ABI: $($manifest.version)/$($manifest.abiVersion)/$($manifest.bpsAbiVersion)/$($manifest.regAbiVersion)"
}
function Assert-ComponentHash([string]$Path, [string]$Expected) {
    if (-not (Test-Path $Path)) { throw "component missing: $Path" }
    $actual = (Get-FileHash $Path -Algorithm SHA256).Hash
    if ($actual -ne $Expected) { throw "SHA256 mismatch: $Path" }
}
foreach ($component in $manifest.components) {
    Assert-ComponentHash (Join-Path $Dest "bin\$($component.layer)\$($component.file)") $component.sha256
}
if ($Archive) {
    if (-not (Test-Path $Archive)) { throw "archive missing: $Archive" }
    $sidecar = "$Archive.sha256"
    if (-not (Test-Path $sidecar)) { throw "archive hash sidecar missing: $sidecar" }
    $expected = (Get-Content $sidecar -Raw).Split(' ')[0].Trim()
    $actual = (Get-FileHash $Archive -Algorithm SHA256).Hash
    if ($expected -ne $actual) { throw "archive SHA256 mismatch: $Archive" }
}
if ($SelfTest) {
    $component = $manifest.components | Where-Object { $_.layer -eq 'core' } | Select-Object -First 1
    if (-not $component) { throw 'no core component available for negative test' }
    $temp = Join-Path ([System.IO.Path]::GetTempPath()) ("sgrt-hash-negative-" + [guid]::NewGuid().ToString('N'))
    New-Item -ItemType Directory -Path $temp | Out-Null
    try {
        $copy = Join-Path $temp $component.file
        Copy-Item (Join-Path $Dest "bin\core\$($component.file)") $copy
        $bytes = [System.IO.File]::ReadAllBytes($copy)
        $bytes[0] = $bytes[0] -bxor 0xFF
        [System.IO.File]::WriteAllBytes($copy, $bytes)
        $rejected = $false
        try { Assert-ComponentHash $copy $component.sha256 } catch { $rejected = $true }
        if (-not $rejected) { throw 'negative hash test was not rejected' }
        Write-Host "HASH NEGATIVE TEST PASS: verifier rejected tampered component"
    } finally {
        Remove-Item $temp -Recurse -Force
    }
}
Write-Host "PACKAGE VERIFY OK: $Dest"

param(
    [switch]$Run,
    [switch]$SmokeTest,
    [switch]$Shipping,
    [string]$Config = "Release",
    [string]$ClientVersion = "0.1.0",
    [int]$DataSchemaVersion = 1,
    [string]$ManifestUrl = ""
)

$ErrorActionPreference = "Stop"

# Locate CMake (PATH or Visual Studio 2022 bundled CMake)
$cmake = (Get-Command cmake -ErrorAction SilentlyContinue | Select-Object -ExpandProperty Source)
if (-not $cmake) {
    $vsCmake = "C:\Program Files\Microsoft Visual Studio\2022\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"
    if (Test-Path $vsCmake) {
        $cmake = $vsCmake
    } else {
        throw "CMake not found. Please install CMake or Visual Studio 2022 C++ CMake tools."
    }
}

Write-Host "[Build] Using CMake: $cmake" -ForegroundColor Cyan

$wantDevFlag = if ($Shipping) { "OFF" } else { "ON" }
$wantShipFlag = if ($Shipping) { "ON" } else { "OFF" }
$needConfigure = -not (Test-Path "build\CMakeCache.txt")
if (-not $needConfigure) {
    $cacheText = Get-Content "build\CMakeCache.txt" -Raw
    $escVer = [regex]::Escape($ClientVersion)
    $escUrl = [regex]::Escape($ManifestUrl)
    if ($cacheText -notmatch "JANGBAEK_ENABLE_SMOKE_TEST:BOOL=$wantDevFlag" -or
        $cacheText -notmatch "JANGBAEK_ENABLE_RL_ENV:BOOL=$wantDevFlag" -or
        $cacheText -notmatch "JANGBAEK_SHIPPING_BUILD:BOOL=$wantShipFlag" -or
        $cacheText -notmatch "JANGBAEK_CLIENT_VERSION:STRING=$escVer(\r?\n|$)" -or
        $cacheText -notmatch "JANGBAEK_DATA_SCHEMA_VERSION:STRING=$DataSchemaVersion(\r?\n|$)" -or
        $cacheText -notmatch "JANGBAEK_PATCH_MANIFEST_URL:STRING=$escUrl(\r?\n|$)") {
        $needConfigure = $true
    }
}

if ($needConfigure) {
    $modeLabel = if ($Shipping) { "SHIPPING v$ClientVersion (SmokeTest=OFF, RLEnv=OFF, EncryptedPacks=ON, EncryptedSaves=ON)" } else { "DEV/QA v$ClientVersion (SmokeTest=ON, RLEnv=ON, LooseFiles=ON)" }
    Write-Host "[Build] Configuring CMake profile: $modeLabel" -ForegroundColor Yellow
    & $cmake -S . -B build -G "Visual Studio 17 2022" -A x64 `
        "-DJANGBAEK_ENABLE_SMOKE_TEST=$wantDevFlag" `
        "-DJANGBAEK_ENABLE_RL_ENV=$wantDevFlag" `
        "-DJANGBAEK_SHIPPING_BUILD=$wantShipFlag" `
        "-DJANGBAEK_CLIENT_VERSION=$ClientVersion" `
        "-DJANGBAEK_DATA_SCHEMA_VERSION=$DataSchemaVersion" `
        "-DJANGBAEK_PATCH_MANIFEST_URL=$ManifestUrl"
    if ($LASTEXITCODE -ne 0) {
        throw "CMake configure failed with exit code $LASTEXITCODE"
    }
}

& $cmake --build build --config $Config --parallel
if ($LASTEXITCODE -ne 0) {
    throw "CMake build failed with exit code $LASTEXITCODE"
}

$exe = Join-Path (Get-Location) "build\$Config\JangbaekRPG.exe"
Write-Host "[Build] Executable ready: $exe" -ForegroundColor Green

if ($Shipping) {
    Write-Host "[Build] Packing shipping release bundle (dist\JangbaekRPG: JangbaekRPG.exe + data.pak + assets.pak + base_snapshot.json)..." -ForegroundColor Cyan
    python tools\pack_release.py --out-dir dist\JangbaekRPG --exe $exe --client-version $ClientVersion --data-schema-version $DataSchemaVersion
    if ($LASTEXITCODE -ne 0) {
        throw "Shipping asset/data packing failed with exit code $LASTEXITCODE"
    }
    $shipExe = Join-Path (Get-Location) "dist\JangbaekRPG\JangbaekRPG.exe"
    Write-Host "[Build] Shipping bundle ready: $shipExe" -ForegroundColor Green
    if ($Run) {
        & $shipExe
    }
    exit 0
}

if ($SmokeTest) {
    & $exe --smoke-test
} elseif ($Run) {
    & $exe
}

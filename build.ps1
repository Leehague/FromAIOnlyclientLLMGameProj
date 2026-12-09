param(
    [switch]$Run,
    [switch]$SmokeTest,
    [switch]$Shipping,
    [string]$Config = "Release"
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
$needConfigure = -not (Test-Path "build\CMakeCache.txt")
if (-not $needConfigure) {
    $cacheText = Get-Content "build\CMakeCache.txt" -Raw
    if ($cacheText -notmatch "JANGBAEK_ENABLE_SMOKE_TEST:BOOL=$wantDevFlag" -or
        $cacheText -notmatch "JANGBAEK_ENABLE_RL_ENV:BOOL=$wantDevFlag") {
        $needConfigure = $true
    }
}

if ($needConfigure) {
    $modeLabel = if ($Shipping) { "SHIPPING (SmokeTest=OFF, RLEnv=OFF)" } else { "DEV/QA (SmokeTest=ON, RLEnv=ON)" }
    Write-Host "[Build] Configuring CMake profile: $modeLabel" -ForegroundColor Yellow
    & $cmake -S . -B build -G "Visual Studio 17 2022" -A x64 `
        "-DJANGBAEK_ENABLE_SMOKE_TEST=$wantDevFlag" `
        "-DJANGBAEK_ENABLE_RL_ENV=$wantDevFlag"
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

if ($SmokeTest) {
    if ($Shipping) {
        Write-Warning "[Build] Skipping --smoke-test because -Shipping strips SmokeTestRunner."
    } else {
        & $exe --smoke-test
    }
} elseif ($Run) {
    & $exe
}

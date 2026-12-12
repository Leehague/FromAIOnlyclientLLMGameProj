param(
    [ValidateSet("Admin", "Demo", "Release", "All")]
    [string]$Edition = "Admin",
    [switch]$Run,
    [switch]$SmokeTest,
    [switch]$Shipping,
    [string]$Config = "Release",
    [string]$ClientVersion = "0.1.0",
    [int]$DataSchemaVersion = 1,
    [string]$ManifestUrl = ""
)

$ErrorActionPreference = "Stop"

# Backward compatibility: -Shipping maps to -Edition Release unless Demo/All was explicitly requested
if ($Shipping -and $Edition -eq "Admin") {
    $Edition = "Release"
}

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

function Invoke-BuildEdition {
    param([string]$TargetEdition)

    $upper = $TargetEdition.ToUpper()
    $isAdmin   = ($TargetEdition -eq "Admin")
    $isDemo    = ($TargetEdition -eq "Demo")
    $isRelease = ($TargetEdition -eq "Release")
    $isShip    = ($isDemo -or $isRelease)

    # Dedicated build directory per edition so Admin / Demo / Release never overwrite each other's cache or binaries
    $buildDir = if ($isAdmin) { "build" } elseif ($isDemo) { "build_demo" } else { "build_release" }

    $wantAdminFlag = if ($isAdmin) { "ON" } else { "OFF" }
    $wantDevFlag   = if ($isAdmin) { "ON" } else { "OFF" }
    $wantDemoFlag  = if ($isDemo)  { "ON" } else { "OFF" }
    $wantShipFlag  = if ($isShip)  { "ON" } else { "OFF" }

    $cacheFile = Join-Path $buildDir "CMakeCache.txt"
    $needConfigure = -not (Test-Path $cacheFile)
    if (-not $needConfigure) {
        $cacheText = Get-Content $cacheFile -Raw
        $escVer = [regex]::Escape($ClientVersion)
        $escUrl = [regex]::Escape($ManifestUrl)
        if ($cacheText -notmatch "JANGBAEK_BUILD_EDITION:STRING=$upper(\r?\n|$)" -or
            $cacheText -notmatch "JANGBAEK_ENABLE_ADMIN_MODE:BOOL=$wantAdminFlag" -or
            $cacheText -notmatch "JANGBAEK_ENABLE_SMOKE_TEST:BOOL=$wantDevFlag" -or
            $cacheText -notmatch "JANGBAEK_ENABLE_RL_ENV:BOOL=$wantDevFlag" -or
            $cacheText -notmatch "JANGBAEK_DEMO_BUILD:BOOL=$wantDemoFlag" -or
            $cacheText -notmatch "JANGBAEK_SHIPPING_BUILD:BOOL=$wantShipFlag" -or
            $cacheText -notmatch "JANGBAEK_CLIENT_VERSION:STRING=$escVer(\r?\n|$)" -or
            $cacheText -notmatch "JANGBAEK_DATA_SCHEMA_VERSION:STRING=$DataSchemaVersion(\r?\n|$)" -or
            $cacheText -notmatch "JANGBAEK_PATCH_MANIFEST_URL:STRING=$escUrl(\r?\n|$)") {
            $needConfigure = $true
        }
    }

    if ($needConfigure) {
        $modeLabel = if ($isAdmin) {
            "ADMIN v$ClientVersion ($buildDir | AdminMode=ON, SmokeTest=ON, RLEnv=ON, Demo=OFF, LooseFiles=ON)"
        } elseif ($isDemo) {
            "DEMO v$ClientVersion ($buildDir | AdminMode=OFF, SmokeTest=OFF, RLEnv=OFF, Demo=ON, EncryptedPacks=ON, EncryptedSaves=ON)"
        } else {
            "RELEASE v$ClientVersion ($buildDir | AdminMode=OFF, SmokeTest=OFF, RLEnv=OFF, Demo=OFF, EncryptedPacks=ON, EncryptedSaves=ON)"
        }
        Write-Host "[Build] Configuring CMake profile: $modeLabel" -ForegroundColor Yellow

        $cmakeArgs = @(
            "-S", ".", "-B", $buildDir,
            "-G", "Visual Studio 17 2022", "-A", "x64",
            "-DJANGBAEK_BUILD_EDITION=$upper",
            "-DJANGBAEK_ENABLE_ADMIN_MODE=$wantAdminFlag",
            "-DJANGBAEK_ENABLE_SMOKE_TEST=$wantDevFlag",
            "-DJANGBAEK_ENABLE_RL_ENV=$wantDevFlag",
            "-DJANGBAEK_DEMO_BUILD=$wantDemoFlag",
            "-DJANGBAEK_SHIPPING_BUILD=$wantShipFlag",
            "-DJANGBAEK_CLIENT_VERSION=$ClientVersion",
            "-DJANGBAEK_DATA_SCHEMA_VERSION=$DataSchemaVersion",
            "-DJANGBAEK_PATCH_MANIFEST_URL=$ManifestUrl"
        )

        # Reuse cached FetchContent source trees from build/_deps when configuring build_demo / build_release (offline & fast)
        $raylibSrc = Join-Path (Get-Location) "build\_deps\raylib-src"
        $jsonSrc   = Join-Path (Get-Location) "build\_deps\nlohmann_json-src"
        if (-not $isAdmin -and (Test-Path $raylibSrc)) {
            $cmakeArgs += "-DFETCHCONTENT_SOURCE_DIR_RAYLIB=$($raylibSrc -replace '\\','/')"
        }
        if (-not $isAdmin -and (Test-Path $jsonSrc)) {
            $cmakeArgs += "-DFETCHCONTENT_SOURCE_DIR_NLOHMANN_JSON=$($jsonSrc -replace '\\','/')"
        }

        & $cmake @cmakeArgs | Out-Host
        if ($LASTEXITCODE -ne 0) {
            throw "CMake configure failed for $TargetEdition with exit code $LASTEXITCODE"
        }
    }

    & $cmake --build $buildDir --config $Config --parallel | Out-Host
    if ($LASTEXITCODE -ne 0) {
        throw "CMake build failed for $TargetEdition with exit code $LASTEXITCODE"
    }

    $exe = Join-Path (Get-Location) "$buildDir\$Config\JangbaekRPG.exe"
    Write-Host "[Build][$upper] Executable ready: $exe" -ForegroundColor Green

    if ($isShip) {
        $packEdition = if ($isDemo) { "demo" } else { "release" }
        $distDir     = if ($isDemo) { "dist\JangbaekRPG_Demo" } else { "dist\JangbaekRPG_Release" }
        $snapFile    = if ($isDemo) { "dist\base_snapshot_demo.json" } else { "dist\base_snapshot_release.json" }
        Write-Host "[Build][$upper] Packing $packEdition bundle (${distDir}: JangbaekRPG.exe + data.pak + assets.pak + $snapFile)..." -ForegroundColor Cyan
        python tools\pack_release.py --edition $packEdition --out-dir $distDir --write-snapshot $snapFile --exe $exe --client-version $ClientVersion --data-schema-version $DataSchemaVersion | Out-Host
        if ($LASTEXITCODE -ne 0) {
            throw "$TargetEdition asset/data packing failed with exit code $LASTEXITCODE"
        }
        $shipExe = Join-Path (Get-Location) "$distDir\JangbaekRPG.exe"
        Write-Host "[Build][$upper] Packaged bundle ready: $shipExe" -ForegroundColor Green
        return $shipExe
    }

    return $exe
}

if ($Edition -eq "All") {
    $adminExe = Invoke-BuildEdition -TargetEdition "Admin"
    $demoExe  = Invoke-BuildEdition -TargetEdition "Demo"
    $relExe   = Invoke-BuildEdition -TargetEdition "Release"
    if ($SmokeTest) {
        & $adminExe --smoke-test
    }
    exit 0
}

$finalExe = Invoke-BuildEdition -TargetEdition $Edition

if ($SmokeTest) {
    if ($Edition -ne "Admin") {
        Write-Host "[Build] Note: --smoke-test is stripped from $Edition builds; skipping runtime smoke test." -ForegroundColor Yellow
    } else {
        & $finalExe --smoke-test
    }
} elseif ($Run) {
    & $finalExe
}

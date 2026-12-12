#pragma once

// Compile-time client version, build edition (ADMIN / DEMO / RELEASE),
// data schema compatibility version, and default patch manifest URL.
// Override any of these at CMake configure time or via build.ps1 -Edition Admin|Demo|Release:
//   -DJANGBAEK_BUILD_EDITION="ADMIN|DEMO|RELEASE"
//   -DJANGBAEK_CLIENT_VERSION="0.1.0"
//   -DJANGBAEK_DATA_SCHEMA_VERSION=1
//   -DJANGBAEK_PATCH_MANIFEST_URL="https://..."
namespace JangbaekVersion {

#ifdef JANGBAEK_BUILD_EDITION
inline constexpr const char* kBuildEdition = JANGBAEK_BUILD_EDITION;
#else
inline constexpr const char* kBuildEdition = "ADMIN";
#endif

constexpr bool IsAdminBuild() {
#ifdef JANGBAEK_ENABLE_ADMIN_MODE
    return true;
#else
    return false;
#endif
}

constexpr bool IsDemoBuild() {
#ifdef JANGBAEK_DEMO_BUILD
    return true;
#else
    return false;
#endif
}

constexpr bool IsReleaseBuild() {
#if defined(JANGBAEK_SHIPPING_BUILD) && !defined(JANGBAEK_DEMO_BUILD)
    return true;
#else
    return false;
#endif
}

#ifdef JANGBAEK_CLIENT_VERSION
inline constexpr const char* kClientVersion = JANGBAEK_CLIENT_VERSION;
#else
inline constexpr const char* kClientVersion = "0.1.0";
#endif

#ifdef JANGBAEK_DATA_SCHEMA_VERSION
inline constexpr int kDataSchemaVersion = JANGBAEK_DATA_SCHEMA_VERSION;
#else
inline constexpr int kDataSchemaVersion = 1;
#endif

#ifdef JANGBAEK_PATCH_MANIFEST_URL
inline constexpr const char* kPatchManifestUrl = JANGBAEK_PATCH_MANIFEST_URL;
#else
inline constexpr const char* kPatchManifestUrl = "";
#endif

} // namespace JangbaekVersion

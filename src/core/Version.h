#pragma once

// Compile-time client version, data schema compatibility version, and default patch manifest URL.
// Override any of these at CMake configure time (or via build.ps1 -Shipping -ClientVersion ... -ManifestUrl ...):
//   -DJANGBAEK_CLIENT_VERSION="0.1.0"
//   -DJANGBAEK_DATA_SCHEMA_VERSION=1
//   -DJANGBAEK_PATCH_MANIFEST_URL="https://..."
namespace JangbaekVersion {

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

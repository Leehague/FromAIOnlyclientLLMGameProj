#pragma once

#include <cstdint>
#include <string>
#include <vector>

struct PatchCheckResult {
    bool attempted             = false;
    bool checkedOnline         = false;
    bool offlineFallback       = false;
    bool dataPatchDownloaded   = false;
    bool assetsPatchDownloaded = false;
    bool dataPatchMounted      = false;
    bool assetsPatchMounted    = false;

    // Client binary reinstall/download notification state
    bool clientUpdateAvailable = false; // latest_client_version > kClientVersion
    bool clientUpdateRequired  = false; // kClientVersion < min_client_version OR force_client_update
    bool patchSkippedBySchema  = false; // manifest data_schema_version != kDataSchemaVersion

    std::string clientVersion;
    std::string latestClientVersion;
    std::string minClientVersion;
    std::string activeDataPatchVersion;
    std::string activeAssetsPatchVersion;
    std::string dataPatchNotes;
    std::string assetsPatchNotes;

    std::string updateNoticeTitle;
    std::string updateNoticeMessage;
    std::string downloadUrl;
    std::string statusSummary;

    // Returns combined remote UTF-8 strings so ResourceManager::LoadUIFont() pre-bakes all needed Korean glyphs.
    std::string GetDisplayGlyphText() const {
        return updateNoticeTitle + "\n" + updateNoticeMessage + "\n" +
               dataPatchNotes + "\n" + assetsPatchNotes + "\n" +
               latestClientVersion + "\n" + activeDataPatchVersion + "\n" + activeAssetsPatchVersion;
    }
};

// Read-Only Static-Hosting Hot-Patch Client & Update Notice Checker.
// - Zero external dependencies (WinHTTP HTTPS/HTTP + BCrypt SHA-256 + ShellExecuteA on Windows).
// - Never mutates installed base data.pak/assets.pak; writes verified patches atomically under <baseDir>/patches/.
// - Offline-first: tight timeouts (1.5s connect / 2.0s manifest receive) so offline/slow boot never stalls.
class PatchClient {
public:
    // Resolves effective manifest URL in priority order:
    //   1. cliOverrideUrl (--manifest-url)
    //   2. JANGBAEK_PATCH_MANIFEST_URL env var
    //   3. <baseDir>/patch_config.json {"manifest_url": "..."}
    //   4. Compile-time JangbaekVersion::kPatchManifestUrl
    static std::string ResolveManifestUrl(const std::string& baseDir, const std::string& cliOverrideUrl = "");

    // Synchronizes local <baseDir>/patches/ against remote manifest.json.
    // Also invalidates stale patches if client_version or data_schema_version changed after a client upgrade.
    static PatchCheckResult CheckAndDownloadPatches(const std::string& baseDir,
                                                    const std::string& cliManifestUrlOverride = "");

    // SemVer comparison ("major.minor.patch"): returns -1 if a < b, 0 if equal, +1 if a > b.
    static int CompareSemVer(const std::string& a, const std::string& b);

    // SHA-256 lowercase 64-hex digest using Windows BCrypt (no external OpenSSL dependency).
    static std::string ComputeSha256Hex(const uint8_t* data, size_t len);
    static std::string ComputeFileSha256Hex(const std::string& filePath);

    // Validates URL scheme (https:// or http://) and opens in the user's default browser.
    static bool OpenDownloadUrlInBrowser(const std::string& url);

    // HTTP/HTTPS GET helper (exposed for automated self-testing).
    static bool HttpGetBytes(const std::string& url,
                             std::vector<uint8_t>& outBytes,
                             size_t maxBytes,
                             int connectTimeoutMs,
                             int receiveTimeoutMs,
                             bool noCache,
                             std::string* outError = nullptr);
};

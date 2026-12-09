#include "core/PatchClient.h"
#include "core/AssetPack.h"
#include "core/CryptoAEAD.h"
#include "core/Version.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <winhttp.h>
#include <bcrypt.h>
#include <shellapi.h>
#endif

namespace fs = std::filesystem;

namespace {

constexpr size_t kMaxManifestBytes    = 256 * 1024;        // 256 KB
constexpr size_t kMaxDataPatchBytes   = 32 * 1024 * 1024;  // 32 MB
constexpr size_t kMaxAssetsPatchBytes = 128 * 1024 * 1024; // 128 MB

constexpr int kManifestConnectTimeoutMs = 1500;
constexpr int kManifestReceiveTimeoutMs = 2000;
constexpr int kPakConnectTimeoutMs      = 3000;
constexpr int kPakReceiveTimeoutMs      = 20000;

std::string ToLowerAscii(std::string s) {
    for (char& c : s) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return s;
}

std::string TrimAscii(const std::string& s) {
    size_t b = 0;
    while (b < s.size() && std::isspace(static_cast<unsigned char>(s[b]))) ++b;
    size_t e = s.size();
    while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) --e;
    return s.substr(b, e - b);
}

bool IsAllowedHttpUrl(const std::string& url) {
    std::string low = ToLowerAscii(TrimAscii(url));
    return low.rfind("https://", 0) == 0 || low.rfind("http://", 0) == 0;
}

std::array<int, 3> ParseSemVer(const std::string& v) {
    std::array<int, 3> out{0, 0, 0};
    std::string clean = TrimAscii(v);
    if (!clean.empty() && (clean[0] == 'v' || clean[0] == 'V')) {
        clean.erase(clean.begin());
    }
    // Strip prerelease/build suffix (e.g. "0.1.0-d2")
    size_t dash = clean.find_first_of("-+");
    if (dash != std::string::npos) {
        clean = clean.substr(0, dash);
    }
    size_t start = 0;
    for (int part = 0; part < 3 && start <= clean.size(); ++part) {
        size_t dot = clean.find('.', start);
        std::string token = (dot == std::string::npos) ? clean.substr(start) : clean.substr(start, dot - start);
        if (!token.empty()) {
            try {
                out[part] = std::stoi(token);
            } catch (...) {
                out[part] = 0;
            }
        }
        if (dot == std::string::npos) break;
        start = dot + 1;
    }
    return out;
}

#ifdef _WIN32
std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (n <= 0) return L"";
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}
#endif

bool AtomicReplaceFile(const fs::path& tmpPath, const fs::path& dstPath) {
#ifdef _WIN32
    std::wstring wTmp = tmpPath.wstring();
    std::wstring wDst = dstPath.wstring();
    if (MoveFileExW(wTmp.c_str(), wDst.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        return true;
    }
    return false;
#else
    std::error_code ec;
    fs::rename(tmpPath, dstPath, ec);
    return !ec;
#endif
}

struct InstalledPatchState {
    std::string clientVersion;
    int dataSchemaVersion = 0;
    std::string dataPatchVersion;
    std::string assetsPatchVersion;
};

InstalledPatchState LoadInstalledState(const fs::path& statePath) {
    InstalledPatchState st;
    std::ifstream in(statePath, std::ios::binary);
    if (!in.is_open()) return st;
    try {
        nlohmann::json j = nlohmann::json::parse(in);
        st.clientVersion      = j.value("client_version", "");
        st.dataSchemaVersion  = j.value("data_schema_version", 0);
        st.dataPatchVersion   = j.value("data_patch_version", "");
        st.assetsPatchVersion = j.value("assets_patch_version", "");
    } catch (...) {
    }
    return st;
}

void SaveInstalledState(const fs::path& statePath, const InstalledPatchState& st) {
    std::error_code ec;
    fs::create_directories(statePath.parent_path(), ec);
    nlohmann::json j;
    j["client_version"]       = st.clientVersion;
    j["data_schema_version"]  = st.dataSchemaVersion;
    j["data_patch_version"]   = st.dataPatchVersion;
    j["assets_patch_version"] = st.assetsPatchVersion;

    fs::path tmp = statePath;
    tmp += ".tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out.is_open()) return;
        std::string dump = j.dump(2);
        out.write(dump.data(), static_cast<std::streamsize>(dump.size()));
        out.flush();
    }
    AtomicReplaceFile(tmp, statePath);
}

bool ValidateDownloadedPackFile(const fs::path& pakPath, bool isEncryptedDataPack) {
    AssetPackVfs probe;
    uint8_t key[CryptoAEAD::kKeySize]{};
    const uint8_t* keyPtr = nullptr;
    if (isEncryptedDataPack) {
        CryptoAEAD::DeriveDataPackKey(key);
        keyPtr = key;
    }
    bool mounted = probe.MountPack(pakPath.string(), keyPtr);
    if (isEncryptedDataPack) {
        std::memset(key, 0, sizeof(key));
    }
    if (!mounted || probe.GetMountedEntryCount() == 0) {
        return false;
    }
    // For encrypted data packs, verify real AEAD decryption on at least one well-known entry if present
    if (isEncryptedDataPack) {
        const char* probePaths[] = {"data/strings.json", "data/player.json", "data/art_mapping.txt"};
        for (const char* pp : probePaths) {
            if (probe.Exists(pp)) {
                std::vector<uint8_t> bytes;
                if (!probe.ReadBytes(pp, bytes)) {
                    return false;
                }
                break;
            }
        }
    }
    return true;
}

bool DownloadAndInstallPatchPack(const nlohmann::json& patchObj,
                                 const fs::path& patchesDir,
                                 const std::string& pakFilename,
                                 const std::string& installedVersion,
                                 bool isEncryptedDataPack,
                                 size_t maxBytes,
                                 std::string& outActiveVersion,
                                 std::string& outNotes,
                                 bool& outDownloaded) {
    outDownloaded = false;
    outNotes = patchObj.value("notes", "");
    const std::string remoteVersion = TrimAscii(patchObj.value("version", ""));
    const std::string url           = TrimAscii(patchObj.value("url", ""));
    const std::string expectedSha   = ToLowerAscii(TrimAscii(patchObj.value("sha256", "")));
    const uint64_t expectedSize     = patchObj.value("size", static_cast<uint64_t>(0));

    const fs::path dstPath = patchesDir / pakFilename;

    // If manifest clears this patch (empty version), remove obsolete local patch so base pack takes over
    if (remoteVersion.empty()) {
        std::error_code ec;
        if (fs::exists(dstPath)) {
            fs::remove(dstPath, ec);
        }
        outActiveVersion.clear();
        return true;
    }

    // Already installed and file still exists & matches expected hash (if provided)
    if (remoteVersion == installedVersion && fs::exists(dstPath)) {
        if (expectedSha.empty() || PatchClient::ComputeFileSha256Hex(dstPath.string()) == expectedSha) {
            outActiveVersion = installedVersion;
            return true;
        }
    }

    if (!IsAllowedHttpUrl(url) || expectedSha.size() != 64) {
        std::cerr << "[PatchClient] Invalid patch entry metadata for " << pakFilename
                  << " (url/sha256 missing or invalid)\n";
        return false;
    }

    std::vector<uint8_t> bytes;
    std::string err;
    if (!PatchClient::HttpGetBytes(url, bytes, maxBytes, kPakConnectTimeoutMs, kPakReceiveTimeoutMs, false, &err)) {
        std::cerr << "[PatchClient] Failed to download " << pakFilename << ": " << err << "\n";
        return false;
    }

    if (expectedSize > 0 && bytes.size() != static_cast<size_t>(expectedSize)) {
        std::cerr << "[PatchClient] Size mismatch for " << pakFilename
                  << " (expected=" << expectedSize << ", got=" << bytes.size() << ")\n";
        return false;
    }

    std::string actualSha = PatchClient::ComputeSha256Hex(bytes.data(), bytes.size());
    if (actualSha != expectedSha) {
        std::cerr << "[PatchClient] SHA-256 mismatch for " << pakFilename
                  << " (expected=" << expectedSha << ", got=" << actualSha << ")\n";
        return false;
    }

    std::error_code ec;
    fs::create_directories(patchesDir, ec);
    const fs::path tmpPath = patchesDir / (pakFilename + ".tmp");
    {
        std::ofstream out(tmpPath, std::ios::binary | std::ios::trunc);
        if (!out.is_open()) {
            std::cerr << "[PatchClient] Failed to write temp file: " << tmpPath.string() << "\n";
            return false;
        }
        out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        out.flush();
        if (!out.good()) {
            out.close();
            fs::remove(tmpPath, ec);
            return false;
        }
    }

    if (!ValidateDownloadedPackFile(tmpPath, isEncryptedDataPack)) {
        std::cerr << "[PatchClient] Downloaded pack failed JBPK/AEAD validation: " << pakFilename << "\n";
        fs::remove(tmpPath, ec);
        return false;
    }

    if (!AtomicReplaceFile(tmpPath, dstPath)) {
        std::cerr << "[PatchClient] Atomic rename failed for: " << dstPath.string() << "\n";
        fs::remove(tmpPath, ec);
        return false;
    }

    outActiveVersion = remoteVersion;
    outDownloaded = true;
    std::cout << "[PatchClient] Installed " << pakFilename << " v" << remoteVersion
              << " (" << bytes.size() << " bytes, SHA-256 verified)" << std::endl;
    return true;
}

} // namespace

int PatchClient::CompareSemVer(const std::string& a, const std::string& b) {
    auto va = ParseSemVer(a);
    auto vb = ParseSemVer(b);
    for (int i = 0; i < 3; ++i) {
        if (va[i] < vb[i]) return -1;
        if (va[i] > vb[i]) return 1;
    }
    return 0;
}

std::string PatchClient::ComputeSha256Hex(const uint8_t* data, size_t len) {
#ifdef _WIN32
    BCRYPT_ALG_HANDLE hAlg = nullptr;
    BCRYPT_HASH_HANDLE hHash = nullptr;
    if (BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) != 0) {
        return "";
    }

    DWORD hashObjSize = 0;
    DWORD cbData = 0;
    DWORD hashLen = 0;
    bool ok = (BCryptGetProperty(hAlg, BCRYPT_OBJECT_LENGTH, reinterpret_cast<PUCHAR>(&hashObjSize),
                                 sizeof(DWORD), &cbData, 0) == 0) &&
              (BCryptGetProperty(hAlg, BCRYPT_HASH_LENGTH, reinterpret_cast<PUCHAR>(&hashLen),
                                 sizeof(DWORD), &cbData, 0) == 0) &&
              (hashLen == 32);

    std::vector<uint8_t> hashObj(hashObjSize);
    std::array<uint8_t, 32> digest{};
    if (ok) {
        ok = (BCryptCreateHash(hAlg, &hHash, hashObj.data(), hashObjSize, nullptr, 0, 0) == 0);
    }
    if (ok && len > 0 && data != nullptr) {
        ok = (BCryptHashData(hHash, const_cast<PUCHAR>(data), static_cast<ULONG>(len), 0) == 0);
    }
    if (ok) {
        ok = (BCryptFinishHash(hHash, digest.data(), static_cast<ULONG>(digest.size()), 0) == 0);
    }

    if (hHash) BCryptDestroyHash(hHash);
    if (hAlg) BCryptCloseAlgorithmProvider(hAlg, 0);
    if (!ok) return "";

    std::ostringstream oss;
    oss << std::hex << std::setfill('0');
    for (uint8_t b : digest) {
        oss << std::setw(2) << static_cast<unsigned int>(b);
    }
    return oss.str();
#else
    (void)data;
    (void)len;
    return "";
#endif
}

std::string PatchClient::ComputeFileSha256Hex(const std::string& filePath) {
    std::ifstream in(filePath, std::ios::binary);
    if (!in.is_open()) return "";
    std::vector<uint8_t> buf((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    return ComputeSha256Hex(buf.data(), buf.size());
}

bool PatchClient::OpenDownloadUrlInBrowser(const std::string& url) {
    std::string clean = TrimAscii(url);
    if (!IsAllowedHttpUrl(clean)) {
        return false;
    }
#ifdef _WIN32
    std::wstring wUrl = Utf8ToWide(clean);
    HINSTANCE res = ShellExecuteW(nullptr, L"open", wUrl.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    return reinterpret_cast<intptr_t>(res) > 32;
#else
    return false;
#endif
}

bool PatchClient::HttpGetBytes(const std::string& url,
                               std::vector<uint8_t>& outBytes,
                               size_t maxBytes,
                               int connectTimeoutMs,
                               int receiveTimeoutMs,
                               bool noCache,
                               std::string* outError) {
    outBytes.clear();
    if (!IsAllowedHttpUrl(url)) {
        if (outError) *outError = "Unsupported URL scheme";
        return false;
    }

#ifdef _WIN32
    std::wstring wUrl = Utf8ToWide(url);
    URL_COMPONENTS uc{};
    uc.dwStructSize = sizeof(uc);
    wchar_t hostBuf[256]{};
    wchar_t pathBuf[2048]{};
    uc.lpszHostName = hostBuf;
    uc.dwHostNameLength = static_cast<DWORD>(std::size(hostBuf));
    uc.lpszUrlPath = pathBuf;
    uc.dwUrlPathLength = static_cast<DWORD>(std::size(pathBuf));

    if (!WinHttpCrackUrl(wUrl.c_str(), static_cast<DWORD>(wUrl.size()), 0, &uc)) {
        if (outError) *outError = "WinHttpCrackUrl failed";
        return false;
    }

    const bool isHttps = (uc.nScheme == INTERNET_SCHEME_HTTPS);
    std::wstring host(uc.lpszHostName, uc.dwHostNameLength);
    std::wstring path(uc.lpszUrlPath, uc.dwUrlPathLength);
    if (path.empty()) path = L"/";

    HINTERNET hSession = WinHttpOpen(L"JangbaekRPG-PatchClient/1.0",
                                     WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                     WINHTTP_NO_PROXY_NAME,
                                     WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hSession) {
        if (outError) *outError = "WinHttpOpen failed";
        return false;
    }

    WinHttpSetTimeouts(hSession, connectTimeoutMs, connectTimeoutMs, connectTimeoutMs, receiveTimeoutMs);

    HINTERNET hConnect = WinHttpConnect(hSession, host.c_str(), uc.nPort, 0);
    if (!hConnect) {
        WinHttpCloseHandle(hSession);
        if (outError) *outError = "WinHttpConnect failed";
        return false;
    }

    DWORD reqFlags = isHttps ? WINHTTP_FLAG_SECURE : 0;
    HINTERNET hRequest = WinHttpOpenRequest(hConnect, L"GET", path.c_str(), nullptr,
                                            WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, reqFlags);
    if (!hRequest) {
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        if (outError) *outError = "WinHttpOpenRequest failed";
        return false;
    }

    // Follow redirects (required for GitHub Releases -> objects.githubusercontent.com)
    DWORD redirectPolicy = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
    WinHttpSetOption(hRequest, WINHTTP_OPTION_REDIRECT_POLICY, &redirectPolicy, sizeof(redirectPolicy));

    const wchar_t* headers = noCache ? L"Cache-Control: no-cache\r\nPragma: no-cache\r\n" : WINHTTP_NO_ADDITIONAL_HEADERS;
    DWORD headersLen = noCache ? static_cast<DWORD>(-1L) : 0;

    bool ok = false;
    if (WinHttpSendRequest(hRequest, headers, headersLen, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
        WinHttpReceiveResponse(hRequest, nullptr)) {
        DWORD statusCode = 0;
        DWORD statusSize = sizeof(statusCode);
        if (WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                WINHTTP_HEADER_NAME_BY_INDEX, &statusCode, &statusSize, WINHTTP_NO_HEADER_INDEX) &&
            statusCode == 200) {
            ok = true;
            DWORD avail = 0;
            while (WinHttpQueryDataAvailable(hRequest, &avail) && avail > 0) {
                if (outBytes.size() + avail > maxBytes) {
                    if (outError) *outError = "Response exceeds maximum allowed byte size";
                    ok = false;
                    break;
                }
                size_t oldSz = outBytes.size();
                outBytes.resize(oldSz + avail);
                DWORD readBytes = 0;
                if (!WinHttpReadData(hRequest, outBytes.data() + oldSz, avail, &readBytes)) {
                    if (outError) *outError = "WinHttpReadData failed";
                    ok = false;
                    break;
                }
                outBytes.resize(oldSz + readBytes);
            }
        } else {
            if (outError) *outError = "HTTP status " + std::to_string(statusCode);
        }
    } else {
        if (outError) *outError = "WinHTTP send/receive failed (error " + std::to_string(GetLastError()) + ")";
    }

    WinHttpCloseHandle(hRequest);
    WinHttpCloseHandle(hConnect);
    WinHttpCloseHandle(hSession);
    return ok;
#else
    (void)maxBytes;
    (void)connectTimeoutMs;
    (void)receiveTimeoutMs;
    (void)noCache;
    if (outError) *outError = "WinHTTP only supported on Windows";
    return false;
#endif
}

std::string PatchClient::ResolveManifestUrl(const std::string& baseDir, const std::string& cliOverrideUrl) {
    if (!TrimAscii(cliOverrideUrl).empty()) {
        return TrimAscii(cliOverrideUrl);
    }
    if (const char* envUrl = std::getenv("JANGBAEK_PATCH_MANIFEST_URL")) {
        std::string s = TrimAscii(envUrl);
        if (!s.empty()) return s;
    }
    // Optional drop-in patch_config.json next to executable (for easy URL retargeting without recompiling)
    fs::path cfgPath = fs::path(baseDir) / "patch_config.json";
    if (fs::exists(cfgPath)) {
        std::ifstream in(cfgPath, std::ios::binary);
        if (in.is_open()) {
            try {
                nlohmann::json j = nlohmann::json::parse(in);
                std::string s = TrimAscii(j.value("manifest_url", ""));
                if (!s.empty()) return s;
            } catch (...) {
            }
        }
    }
    return TrimAscii(JangbaekVersion::kPatchManifestUrl);
}

PatchCheckResult PatchClient::CheckAndDownloadPatches(const std::string& baseDir,
                                                      const std::string& cliManifestUrlOverride) {
    PatchCheckResult res;
    res.clientVersion = JangbaekVersion::kClientVersion;

    const fs::path patchesDir = fs::path(baseDir) / "patches";
    const fs::path statePath  = patchesDir / "installed.json";
    InstalledPatchState installed = LoadInstalledState(statePath);

    // Upgrade safety: if the installed base client version or schema version changed since patches were saved,
    // invalidate stale patches so an older v0.1.0 patch never overrides a newly installed v0.2.0 base pack.
    if ((!installed.clientVersion.empty() && installed.clientVersion != JangbaekVersion::kClientVersion) ||
        (installed.dataSchemaVersion != 0 && installed.dataSchemaVersion != JangbaekVersion::kDataSchemaVersion)) {
        std::cout << "[PatchClient] Client upgraded (" << installed.clientVersion << " -> "
                  << JangbaekVersion::kClientVersion << "); clearing stale patches.\n";
        std::error_code ec;
        fs::remove(patchesDir / "data_patch.pak", ec);
        fs::remove(patchesDir / "assets_patch.pak", ec);
        installed = InstalledPatchState{};
        installed.clientVersion = JangbaekVersion::kClientVersion;
        installed.dataSchemaVersion = JangbaekVersion::kDataSchemaVersion;
        SaveInstalledState(statePath, installed);
    }

    // Preserve currently cached patch versions for offline display
    if (fs::exists(patchesDir / "data_patch.pak")) {
        res.activeDataPatchVersion = installed.dataPatchVersion;
    }
    if (fs::exists(patchesDir / "assets_patch.pak")) {
        res.activeAssetsPatchVersion = installed.assetsPatchVersion;
    }

    const std::string manifestUrl = ResolveManifestUrl(baseDir, cliManifestUrlOverride);
    if (manifestUrl.empty()) {
        res.statusSummary = "Patch manifest URL not configured (local mode)";
        return res;
    }

    res.attempted = true;
    std::vector<uint8_t> manifestBytes;
    std::string httpErr;
    if (!HttpGetBytes(manifestUrl, manifestBytes, kMaxManifestBytes,
                      kManifestConnectTimeoutMs, kManifestReceiveTimeoutMs, true, &httpErr)) {
        res.offlineFallback = true;
        res.statusSummary = "Offline fallback (" + httpErr + ")";
        std::cout << "[PatchClient] Manifest fetch skipped/offline: " << httpErr << std::endl;
        return res;
    }

    nlohmann::json manifest;
    try {
        manifest = nlohmann::json::parse(manifestBytes.begin(), manifestBytes.end());
    } catch (const std::exception& ex) {
        res.offlineFallback = true;
        res.statusSummary = std::string("Manifest JSON parse error: ") + ex.what();
        std::cerr << "[PatchClient] " << res.statusSummary << "\n";
        return res;
    }

    res.checkedOnline       = true;
    res.minClientVersion    = TrimAscii(manifest.value("min_client_version", JangbaekVersion::kClientVersion));
    res.latestClientVersion = TrimAscii(manifest.value("latest_client_version", JangbaekVersion::kClientVersion));
    res.downloadUrl         = TrimAscii(manifest.value("client_download_url", ""));
    const bool forceFlag    = manifest.value("force_client_update", false);
    const int remoteSchema  = manifest.value("data_schema_version", JangbaekVersion::kDataSchemaVersion);

    if (manifest.contains("update_notice") && manifest["update_notice"].is_object()) {
        const auto& un = manifest["update_notice"];
        res.updateNoticeTitle   = un.value("title", "");
        res.updateNoticeMessage = un.value("message", "");
    }

    const bool belowMin    = CompareSemVer(JangbaekVersion::kClientVersion, res.minClientVersion) < 0;
    const bool belowLatest = CompareSemVer(JangbaekVersion::kClientVersion, res.latestClientVersion) < 0;
    res.clientUpdateAvailable = belowLatest || belowMin;
    res.clientUpdateRequired  = belowMin || (res.clientUpdateAvailable && forceFlag);

    if (belowMin || remoteSchema != JangbaekVersion::kDataSchemaVersion) {
        res.patchSkippedBySchema = (remoteSchema != JangbaekVersion::kDataSchemaVersion);
        res.statusSummary = "Client reinstall required (" + res.clientVersion + " -> " + res.latestClientVersion + ")";
        std::cout << "[PatchClient] " << res.statusSummary
                  << " (skipping incompatible hot-patch; remote_schema=" << remoteSchema
                  << ", local_schema=" << JangbaekVersion::kDataSchemaVersion << ")" << std::endl;
        return res;
    }

    bool stateChanged = false;
    installed.clientVersion = JangbaekVersion::kClientVersion;
    installed.dataSchemaVersion = JangbaekVersion::kDataSchemaVersion;

    if (manifest.contains("data_patch") && manifest["data_patch"].is_object()) {
        std::string newVer = installed.dataPatchVersion;
        std::string notes;
        bool downloaded = false;
        if (DownloadAndInstallPatchPack(manifest["data_patch"], patchesDir, "data_patch.pak",
                                        installed.dataPatchVersion, true, kMaxDataPatchBytes,
                                        newVer, notes, downloaded)) {
            if (newVer != installed.dataPatchVersion) {
                installed.dataPatchVersion = newVer;
                stateChanged = true;
            }
            res.activeDataPatchVersion = newVer;
            res.dataPatchNotes = notes;
            res.dataPatchDownloaded = downloaded;
        }
    }

    if (manifest.contains("assets_patch") && manifest["assets_patch"].is_object()) {
        std::string newVer = installed.assetsPatchVersion;
        std::string notes;
        bool downloaded = false;
        if (DownloadAndInstallPatchPack(manifest["assets_patch"], patchesDir, "assets_patch.pak",
                                        installed.assetsPatchVersion, false, kMaxAssetsPatchBytes,
                                        newVer, notes, downloaded)) {
            if (newVer != installed.assetsPatchVersion) {
                installed.assetsPatchVersion = newVer;
                stateChanged = true;
            }
            res.activeAssetsPatchVersion = newVer;
            res.assetsPatchNotes = notes;
            res.assetsPatchDownloaded = downloaded;
        }
    }

    if (stateChanged || res.dataPatchDownloaded || res.assetsPatchDownloaded) {
        SaveInstalledState(statePath, installed);
    }

    res.statusSummary = "Online sync OK (data=" +
                        (res.activeDataPatchVersion.empty() ? std::string("base") : res.activeDataPatchVersion) +
                        ", assets=" +
                        (res.activeAssetsPatchVersion.empty() ? std::string("base") : res.activeAssetsPatchVersion) + ")";
    std::cout << "[PatchClient] " << res.statusSummary << std::endl;
    return res;
}

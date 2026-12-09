#pragma once

#include <nlohmann/json.hpp>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

// Virtual File System & Encrypted Archive Reader (JBPK v1: MessagePack + raw DEFLATE + RFC 8439 ChaCha20-Poly1305)
// - Dev/QA builds read loose disk files first (preserving Designer Tool & F11 hot-reload workflow).
// - Shipping builds (JANGBAEK_SHIPPING_BUILD) mount data.pak & assets.pak exclusively.
class AssetPackVfs {
public:
    static constexpr uint32_t kFlagCompressed = 1u << 0;
    static constexpr uint32_t kFlagEncrypted  = 1u << 1;
    static constexpr uint32_t kFlagMsgPack    = 1u << 2;

    AssetPackVfs() = default;

    void SetBasePath(const std::string& basePath) { m_basePath = basePath; }
    void SetShippingPackOnly(bool packOnly) { m_shippingPackOnly = packOnly; }
    bool IsShippingPackOnly() const { return m_shippingPackOnly; }

    // Mounts a JBPK v1 archive (data.pak or assets.pak). Pass 32-byte key if archive contains encrypted entries.
    bool MountPack(const std::string& pakFullPath, const uint8_t* key32 = nullptr);
    void UnmountAll();
    size_t GetMountedPackCount() const { return m_packs.size(); }
    size_t GetMountedEntryCount() const { return m_index.size(); }

    // Unified resource reading API (transparently resolves disk vs mounted .pak archives)
    bool Exists(const std::string& relPath) const;
    bool ReadBytes(const std::string& relPath, std::vector<uint8_t>& outBytes, bool* outIsMsgPack = nullptr) const;
    bool ReadText(const std::string& relPath, std::string& outText) const;
    bool ReadJson(const std::string& relPath, nlohmann::json& outJson, std::string* outGlyphText = nullptr) const;

    // Shared raw-DEFLATE helpers (matching raylib sdefl/sinfl & Python zlib wbits=-15)
    static bool CompressRawDeflate(const uint8_t* data, size_t len, std::vector<uint8_t>& out);
    static bool DecompressRawDeflate(const uint8_t* data, size_t len, std::vector<uint8_t>& out);

    // Save-file AEAD envelope helpers (JBSV v1: raw DEFLATE + ChaCha20-Poly1305)
    static bool IsEncryptedSaveBlob(const std::vector<uint8_t>& blob);
    static bool SealSaveJson(const std::string& utf8Json, int slot, std::vector<uint8_t>& outBlob);
    static bool OpenSaveJson(const std::vector<uint8_t>& blob, int slot, std::string& outUtf8Json);

    static std::string NormalizeRelPath(const std::string& p);
    static uint64_t HashPathFnv1a(const std::string& normPath);
    static void CollectJsonStrings(const nlohmann::json& j, std::string& outBuf);

private:
    struct MountedPack {
        std::string filePath;
        bool hasKey = false;
        uint8_t key[32]{};
    };

    struct EntryRecord {
        size_t packIdx = 0;
        uint64_t dataOffset = 0;
        uint32_t storedSize = 0;
        uint32_t rawSize = 0;
        uint32_t flags = 0;
        uint8_t nonce[12]{};
        uint8_t tag[16]{};
        std::string normPath;
    };

    bool ReadFromPack(const std::string& normPath, std::vector<uint8_t>& outBytes, bool* outIsMsgPack) const;
    bool ReadFromDisk(const std::string& normPath, std::vector<uint8_t>& outBytes) const;

    std::string m_basePath;
    bool m_shippingPackOnly = false;
    std::vector<MountedPack> m_packs;
    std::unordered_map<std::string, EntryRecord> m_index;
};

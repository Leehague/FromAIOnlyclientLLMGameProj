#include "core/AssetPack.h"
#include "core/CryptoAEAD.h"

#include <raylib.h>
#include <algorithm>
#include <cctype>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>

namespace fs = std::filesystem;

namespace {

uint16_t ReadLE16(const uint8_t* p) {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

uint32_t ReadLE32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

uint64_t ReadLE64(const uint8_t* p) {
    uint64_t v = 0;
    for (int i = 0; i < 8; ++i) {
        v |= (static_cast<uint64_t>(p[i]) << (8 * i));
    }
    return v;
}

void WriteLE32(uint8_t* p, uint32_t v) {
    p[0] = static_cast<uint8_t>(v & 0xFFu);
    p[1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
    p[2] = static_cast<uint8_t>((v >> 16) & 0xFFu);
    p[3] = static_cast<uint8_t>((v >> 24) & 0xFFu);
}

} // namespace

std::string AssetPackVfs::NormalizeRelPath(const std::string& p) {
    std::string out;
    out.reserve(p.size());
    for (char c : p) {
        if (c == '\\') out.push_back('/');
        else out.push_back(c);
    }
    while (out.size() >= 2 && out[0] == '.' && out[1] == '/') {
        out.erase(0, 2);
    }
    while (!out.empty() && out.front() == '/') {
        out.erase(0, 1);
    }
    return out;
}

uint64_t AssetPackVfs::HashPathFnv1a(const std::string& normPath) {
    uint64_t h = 14695981039346656037ULL;
    for (unsigned char c : normPath) {
        h ^= static_cast<uint64_t>(c);
        h *= 1099511628211ULL;
    }
    return h;
}

void AssetPackVfs::CollectJsonStrings(const nlohmann::json& j, std::string& outBuf) {
    if (j.is_string()) {
        outBuf += j.get_ref<const std::string&>();
        outBuf.push_back('\n');
    } else if (j.is_array()) {
        for (const auto& item : j) CollectJsonStrings(item, outBuf);
    } else if (j.is_object()) {
        for (auto it = j.begin(); it != j.end(); ++it) {
            CollectJsonStrings(it.value(), outBuf);
        }
    }
}

bool AssetPackVfs::CompressRawDeflate(const uint8_t* data, size_t len, std::vector<uint8_t>& out) {
    out.clear();
    if (len == 0) return true;
    int compLen = 0;
    unsigned char* buf = CompressData(data, static_cast<int>(len), &compLen);
    if (!buf || compLen <= 0) {
        if (buf) MemFree(buf);
        return false;
    }
    out.assign(buf, buf + compLen);
    MemFree(buf);
    return true;
}

bool AssetPackVfs::DecompressRawDeflate(const uint8_t* data, size_t len, std::vector<uint8_t>& out) {
    out.clear();
    if (len == 0) return true;
    int rawLen = 0;
    unsigned char* buf = DecompressData(data, static_cast<int>(len), &rawLen);
    if (!buf || rawLen < 0) {
        if (buf) MemFree(buf);
        return false;
    }
    out.assign(buf, buf + rawLen);
    MemFree(buf);
    return true;
}

bool AssetPackVfs::MountPack(const std::string& pakFullPath, const uint8_t* key32) {
    std::ifstream in(pakFullPath, std::ios::binary | std::ios::ate);
    if (!in.is_open()) {
        return false;
    }
    const std::streamoff fileSize = in.tellg();
    if (fileSize < 24) {
        std::cerr << "[AssetPackVfs] Invalid pack file (too small): " << pakFullPath << "\n";
        return false;
    }
    in.seekg(0, std::ios::beg);

    uint8_t hdr[24];
    in.read(reinterpret_cast<char*>(hdr), 24);
    if (!in.good() || std::memcmp(hdr, "JBPK", 4) != 0) {
        std::cerr << "[AssetPackVfs] Invalid JBPK magic in: " << pakFullPath << "\n";
        return false;
    }
    uint32_t version = ReadLE32(hdr + 4);
    uint32_t entryCount = ReadLE32(hdr + 12);
    uint64_t indexOffset = ReadLE64(hdr + 16);
    if (version != 1 || indexOffset < 24 || indexOffset > static_cast<uint64_t>(fileSize)) {
        std::cerr << "[AssetPackVfs] Unsupported version or corrupt index offset in: " << pakFullPath << "\n";
        return false;
    }

    in.seekg(static_cast<std::streamoff>(indexOffset), std::ios::beg);
    const size_t idxBytes = static_cast<size_t>(static_cast<uint64_t>(fileSize) - indexOffset);
    std::vector<uint8_t> idxBuf(idxBytes);
    in.read(reinterpret_cast<char*>(idxBuf.data()), static_cast<std::streamsize>(idxBytes));
    if (!in.good()) {
        std::cerr << "[AssetPackVfs] Failed to read index table: " << pakFullPath << "\n";
        return false;
    }

    MountedPack mp;
    mp.filePath = pakFullPath;
    if (key32) {
        mp.hasKey = true;
        std::memcpy(mp.key, key32, 32);
    }
    size_t packIdx = m_packs.size();
    m_packs.push_back(std::move(mp));

    size_t pos = 0;
    for (uint32_t i = 0; i < entryCount; ++i) {
        // Fixed record header: 8(hash)+8(off)+4(stored)+4(raw)+4(flags)+2(pathLen)+12(nonce)+16(tag) = 58 bytes
        if (pos + 58 > idxBuf.size()) {
            std::cerr << "[AssetPackVfs] Truncated index entry " << i << " in: " << pakFullPath << "\n";
            return false;
        }
        uint64_t pathHash = ReadLE64(idxBuf.data() + pos + 0);
        uint64_t dataOffset = ReadLE64(idxBuf.data() + pos + 8);
        uint32_t storedSize = ReadLE32(idxBuf.data() + pos + 16);
        uint32_t rawSize = ReadLE32(idxBuf.data() + pos + 20);
        uint32_t flags = ReadLE32(idxBuf.data() + pos + 24);
        uint16_t pathLen = ReadLE16(idxBuf.data() + pos + 28);
        const uint8_t* noncePtr = idxBuf.data() + pos + 30;
        const uint8_t* tagPtr = idxBuf.data() + pos + 42;
        pos += 58;

        if (pos + pathLen > idxBuf.size()) {
            std::cerr << "[AssetPackVfs] Truncated path string in index entry " << i << "\n";
            return false;
        }
        std::string relPath(reinterpret_cast<const char*>(idxBuf.data() + pos), pathLen);
        pos += pathLen;

        std::string norm = NormalizeRelPath(relPath);
        if (HashPathFnv1a(norm) != pathHash) {
            std::cerr << "[AssetPackVfs] Path hash mismatch for: " << norm << "\n";
            return false;
        }
        if (dataOffset + storedSize > indexOffset) {
            std::cerr << "[AssetPackVfs] Out-of-bounds data slice for: " << norm << "\n";
            return false;
        }

        EntryRecord rec;
        rec.packIdx = packIdx;
        rec.dataOffset = dataOffset;
        rec.storedSize = storedSize;
        rec.rawSize = rawSize;
        rec.flags = flags;
        std::memcpy(rec.nonce, noncePtr, 12);
        std::memcpy(rec.tag, tagPtr, 16);
        rec.normPath = norm;
        m_index[norm] = std::move(rec);
    }
    return true;
}

void AssetPackVfs::UnmountAll() {
    for (auto& mp : m_packs) {
        std::memset(mp.key, 0, sizeof(mp.key));
    }
    m_packs.clear();
    m_index.clear();
}

bool AssetPackVfs::ReadFromPack(const std::string& normPath, std::vector<uint8_t>& outBytes, bool* outIsMsgPack) const {
    auto it = m_index.find(normPath);
    if (it == m_index.end()) return false;
    const EntryRecord& rec = it->second;
    const MountedPack& mp = m_packs[rec.packIdx];

    std::ifstream in(mp.filePath, std::ios::binary);
    if (!in.is_open()) return false;
    in.seekg(static_cast<std::streamoff>(rec.dataOffset), std::ios::beg);

    std::vector<uint8_t> buf(rec.storedSize);
    if (rec.storedSize > 0) {
        in.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(rec.storedSize));
        if (!in.good()) return false;
    }

    // 1. Decrypt & authenticate (ChaCha20-Poly1305 with AAD = normalized relative path)
    if (rec.flags & kFlagEncrypted) {
        if (!mp.hasKey) {
            std::cerr << "[AssetPackVfs] Missing key for encrypted entry: " << normPath << "\n";
            return false;
        }
        std::vector<uint8_t> plain;
        if (!CryptoAEAD::Open(mp.key, rec.nonce,
                              reinterpret_cast<const uint8_t*>(rec.normPath.data()), rec.normPath.size(),
                              buf.data(), buf.size(), rec.tag, plain)) {
            std::cerr << "[AssetPackVfs] Authentication failed (tampered or wrong key): " << normPath << "\n";
            return false;
        }
        buf = std::move(plain);
    }

    // 2. Decompress (raw DEFLATE)
    if (rec.flags & kFlagCompressed) {
        std::vector<uint8_t> inflated;
        if (!DecompressRawDeflate(buf.data(), buf.size(), inflated)) {
            std::cerr << "[AssetPackVfs] DEFLATE decompression failed: " << normPath << "\n";
            return false;
        }
        if (rec.rawSize > 0 && inflated.size() != rec.rawSize) {
            std::cerr << "[AssetPackVfs] Decompressed size mismatch for " << normPath
                      << " (got " << inflated.size() << ", expected " << rec.rawSize << ")\n";
            return false;
        }
        buf = std::move(inflated);
    }

    if (outIsMsgPack) {
        *outIsMsgPack = ((rec.flags & kFlagMsgPack) != 0);
    }
    outBytes = std::move(buf);
    return true;
}

bool AssetPackVfs::ReadFromDisk(const std::string& normPath, std::vector<uint8_t>& outBytes) const {
    fs::path full = m_basePath.empty() ? fs::path(normPath) : (fs::path(m_basePath) / normPath);
    std::error_code ec;
    if (!fs::exists(full, ec) || !fs::is_regular_file(full, ec)) return false;

    std::ifstream in(full, std::ios::binary | std::ios::ate);
    if (!in.is_open()) return false;
    std::streamoff sz = in.tellg();
    if (sz < 0) return false;
    in.seekg(0, std::ios::beg);
    outBytes.resize(static_cast<size_t>(sz));
    if (sz > 0) {
        in.read(reinterpret_cast<char*>(outBytes.data()), sz);
        if (!in.good()) {
            outBytes.clear();
            return false;
        }
    }
    return true;
}

bool AssetPackVfs::Exists(const std::string& relPath) const {
    std::string norm = NormalizeRelPath(relPath);
    if (m_shippingPackOnly) {
        return m_index.find(norm) != m_index.end();
    }
    fs::path full = m_basePath.empty() ? fs::path(norm) : (fs::path(m_basePath) / norm);
    std::error_code ec;
    if (fs::exists(full, ec)) return true;
    return m_index.find(norm) != m_index.end();
}

bool AssetPackVfs::ReadBytes(const std::string& relPath, std::vector<uint8_t>& outBytes, bool* outIsMsgPack) const {
    std::string norm = NormalizeRelPath(relPath);
    if (outIsMsgPack) *outIsMsgPack = false;
    if (m_shippingPackOnly) {
        return ReadFromPack(norm, outBytes, outIsMsgPack);
    }
    // Dev/QA mode: prefer live disk file so Designer Tool & F11 hot-reload apply immediately
    if (ReadFromDisk(norm, outBytes)) {
        return true;
    }
    return ReadFromPack(norm, outBytes, outIsMsgPack);
}

bool AssetPackVfs::ReadText(const std::string& relPath, std::string& outText) const {
    std::vector<uint8_t> bytes;
    bool isMsgPack = false;
    if (!ReadBytes(relPath, bytes, &isMsgPack)) return false;
    if (isMsgPack) {
        try {
            nlohmann::json j = nlohmann::json::from_msgpack(bytes);
            outText = j.dump();
            return true;
        } catch (...) {
            return false;
        }
    }
    outText.assign(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    return true;
}

bool AssetPackVfs::ReadJson(const std::string& relPath, nlohmann::json& outJson, std::string* outGlyphText) const {
    std::vector<uint8_t> bytes;
    bool isMsgPack = false;
    if (!ReadBytes(relPath, bytes, &isMsgPack)) return false;
    try {
        if (isMsgPack) {
            outJson = nlohmann::json::from_msgpack(bytes);
            if (outGlyphText) {
                CollectJsonStrings(outJson, *outGlyphText);
            }
        } else {
            outJson = nlohmann::json::parse(bytes.begin(), bytes.end());
            if (outGlyphText) {
                outGlyphText->append(reinterpret_cast<const char*>(bytes.data()), bytes.size());
                outGlyphText->push_back('\n');
            }
        }
        return true;
    } catch (const std::exception& e) {
        std::cerr << "[AssetPackVfs] JSON/MsgPack parse error in '" << relPath << "': " << e.what() << "\n";
        return false;
    }
}

// ---------------- Save-file AEAD Envelope (JBSV v1) ----------------
// Layout: "JBSV"(4) | ver=1(1) | flags=0x03(1) | rawSize(4 LE) | nonce(12) | tag(16) | ciphertext(...)

bool AssetPackVfs::IsEncryptedSaveBlob(const std::vector<uint8_t>& blob) {
    return blob.size() >= 38 && std::memcmp(blob.data(), "JBSV", 4) == 0;
}

bool AssetPackVfs::SealSaveJson(const std::string& utf8Json, int slot, std::vector<uint8_t>& outBlob) {
    outBlob.clear();
    std::vector<uint8_t> comp;
    if (!CompressRawDeflate(reinterpret_cast<const uint8_t*>(utf8Json.data()), utf8Json.size(), comp)) {
        return false;
    }

    uint8_t key[CryptoAEAD::kKeySize];
    CryptoAEAD::DeriveSaveFileKey(key);
    uint8_t nonce[CryptoAEAD::kNonceSize];
    CryptoAEAD::FillRandomBytes(nonce, sizeof(nonce));

    std::string aad = "JBSV:v1:slot:" + std::to_string(slot);
    std::vector<uint8_t> ct;
    uint8_t tag[CryptoAEAD::kTagSize];
    CryptoAEAD::Seal(key, nonce,
                     reinterpret_cast<const uint8_t*>(aad.data()), aad.size(),
                     comp.data(), comp.size(), ct, tag);
    std::memset(key, 0, sizeof(key));

    outBlob.resize(38 + ct.size());
    std::memcpy(outBlob.data() + 0, "JBSV", 4);
    outBlob[4] = 1u;
    outBlob[5] = static_cast<uint8_t>(kFlagCompressed | kFlagEncrypted);
    WriteLE32(outBlob.data() + 6, static_cast<uint32_t>(utf8Json.size()));
    std::memcpy(outBlob.data() + 10, nonce, 12);
    std::memcpy(outBlob.data() + 22, tag, 16);
    if (!ct.empty()) {
        std::memcpy(outBlob.data() + 38, ct.data(), ct.size());
    }
    return true;
}

bool AssetPackVfs::OpenSaveJson(const std::vector<uint8_t>& blob, int slot, std::string& outUtf8Json) {
    outUtf8Json.clear();
    if (!IsEncryptedSaveBlob(blob)) return false;
    if (blob[4] != 1u) return false;
    uint8_t flags = blob[5];
    uint32_t rawSize = ReadLE32(blob.data() + 6);
    const uint8_t* nonce = blob.data() + 10;
    const uint8_t* tag = blob.data() + 22;
    const uint8_t* ct = blob.data() + 38;
    const size_t ctLen = blob.size() - 38;

    uint8_t key[CryptoAEAD::kKeySize];
    CryptoAEAD::DeriveSaveFileKey(key);
    std::string aad = "JBSV:v1:slot:" + std::to_string(slot);

    std::vector<uint8_t> plain;
    bool ok = CryptoAEAD::Open(key, nonce,
                               reinterpret_cast<const uint8_t*>(aad.data()), aad.size(),
                               ct, ctLen, tag, plain);
    std::memset(key, 0, sizeof(key));
    if (!ok) {
        return false;
    }

    if (flags & kFlagCompressed) {
        std::vector<uint8_t> inflated;
        if (!DecompressRawDeflate(plain.data(), plain.size(), inflated)) return false;
        if (rawSize > 0 && inflated.size() != rawSize) return false;
        outUtf8Json.assign(reinterpret_cast<const char*>(inflated.data()), inflated.size());
    } else {
        outUtf8Json.assign(reinterpret_cast<const char*>(plain.data()), plain.size());
    }
    return true;
}

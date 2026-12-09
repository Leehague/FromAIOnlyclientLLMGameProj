#include "core/CryptoAEAD.h"

#include <cstring>
#include <random>

namespace CryptoAEAD {
namespace {

inline uint32_t LoadLE32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

inline void StoreLE32(uint8_t* p, uint32_t v) {
    p[0] = static_cast<uint8_t>(v & 0xFFu);
    p[1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
    p[2] = static_cast<uint8_t>((v >> 16) & 0xFFu);
    p[3] = static_cast<uint8_t>((v >> 24) & 0xFFu);
}

inline void StoreLE64(uint8_t* p, uint64_t v) {
    for (int i = 0; i < 8; ++i) {
        p[i] = static_cast<uint8_t>((v >> (8 * i)) & 0xFFu);
    }
}

inline uint32_t RotL32(uint32_t v, int n) {
    return (v << n) | (v >> (32 - n));
}

inline void QuarterRound(uint32_t& a, uint32_t& b, uint32_t& c, uint32_t& d) {
    a += b; d ^= a; d = RotL32(d, 16);
    c += d; b ^= c; b = RotL32(b, 12);
    a += b; d ^= a; d = RotL32(d, 8);
    c += d; b ^= c; b = RotL32(b, 7);
}

void ChaCha20Block(const uint8_t key[32], uint32_t counter, const uint8_t nonce[12], uint8_t out[64]) {
    static constexpr uint32_t kConst[4] = {0x61707865u, 0x3320646eu, 0x79622d32u, 0x6b206574u};
    uint32_t state[16];
    state[0] = kConst[0];
    state[1] = kConst[1];
    state[2] = kConst[2];
    state[3] = kConst[3];
    for (int i = 0; i < 8; ++i) state[4 + i] = LoadLE32(key + i * 4);
    state[12] = counter;
    state[13] = LoadLE32(nonce + 0);
    state[14] = LoadLE32(nonce + 4);
    state[15] = LoadLE32(nonce + 8);

    uint32_t w[16];
    std::memcpy(w, state, sizeof(w));
    for (int r = 0; r < 10; ++r) {
        // Column rounds
        QuarterRound(w[0], w[4], w[8],  w[12]);
        QuarterRound(w[1], w[5], w[9],  w[13]);
        QuarterRound(w[2], w[6], w[10], w[14]);
        QuarterRound(w[3], w[7], w[11], w[15]);
        // Diagonal rounds
        QuarterRound(w[0], w[5], w[10], w[15]);
        QuarterRound(w[1], w[6], w[11], w[12]);
        QuarterRound(w[2], w[7], w[8],  w[13]);
        QuarterRound(w[3], w[4], w[9],  w[14]);
    }
    for (int i = 0; i < 16; ++i) {
        StoreLE32(out + i * 4, w[i] + state[i]);
    }
}

void ChaCha20Xor(const uint8_t key[32], uint32_t initialCounter, const uint8_t nonce[12],
                 const uint8_t* in, uint8_t* out, size_t len) {
    uint8_t block[64];
    uint32_t counter = initialCounter;
    size_t offset = 0;
    while (offset < len) {
        ChaCha20Block(key, counter++, nonce, block);
        size_t chunk = (len - offset < 64) ? (len - offset) : 64;
        for (size_t i = 0; i < chunk; ++i) {
            out[offset + i] = static_cast<uint8_t>(in[offset + i] ^ block[i]);
        }
        offset += chunk;
    }
    std::memset(block, 0, sizeof(block));
}

// RFC 8439 Poly1305 (radix-2^26 5-limb Donna formulation — portable MSVC C++17, zero __int128)
struct Poly1305State {
    uint32_t r[5]{};
    uint32_t h[5]{};
    uint32_t pad[4]{};
    uint8_t buf[16]{};
    size_t leftover = 0;
};

void Poly1305Init(Poly1305State& st, const uint8_t otk[32]) {
    st = Poly1305State{};
    // Clamp r per RFC 8439 Section 2.5
    st.r[0] = (LoadLE32(otk + 0)) & 0x3ffffffu;
    st.r[1] = (LoadLE32(otk + 3) >> 2) & 0x3ffff03u;
    st.r[2] = (LoadLE32(otk + 6) >> 4) & 0x3ffc0ffu;
    st.r[3] = (LoadLE32(otk + 9) >> 6) & 0x3f03fffu;
    st.r[4] = (LoadLE32(otk + 12) >> 8) & 0x00fffffu;

    st.pad[0] = LoadLE32(otk + 16);
    st.pad[1] = LoadLE32(otk + 20);
    st.pad[2] = LoadLE32(otk + 24);
    st.pad[3] = LoadLE32(otk + 28);
}

void Poly1305Blocks(Poly1305State& st, const uint8_t* m, size_t bytes, bool isFinal) {
    const uint32_t hibit = isFinal ? 0u : (1u << 24);
    uint32_t r0 = st.r[0], r1 = st.r[1], r2 = st.r[2], r3 = st.r[3], r4 = st.r[4];
    uint32_t s1 = r1 * 5u, s2 = r2 * 5u, s3 = r3 * 5u, s4 = r4 * 5u;
    uint32_t h0 = st.h[0], h1 = st.h[1], h2 = st.h[2], h3 = st.h[3], h4 = st.h[4];

    while (bytes >= 16) {
        h0 += (LoadLE32(m + 0)) & 0x3ffffffu;
        h1 += (LoadLE32(m + 3) >> 2) & 0x3ffffffu;
        h2 += (LoadLE32(m + 6) >> 4) & 0x3ffffffu;
        h3 += (LoadLE32(m + 9) >> 6) & 0x3ffffffu;
        h4 += (LoadLE32(m + 12) >> 8) | hibit;

        uint64_t d0 = static_cast<uint64_t>(h0) * r0 + static_cast<uint64_t>(h1) * s4 +
                      static_cast<uint64_t>(h2) * s3 + static_cast<uint64_t>(h3) * s2 +
                      static_cast<uint64_t>(h4) * s1;
        uint64_t d1 = static_cast<uint64_t>(h0) * r1 + static_cast<uint64_t>(h1) * r0 +
                      static_cast<uint64_t>(h2) * s4 + static_cast<uint64_t>(h3) * s3 +
                      static_cast<uint64_t>(h4) * s2;
        uint64_t d2 = static_cast<uint64_t>(h0) * r2 + static_cast<uint64_t>(h1) * r1 +
                      static_cast<uint64_t>(h2) * r0 + static_cast<uint64_t>(h3) * s4 +
                      static_cast<uint64_t>(h4) * s3;
        uint64_t d3 = static_cast<uint64_t>(h0) * r3 + static_cast<uint64_t>(h1) * r2 +
                      static_cast<uint64_t>(h2) * r1 + static_cast<uint64_t>(h3) * r0 +
                      static_cast<uint64_t>(h4) * s4;
        uint64_t d4 = static_cast<uint64_t>(h0) * r4 + static_cast<uint64_t>(h1) * r3 +
                      static_cast<uint64_t>(h2) * r2 + static_cast<uint64_t>(h3) * r1 +
                      static_cast<uint64_t>(h4) * r0;

        uint32_t c;
        c = static_cast<uint32_t>(d0 >> 26); h0 = static_cast<uint32_t>(d0) & 0x3ffffffu;
        d1 += c; c = static_cast<uint32_t>(d1 >> 26); h1 = static_cast<uint32_t>(d1) & 0x3ffffffu;
        d2 += c; c = static_cast<uint32_t>(d2 >> 26); h2 = static_cast<uint32_t>(d2) & 0x3ffffffu;
        d3 += c; c = static_cast<uint32_t>(d3 >> 26); h3 = static_cast<uint32_t>(d3) & 0x3ffffffu;
        d4 += c; c = static_cast<uint32_t>(d4 >> 26); h4 = static_cast<uint32_t>(d4) & 0x3ffffffu;
        h0 += c * 5u; c = h0 >> 26; h0 &= 0x3ffffffu;
        h1 += c;

        m += 16;
        bytes -= 16;
    }

    st.h[0] = h0; st.h[1] = h1; st.h[2] = h2; st.h[3] = h3; st.h[4] = h4;
}

void Poly1305Update(Poly1305State& st, const uint8_t* m, size_t bytes) {
    if (!m || bytes == 0) return;
    if (st.leftover > 0) {
        size_t want = 16 - st.leftover;
        if (want > bytes) want = bytes;
        std::memcpy(st.buf + st.leftover, m, want);
        bytes -= want;
        m += want;
        st.leftover += want;
        if (st.leftover < 16) return;
        Poly1305Blocks(st, st.buf, 16, false);
        st.leftover = 0;
    }
    if (bytes >= 16) {
        size_t want = bytes & ~size_t(15);
        Poly1305Blocks(st, m, want, false);
        m += want;
        bytes -= want;
    }
    if (bytes > 0) {
        std::memcpy(st.buf + st.leftover, m, bytes);
        st.leftover += bytes;
    }
}

void Poly1305Finish(Poly1305State& st, uint8_t mac[16]) {
    if (st.leftover > 0) {
        size_t i = st.leftover;
        st.buf[i++] = 1;
        while (i < 16) st.buf[i++] = 0;
        Poly1305Blocks(st, st.buf, 16, true);
    }

    uint32_t h0 = st.h[0], h1 = st.h[1], h2 = st.h[2], h3 = st.h[3], h4 = st.h[4];
    uint32_t c;
    c = h1 >> 26; h1 &= 0x3ffffffu;
    h2 += c; c = h2 >> 26; h2 &= 0x3ffffffu;
    h3 += c; c = h3 >> 26; h3 &= 0x3ffffffu;
    h4 += c; c = h4 >> 26; h4 &= 0x3ffffffu;
    h0 += c * 5u; c = h0 >> 26; h0 &= 0x3ffffffu;
    h1 += c;

    // Compute h + -p
    uint32_t g0 = h0 + 5u; c = g0 >> 26; g0 &= 0x3ffffffu;
    uint32_t g1 = h1 + c;  c = g1 >> 26; g1 &= 0x3ffffffu;
    uint32_t g2 = h2 + c;  c = g2 >> 26; g2 &= 0x3ffffffu;
    uint32_t g3 = h3 + c;  c = g3 >> 26; g3 &= 0x3ffffffu;
    uint32_t g4 = h4 + c - (1u << 26);

    // Select h if h < p, or g if h >= p
    uint32_t mask = (g4 >> 31) - 1u;
    g0 &= mask; g1 &= mask; g2 &= mask; g3 &= mask; g4 &= mask;
    mask = ~mask;
    h0 = (h0 & mask) | g0;
    h1 = (h1 & mask) | g1;
    h2 = (h2 & mask) | g2;
    h3 = (h3 & mask) | g3;
    h4 = (h4 & mask) | g4;

    // h = h % 2^128
    h0 = ((h0)       | (h1 << 26)) & 0xffffffffu;
    h1 = ((h1 >> 6)  | (h2 << 20)) & 0xffffffffu;
    h2 = ((h2 >> 12) | (h3 << 14)) & 0xffffffffu;
    h3 = ((h3 >> 18) | (h4 << 8))  & 0xffffffffu;

    // mac = (h + pad) % 2^128
    uint64_t f;
    f = static_cast<uint64_t>(h0) + st.pad[0];            h0 = static_cast<uint32_t>(f);
    f = static_cast<uint64_t>(h1) + st.pad[1] + (f >> 32); h1 = static_cast<uint32_t>(f);
    f = static_cast<uint64_t>(h2) + st.pad[2] + (f >> 32); h2 = static_cast<uint32_t>(f);
    f = static_cast<uint64_t>(h3) + st.pad[3] + (f >> 32); h3 = static_cast<uint32_t>(f);

    StoreLE32(mac + 0, h0);
    StoreLE32(mac + 4, h1);
    StoreLE32(mac + 8, h2);
    StoreLE32(mac + 12, h3);
    std::memset(&st, 0, sizeof(st));
}

void ComputeAeadTag(const uint8_t key[32], const uint8_t nonce[12],
                    const uint8_t* aad, size_t aadLen,
                    const uint8_t* ct, size_t ctLen,
                    uint8_t outTag[16]) {
    uint8_t otkBlock[64];
    ChaCha20Block(key, 0u, nonce, otkBlock);

    Poly1305State poly;
    Poly1305Init(poly, otkBlock);
    std::memset(otkBlock, 0, sizeof(otkBlock));

    static constexpr uint8_t kZeros[16] = {0};
    if (aad && aadLen > 0) {
        Poly1305Update(poly, aad, aadLen);
        size_t pad = (16 - (aadLen % 16)) % 16;
        if (pad > 0) Poly1305Update(poly, kZeros, pad);
    }
    if (ct && ctLen > 0) {
        Poly1305Update(poly, ct, ctLen);
        size_t pad = (16 - (ctLen % 16)) % 16;
        if (pad > 0) Poly1305Update(poly, kZeros, pad);
    }
    uint8_t lens[16];
    StoreLE64(lens + 0, static_cast<uint64_t>(aadLen));
    StoreLE64(lens + 8, static_cast<uint64_t>(ctLen));
    Poly1305Update(poly, lens, 16);
    Poly1305Finish(poly, outTag);
}

bool ConstantTimeEqual(const uint8_t* a, const uint8_t* b, size_t len) {
    uint8_t diff = 0;
    for (size_t i = 0; i < len; ++i) {
        diff |= static_cast<uint8_t>(a[i] ^ b[i]);
    }
    return diff == 0;
}

} // namespace

void Seal(const uint8_t key[kKeySize],
          const uint8_t nonce[kNonceSize],
          const uint8_t* aad, size_t aadLen,
          const uint8_t* plaintext, size_t ptLen,
          std::vector<uint8_t>& outCiphertext,
          uint8_t outTag[kTagSize]) {
    outCiphertext.resize(ptLen);
    if (ptLen > 0 && plaintext) {
        ChaCha20Xor(key, 1u, nonce, plaintext, outCiphertext.data(), ptLen);
    }
    ComputeAeadTag(key, nonce, aad, aadLen, outCiphertext.data(), ptLen, outTag);
}

bool Open(const uint8_t key[kKeySize],
          const uint8_t nonce[kNonceSize],
          const uint8_t* aad, size_t aadLen,
          const uint8_t* ciphertext, size_t ctLen,
          const uint8_t tag[kTagSize],
          std::vector<uint8_t>& outPlaintext) {
    uint8_t expected[kTagSize];
    ComputeAeadTag(key, nonce, aad, aadLen, ciphertext, ctLen, expected);
    if (!ConstantTimeEqual(expected, tag, kTagSize)) {
        outPlaintext.clear();
        return false;
    }
    outPlaintext.resize(ctLen);
    if (ctLen > 0 && ciphertext) {
        ChaCha20Xor(key, 1u, nonce, ciphertext, outPlaintext.data(), ctLen);
    }
    return true;
}

void FillRandomBytes(uint8_t* out, size_t len) {
    std::random_device rd;
    size_t i = 0;
    while (i < len) {
        uint32_t v = rd();
        for (int b = 0; b < 4 && i < len; ++b, ++i) {
            out[i] = static_cast<uint8_t>((v >> (8 * b)) & 0xFFu);
        }
    }
}

void DeriveDataPackKey(uint8_t outKey[kKeySize]) {
    // Split XOR/rotate-masked key shards (matches tools/pack_release.py; never stored as plaintext string)
    static constexpr uint8_t kShardA[32] = {
        0x4A, 0x91, 0x2F, 0xE3, 0x67, 0x18, 0xC4, 0x5B,
        0x8E, 0x33, 0xA9, 0x0D, 0xF2, 0x74, 0x1B, 0x6C,
        0xD5, 0x42, 0x9E, 0x07, 0x83, 0xBA, 0x26, 0x51,
        0xEC, 0x19, 0x70, 0xAF, 0x38, 0xC1, 0x54, 0x9B
    };
    static constexpr uint8_t kShardB[32] = {
        0x21, 0xD4, 0x7A, 0x19, 0xB3, 0x6E, 0x05, 0x8C,
        0x47, 0xF1, 0x22, 0x9A, 0x3D, 0x88, 0xC6, 0x13,
        0x59, 0xE0, 0x4B, 0x72, 0x1F, 0xA4, 0x69, 0x30,
        0x85, 0xDE, 0x03, 0x4E, 0x97, 0x2C, 0xF8, 0x61
    };
    for (size_t i = 0; i < kKeySize; ++i) {
        uint8_t mixed = static_cast<uint8_t>(kShardA[i] ^ kShardB[(i * 7u + 3u) & 31u]);
        outKey[i] = static_cast<uint8_t>(((mixed << 3) | (mixed >> 5)) ^ static_cast<uint8_t>((i * 0x5Bu + 0xA5u) & 0xFFu));
    }
}

void DeriveSaveFileKey(uint8_t outKey[kKeySize]) {
    uint8_t base[kKeySize];
    DeriveDataPackKey(base);
    // Domain-separate save encryption key from data.pak key via ChaCha20 one-block KDF
    static constexpr uint8_t kSaveDomainNonce[12] = {
        0x4A, 0x42, 0x53, 0x56, 0x2D, 0x53, 0x41, 0x56, 0x45, 0x2D, 0x56, 0x31
    };
    uint8_t block[64];
    ChaCha20Block(base, 0x53415645u, kSaveDomainNonce, block);
    std::memcpy(outKey, block, kKeySize);
    std::memset(base, 0, sizeof(base));
    std::memset(block, 0, sizeof(block));
}

bool SelfTestRFC8439() {
    // Official RFC 8439 Section 2.8.2 test vector
    static constexpr uint8_t kKey[32] = {
        0x80,0x81,0x82,0x83,0x84,0x85,0x86,0x87,0x88,0x89,0x8a,0x8b,0x8c,0x8d,0x8e,0x8f,
        0x90,0x91,0x92,0x93,0x94,0x95,0x96,0x97,0x98,0x99,0x9a,0x9b,0x9c,0x9d,0x9e,0x9f
    };
    static constexpr uint8_t kNonce[12] = {
        0x07,0x00,0x00,0x00,0x40,0x41,0x42,0x43,0x44,0x45,0x46,0x47
    };
    static constexpr uint8_t kAad[12] = {
        0x50,0x51,0x52,0x53,0xc0,0xc1,0xc2,0xc3,0xc4,0xc5,0xc6,0xc7
    };
    static const char kPlain[] =
        "Ladies and Gentlemen of the class of '99: If I could offer you only one tip for the future, sunscreen would be it.";
    static constexpr uint8_t kExpectedCt[114] = {
        0xd3,0x1a,0x8d,0x34,0x64,0x8e,0x60,0xdb,0x7b,0x86,0xaf,0xbc,0x53,0xef,0x7e,0xc2,
        0xa4,0xad,0xed,0x51,0x29,0x6e,0x08,0xfe,0xa9,0xe2,0xb5,0xa7,0x36,0xee,0x62,0xd6,
        0x3d,0xbe,0xa4,0x5e,0x8c,0xa9,0x67,0x12,0x82,0xfa,0xfb,0x69,0xda,0x92,0x72,0x8b,
        0x1a,0x71,0xde,0x0a,0x9e,0x06,0x0b,0x29,0x05,0xd6,0xa5,0xb6,0x7e,0xcd,0x3b,0x36,
        0x92,0xdd,0xbd,0x7f,0x2d,0x77,0x8b,0x8c,0x98,0x03,0xae,0xe3,0x28,0x09,0x1b,0x58,
        0xfa,0xb3,0x24,0xe4,0xfa,0xd6,0x75,0x94,0x55,0x85,0x80,0x8b,0x48,0x31,0xd7,0xbc,
        0x3f,0xf4,0xde,0xf0,0x8e,0x4b,0x7a,0x9d,0xe5,0x76,0xd2,0x65,0x86,0xce,0xc6,0x4b,
        0x61,0x16
    };
    static constexpr uint8_t kExpectedTag[16] = {
        0x1a,0xe1,0x0b,0x59,0x4f,0x09,0xe2,0x6a,0x7e,0x90,0x2e,0xcb,0xd0,0x60,0x06,0x91
    };

    const size_t ptLen = sizeof(kPlain) - 1;
    std::vector<uint8_t> ct;
    uint8_t tag[kTagSize];
    Seal(kKey, kNonce, kAad, sizeof(kAad), reinterpret_cast<const uint8_t*>(kPlain), ptLen, ct, tag);
    if (ct.size() != sizeof(kExpectedCt) ||
        std::memcmp(ct.data(), kExpectedCt, sizeof(kExpectedCt)) != 0 ||
        std::memcmp(tag, kExpectedTag, sizeof(kExpectedTag)) != 0) {
        return false;
    }

    std::vector<uint8_t> pt;
    if (!Open(kKey, kNonce, kAad, sizeof(kAad), ct.data(), ct.size(), tag, pt) ||
        pt.size() != ptLen || std::memcmp(pt.data(), kPlain, ptLen) != 0) {
        return false;
    }

    // Tamper 1 bit -> Open MUST reject
    ct[10] ^= 0x01;
    if (Open(kKey, kNonce, kAad, sizeof(kAad), ct.data(), ct.size(), tag, pt)) {
        return false;
    }
    return true;
}

} // namespace CryptoAEAD

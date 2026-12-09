#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace CryptoAEAD {

constexpr size_t kKeySize = 32;
constexpr size_t kNonceSize = 12;
constexpr size_t kTagSize = 16;

// RFC 8439 ChaCha20-Poly1305 AEAD (zero external dependencies).
// Encrypts plaintext into outCiphertext (same length) and computes 16-byte authentication tag.
void Seal(const uint8_t key[kKeySize],
          const uint8_t nonce[kNonceSize],
          const uint8_t* aad, size_t aadLen,
          const uint8_t* plaintext, size_t ptLen,
          std::vector<uint8_t>& outCiphertext,
          uint8_t outTag[kTagSize]);

// Verifies 16-byte Poly1305 tag in constant time; decrypts into outPlaintext ONLY if authentic.
// Returns false (and clears outPlaintext) on any 1-bit tamper or wrong key/nonce/AAD.
bool Open(const uint8_t key[kKeySize],
          const uint8_t nonce[kNonceSize],
          const uint8_t* aad, size_t aadLen,
          const uint8_t* ciphertext, size_t ctLen,
          const uint8_t tag[kTagSize],
          std::vector<uint8_t>& outPlaintext);

// Cryptographically strong random bytes (OS CSPRNG via std::random_device).
void FillRandomBytes(uint8_t* out, size_t len);

// Reconstructs obfuscated domain-separated 32-byte keys at runtime (no contiguous plaintext key in binary).
void DeriveDataPackKey(uint8_t outKey[kKeySize]);
void DeriveSaveFileKey(uint8_t outKey[kKeySize]);

// Verifies implementation against the official RFC 8439 Section 2.8.2 test vector + tamper rejection.
bool SelfTestRFC8439();

} // namespace CryptoAEAD

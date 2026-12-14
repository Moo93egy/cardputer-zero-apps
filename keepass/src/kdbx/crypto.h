// SPDX-License-Identifier: MIT
// Thin wrappers over OpenSSL (hashes, AES, ChaCha20, HMAC) and the reference
// Argon2 implementation, plus a small Salsa20 used by KDBX 3 protected fields.
#pragma once

#include "secure.h"

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>

namespace kdbx::crypto {

using Hash256 = std::array<uint8_t, 32>;
using Hash512 = std::array<uint8_t, 64>;

Hash256 sha256(const void* data, std::size_t size);
Hash256 sha256(std::initializer_list<std::pair<const void*, std::size_t>> parts);
Hash512 sha512(std::initializer_list<std::pair<const void*, std::size_t>> parts);
Hash256 hmac_sha256(const uint8_t* key, std::size_t key_size,
                    std::initializer_list<std::pair<const void*, std::size_t>> parts);

enum class HmacAlgo { Sha1, Sha256, Sha512 };
// Returns the raw MAC, used by TOTP.
Bytes hmac(HmacAlgo algo, const uint8_t* key, std::size_t key_size, const uint8_t* data, std::size_t size);

// Constant-time comparison.
bool equal(const uint8_t* a, const uint8_t* b, std::size_t size);

// AES-KDF: encrypts both 16-byte halves of `key` `rounds` times with AES-256-ECB keyed by `seed`,
// then hashes the result with SHA-256. Returns false on a library error.
bool aes_kdf(const Hash256& key, const uint8_t seed[32], uint64_t rounds, Hash256& out);

// Argon2d / Argon2id (version 0x10 or 0x13). `memory_kib` is in KiB.
enum class Argon2Type { D, ID };
// Returns an empty string on success or an error description.
std::string argon2(Argon2Type type, uint32_t version, const Hash256& password, const Bytes& salt,
                   uint32_t parallelism, uint64_t memory_kib, uint64_t iterations, const Bytes& secret,
                   const Bytes& assoc, Hash256& out);

// AES-256-CBC with PKCS#7 padding. Returns false when the padding or key is wrong.
bool aes256_cbc_decrypt(const uint8_t key[32], const uint8_t iv[16], const uint8_t* in, std::size_t size,
                        SecureBytes& out);

// Stream ciphers used for payload decryption and protected values.
class KeyStream {
public:
    virtual ~KeyStream() = default;
    // XORs `size` bytes of keystream into `data`.
    virtual bool apply(uint8_t* data, std::size_t size) = 0;
};

// ChaCha20 (RFC 7539) with a 12-byte nonce and the block counter starting at 0.
std::unique_ptr<KeyStream> make_chacha20(const uint8_t key[32], const uint8_t nonce[12]);
// Salsa20/20 with an 8-byte nonce.
std::unique_ptr<KeyStream> make_salsa20(const uint8_t key[32], const uint8_t nonce[8]);

// AES-256-CBC with PKCS#7 padding.
bool aes256_cbc_encrypt(const uint8_t key[32], const uint8_t iv[16], const uint8_t* in, std::size_t size,
                        SecureBytes& out);

// Cryptographically secure random bytes (OpenSSL RAND_bytes). Returns false if the RNG fails.
bool random_bytes(uint8_t* out, std::size_t size);

bool base64_decode(std::string_view in, SecureBytes& out);
std::string base64_encode(const uint8_t* data, std::size_t size);
std::string hex_encode(const uint8_t* data, std::size_t size);
// RFC 4648 base32 without padding (for TOTP secrets).
std::string base32_encode(const uint8_t* data, std::size_t size);
bool hex_decode(std::string_view in, SecureBytes& out);
// RFC 4648 base32 (case-insensitive, padding and spaces ignored).
bool base32_decode(std::string_view in, SecureBytes& out);

}  // namespace kdbx::crypto

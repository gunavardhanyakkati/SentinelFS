#pragma once

#include <string>

namespace dfs {
namespace crypto {

// Performs AES-256-GCM encryption
bool aes_gcm_encrypt(const std::string& plaintext, const std::string& key_bytes, const std::string& iv_bytes,
                     std::string& ciphertext, std::string& tag);

// Performs AES-256-GCM decryption
bool aes_gcm_decrypt(const std::string& ciphertext, const std::string& key_bytes, const std::string& iv_bytes,
                     const std::string& tag, std::string& plaintext);

// Helper to derive a 256-bit convergent key from raw chunk data using SHA-256
std::string derive_convergent_key(const std::string& chunk_data);

// Helper to derive a 96-bit (12-byte) IV from the key (and an optional salt) for convergent encryption
std::string derive_convergent_iv(const std::string& key, const std::string& salt);

// Helper to encrypt (wrap) a convergent key using the tenant root key
// Returns wrapped key payload: wrap_IV (12 bytes) + wrap_Tag (16 bytes) + wrapped_key_ciphertext (32 bytes)
bool wrap_key(const std::string& key, const std::string& tenant_root_key, std::string& wrapped_key);

// Helper to decrypt (unwrap) a convergent key using the tenant root key
bool unwrap_key(const std::string& wrapped_key, const std::string& tenant_root_key, std::string& key);

// Helper to convert binary string to hex
std::string to_hex(const std::string& data);

// Helper to convert hex string to binary
std::string from_hex(const std::string& hex);

}  // namespace crypto
}  // namespace dfs

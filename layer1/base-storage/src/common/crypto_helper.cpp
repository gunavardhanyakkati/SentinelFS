#include "common/crypto_helper.h"

#include <openssl/evp.h>
#include <openssl/sha.h>
#include <openssl/rand.h>
#include <iomanip>
#include <sstream>
#include <vector>
#include <cstring>
#include <iostream>

namespace dfs {
namespace crypto {

bool aes_gcm_encrypt(const std::string& plaintext, const std::string& key_bytes, const std::string& iv_bytes,
                     std::string& ciphertext, std::string& tag) {
    if (key_bytes.size() != 32 || iv_bytes.size() != 12) {
        return false;
    }

    EVP_CIPHER_CTX* ctx = EVP_CIPHER_CTX_new();
    if (!ctx) return false;

    if (EVP_EncryptInit_ex(ctx, EVP_aes_256_gcm(), NULL, NULL, NULL) != 1) {
        EVP_CIPHER_CTX_free(ctx);
        return false;
    }

    if (EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_IVLEN, iv_bytes.size(), NULL) != 1) {
        EVP_CIPHER_CTX_free(ctx);
        return false;
    }

    if (EVP_EncryptInit_ex(ctx, NULL, NULL, reinterpret_cast<const unsigned char*>(key_bytes.data()),
                           reinterpret_cast<const unsigned char*>(iv_bytes.data())) != 1) {
        EVP_CIPHER_CTX_free(ctx);
        return false;
    }

    ciphertext.resize(plaintext.size());
    int len = 0;
    if (EVP_EncryptUpdate(ctx, reinterpret_cast<unsigned char*>(&ciphertext[0]), &len,
                          reinterpret_cast<const unsigned char*>(plaintext.data()), plaintext.size()) != 1) {
        EVP_CIPHER_CTX_free(ctx);
        return false;
    }

    int final_len = 0;
    if (EVP_EncryptFinal_ex(ctx, NULL, &final_len) != 1) {
        EVP_CIPHER_CTX_free(ctx);
        return false;
    }

    tag.resize(16);
    if (EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_GET_TAG, 16, &tag[0]) != 1) {
        EVP_CIPHER_CTX_free(ctx);
        return false;
    }

    EVP_CIPHER_CTX_free(ctx);
    return true;
}

bool aes_gcm_decrypt(const std::string& ciphertext, const std::string& key_bytes, const std::string& iv_bytes,
                     const std::string& tag, std::string& plaintext) {
    if (key_bytes.size() != 32 || iv_bytes.size() != 12 || tag.size() != 16) {
        return false;
    }

    EVP_CIPHER_CTX* ctx = EVP_CIPHER_CTX_new();
    if (!ctx) return false;

    if (EVP_DecryptInit_ex(ctx, EVP_aes_256_gcm(), NULL, NULL, NULL) != 1) {
        EVP_CIPHER_CTX_free(ctx);
        return false;
    }

    if (EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_IVLEN, iv_bytes.size(), NULL) != 1) {
        EVP_CIPHER_CTX_free(ctx);
        return false;
    }

    if (EVP_DecryptInit_ex(ctx, NULL, NULL, reinterpret_cast<const unsigned char*>(key_bytes.data()),
                           reinterpret_cast<const unsigned char*>(iv_bytes.data())) != 1) {
        EVP_CIPHER_CTX_free(ctx);
        return false;
    }

    plaintext.resize(ciphertext.size());
    int len = 0;
    if (EVP_DecryptUpdate(ctx, reinterpret_cast<unsigned char*>(&plaintext[0]), &len,
                          reinterpret_cast<const unsigned char*>(ciphertext.data()), ciphertext.size()) != 1) {
        EVP_CIPHER_CTX_free(ctx);
        return false;
    }

    if (EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_TAG, 16, const_cast<char*>(tag.data())) != 1) {
        EVP_CIPHER_CTX_free(ctx);
        return false;
    }

    int final_len = 0;
    int ret = EVP_DecryptFinal_ex(ctx, NULL, &final_len);

    EVP_CIPHER_CTX_free(ctx);
    return ret > 0;
}

std::string derive_convergent_key(const std::string& chunk_data) {
    unsigned char hash[SHA256_DIGEST_LENGTH];
    SHA256(reinterpret_cast<const unsigned char*>(chunk_data.data()), chunk_data.size(), hash);
    return std::string(reinterpret_cast<char*>(hash), SHA256_DIGEST_LENGTH);
}

std::string derive_convergent_iv(const std::string& key, const std::string& salt) {
    std::string input = key + salt;
    unsigned char hash[SHA256_DIGEST_LENGTH];
    SHA256(reinterpret_cast<const unsigned char*>(input.data()), input.size(), hash);
    // Return first 12 bytes as the IV
    return std::string(reinterpret_cast<char*>(hash), 12);
}

bool wrap_key(const std::string& key, const std::string& tenant_root_key, std::string& wrapped_key) {
    if (key.size() != 32 || tenant_root_key.size() != 32) {
        return false;
    }

    unsigned char iv[12];
    if (RAND_bytes(iv, sizeof(iv)) != 1) {
        return false;
    }
    std::string iv_bytes(reinterpret_cast<char*>(iv), 12);

    std::string ciphertext;
    std::string tag;
    if (!aes_gcm_encrypt(key, tenant_root_key, iv_bytes, ciphertext, tag)) {
        return false;
    }

    wrapped_key = iv_bytes + tag + ciphertext;
    return true;
}

bool unwrap_key(const std::string& wrapped_key, const std::string& tenant_root_key, std::string& key) {
    if (wrapped_key.size() != 60 || tenant_root_key.size() != 32) {
        return false;
    }

    std::string iv_bytes = wrapped_key.substr(0, 12);
    std::string tag = wrapped_key.substr(12, 16);
    std::string ciphertext = wrapped_key.substr(28, 32);

    return aes_gcm_decrypt(ciphertext, tenant_root_key, iv_bytes, tag, key);
}

std::string to_hex(const std::string& data) {
    std::ostringstream oss;
    for (unsigned char c : data) {
        oss << std::hex << std::setw(2) << std::setfill('0') << static_cast<int>(c);
    }
    return oss.str();
}

std::string from_hex(const std::string& hex) {
    std::string result;
    result.reserve(hex.size() / 2);
    for (size_t i = 0; i < hex.size(); i += 2) {
        std::string byte_str = hex.substr(i, 2);
        char byte = static_cast<char>(std::stoi(byte_str, nullptr, 16));
        result.push_back(byte);
    }
    return result;
}

}  // namespace crypto
}  // namespace dfs

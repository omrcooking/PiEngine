#include "Core/CryptoToolkit.hpp"

#include "mbedtls/base64.h"
#include "mbedtls/sha256.h"

namespace Pi {

std::string CryptoToolkit::Sha256Hex(const void* data, size_t size) {
    unsigned char hash[32]{};
    const unsigned char* ptr = static_cast<const unsigned char*>(data ? data : "");
    mbedtls_sha256(ptr, data ? size : 0, hash, 0);

    static const char* kHex = "0123456789abcdef";
    std::string out(64, '0');
    for (int i = 0; i < 32; ++i) {
        out[i * 2] = kHex[(hash[i] >> 4) & 0xF];
        out[i * 2 + 1] = kHex[hash[i] & 0xF];
    }
    return out;
}

std::string CryptoToolkit::Sha256StringHex(const std::string& text) {
    return Sha256Hex(text.data(), text.size());
}

bool CryptoToolkit::Base64Encode(const std::vector<uint8_t>& src, std::string& outB64) {
    outB64.clear();
    size_t needed = 0;
    mbedtls_base64_encode(nullptr, 0, &needed, src.data(), src.size());
    if (needed == 0) return false;
    outB64.resize(needed);
    size_t written = 0;
    if (mbedtls_base64_encode(
            reinterpret_cast<unsigned char*>(outB64.data()), outB64.size(), &written,
            src.data(), src.size()) != 0) {
        outB64.clear();
        return false;
    }
    outB64.resize(written);
    return true;
}

bool CryptoToolkit::Base64Decode(const std::string& b64, std::vector<uint8_t>& outDst) {
    outDst.clear();
    size_t needed = 0;
    const unsigned char* srcPtr = reinterpret_cast<const unsigned char*>(b64.data());
    const int probe = mbedtls_base64_decode(nullptr, 0, &needed, srcPtr, b64.size());
    if (probe != MBEDTLS_ERR_BASE64_BUFFER_TOO_SMALL && probe != 0) return false;
    if (needed == 0) return true;
    outDst.resize(needed);
    size_t written = 0;
    if (mbedtls_base64_decode(outDst.data(), outDst.size(), &written, srcPtr, b64.size()) != 0) {
        outDst.clear();
        return false;
    }
    outDst.resize(written);
    return true;
}

} // namespace Pi

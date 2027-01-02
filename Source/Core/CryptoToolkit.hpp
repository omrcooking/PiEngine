#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace Pi {

// Phase 5: Cross-platform crypto backed by mbed TLS v3.6.2 (mbedcrypto).
class CryptoToolkit {
public:
    static std::string Sha256Hex(const void* data, size_t size);
    static std::string Sha256StringHex(const std::string& text);

    static bool Base64Encode(const std::vector<uint8_t>& src, std::string& outB64);
    static bool Base64Decode(const std::string& b64, std::vector<uint8_t>& outDst);
};

} // namespace Pi

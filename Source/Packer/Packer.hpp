#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace Pi {

enum class PakCompression : uint8_t {
    Store = 0,
    ZlibDeflate = 1
};

struct PakEntryInfo {
    std::string virtualPath;
    uint64_t offset = 0;
    uint64_t uncompressedSize = 0;
    uint64_t compressedSize = 0;
    PakCompression compression = PakCompression::Store;
    uint32_t crc32 = 0;
};

struct PakInputFile {
    std::string diskPath;
    std::string virtualPath;
};

class Packer {
public:
    static uint32_t ComputeCrc32(const uint8_t* data, size_t size);

    static bool PackFiles(
        const std::vector<PakInputFile>& inputs,
        const std::string& outputPakPath,
        std::string& outError,
        int compressionLevel = -1 /* Z_DEFAULT_COMPRESSION */);

    static bool ListArchive(
        const std::string& pakPath,
        std::vector<PakEntryInfo>& outEntries,
        std::string& outError);

    static bool UnpackArchive(
        const std::string& pakPath,
        const std::string& destinationDir,
        std::string& outError);
};

} // namespace Pi

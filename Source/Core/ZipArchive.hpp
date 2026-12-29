#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace Pi {

struct ZipEntryInfo {
    std::string name;
    uint16_t compressionMethod = 0; // 0 = Store, 8 = Deflate
    uint64_t compressedSize = 0;
    uint64_t uncompressedSize = 0;
    bool isDirectory = false;
};

class ZipArchive {
public:
    static bool ListEntries(
        const std::string& zipPath,
        std::vector<ZipEntryInfo>& outEntries,
        std::string& outError);

    static bool ExtractToDirectory(
        const std::string& zipPath,
        const std::string& outputDir,
        std::vector<std::string>& outExtractedFiles,
        std::string& outError);

    static bool CreateZipFromFiles(
        const std::string& zipPath,
        const std::vector<std::pair<std::string, std::vector<uint8_t>>>& entries,
        std::string& outError);
};

} // namespace Pi

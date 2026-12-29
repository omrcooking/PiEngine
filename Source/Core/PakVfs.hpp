#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace Pi {

struct PakSourceItem {
    std::string virtualPath;
    std::string diskPath;
    std::vector<uint8_t> memoryBytes;
    bool useMemory = false;
};

class PakVfs {
public:
    static PakVfs& Instance();

    // Builds an AES-256-GCM + zlib encrypted PIPK v3 archive.
    // Both entry payloads AND the entire entry table (filenames, sizes, offsets) are encrypted.
    static bool WriteEncryptedPak(
        const std::vector<PakSourceItem>& items,
        const std::string& outputPakPath,
        std::string& outError,
        int compressionLevel = 6);

    bool MountPak(const std::string& pakPath, std::string& outError);
    uint32_t MountDirectoryPaks(const std::string& dirPath);
    void UnmountAll();

    bool HasMountedPaks() const;
    bool Exists(const std::string& virtualPath) const;
    bool ReadFile(const std::string& virtualPath, std::vector<uint8_t>& outBytes, std::string& outError) const;
    uint32_t EntryCount() const;

    // Checks mounted encrypted .pak archives first; falls back to disk if not found in any .pak.
    static bool ReadFileOrDisk(const std::string& path, std::vector<uint8_t>& outBytes, std::string& outError);
    static bool ReadTextOrDisk(const std::string& path, std::string& outText, std::string& outError);

    static std::string NormalizePath(const std::string& path);

private:
    PakVfs();
    ~PakVfs();
    PakVfs(const PakVfs&) = delete;
    PakVfs& operator=(const PakVfs&) = delete;

    struct Impl;
    Impl* impl_ = nullptr;
};

} // namespace Pi

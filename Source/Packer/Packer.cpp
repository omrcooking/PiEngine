#include "Packer/Packer.hpp"

#include <zlib.h>

#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>

namespace Pi {

namespace {

constexpr uint32_t kPakMagic = 0x4B504950u; // "PIPK" little-endian
constexpr uint32_t kPakVersionV1 = 1u;
constexpr uint32_t kPakVersionV2 = 2u;

template <typename T>
void WriteVal(std::ostream& os, const T& value) {
    os.write(reinterpret_cast<const char*>(&value), sizeof(T));
}

template <typename T>
bool ReadVal(std::istream& is, T& value) {
    is.read(reinterpret_cast<char*>(&value), sizeof(T));
    return static_cast<bool>(is);
}

std::string NormalizeVirtualPath(std::string path) {
    std::replace(path.begin(), path.end(), '\\', '/');
    while (!path.empty() && path.front() == '/') {
        path.erase(path.begin());
    }
    return path;
}

bool IsSafeRelativePath(const std::string& path) {
    if (path.empty() || path.find(':') != std::string::npos || path.front() == '/' || path.front() == '\\') {
        return false;
    }
    std::filesystem::path p(path);
    if (p.is_absolute()) {
        return false;
    }
    for (const auto& part : p) {
        if (part == "..") {
            return false;
        }
    }
    return true;
}

bool WriteArchiveFromPayloads(
    const std::vector<std::pair<std::string, std::vector<uint8_t>>>& entries,
    const std::string& outputPakPath,
    int compressionLevel,
    std::string& outError) {
    namespace fs = std::filesystem;

    const fs::path outPath(outputPakPath);
    if (outPath.has_parent_path()) {
        std::error_code ec;
        fs::create_directories(outPath.parent_path(), ec);
        if (ec) {
            outError = "Failed to create output directory: " + ec.message();
            return false;
        }
    }

    std::ofstream out(outputPakPath, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) {
        outError = "Failed to open archive for writing: " + outputPakPath;
        return false;
    }

    const uint32_t entryCount = static_cast<uint32_t>(entries.size());
    uint64_t tableOffset = 0;

    WriteVal(out, kPakMagic);
    WriteVal(out, kPakVersionV2);
    WriteVal(out, entryCount);
    WriteVal(out, tableOffset);

    std::vector<PakEntryInfo> table;
    table.reserve(entries.size());

    const int level = (compressionLevel < 0) ? Z_DEFAULT_COMPRESSION : std::clamp(compressionLevel, 0, 9);

    for (const auto& [rawName, rawData] : entries) {
        const std::string virtualName = NormalizeVirtualPath(rawName);
        if (!IsSafeRelativePath(virtualName)) {
            outError = "Unsafe virtual entry path in archive: " + rawName;
            return false;
        }

        PakEntryInfo info;
        info.virtualPath = virtualName;
        info.offset = static_cast<uint64_t>(out.tellp());
        info.uncompressedSize = static_cast<uint64_t>(rawData.size());
        info.crc32 = Packer::ComputeCrc32(rawData.data(), rawData.size());
        info.compression = PakCompression::Store;

        const uint8_t* writePtr = rawData.data();
        size_t writeSize = rawData.size();
        std::vector<uint8_t> compressedBuf;

        if (!rawData.empty() && level != 0) {
            uLongf bound = compressBound(static_cast<uLong>(rawData.size()));
            compressedBuf.resize(static_cast<size_t>(bound));
            const int zres = compress2(
                compressedBuf.data(),
                &bound,
                rawData.data(),
                static_cast<uLong>(rawData.size()),
                level);
            if (zres == Z_OK && bound < rawData.size()) {
                compressedBuf.resize(static_cast<size_t>(bound));
                writePtr = compressedBuf.data();
                writeSize = compressedBuf.size();
                info.compression = PakCompression::ZlibDeflate;
            }
        }

        info.compressedSize = static_cast<uint64_t>(writeSize);
        if (writeSize > 0) {
            out.write(reinterpret_cast<const char*>(writePtr), static_cast<std::streamsize>(writeSize));
        }
        table.push_back(std::move(info));
    }

    tableOffset = static_cast<uint64_t>(out.tellp());
    for (const PakEntryInfo& info : table) {
        const uint32_t pathLen = static_cast<uint32_t>(info.virtualPath.size());
        const uint8_t methodByte = static_cast<uint8_t>(info.compression);
        WriteVal(out, pathLen);
        out.write(info.virtualPath.data(), pathLen);
        WriteVal(out, info.offset);
        WriteVal(out, info.uncompressedSize);
        WriteVal(out, info.compressedSize);
        WriteVal(out, methodByte);
        WriteVal(out, info.crc32);
    }

    out.seekp(12, std::ios::beg);
    WriteVal(out, tableOffset);

    if (!out.good()) {
        outError = "I/O error while finalizing archive: " + outputPakPath;
        return false;
    }
    return true;
}

} // namespace

uint32_t Packer::ComputeCrc32(const uint8_t* data, size_t size) {
    uLong crc = crc32(0L, Z_NULL, 0);
    if (data && size > 0) {
        crc = crc32(crc, data, static_cast<uInt>(size));
    }
    return static_cast<uint32_t>(crc);
}

bool Packer::PackFiles(
    const std::vector<PakInputFile>& inputs,
    const std::string& outputPakPath,
    std::string& outError,
    int compressionLevel) {
    if (inputs.empty()) {
        outError = "No input files provided to packer.";
        return false;
    }

    std::vector<std::pair<std::string, std::vector<uint8_t>>> payloads;
    payloads.reserve(inputs.size());

    for (const PakInputFile& input : inputs) {
        std::ifstream in(input.diskPath, std::ios::binary | std::ios::ate);
        if (!in.is_open()) {
            outError = "Failed to open input file: " + input.diskPath;
            return false;
        }
        const std::streamsize fileSize = in.tellg();
        if (fileSize < 0) {
            outError = "Failed to determine file size: " + input.diskPath;
            return false;
        }
        in.seekg(0, std::ios::beg);

        std::vector<uint8_t> bytes(static_cast<size_t>(fileSize));
        if (fileSize > 0 && !in.read(reinterpret_cast<char*>(bytes.data()), fileSize)) {
            outError = "Failed to read input file: " + input.diskPath;
            return false;
        }

        const std::string virtualPath = input.virtualPath.empty()
            ? std::filesystem::path(input.diskPath).filename().string()
            : input.virtualPath;
        payloads.emplace_back(virtualPath, std::move(bytes));
    }

    return WriteArchiveFromPayloads(payloads, outputPakPath, compressionLevel, outError);
}

bool Packer::ListArchive(
    const std::string& pakPath,
    std::vector<PakEntryInfo>& outEntries,
    std::string& outError) {
    outEntries.clear();

    std::ifstream in(pakPath, std::ios::binary);
    if (!in.is_open()) {
        outError = "Failed to open archive: " + pakPath;
        return false;
    }

    uint32_t magic = 0;
    uint32_t version = 0;
    uint32_t count = 0;
    uint64_t tableOffset = 0;
    if (!ReadVal(in, magic) || !ReadVal(in, version) || !ReadVal(in, count) || !ReadVal(in, tableOffset)) {
        outError = "Archive header is truncated.";
        return false;
    }
    if (magic != kPakMagic) {
        outError = "Invalid archive signature (expected PIPK).";
        return false;
    }
    if (version != kPakVersionV1 && version != kPakVersionV2) {
        outError = "Unsupported archive version: " + std::to_string(version);
        return false;
    }
    if (count > 100000u) {
        outError = "Archive entry count exceeds limit.";
        return false;
    }

    in.seekg(static_cast<std::streamoff>(tableOffset), std::ios::beg);
    if (!in.good()) {
        outError = "Failed to seek to archive table.";
        return false;
    }

    outEntries.reserve(count);
    for (uint32_t i = 0; i < count; ++i) {
        uint32_t pathLen = 0;
        if (!ReadVal(in, pathLen) || pathLen == 0 || pathLen > 4096u) {
            outError = "Invalid entry path length at index " + std::to_string(i);
            return false;
        }
        PakEntryInfo info;
        info.virtualPath.resize(pathLen);
        if (!in.read(info.virtualPath.data(), pathLen) || !ReadVal(in, info.offset)) {
            outError = "Truncated entry record at index " + std::to_string(i);
            return false;
        }

        if (version == kPakVersionV1) {
            uint64_t size = 0;
            if (!ReadVal(in, size) || !ReadVal(in, info.crc32)) {
                outError = "Truncated v1 entry record at index " + std::to_string(i);
                return false;
            }
            info.uncompressedSize = size;
            info.compressedSize = size;
            info.compression = PakCompression::Store;
        } else {
            uint8_t methodByte = 0;
            if (!ReadVal(in, info.uncompressedSize) ||
                !ReadVal(in, info.compressedSize) ||
                !ReadVal(in, methodByte) ||
                !ReadVal(in, info.crc32)) {
                outError = "Truncated v2 entry record at index " + std::to_string(i);
                return false;
            }
            if (methodByte > static_cast<uint8_t>(PakCompression::ZlibDeflate)) {
                outError = "Unknown compression method in archive: " + std::to_string(methodByte);
                return false;
            }
            info.compression = static_cast<PakCompression>(methodByte);
        }
        outEntries.push_back(std::move(info));
    }
    return true;
}

bool Packer::UnpackArchive(
    const std::string& pakPath,
    const std::string& destinationDir,
    std::string& outError) {
    namespace fs = std::filesystem;

    std::vector<PakEntryInfo> entries;
    if (!ListArchive(pakPath, entries, outError)) {
        return false;
    }

    std::ifstream in(pakPath, std::ios::binary | std::ios::ate);
    if (!in.is_open()) {
        outError = "Failed to reopen archive for extraction: " + pakPath;
        return false;
    }
    const auto endPos = in.tellg();
    const uint64_t pakFileSize = (endPos > 0) ? static_cast<uint64_t>(endPos) : 0ull;
    in.seekg(0, std::ios::beg);

    const fs::path destRoot(destinationDir);
    std::error_code ec;
    fs::create_directories(destRoot, ec);
    if (ec) {
        outError = "Failed to create destination directory: " + ec.message();
        return false;
    }

    constexpr uint64_t kMaxPakEntryBytes = 512ull * 1024ull * 1024ull;
    for (const PakEntryInfo& entry : entries) {
        if (!IsSafeRelativePath(entry.virtualPath)) {
            outError = "Refusing to extract unsafe archive path: " + entry.virtualPath;
            return false;
        }
        if (entry.offset > pakFileSize || entry.compressedSize > pakFileSize - entry.offset ||
            entry.compressedSize > kMaxPakEntryBytes || entry.uncompressedSize > kMaxPakEntryBytes) {
            outError = "Archive entry exceeds safety bounds: " + entry.virtualPath;
            return false;
        }

        in.seekg(static_cast<std::streamoff>(entry.offset), std::ios::beg);
        std::vector<uint8_t> storedBytes(static_cast<size_t>(entry.compressedSize));
        if (entry.compressedSize > 0 &&
            !in.read(reinterpret_cast<char*>(storedBytes.data()), static_cast<std::streamsize>(entry.compressedSize))) {
            outError = "Failed to read archive payload for: " + entry.virtualPath;
            return false;
        }

        std::vector<uint8_t> finalBytes;
        if (entry.compression == PakCompression::ZlibDeflate) {
            finalBytes.resize(static_cast<size_t>(entry.uncompressedSize));
            uLongf destLen = static_cast<uLongf>(entry.uncompressedSize);
            const int zres = uncompress(
                finalBytes.data(),
                &destLen,
                storedBytes.data(),
                static_cast<uLong>(storedBytes.size()));
            if (zres != Z_OK || destLen != entry.uncompressedSize) {
                outError = "zlib decompression failed for: " + entry.virtualPath +
                    " (code " + std::to_string(zres) + ")";
                return false;
            }
        } else {
            finalBytes = std::move(storedBytes);
        }

        const uint32_t actualCrc = ComputeCrc32(finalBytes.data(), finalBytes.size());
        if (actualCrc != entry.crc32) {
            outError = "CRC32 checksum mismatch for: " + entry.virtualPath;
            return false;
        }

        const fs::path targetPath = destRoot / fs::path(entry.virtualPath);
        if (targetPath.has_parent_path()) {
            fs::create_directories(targetPath.parent_path(), ec);
        }

        std::ofstream out(targetPath, std::ios::binary | std::ios::trunc);
        if (!out.is_open()) {
            outError = "Failed to write extracted file: " + targetPath.string();
            return false;
        }
        if (!finalBytes.empty()) {
            out.write(reinterpret_cast<const char*>(finalBytes.data()), static_cast<std::streamsize>(finalBytes.size()));
        }
        if (!out.good()) {
            outError = "I/O error writing extracted file: " + targetPath.string();
            return false;
        }
    }

    return true;
}

} // namespace Pi

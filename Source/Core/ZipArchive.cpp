#include "Core/ZipArchive.hpp"

#include <zlib.h>

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <vector>

namespace Pi {

namespace {

namespace fs = std::filesystem;

constexpr uint32_t kSigLocalHeader   = 0x04034B50u;
constexpr uint32_t kSigCentralDir    = 0x02014B50u;
constexpr uint32_t kSigEocd          = 0x06054B50u;
constexpr uint32_t kSigZip64Eocd     = 0x06064B50u;
constexpr uint32_t kSigZip64Locator  = 0x07064B50u;
constexpr uint16_t kExtraZip64       = 0x0001u;
constexpr uint64_t kMaxSingleFile    = 1024ull * 1024ull * 1024ull; // 1 GB safety cap

fs::path PathFromUtf8(const std::string& s) {
    return fs::path(reinterpret_cast<const char8_t*>(s.c_str()));
}

std::string PathToUtf8(const fs::path& p) {
    const std::u8string u = p.generic_u8string();
    return std::string(reinterpret_cast<const char*>(u.data()), u.size());
}

uint16_t ReadU16(const uint8_t* p) {
    uint16_t v = 0;
    std::memcpy(&v, p, sizeof(v));
    return v;
}

uint32_t ReadU32(const uint8_t* p) {
    uint32_t v = 0;
    std::memcpy(&v, p, sizeof(v));
    return v;
}

uint64_t ReadU64(const uint8_t* p) {
    uint64_t v = 0;
    std::memcpy(&v, p, sizeof(v));
    return v;
}

void AppendU16(std::vector<uint8_t>& buf, uint16_t v) {
    const uint8_t* b = reinterpret_cast<const uint8_t*>(&v);
    buf.insert(buf.end(), b, b + 2);
}

void AppendU32(std::vector<uint8_t>& buf, uint32_t v) {
    const uint8_t* b = reinterpret_cast<const uint8_t*>(&v);
    buf.insert(buf.end(), b, b + 4);
}

bool ShouldSkipMacJunk(const std::string& normalized) {
    if (normalized.rfind("__MACOSX/", 0) == 0 || normalized == "__MACOSX") return true;
    const size_t slash = normalized.find_last_of('/');
    const std::string base = (slash == std::string::npos) ? normalized : normalized.substr(slash + 1);
    if (base == ".DS_Store" || base == "Thumbs.db") return true;
    return false;
}

// Normalizes separators to '/', strips leading slashes, rejects drive letters and '..' segments.
bool SanitizeZipEntryPath(const std::string& rawName, std::string& outSafeRel, bool& outIsDir) {
    outSafeRel.clear();
    outIsDir = false;
    if (rawName.empty()) return false;

    std::string s = rawName;
    for (char& c : s) {
        if (c == '\\') c = '/';
    }
    if (!s.empty() && s.back() == '/') {
        outIsDir = true;
    }

    // Reject Windows drive prefix like C:/ or embedded colon
    if (s.find(':') != std::string::npos) {
        return false;
    }
    // Reject embedded NUL bytes
    if (s.find('\0') != std::string::npos) {
        return false;
    }

    std::string result;
    size_t start = 0;
    while (start <= s.size()) {
        const size_t slash = s.find('/', start);
        const std::string seg = (slash == std::string::npos)
            ? s.substr(start)
            : s.substr(start, slash - start);
        if (seg == "..") {
            return false; // Zip-slip traversal rejected
        }
        if (!seg.empty() && seg != ".") {
            if (!result.empty()) result.push_back('/');
            result += seg;
        }
        if (slash == std::string::npos) break;
        start = slash + 1;
    }
    if (result.empty()) {
        outIsDir = true;
        return true;
    }
    outSafeRel = std::move(result);
    return true;
}

struct CentralDirEntry {
    std::string rawName;
    std::string safeRel;
    uint16_t method = 0;
    uint32_t crc32 = 0;
    uint64_t compSize = 0;
    uint64_t uncompSize = 0;
    uint64_t localHeaderOffset = 0;
    bool isDirectory = false;
};

bool ReadCentralDirectory(
    std::ifstream& in,
    uint64_t fileSize,
    std::vector<CentralDirEntry>& outEntries,
    std::string& outError) {
    outEntries.clear();
    if (fileSize < 22) {
        outError = "ZIP archive is truncated (smaller than EOCD header).";
        return false;
    }

    const uint64_t searchLen = std::min<uint64_t>(fileSize, 65557ull);
    const uint64_t searchStart = fileSize - searchLen;
    std::vector<uint8_t> tail(static_cast<size_t>(searchLen));
    in.seekg(static_cast<std::streamoff>(searchStart), std::ios::beg);
    if (!in.read(reinterpret_cast<char*>(tail.data()), static_cast<std::streamsize>(tail.size()))) {
        outError = "Failed to read ZIP end-of-central-directory.";
        return false;
    }

    int64_t eocdRel = -1;
    for (int64_t i = static_cast<int64_t>(tail.size()) - 22; i >= 0; --i) {
        if (ReadU32(tail.data() + i) == kSigEocd) {
            const uint16_t commentLen = ReadU16(tail.data() + i + 20);
            if (static_cast<size_t>(i) + 22u + commentLen == tail.size()) {
                eocdRel = i;
                break;
            }
        }
    }
    if (eocdRel < 0) {
        outError = "Invalid ZIP archive: End-of-Central-Directory record not found.";
        return false;
    }

    const uint8_t* eocd = tail.data() + eocdRel;
    uint64_t totalEntries = ReadU16(eocd + 10);
    uint64_t cdSize = ReadU32(eocd + 12);
    uint64_t cdOffset = ReadU32(eocd + 16);

    // Handle ZIP64 EOCD locator immediately preceding classic EOCD
    if ((totalEntries == 0xFFFFu || cdSize == 0xFFFFFFFFu || cdOffset == 0xFFFFFFFFu) && eocdRel >= 20) {
        const uint8_t* loc = tail.data() + eocdRel - 20;
        if (ReadU32(loc) == kSigZip64Locator) {
            const uint64_t z64Offset = ReadU64(loc + 8);
            if (z64Offset <= fileSize && 56ull <= fileSize - z64Offset) {
                uint8_t z64[56]{};
                in.seekg(static_cast<std::streamoff>(z64Offset), std::ios::beg);
                if (in.read(reinterpret_cast<char*>(z64), sizeof(z64)) && ReadU32(z64) == kSigZip64Eocd) {
                    totalEntries = ReadU64(z64 + 32);
                    cdSize = ReadU64(z64 + 40);
                    cdOffset = ReadU64(z64 + 48);
                }
            }
        }
    }

    if (cdOffset > fileSize || cdSize > fileSize - cdOffset || cdSize > 256ull * 1024ull * 1024ull) {
        outError = "Corrupt ZIP archive: Central Directory exceeds file bounds.";
        return false;
    }

    std::vector<uint8_t> cd(static_cast<size_t>(cdSize));
    in.seekg(static_cast<std::streamoff>(cdOffset), std::ios::beg);
    if (cdSize > 0 && !in.read(reinterpret_cast<char*>(cd.data()), static_cast<std::streamsize>(cd.size()))) {
        outError = "Failed to read ZIP Central Directory.";
        return false;
    }

    size_t pos = 0;
    uint64_t parsed = 0;
    outEntries.reserve(static_cast<size_t>(std::min<uint64_t>(totalEntries, 65536ull)));
    while (pos + 46 <= cd.size() && parsed < totalEntries) {
        const uint8_t* rec = cd.data() + pos;
        if (ReadU32(rec) != kSigCentralDir) {
            outError = "Corrupt ZIP archive: invalid Central Directory signature.";
            return false;
        }
        const uint16_t method = ReadU16(rec + 10);
        const uint32_t crc = ReadU32(rec + 16);
        uint64_t compSize = ReadU32(rec + 20);
        uint64_t uncompSize = ReadU32(rec + 24);
        const uint16_t nameLen = ReadU16(rec + 28);
        const uint16_t extraLen = ReadU16(rec + 30);
        const uint16_t commentLen = ReadU16(rec + 32);
        uint64_t localOff = ReadU32(rec + 42);

        const size_t recTotal = 46u + nameLen + extraLen + commentLen;
        if (pos + recTotal > cd.size()) {
            outError = "Corrupt ZIP archive: truncated Central Directory entry.";
            return false;
        }

        std::string rawName(reinterpret_cast<const char*>(rec + 46), nameLen);
        const uint8_t* extra = rec + 46 + nameLen;
        size_t epos = 0;
        while (epos + 4 <= extraLen) {
            const uint16_t eid = ReadU16(extra + epos);
            const uint16_t esz = ReadU16(extra + epos + 2);
            epos += 4;
            if (epos + esz > extraLen) break;
            if (eid == kExtraZip64) {
                size_t zpos = 0;
                if (uncompSize == 0xFFFFFFFFu && zpos + 8 <= esz) {
                    uncompSize = ReadU64(extra + epos + zpos); zpos += 8;
                }
                if (compSize == 0xFFFFFFFFu && zpos + 8 <= esz) {
                    compSize = ReadU64(extra + epos + zpos); zpos += 8;
                }
                if (localOff == 0xFFFFFFFFu && zpos + 8 <= esz) {
                    localOff = ReadU64(extra + epos + zpos); zpos += 8;
                }
            }
            epos += esz;
        }

        CentralDirEntry entry;
        entry.rawName = std::move(rawName);
        entry.method = method;
        entry.crc32 = crc;
        entry.compSize = compSize;
        entry.uncompSize = uncompSize;
        entry.localHeaderOffset = localOff;
        entry.isDirectory = (!entry.rawName.empty() && (entry.rawName.back() == '/' || entry.rawName.back() == '\\'));

        outEntries.push_back(std::move(entry));
        pos += recTotal;
        ++parsed;
    }

    return true;
}

bool InflateRaw(
    const uint8_t* src,
    size_t srcSize,
    uint64_t expectedUncompSize,
    std::vector<uint8_t>& outData,
    std::string& outError) {
    outData.clear();
    if (expectedUncompSize > kMaxSingleFile) {
        outError = "ZIP entry exceeds maximum allowed uncompressed size (1 GB).";
        return false;
    }
    if (expectedUncompSize > 0) {
        outData.reserve(static_cast<size_t>(std::min<uint64_t>(expectedUncompSize, 128ull * 1024ull * 1024ull)));
    }

    z_stream zs{};
    if (inflateInit2(&zs, -MAX_WBITS) != Z_OK) {
        outError = "zlib inflateInit2 failed.";
        return false;
    }

    zs.next_in = const_cast<Bytef*>(reinterpret_cast<const Bytef*>(src));
    zs.avail_in = static_cast<uInt>(srcSize);

    std::vector<uint8_t> chunk(65536u);
    int ret = Z_OK;
    do {
        zs.next_out = chunk.data();
        zs.avail_out = static_cast<uInt>(chunk.size());
        ret = inflate(&zs, Z_NO_FLUSH);
        if (ret != Z_OK && ret != Z_STREAM_END) {
            inflateEnd(&zs);
            outError = "zlib inflate failed while extracting ZIP entry.";
            return false;
        }
        const size_t produced = chunk.size() - zs.avail_out;
        if (produced > 0) {
            if (outData.size() + produced > kMaxSingleFile) {
                inflateEnd(&zs);
                outError = "ZIP entry decompressed data exceeds 1 GB safety limit.";
                return false;
            }
            outData.insert(outData.end(), chunk.data(), chunk.data() + produced);
        }
    } while (ret != Z_STREAM_END);

    inflateEnd(&zs);
    return true;
}

bool DeflateRaw(const uint8_t* src, size_t srcSize, std::vector<uint8_t>& outData) {
    outData.clear();
    z_stream zs{};
    if (deflateInit2(&zs, Z_DEFAULT_COMPRESSION, Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY) != Z_OK) {
        return false;
    }
    const uLong bound = deflateBound(&zs, static_cast<uLong>(srcSize));
    outData.resize(bound);
    zs.next_in = const_cast<Bytef*>(reinterpret_cast<const Bytef*>(src));
    zs.avail_in = static_cast<uInt>(srcSize);
    zs.next_out = outData.data();
    zs.avail_out = static_cast<uInt>(outData.size());
    const int ret = deflate(&zs, Z_FINISH);
    const size_t finalSize = static_cast<size_t>(zs.total_out);
    deflateEnd(&zs);
    if (ret != Z_STREAM_END) {
        outData.clear();
        return false;
    }
    outData.resize(finalSize);
    return true;
}

} // namespace

bool ZipArchive::ListEntries(
    const std::string& zipPath,
    std::vector<ZipEntryInfo>& outEntries,
    std::string& outError) {
    outEntries.clear();
    std::error_code ec;
    const fs::path zp = PathFromUtf8(zipPath);
    if (!fs::exists(zp, ec) || fs::is_directory(zp, ec)) {
        outError = "ZIP file does not exist: " + zipPath;
        return false;
    }
    const uint64_t fileSize = static_cast<uint64_t>(fs::file_size(zp, ec));
    if (ec) {
        outError = "Cannot inspect ZIP file size: " + zipPath;
        return false;
    }
    std::ifstream in(zp, std::ios::binary);
    if (!in.is_open()) {
        outError = "Failed to open ZIP file: " + zipPath;
        return false;
    }

    std::vector<CentralDirEntry> cd;
    if (!ReadCentralDirectory(in, fileSize, cd, outError)) {
        return false;
    }

    outEntries.reserve(cd.size());
    for (const auto& e : cd) {
        ZipEntryInfo info;
        info.name = e.rawName;
        info.compressionMethod = e.method;
        info.compressedSize = e.compSize;
        info.uncompressedSize = e.uncompSize;
        info.isDirectory = e.isDirectory;
        outEntries.push_back(std::move(info));
    }
    return true;
}

bool ZipArchive::ExtractToDirectory(
    const std::string& zipPath,
    const std::string& outputDir,
    std::vector<std::string>& outExtractedFiles,
    std::string& outError) {
    outExtractedFiles.clear();

    std::error_code ec;
    const fs::path zp = PathFromUtf8(zipPath);
    if (!fs::exists(zp, ec) || fs::is_directory(zp, ec)) {
        outError = "ZIP file does not exist: " + zipPath;
        return false;
    }
    const uint64_t fileSize = static_cast<uint64_t>(fs::file_size(zp, ec));
    if (ec) {
        outError = "Cannot read ZIP file size: " + zipPath;
        return false;
    }

    std::ifstream in(zp, std::ios::binary);
    if (!in.is_open()) {
        outError = "Failed to open ZIP file: " + zipPath;
        return false;
    }

    std::vector<CentralDirEntry> cd;
    if (!ReadCentralDirectory(in, fileSize, cd, outError)) {
        return false;
    }

    const fs::path outRoot = PathFromUtf8(outputDir);
    fs::create_directories(outRoot, ec);
    if (ec) {
        outError = "Failed to create extraction directory: " + outputDir;
        return false;
    }

    for (const auto& e : cd) {
        std::string safeRel;
        bool isDir = e.isDirectory;
        if (!SanitizeZipEntryPath(e.rawName, safeRel, isDir)) {
            outError = "Unsafe path rejected in ZIP archive (Zip-Slip protection): " + e.rawName;
            return false;
        }
        if (safeRel.empty() || ShouldSkipMacJunk(safeRel)) {
            continue;
        }

        const fs::path dstPath = outRoot / PathFromUtf8(safeRel);
        if (isDir) {
            fs::create_directories(dstPath, ec);
            continue;
        }

        if (e.localHeaderOffset > fileSize || 30ull > fileSize - e.localHeaderOffset) {
            outError = "Corrupt ZIP archive: local header out of bounds for " + e.rawName;
            return false;
        }
        uint8_t lh[30]{};
        in.seekg(static_cast<std::streamoff>(e.localHeaderOffset), std::ios::beg);
        if (!in.read(reinterpret_cast<char*>(lh), sizeof(lh)) || ReadU32(lh) != kSigLocalHeader) {
            outError = "Corrupt ZIP archive: invalid local header signature for " + e.rawName;
            return false;
        }
        const uint16_t lhNameLen = ReadU16(lh + 26);
        const uint16_t lhExtraLen = ReadU16(lh + 28);
        const uint64_t dataOff = e.localHeaderOffset + 30ull + lhNameLen + lhExtraLen;
        if (dataOff > fileSize || e.compSize > fileSize - dataOff || e.compSize > 512ull * 1024ull * 1024ull) {
            outError = "Corrupt ZIP archive: payload out of bounds for " + e.rawName;
            return false;
        }

        std::vector<uint8_t> compBuf(static_cast<size_t>(e.compSize));
        in.seekg(static_cast<std::streamoff>(dataOff), std::ios::beg);
        if (e.compSize > 0 && !in.read(reinterpret_cast<char*>(compBuf.data()), static_cast<std::streamsize>(compBuf.size()))) {
            outError = "Failed reading compressed payload for " + e.rawName;
            return false;
        }

        std::vector<uint8_t> payload;
        if (e.method == 0) {
            payload = std::move(compBuf);
        } else if (e.method == 8) {
            if (!InflateRaw(compBuf.data(), compBuf.size(), e.uncompSize, payload, outError)) {
                outError += " (" + e.rawName + ")";
                return false;
            }
        } else {
            outError = "Unsupported ZIP compression method (" + std::to_string(e.method) + ") in " + e.rawName;
            return false;
        }

        if (!payload.empty() && e.crc32 != 0) {
            const uLong computed = crc32(crc32(0L, Z_NULL, 0), payload.data(), static_cast<uInt>(payload.size()));
            if (static_cast<uint32_t>(computed) != e.crc32) {
                outError = "ZIP CRC-32 mismatch for " + e.rawName;
                return false;
            }
        }

        fs::create_directories(dstPath.parent_path(), ec);
        std::ofstream out(dstPath, std::ios::binary | std::ios::trunc);
        if (!out.is_open()) {
            outError = "Failed to write extracted file: " + PathToUtf8(dstPath);
            return false;
        }
        if (!payload.empty()) {
            out.write(reinterpret_cast<const char*>(payload.data()), static_cast<std::streamsize>(payload.size()));
        }
        out.close();
        if (!out) {
            outError = "Disk write failed while extracting: " + PathToUtf8(dstPath);
            return false;
        }
        outExtractedFiles.push_back(PathToUtf8(dstPath));
    }

    return true;
}

bool ZipArchive::CreateZipFromFiles(
    const std::string& zipPath,
    const std::vector<std::pair<std::string, std::vector<uint8_t>>>& entries,
    std::string& outError) {
    if (entries.size() > std::numeric_limits<uint16_t>::max()) {
        outError = "Too many entries for classic ZIP archive.";
        return false;
    }

    const fs::path zp = PathFromUtf8(zipPath);
    std::error_code ec;
    if (!zp.parent_path().empty()) {
        fs::create_directories(zp.parent_path(), ec);
    }

    std::vector<uint8_t> archive;
    struct WrittenEntry {
        std::string name;
        uint16_t method = 0;
        uint32_t crc = 0;
        uint32_t compSize = 0;
        uint32_t uncompSize = 0;
        uint32_t localOff = 0;
    };
    std::vector<WrittenEntry> cdList;
    cdList.reserve(entries.size());

    for (const auto& [rawName, data] : entries) {
        std::string name = rawName;
        for (char& c : name) {
            if (c == '\\') c = '/';
        }
        const uint32_t crc = data.empty()
            ? 0u
            : static_cast<uint32_t>(crc32(crc32(0L, Z_NULL, 0), data.data(), static_cast<uInt>(data.size())));

        std::vector<uint8_t> deflated;
        uint16_t method = 0;
        const uint8_t* payloadPtr = data.data();
        size_t payloadSize = data.size();
        if (!data.empty() && DeflateRaw(data.data(), data.size(), deflated) && deflated.size() < data.size()) {
            method = 8;
            payloadPtr = deflated.data();
            payloadSize = deflated.size();
        }

        WrittenEntry we;
        we.name = std::move(name);
        we.method = method;
        we.crc = crc;
        we.compSize = static_cast<uint32_t>(payloadSize);
        we.uncompSize = static_cast<uint32_t>(data.size());
        we.localOff = static_cast<uint32_t>(archive.size());

        // Local file header (30 bytes)
        AppendU32(archive, kSigLocalHeader);
        AppendU16(archive, 20); // version needed
        AppendU16(archive, 0x0800); // UTF-8 filename flag
        AppendU16(archive, we.method);
        AppendU16(archive, 0); // mod time
        AppendU16(archive, 0x5421); // mod date
        AppendU32(archive, we.crc);
        AppendU32(archive, we.compSize);
        AppendU32(archive, we.uncompSize);
        AppendU16(archive, static_cast<uint16_t>(we.name.size()));
        AppendU16(archive, 0); // extra len
        archive.insert(archive.end(), we.name.begin(), we.name.end());
        if (payloadSize > 0) {
            archive.insert(archive.end(), payloadPtr, payloadPtr + payloadSize);
        }
        cdList.push_back(std::move(we));
    }

    const uint32_t cdOffset = static_cast<uint32_t>(archive.size());
    for (const auto& we : cdList) {
        AppendU32(archive, kSigCentralDir);
        AppendU16(archive, 20); // version made by
        AppendU16(archive, 20); // version needed
        AppendU16(archive, 0x0800); // UTF-8 filename flag
        AppendU16(archive, we.method);
        AppendU16(archive, 0);
        AppendU16(archive, 0x5421);
        AppendU32(archive, we.crc);
        AppendU32(archive, we.compSize);
        AppendU32(archive, we.uncompSize);
        AppendU16(archive, static_cast<uint16_t>(we.name.size()));
        AppendU16(archive, 0); // extra len
        AppendU16(archive, 0); // comment len
        AppendU16(archive, 0); // disk number
        AppendU16(archive, 0); // internal attrs
        AppendU32(archive, 0); // external attrs
        AppendU32(archive, we.localOff);
        archive.insert(archive.end(), we.name.begin(), we.name.end());
    }
    const uint32_t cdSize = static_cast<uint32_t>(archive.size()) - cdOffset;

    // End of Central Directory (22 bytes)
    AppendU32(archive, kSigEocd);
    AppendU16(archive, 0);
    AppendU16(archive, 0);
    AppendU16(archive, static_cast<uint16_t>(cdList.size()));
    AppendU16(archive, static_cast<uint16_t>(cdList.size()));
    AppendU32(archive, cdSize);
    AppendU32(archive, cdOffset);
    AppendU16(archive, 0);

    std::ofstream out(zp, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) {
        outError = "Failed to open ZIP output file: " + zipPath;
        return false;
    }
    out.write(reinterpret_cast<const char*>(archive.data()), static_cast<std::streamsize>(archive.size()));
    out.close();
    if (!out) {
        outError = "Failed to write ZIP output file: " + zipPath;
        return false;
    }
    return true;
}

} // namespace Pi

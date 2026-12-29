#include "Core/PakVfs.hpp"
#include "Core/Logger.hpp"

#include <zlib.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <bcrypt.h>
#endif

#include <algorithm>
#include <array>
#include <cctype>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>
#include <unordered_map>

namespace Pi {

namespace {

constexpr uint32_t kPakMagic = 0x4B504950u; // "PIPK" little-endian
constexpr uint32_t kPakVersionV3 = 3u;
constexpr uint32_t kPakFlagAes256Gcm = 1u;
constexpr uint8_t kCompStore = 0u;
constexpr uint8_t kCompZlib = 1u;

// Obfuscated engine master key seed combined with per-archive random 32-byte salt via SHA-256.
const std::array<uint8_t, 32> GetMasterSeed() {
    static constexpr uint8_t kMasked[32]{
        0xC3, 0x91, 0x4E, 0x7A, 0x1D, 0xB8, 0x62, 0xF0,
        0x35, 0xAC, 0x89, 0x2F, 0xE7, 0x54, 0x18, 0xD3,
        0x72, 0x0B, 0xC6, 0x99, 0x41, 0xFA, 0x6D, 0x38,
        0x8E, 0x25, 0xB3, 0x5C, 0x07, 0xE1, 0xA4, 0x6B
    };
    static constexpr uint8_t kMask = 0x5Au;
    std::array<uint8_t, 32> out{};
    for (size_t i = 0; i < 32; ++i) {
        out[i] = static_cast<uint8_t>(kMasked[i] ^ static_cast<uint8_t>(kMask + i * 7u));
    }
    return out;
}

template <typename T>
void WriteVal(std::ostream& os, const T& val) {
    os.write(reinterpret_cast<const char*>(&val), sizeof(T));
}

template <typename T>
bool ReadVal(std::istream& is, T& val) {
    is.read(reinterpret_cast<char*>(&val), sizeof(T));
    return static_cast<bool>(is);
}

std::string ToLowerAscii(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

std::filesystem::path PathFromUtf8(const std::string& utf8) {
    return std::filesystem::path(std::u8string_view(
        reinterpret_cast<const char8_t*>(utf8.data()), utf8.size()));
}

uint32_t ComputeCrc32(const uint8_t* data, size_t size) {
    uLong crc = crc32(0L, Z_NULL, 0);
    if (data && size > 0) {
        crc = crc32(crc, data, static_cast<uInt>(size));
    }
    return static_cast<uint32_t>(crc);
}

#ifdef _WIN32

bool FillRandomBytes(uint8_t* dst, size_t count, std::string& outError) {
    if (count == 0) return true;
    const NTSTATUS st = BCryptGenRandom(nullptr, dst, static_cast<ULONG>(count), BCRYPT_USE_SYSTEM_PREFERRED_RNG);
    if (st < 0) {
        outError = "BCryptGenRandom failed.";
        return false;
    }
    return true;
}

bool DeriveArchiveKey(const uint8_t salt[32], uint8_t outKey[32], std::string& outError) {
    BCRYPT_ALG_HANDLE hAlg = nullptr;
    if (BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0) {
        outError = "BCryptOpenAlgorithmProvider(SHA256) failed.";
        return false;
    }
    DWORD hashObjSize = 0, cbData = 0;
    if (BCryptGetProperty(hAlg, BCRYPT_OBJECT_LENGTH, reinterpret_cast<PUCHAR>(&hashObjSize), sizeof(DWORD), &cbData, 0) < 0) {
        BCryptCloseAlgorithmProvider(hAlg, 0);
        outError = "BCryptGetProperty(SHA256 object length) failed.";
        return false;
    }
    std::vector<uint8_t> hashObj(hashObjSize);
    BCRYPT_HASH_HANDLE hHash = nullptr;
    if (BCryptCreateHash(hAlg, &hHash, hashObj.data(), hashObjSize, nullptr, 0, 0) < 0) {
        BCryptCloseAlgorithmProvider(hAlg, 0);
        outError = "BCryptCreateHash failed.";
        return false;
    }

    const auto seed = GetMasterSeed();
    static constexpr char kDomain[] = "PiEngine.PAK.v3.AES256GCM";
    NTSTATUS st = BCryptHashData(hHash, const_cast<PUCHAR>(seed.data()), static_cast<ULONG>(seed.size()), 0);
    if (st >= 0) st = BCryptHashData(hHash, reinterpret_cast<PUCHAR>(const_cast<char*>(kDomain)), static_cast<ULONG>(sizeof(kDomain) - 1), 0);
    if (st >= 0) st = BCryptHashData(hHash, const_cast<PUCHAR>(salt), 32, 0);
    if (st >= 0) st = BCryptFinishHash(hHash, outKey, 32, 0);

    BCryptDestroyHash(hHash);
    BCryptCloseAlgorithmProvider(hAlg, 0);
    if (st < 0) {
        outError = "SHA-256 key derivation failed.";
        return false;
    }
    return true;
}

struct AesGcmContext {
    BCRYPT_ALG_HANDLE hAlg = nullptr;
    BCRYPT_KEY_HANDLE hKey = nullptr;
    std::vector<uint8_t> keyObj;

    ~AesGcmContext() {
        if (hKey) BCryptDestroyKey(hKey);
        if (hAlg) BCryptCloseAlgorithmProvider(hAlg, 0);
    }

    bool Init(const uint8_t key[32], std::string& outError) {
        if (BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_AES_ALGORITHM, nullptr, 0) < 0) {
            outError = "BCryptOpenAlgorithmProvider(AES) failed.";
            return false;
        }
        if (BCryptSetProperty(
                hAlg, BCRYPT_CHAINING_MODE,
                reinterpret_cast<PUCHAR>(const_cast<wchar_t*>(BCRYPT_CHAIN_MODE_GCM)),
                sizeof(BCRYPT_CHAIN_MODE_GCM), 0) < 0) {
            outError = "Failed to set AES-GCM chaining mode.";
            return false;
        }
        DWORD keyObjSize = 0, cbData = 0;
        if (BCryptGetProperty(hAlg, BCRYPT_OBJECT_LENGTH, reinterpret_cast<PUCHAR>(&keyObjSize), sizeof(DWORD), &cbData, 0) < 0) {
            outError = "BCryptGetProperty(AES object length) failed.";
            return false;
        }
        keyObj.resize(keyObjSize);
        if (BCryptGenerateSymmetricKey(hAlg, &hKey, keyObj.data(), keyObjSize, const_cast<PUCHAR>(key), 32, 0) < 0) {
            outError = "BCryptGenerateSymmetricKey failed.";
            return false;
        }
        return true;
    }

    bool Encrypt(const uint8_t* plain, size_t len, const uint8_t nonce[12],
                 std::vector<uint8_t>& outCipher, uint8_t outTag[16], std::string& outError) const {
        outCipher.resize(len);
        uint8_t dummy = 0;
        PUCHAR inPtr = (len > 0) ? const_cast<PUCHAR>(plain) : &dummy;
        PUCHAR outPtr = (len > 0) ? outCipher.data() : &dummy;

        BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO authInfo;
        BCRYPT_INIT_AUTH_MODE_INFO(authInfo);
        authInfo.pbNonce = const_cast<PUCHAR>(nonce);
        authInfo.cbNonce = 12;
        authInfo.pbTag = outTag;
        authInfo.cbTag = 16;

        ULONG outLen = 0;
        const NTSTATUS st = BCryptEncrypt(
            hKey, inPtr, static_cast<ULONG>(len),
            &authInfo, nullptr, 0,
            outPtr, static_cast<ULONG>(len),
            &outLen, 0);
        if (st < 0) {
            outError = "AES-256-GCM encryption failed.";
            return false;
        }
        outCipher.resize(outLen);
        return true;
    }

    bool Decrypt(const uint8_t* cipher, size_t len, const uint8_t nonce[12], const uint8_t tag[16],
                 std::vector<uint8_t>& outPlain, std::string& outError) const {
        outPlain.resize(len);
        uint8_t dummy = 0;
        PUCHAR inPtr = (len > 0) ? const_cast<PUCHAR>(cipher) : &dummy;
        PUCHAR outPtr = (len > 0) ? outPlain.data() : &dummy;

        BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO authInfo;
        BCRYPT_INIT_AUTH_MODE_INFO(authInfo);
        authInfo.pbNonce = const_cast<PUCHAR>(nonce);
        authInfo.cbNonce = 12;
        authInfo.pbTag = const_cast<PUCHAR>(tag);
        authInfo.cbTag = 16;

        ULONG outLen = 0;
        const NTSTATUS st = BCryptDecrypt(
            hKey, inPtr, static_cast<ULONG>(len),
            &authInfo, nullptr, 0,
            outPtr, static_cast<ULONG>(len),
            &outLen, 0);
        if (st < 0) {
            outError = "AES-256-GCM decryption/authentication failed.";
            return false;
        }
        outPlain.resize(outLen);
        return true;
    }
};

#endif

bool CompressBuffer(const std::vector<uint8_t>& raw, int level, std::vector<uint8_t>& outStored, uint8_t& outMethod) {
    outMethod = kCompStore;
    if (raw.empty() || level == 0) {
        outStored = raw;
        return true;
    }
    const int zLevel = (level < 0) ? Z_DEFAULT_COMPRESSION : std::clamp(level, 0, 9);
    uLongf bound = compressBound(static_cast<uLong>(raw.size()));
    std::vector<uint8_t> comp(static_cast<size_t>(bound));
    const int zres = compress2(comp.data(), &bound, raw.data(), static_cast<uLong>(raw.size()), zLevel);
    if (zres == Z_OK && bound < raw.size()) {
        comp.resize(static_cast<size_t>(bound));
        outStored = std::move(comp);
        outMethod = kCompZlib;
        return true;
    }
    outStored = raw;
    return true;
}

bool DecompressBuffer(const std::vector<uint8_t>& stored, uint8_t method, uint64_t expectedSize,
                      std::vector<uint8_t>& outRaw, std::string& outError) {
    if (method == kCompStore) {
        outRaw = stored;
        return true;
    }
    if (method != kCompZlib) {
        outError = "Unknown compression method in .pak archive.";
        return false;
    }
    if (expectedSize > 512ull * 1024ull * 1024ull) {
        outError = "Archive entry uncompressed size exceeds safety limit.";
        return false;
    }
    outRaw.resize(static_cast<size_t>(expectedSize));
    if (expectedSize == 0) return true;
    uLongf destLen = static_cast<uLongf>(expectedSize);
    const int zres = uncompress(outRaw.data(), &destLen, stored.data(), static_cast<uLong>(stored.size()));
    if (zres != Z_OK || destLen != expectedSize) {
        outError = "Failed to inflate zlib payload from .pak archive.";
        return false;
    }
    return true;
}

struct PakHeaderV3 {
    uint32_t magic = kPakMagic;
    uint32_t version = kPakVersionV3;
    uint32_t flags = kPakFlagAes256Gcm;
    uint32_t entryCount = 0;
    uint64_t tableOffset = 0;
    uint64_t tableCipherSize = 0;
    uint64_t tableUncompressedSize = 0;
    uint8_t tableCompression = kCompStore;
    uint8_t pad[7]{};
    uint8_t salt[32]{};
    uint8_t tableNonce[12]{};
    uint8_t tableTag[16]{};
};

struct MountedEntry {
    uint32_t pakIndex = 0;
    uint64_t offset = 0;
    uint64_t uncompressedSize = 0;
    uint64_t storedSize = 0;
    uint8_t compression = kCompStore;
    uint32_t crc32 = 0;
    uint8_t nonce[12]{};
    uint8_t tag[16]{};
};

struct MountedPak {
    std::string pakPath;
    uint8_t key[32]{};
};

} // namespace

struct PakVfs::Impl {
    mutable std::mutex mutex;
    std::vector<MountedPak> paks;
    std::unordered_map<std::string, MountedEntry> entries; // lowercase normalized virtual path
};

PakVfs::PakVfs() : impl_(new Impl()) {}
PakVfs::~PakVfs() { delete impl_; }

PakVfs& PakVfs::Instance() {
    static PakVfs inst;
    return inst;
}

std::string PakVfs::NormalizePath(const std::string& path) {
    std::string s = path;
    std::replace(s.begin(), s.end(), '\\', '/');
    while (s.size() >= 2 && s[0] == '.' && s[1] == '/') {
        s.erase(0, 2);
    }
    while (!s.empty() && s.front() == '/') {
        s.erase(s.begin());
    }
    return s;
}

bool PakVfs::WriteEncryptedPak(
    const std::vector<PakSourceItem>& items,
    const std::string& outputPakPath,
    std::string& outError,
    int compressionLevel) {
#ifndef _WIN32
    (void)items; (void)outputPakPath; (void)compressionLevel;
    outError = "Encrypted .pak writing requires Windows CNG (bcrypt).";
    return false;
#else
    if (items.empty()) {
        outError = "No files provided to WriteEncryptedPak.";
        return false;
    }

    const std::filesystem::path outPath = PathFromUtf8(outputPakPath);
    if (outPath.has_parent_path()) {
        std::error_code ec;
        std::filesystem::create_directories(outPath.parent_path(), ec);
    }

    PakHeaderV3 header{};
    header.entryCount = static_cast<uint32_t>(items.size());
    if (!FillRandomBytes(header.salt, sizeof(header.salt), outError) ||
        !FillRandomBytes(header.tableNonce, sizeof(header.tableNonce), outError)) {
        return false;
    }

    uint8_t key[32]{};
    if (!DeriveArchiveKey(header.salt, key, outError)) return false;

    AesGcmContext aes;
    if (!aes.Init(key, outError)) return false;

    std::ofstream out(outPath, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) {
        outError = "Failed to open output .pak for writing: " + outputPakPath;
        return false;
    }

    // Reserve header bytes; finalized at end once table offset & tag are computed.
    out.write(reinterpret_cast<const char*>(&header), sizeof(header));

    std::ostringstream tableStream(std::ios::binary);

    for (const PakSourceItem& item : items) {
        std::vector<uint8_t> raw;
        if (item.useMemory) {
            raw = item.memoryBytes;
        } else {
            std::ifstream in(PathFromUtf8(item.diskPath), std::ios::binary | std::ios::ate);
            if (!in.is_open()) {
                outError = "Failed to open input file for .pak: " + item.diskPath;
                return false;
            }
            const std::streamsize sz = in.tellg();
            if (sz < 0) {
                outError = "Failed to stat input file for .pak: " + item.diskPath;
                return false;
            }
            in.seekg(0, std::ios::beg);
            raw.resize(static_cast<size_t>(sz));
            if (sz > 0 && !in.read(reinterpret_cast<char*>(raw.data()), sz)) {
                outError = "Failed to read input file for .pak: " + item.diskPath;
                return false;
            }
        }

        const std::string vpath = NormalizePath(item.virtualPath);
        if (vpath.empty()) {
            outError = "Empty virtual path in .pak item.";
            return false;
        }

        std::vector<uint8_t> compressed;
        uint8_t method = kCompStore;
        CompressBuffer(raw, compressionLevel, compressed, method);

        uint8_t nonce[12]{};
        uint8_t tag[16]{};
        if (!FillRandomBytes(nonce, sizeof(nonce), outError)) return false;

        std::vector<uint8_t> cipher;
        if (!aes.Encrypt(compressed.data(), compressed.size(), nonce, cipher, tag, outError)) {
            return false;
        }

        const uint64_t offset = static_cast<uint64_t>(out.tellp());
        const uint64_t uncompSize = static_cast<uint64_t>(raw.size());
        const uint64_t storedSize = static_cast<uint64_t>(cipher.size());
        const uint32_t crc = ComputeCrc32(raw.data(), raw.size());

        if (!cipher.empty()) {
            out.write(reinterpret_cast<const char*>(cipher.data()), static_cast<std::streamsize>(cipher.size()));
        }

        const uint32_t pathLen = static_cast<uint32_t>(vpath.size());
        WriteVal(tableStream, pathLen);
        tableStream.write(vpath.data(), pathLen);
        WriteVal(tableStream, offset);
        WriteVal(tableStream, uncompSize);
        WriteVal(tableStream, storedSize);
        WriteVal(tableStream, method);
        WriteVal(tableStream, crc);
        tableStream.write(reinterpret_cast<const char*>(nonce), 12);
        tableStream.write(reinterpret_cast<const char*>(tag), 16);
    }

    const std::string tableRawStr = tableStream.str();
    std::vector<uint8_t> tableRaw(tableRawStr.begin(), tableRawStr.end());
    std::vector<uint8_t> tableComp;
    uint8_t tableMethod = kCompStore;
    CompressBuffer(tableRaw, compressionLevel, tableComp, tableMethod);

    std::vector<uint8_t> tableCipher;
    if (!aes.Encrypt(tableComp.data(), tableComp.size(), header.tableNonce, tableCipher, header.tableTag, outError)) {
        return false;
    }

    header.tableOffset = static_cast<uint64_t>(out.tellp());
    header.tableCipherSize = static_cast<uint64_t>(tableCipher.size());
    header.tableUncompressedSize = static_cast<uint64_t>(tableRaw.size());
    header.tableCompression = tableMethod;

    if (!tableCipher.empty()) {
        out.write(reinterpret_cast<const char*>(tableCipher.data()), static_cast<std::streamsize>(tableCipher.size()));
    }

    out.seekp(0, std::ios::beg);
    out.write(reinterpret_cast<const char*>(&header), sizeof(header));
    out.flush();

    if (!out.good()) {
        outError = "I/O error while finalizing encrypted .pak: " + outputPakPath;
        return false;
    }
    return true;
#endif
}

bool PakVfs::MountPak(const std::string& pakPath, std::string& outError) {
#ifndef _WIN32
    (void)pakPath;
    outError = "Encrypted .pak mounting requires Windows CNG (bcrypt).";
    return false;
#else
    std::ifstream in(PathFromUtf8(pakPath), std::ios::binary);
    if (!in.is_open()) {
        outError = "Failed to open .pak archive: " + pakPath;
        return false;
    }

    PakHeaderV3 header{};
    if (!in.read(reinterpret_cast<char*>(&header), sizeof(header))) {
        outError = "Truncated .pak header: " + pakPath;
        return false;
    }
    if (header.magic != kPakMagic || header.version != kPakVersionV3 || header.flags != kPakFlagAes256Gcm) {
        outError = "Invalid or unsupported encrypted .pak format: " + pakPath;
        return false;
    }
    if (header.entryCount > 200000u || header.tableCipherSize > 128ull * 1024ull * 1024ull) {
        outError = "Encrypted .pak header exceeds safety limits.";
        return false;
    }

    uint8_t key[32]{};
    if (!DeriveArchiveKey(header.salt, key, outError)) return false;

    AesGcmContext aes;
    if (!aes.Init(key, outError)) return false;

    in.seekg(static_cast<std::streamoff>(header.tableOffset), std::ios::beg);
    std::vector<uint8_t> tableCipher(static_cast<size_t>(header.tableCipherSize));
    if (header.tableCipherSize > 0 &&
        !in.read(reinterpret_cast<char*>(tableCipher.data()), static_cast<std::streamsize>(header.tableCipherSize))) {
        outError = "Failed to read encrypted .pak table.";
        return false;
    }

    std::vector<uint8_t> tableComp;
    if (!aes.Decrypt(tableCipher.data(), tableCipher.size(), header.tableNonce, header.tableTag, tableComp, outError)) {
        return false;
    }

    std::vector<uint8_t> tableRaw;
    if (!DecompressBuffer(tableComp, header.tableCompression, header.tableUncompressedSize, tableRaw, outError)) {
        return false;
    }

    std::string tableStr(tableRaw.begin(), tableRaw.end());
    std::istringstream ts(tableStr, std::ios::binary);

    std::vector<std::pair<std::string, MountedEntry>> parsedEntries;
    parsedEntries.reserve(header.entryCount);
    for (uint32_t i = 0; i < header.entryCount; ++i) {
        uint32_t pathLen = 0;
        if (!ReadVal(ts, pathLen) || pathLen == 0 || pathLen > 4096u) {
            outError = "Corrupted virtual path length in .pak table.";
            return false;
        }
        std::string vpath(pathLen, '\0');
        MountedEntry e{};
        if (!ts.read(vpath.data(), pathLen) ||
            !ReadVal(ts, e.offset) ||
            !ReadVal(ts, e.uncompressedSize) ||
            !ReadVal(ts, e.storedSize) ||
            !ReadVal(ts, e.compression) ||
            !ReadVal(ts, e.crc32) ||
            !ts.read(reinterpret_cast<char*>(e.nonce), 12) ||
            !ts.read(reinterpret_cast<char*>(e.tag), 16)) {
            outError = "Truncated entry in .pak table.";
            return false;
        }
        parsedEntries.emplace_back(ToLowerAscii(NormalizePath(vpath)), e);
    }

    {
        std::lock_guard<std::mutex> lock(impl_->mutex);
        const uint32_t pakIdx = static_cast<uint32_t>(impl_->paks.size());
        MountedPak mp{};
        mp.pakPath = pakPath;
        std::memcpy(mp.key, key, 32);
        impl_->paks.push_back(std::move(mp));
        for (auto& [normPath, e] : parsedEntries) {
            e.pakIndex = pakIdx;
            impl_->entries[normPath] = e;
        }
    }

    Logger::Instance().Info("Mounted encrypted .pak: " + pakPath + " (" + std::to_string(header.entryCount) + " entries)");
    return true;
#endif
}

uint32_t PakVfs::MountDirectoryPaks(const std::string& dirPath) {
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path dir = PathFromUtf8(dirPath);
    if (!fs::exists(dir, ec) || !fs::is_directory(dir, ec)) return 0;

    std::vector<fs::path> pakFiles;
    for (const auto& entry : fs::directory_iterator(dir, ec)) {
        if (!entry.is_regular_file(ec)) continue;
        std::string ext = entry.path().extension().string();
        std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (ext == ".pak") {
            pakFiles.push_back(entry.path());
        }
    }
    std::sort(pakFiles.begin(), pakFiles.end());

    uint32_t mounted = 0;
    for (const auto& p : pakFiles) {
        std::string err;
        const auto u8 = p.u8string();
        std::string pStr(reinterpret_cast<const char*>(u8.data()), u8.size());
        if (MountPak(pStr, err)) {
            ++mounted;
        } else {
            Logger::Instance().Warn("Skipped .pak '" + pStr + "': " + err);
        }
    }
    return mounted;
}

void PakVfs::UnmountAll() {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    impl_->entries.clear();
    impl_->paks.clear();
}

bool PakVfs::HasMountedPaks() const {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    return !impl_->paks.empty();
}

uint32_t PakVfs::EntryCount() const {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    return static_cast<uint32_t>(impl_->entries.size());
}

bool PakVfs::Exists(const std::string& virtualPath) const {
    const std::string key = ToLowerAscii(NormalizePath(virtualPath));
    std::lock_guard<std::mutex> lock(impl_->mutex);
    return impl_->entries.find(key) != impl_->entries.end();
}

bool PakVfs::ReadFile(const std::string& virtualPath, std::vector<uint8_t>& outBytes, std::string& outError) const {
#ifndef _WIN32
    (void)virtualPath; (void)outBytes;
    outError = "Encrypted .pak reading requires Windows CNG (bcrypt).";
    return false;
#else
    const std::string lookup = ToLowerAscii(NormalizePath(virtualPath));
    MountedEntry entry{};
    std::string pakPath;
    uint8_t key[32]{};
    {
        std::lock_guard<std::mutex> lock(impl_->mutex);
        auto it = impl_->entries.find(lookup);
        if (it == impl_->entries.end()) {
            outError = "Entry not found in mounted .pak archives: " + virtualPath;
            return false;
        }
        entry = it->second;
        pakPath = impl_->paks[entry.pakIndex].pakPath;
        std::memcpy(key, impl_->paks[entry.pakIndex].key, 32);
    }

    std::ifstream in(PathFromUtf8(pakPath), std::ios::binary);
    if (!in.is_open()) {
        outError = "Failed to open mounted .pak: " + pakPath;
        return false;
    }
    in.seekg(static_cast<std::streamoff>(entry.offset), std::ios::beg);
    std::vector<uint8_t> cipher(static_cast<size_t>(entry.storedSize));
    if (entry.storedSize > 0 &&
        !in.read(reinterpret_cast<char*>(cipher.data()), static_cast<std::streamsize>(entry.storedSize))) {
        outError = "Failed to read encrypted entry bytes: " + virtualPath;
        return false;
    }

    AesGcmContext aes;
    if (!aes.Init(key, outError)) return false;

    std::vector<uint8_t> compressed;
    if (!aes.Decrypt(cipher.data(), cipher.size(), entry.nonce, entry.tag, compressed, outError)) {
        return false;
    }

    if (!DecompressBuffer(compressed, entry.compression, entry.uncompressedSize, outBytes, outError)) {
        return false;
    }

    const uint32_t actualCrc = ComputeCrc32(outBytes.data(), outBytes.size());
    if (actualCrc != entry.crc32) {
        outError = "CRC32 integrity mismatch in .pak entry: " + virtualPath;
        return false;
    }
    return true;
#endif
}

bool PakVfs::ReadFileOrDisk(const std::string& path, std::vector<uint8_t>& outBytes, std::string& outError) {
    if (Instance().HasMountedPaks() && Instance().Exists(path)) {
        return Instance().ReadFile(path, outBytes, outError);
    }
    std::ifstream in(PathFromUtf8(path), std::ios::binary | std::ios::ate);
    if (!in.is_open()) {
        outError = "Failed to open file: " + path;
        return false;
    }
    const std::streamsize sz = in.tellg();
    if (sz < 0) {
        outError = "Failed to determine file size: " + path;
        return false;
    }
    in.seekg(0, std::ios::beg);
    outBytes.resize(static_cast<size_t>(sz));
    if (sz > 0 && !in.read(reinterpret_cast<char*>(outBytes.data()), sz)) {
        outError = "Failed to read file: " + path;
        return false;
    }
    return true;
}

bool PakVfs::ReadTextOrDisk(const std::string& path, std::string& outText, std::string& outError) {
    std::vector<uint8_t> bytes;
    if (!ReadFileOrDisk(path, bytes, outError)) return false;
    outText.assign(bytes.begin(), bytes.end());
    return true;
}

} // namespace Pi

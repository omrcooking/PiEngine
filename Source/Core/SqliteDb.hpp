#pragma once

#include <cstdint>
#include <string>

struct sqlite3;

namespace Pi {

// Phase 5: SQLite 3.47.2 RAII wrapper for asset indexing and editor metadata cache.
class SqliteDb {
public:
    SqliteDb() = default;
    ~SqliteDb();

    SqliteDb(const SqliteDb&) = delete;
    SqliteDb& operator=(const SqliteDb&) = delete;

    // Opens a file path or ":memory:" for in-memory database.
    bool Open(const std::string& path, std::string* outError = nullptr);
    void Close();
    bool IsOpen() const { return db_ != nullptr; }

    bool Exec(const std::string& sql, std::string* outError = nullptr);
    bool EnsureAssetTable(std::string* outError = nullptr);
    bool UpsertAsset(const std::string& assetId, const std::string& path, const std::string& kind, int64_t sizeBytes, uint64_t hash64);
    bool FindAssetPath(const std::string& assetId, std::string& outPath) const;
    int64_t CountAssets() const;

private:
    sqlite3* db_ = nullptr;
};

} // namespace Pi

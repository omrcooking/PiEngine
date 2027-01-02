#include "Core/SqliteDb.hpp"

#include "sqlite3.h"

namespace Pi {

SqliteDb::~SqliteDb() {
    Close();
}

bool SqliteDb::Open(const std::string& path, std::string* outError) {
    Close();
    const int rc = sqlite3_open(path.c_str(), &db_);
    if (rc != SQLITE_OK) {
        if (outError) {
            *outError = db_ ? sqlite3_errmsg(db_) : "sqlite3_open failed";
        }
        Close();
        return false;
    }
    return true;
}

void SqliteDb::Close() {
    if (db_) {
        sqlite3_close(db_);
        db_ = nullptr;
    }
}

bool SqliteDb::Exec(const std::string& sql, std::string* outError) {
    if (!db_) {
        if (outError) *outError = "Database is not open";
        return false;
    }
    char* errMsg = nullptr;
    const int rc = sqlite3_exec(db_, sql.c_str(), nullptr, nullptr, &errMsg);
    if (rc != SQLITE_OK) {
        if (outError) *outError = errMsg ? errMsg : "sqlite3_exec failed";
        sqlite3_free(errMsg);
        return false;
    }
    return true;
}

bool SqliteDb::EnsureAssetTable(std::string* outError) {
    return Exec(
        "CREATE TABLE IF NOT EXISTS pi_assets ("
        "  asset_id TEXT PRIMARY KEY,"
        "  path TEXT NOT NULL,"
        "  kind TEXT NOT NULL,"
        "  size_bytes INTEGER NOT NULL,"
        "  hash64 INTEGER NOT NULL"
        ");",
        outError);
}

bool SqliteDb::UpsertAsset(const std::string& assetId, const std::string& path, const std::string& kind, int64_t sizeBytes, uint64_t hash64) {
    if (!db_) return false;
    const char* sql =
        "INSERT INTO pi_assets(asset_id, path, kind, size_bytes, hash64) "
        "VALUES(?1, ?2, ?3, ?4, ?5) "
        "ON CONFLICT(asset_id) DO UPDATE SET "
        "  path=excluded.path, kind=excluded.kind, size_bytes=excluded.size_bytes, hash64=excluded.hash64;";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return false;

    sqlite3_bind_text(stmt, 1, assetId.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, path.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 3, kind.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(stmt, 4, sizeBytes);
    sqlite3_bind_int64(stmt, 5, static_cast<sqlite3_int64>(hash64));

    const bool ok = (sqlite3_step(stmt) == SQLITE_DONE);
    sqlite3_finalize(stmt);
    return ok;
}

bool SqliteDb::FindAssetPath(const std::string& assetId, std::string& outPath) const {
    outPath.clear();
    if (!db_) return false;
    const char* sql = "SELECT path FROM pi_assets WHERE asset_id = ?1 LIMIT 1;";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) return false;

    sqlite3_bind_text(stmt, 1, assetId.c_str(), -1, SQLITE_TRANSIENT);
    bool found = false;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        const unsigned char* txt = sqlite3_column_text(stmt, 0);
        if (txt) {
            outPath = reinterpret_cast<const char*>(txt);
            found = true;
        }
    }
    sqlite3_finalize(stmt);
    return found;
}

int64_t SqliteDb::CountAssets() const {
    if (!db_) return 0;
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, "SELECT COUNT(*) FROM pi_assets;", -1, &stmt, nullptr) != SQLITE_OK) return 0;
    int64_t count = 0;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        count = sqlite3_column_int64(stmt, 0);
    }
    sqlite3_finalize(stmt);
    return count;
}

} // namespace Pi

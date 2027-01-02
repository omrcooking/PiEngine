#include "Core/UiCacheToolkit.hpp"

#include "lmdb.h"
#include "yoga/Yoga.h"
#include "zlib.h"

#include <cstring>

namespace Pi {

LmdbCache::~LmdbCache() {
    Close();
}

bool LmdbCache::Open(const std::string& directoryPath, size_t mapSizeBytes) {
    Close();
    if (mdb_env_create(&env_) != MDB_SUCCESS) {
        env_ = nullptr;
        return false;
    }
    mdb_env_set_mapsize(env_, mapSizeBytes);
    if (mdb_env_open(env_, directoryPath.c_str(), MDB_NOTLS, 0664) != MDB_SUCCESS) {
        Close();
        return false;
    }
    MDB_txn* txn = nullptr;
    if (mdb_txn_begin(env_, nullptr, 0, &txn) != MDB_SUCCESS) {
        Close();
        return false;
    }
    if (mdb_dbi_open(txn, nullptr, 0, &dbi_) != MDB_SUCCESS) {
        mdb_txn_abort(txn);
        Close();
        return false;
    }
    if (mdb_txn_commit(txn) != MDB_SUCCESS) {
        Close();
        return false;
    }
    return true;
}

void LmdbCache::Close() {
    if (env_) {
        mdb_env_close(env_);
        env_ = nullptr;
        dbi_ = 0;
    }
}

bool LmdbCache::Put(const std::string& key, const std::vector<uint8_t>& value) {
    if (!env_ || key.empty()) return false;
    MDB_txn* txn = nullptr;
    if (mdb_txn_begin(env_, nullptr, 0, &txn) != MDB_SUCCESS) return false;

    MDB_val k{};
    k.mv_size = key.size();
    k.mv_data = const_cast<char*>(key.data());
    MDB_val v{};
    v.mv_size = value.size();
    v.mv_data = const_cast<uint8_t*>(value.data());

    const int rc = mdb_put(txn, dbi_, &k, &v, 0);
    if (rc != MDB_SUCCESS) {
        mdb_txn_abort(txn);
        return false;
    }
    return mdb_txn_commit(txn) == MDB_SUCCESS;
}

bool LmdbCache::Get(const std::string& key, std::vector<uint8_t>& outValue) const {
    outValue.clear();
    if (!env_ || key.empty()) return false;
    MDB_txn* txn = nullptr;
    if (mdb_txn_begin(env_, nullptr, MDB_RDONLY, &txn) != MDB_SUCCESS) return false;

    MDB_val k{};
    k.mv_size = key.size();
    k.mv_data = const_cast<char*>(key.data());
    MDB_val v{};
    const int rc = mdb_get(txn, dbi_, &k, &v);
    bool found = false;
    if (rc == MDB_SUCCESS) {
        const auto* bytes = static_cast<const uint8_t*>(v.mv_data);
        outValue.assign(bytes, bytes + v.mv_size);
        found = true;
    }
    mdb_txn_abort(txn);
    return found;
}

std::vector<FlexBoxRect> UiCacheToolkit::ComputeFlexRowLayout(
    float containerWidth,
    float containerHeight,
    float padding,
    float gap,
    const std::vector<float>& flexGrowWeights) {
    std::vector<FlexBoxRect> out;
    if (flexGrowWeights.empty()) return out;

    YGNodeRef root = YGNodeNew();
    YGNodeStyleSetFlexDirection(root, YGFlexDirectionRow);
    YGNodeStyleSetWidth(root, containerWidth);
    YGNodeStyleSetHeight(root, containerHeight);
    YGNodeStyleSetPadding(root, YGEdgeAll, padding);
    YGNodeStyleSetGap(root, YGGutterColumn, gap);

    std::vector<YGNodeRef> children;
    children.reserve(flexGrowWeights.size());
    for (size_t i = 0; i < flexGrowWeights.size(); ++i) {
        YGNodeRef child = YGNodeNew();
        YGNodeStyleSetFlexGrow(child, flexGrowWeights[i]);
        YGNodeStyleSetHeightPercent(child, 100.0f);
        YGNodeInsertChild(root, child, i);
        children.push_back(child);
    }

    YGNodeCalculateLayout(root, containerWidth, containerHeight, YGDirectionLTR);

    out.reserve(children.size());
    for (YGNodeRef child : children) {
        FlexBoxRect r{};
        r.x = YGNodeLayoutGetLeft(child);
        r.y = YGNodeLayoutGetTop(child);
        r.width = YGNodeLayoutGetWidth(child);
        r.height = YGNodeLayoutGetHeight(child);
        out.push_back(r);
    }

    YGNodeFreeRecursive(root);
    return out;
}

uint32_t UiCacheToolkit::ComputeCrc32(const void* data, size_t size, uint32_t seed) {
    uLong crc = seed ? static_cast<uLong>(seed) : crc32(0L, Z_NULL, 0);
    if (data && size > 0) {
        crc = crc32(crc, static_cast<const Bytef*>(data), static_cast<uInt>(size));
    }
    return static_cast<uint32_t>(crc);
}

uint32_t UiCacheToolkit::ComputeCrc32String(const std::string& text) {
    return ComputeCrc32(text.data(), text.size(), 0);
}

} // namespace Pi

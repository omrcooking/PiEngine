#include "Core/Scene.hpp"

#include <DirectXMath.h>

#include <algorithm>
#include <cmath>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace Pi {

namespace {

constexpr float kDegToRad = 3.14159265358979323846f / 180.0f;
constexpr float kRadToDeg = 180.0f / 3.14159265358979323846f;

DirectX::XMMATRIX BuildLocalMatrix(const TransformComponent& t) {
    const auto S = DirectX::XMMatrixScaling(t.scale[0], t.scale[1], t.scale[2]);
    const auto R = DirectX::XMMatrixRotationRollPitchYaw(
        t.rotationDeg[0] * kDegToRad,
        t.rotationDeg[1] * kDegToRad,
        t.rotationDeg[2] * kDegToRad);
    const auto T = DirectX::XMMatrixTranslation(t.position[0], t.position[1], t.position[2]);
    return S * R * T;
}

std::array<float, 3> QuatToEulerDeg(DirectX::FXMVECTOR q) {
    DirectX::XMFLOAT4 qf{};
    DirectX::XMStoreFloat4(&qf, DirectX::XMQuaternionNormalize(q));
    // Matches XMMatrixRotationRollPitchYaw(pitch=X, yaw=Y, roll=Z) LH row-vector convention
    const auto R = DirectX::XMMatrixRotationQuaternion(DirectX::XMLoadFloat4(&qf));
    DirectX::XMFLOAT4X4 m{};
    DirectX::XMStoreFloat4x4(&m, R);
    // In DirectXMath RollPitchYaw: row 2 (index _31,_32,_33) has sin(pitch) = -m._32
    const float sp = std::clamp(-m._32, -1.0f, 1.0f);
    const float pitch = std::asin(sp);
    float yaw = 0.0f;
    float roll = 0.0f;
    if (std::fabs(sp) < 0.9999f) {
        yaw = std::atan2(m._31, m._33);
        roll = std::atan2(m._12, m._22);
    } else {
        yaw = std::atan2(-m._13, m._11);
        roll = 0.0f;
    }
    return {pitch * kRadToDeg, yaw * kRadToDeg, roll * kRadToDeg};
}

} // namespace

Scene::Scene() {
    ResetToDefault();
}

void Scene::ResetToDefault() {
    entities_.clear();
    idToIndex_.clear();
    nextId_ = 1;
    lighting_ = LightingSettings{};
    physicsSettings_ = PhysicsSettings{};

    // Bare world essentials only (all demo/game scenes live in external .piscene templates).
    {
        Entity& sun = CreateEntity("Directional Light", PrimitiveType::Empty);
        sun.transform.position = {6.0f, 10.0f, -6.0f};
        sun.transform.rotationDeg = {52.0f, 42.0f, 0.0f};
        sun.light.enabled = true;
        sun.light.type = LightType::Directional;
        sun.light.color = {1.0f, 0.96f, 0.90f};
        sun.light.intensity = 2.6f;
        sun.light.castShadows = true;
    }

    {
        Entity& cam = CreateEntity("Main Camera", PrimitiveType::Empty);
        cam.transform.position = {-4.8f, 3.6f, -7.2f};
        cam.transform.rotationDeg = {18.0f, 34.0f, 0.0f};
        cam.camera.enabled = true;
        cam.camera.isMain = true;
        cam.camera.mode = CameraMode::FreeOrbit;
        cam.camera.fovDeg = 52.0f;
        cam.camera.targetEntityName.clear();
    }
}

void Scene::Clear() {
    entities_.clear();
    idToIndex_.clear();
    nextId_ = 1;
}

std::string Scene::MakeUniqueName(const std::string& baseName) const {
    auto exists = [this](const std::string& candidate) {
        return std::any_of(entities_.begin(), entities_.end(),
            [&candidate](const Entity& e) { return e.name == candidate; });
    };

    if (!exists(baseName)) {
        return baseName;
    }

    for (uint32_t suffix = 2; suffix < 100000; ++suffix) {
        std::string candidate = baseName + " " + std::to_string(suffix);
        if (!exists(candidate)) {
            return candidate;
        }
    }
    return baseName + " " + std::to_string(nextId_);
}

Entity& Scene::CreateEntity(const std::string& name, PrimitiveType type) {
    Entity e;
    e.id = nextId_++;
    e.name = MakeUniqueName(name.empty() ? std::string(PrimitiveTypeName(type)) : name);
    e.visible = true;
    e.primitive = type;
    e.transform.position = {0.0f, type == PrimitiveType::Plane ? 0.0f : 1.5f, 0.0f};
    if (type == PrimitiveType::Plane) {
        e.transform.scale = {4.0f, 1.0f, 4.0f};
        e.physics.motionType = PhysicsMotionType::Static;
    } else {
        e.physics.motionType = PhysicsMotionType::Dynamic;
    }
    entities_.push_back(std::move(e));
    idToIndex_[entities_.back().id] = entities_.size() - 1;
    return entities_.back();
}

Entity* Scene::DuplicateEntity(uint32_t id) {
    const Entity* src = FindEntity(id);
    if (!src) {
        return nullptr;
    }

    std::vector<uint32_t> subtreeIds;
    CollectSubtree(id, subtreeIds);
    if (subtreeIds.empty()) {
        return nullptr;
    }

    std::unordered_map<uint32_t, uint32_t> idMap;
    std::vector<Entity> clones;
    clones.reserve(subtreeIds.size());

    // Pre-assign IDs so parent remapping works regardless of order
    for (uint32_t oldId : subtreeIds) {
        idMap[oldId] = nextId_++;
    }

    // Reserve unique names incrementally against existing + newly created clones
    std::unordered_set<std::string> usedNames;
    usedNames.reserve(entities_.size() + subtreeIds.size());
    for (const Entity& e : entities_) {
        usedNames.insert(e.name);
    }
    auto makeUniqueLocal = [&](const std::string& base) -> std::string {
        if (!usedNames.count(base)) {
            usedNames.insert(base);
            return base;
        }
        for (uint32_t suffix = 2; suffix < 100000; ++suffix) {
            std::string candidate = base + " " + std::to_string(suffix);
            if (!usedNames.count(candidate)) {
                usedNames.insert(candidate);
                return candidate;
            }
        }
        std::string fallback = base + " " + std::to_string(nextId_);
        usedNames.insert(fallback);
        return fallback;
    };

    for (uint32_t oldId : subtreeIds) {
        const Entity* orig = FindEntity(oldId);
        if (!orig) continue;
        Entity copy = *orig;
        copy.id = idMap[oldId];
        if (oldId == id) {
            copy.name = makeUniqueLocal(orig->name + " Copy");
            copy.parentId = orig->parentId;
            copy.transform.position[0] += 1.25f;
        } else {
            copy.name = makeUniqueLocal(orig->name + " Copy");
            auto pit = idMap.find(orig->parentId);
            copy.parentId = (pit != idMap.end()) ? pit->second : idMap[id];
        }
        clones.push_back(std::move(copy));
    }

    const uint32_t newRootId = idMap[id];
    for (Entity& c : clones) {
        entities_.push_back(std::move(c));
    }
    RebuildIndexMap();
    return FindEntity(newRootId);
}

bool Scene::DeleteEntity(uint32_t id) {
    if (!FindEntity(id)) {
        return false;
    }
    std::vector<uint32_t> subtreeIds;
    CollectSubtree(id, subtreeIds);
    std::unordered_set<uint32_t> toRemove(subtreeIds.begin(), subtreeIds.end());
    const auto oldSize = entities_.size();
    entities_.erase(
        std::remove_if(entities_.begin(), entities_.end(),
            [&toRemove](const Entity& e) { return toRemove.count(e.id) > 0; }),
        entities_.end());
    RebuildIndexMap();
    return entities_.size() < oldSize;
}

bool Scene::SetParent(uint32_t childId, uint32_t parentId) {
    Entity* child = FindEntity(childId);
    if (!child) return false;
    if (parentId == 0) {
        child->parentId = 0;
        return true;
    }
    if (parentId == childId) return false;
    if (!FindEntity(parentId)) return false;
    if (IsDescendantOf(parentId, childId)) return false;
    child->parentId = parentId;
    return true;
}

bool Scene::IsDescendantOf(uint32_t entityId, uint32_t ancestorId) const {
    if (entityId == 0 || ancestorId == 0) return false;
    uint32_t curId = entityId;
    for (int depth = 0; depth < 256; ++depth) {
        const Entity* e = FindEntity(curId);
        if (!e || e->parentId == 0) return false;
        if (e->parentId == ancestorId) return true;
        curId = e->parentId;
    }
    return false;
}

std::vector<uint32_t> Scene::GetChildren(uint32_t parentId) const {
    std::vector<uint32_t> result;
    for (const Entity& e : entities_) {
        if (e.parentId == parentId) {
            result.push_back(e.id);
        }
    }
    return result;
}

void Scene::CollectSubtree(uint32_t rootId, std::vector<uint32_t>& outIds) const {
    if (!FindEntity(rootId)) return;
    std::unordered_set<uint32_t> visited;
    std::vector<uint32_t> stack;
    stack.push_back(rootId);
    while (!stack.empty()) {
        const uint32_t cur = stack.back();
        stack.pop_back();
        if (!visited.insert(cur).second) continue;
        outIds.push_back(cur);
        for (const Entity& e : entities_) {
            if (e.parentId == cur && !visited.count(e.id)) {
                stack.push_back(e.id);
            }
        }
    }
}

std::array<float, 16> Scene::ComputeWorldMatrix(uint32_t entityId) const {
    DirectX::XMMATRIX world = DirectX::XMMatrixIdentity();
    const Entity* e = FindEntity(entityId);
    if (e) {
        world = BuildLocalMatrix(e->transform);
        uint32_t curParent = e->parentId;
        for (int depth = 0; curParent != 0 && depth < 128; ++depth) {
            const Entity* p = FindEntity(curParent);
            if (!p) break;
            world = world * BuildLocalMatrix(p->transform);
            curParent = p->parentId;
        }
    }
    std::array<float, 16> out{};
    DirectX::XMFLOAT4X4 m{};
    DirectX::XMStoreFloat4x4(&m, world);
    out = {
        m._11, m._12, m._13, m._14,
        m._21, m._22, m._23, m._24,
        m._31, m._32, m._33, m._34,
        m._41, m._42, m._43, m._44
    };
    return out;
}

TransformComponent Scene::ComputeWorldTransform(uint32_t entityId) const {
    const Entity* e = FindEntity(entityId);
    if (!e) return TransformComponent{};
    if (e->parentId == 0) {
        return e->transform;
    }

    const std::array<float, 16> mArr = ComputeWorldMatrix(entityId);
    const DirectX::XMFLOAT4X4 mf(mArr.data());
    const DirectX::XMMATRIX world = DirectX::XMLoadFloat4x4(&mf);

    DirectX::XMVECTOR s{}, q{}, t{};
    if (DirectX::XMMatrixDecompose(&s, &q, &t, world)) {
        TransformComponent out{};
        DirectX::XMFLOAT3 sf{}, tf{};
        DirectX::XMStoreFloat3(&sf, s);
        DirectX::XMStoreFloat3(&tf, t);
        out.position = {tf.x, tf.y, tf.z};
        out.rotationDeg = QuatToEulerDeg(q);
        out.scale = {sf.x, sf.y, sf.z};
        return out;
    }

    TransformComponent fallback = e->transform;
    fallback.position = {mf._41, mf._42, mf._43};
    return fallback;
}

bool Scene::IsWorldVisible(uint32_t entityId) const {
    const Entity* e = FindEntity(entityId);
    if (!e || !e->visible) return false;
    if (e->parentId == 0) return true;
    uint32_t curParent = e->parentId;
    for (int depth = 0; curParent != 0 && depth < 128; ++depth) {
        const Entity* p = FindEntity(curParent);
        if (!p) break;
        if (!p->visible) return false;
        curParent = p->parentId;
    }
    return true;
}

std::vector<uint32_t> Scene::FindEntitiesByTag(const std::string& tag) const {
    std::vector<uint32_t> out;
    if (tag.empty()) return out;
    for (const Entity& e : entities_) {
        if (e.tag == tag) out.push_back(e.id);
    }
    return out;
}

void Scene::RebuildIndexMap() {
    idToIndex_.clear();
    idToIndex_.reserve(entities_.size());
    for (size_t i = 0; i < entities_.size(); ++i) {
        idToIndex_[entities_[i].id] = i;
    }
}

Entity* Scene::FindEntity(uint32_t id) {
    if (auto it = idToIndex_.find(id); it != idToIndex_.end()) {
        const size_t idx = it->second;
        if (idx < entities_.size() && entities_[idx].id == id) {
            return &entities_[idx];
        }
    }
    const auto it = std::find_if(entities_.begin(), entities_.end(),
        [id](const Entity& e) { return e.id == id; });
    return it != entities_.end() ? &(*it) : nullptr;
}

const Entity* Scene::FindEntity(uint32_t id) const {
    if (auto it = idToIndex_.find(id); it != idToIndex_.end()) {
        const size_t idx = it->second;
        if (idx < entities_.size() && entities_[idx].id == id) {
            return &entities_[idx];
        }
    }
    const auto it = std::find_if(entities_.begin(), entities_.end(),
        [id](const Entity& e) { return e.id == id; });
    return it != entities_.end() ? &(*it) : nullptr;
}

Entity* Scene::FindEntityByName(const std::string& name) {
    if (name.empty()) return nullptr;
    const auto it = std::find_if(entities_.begin(), entities_.end(),
        [&name](const Entity& e) { return e.name == name; });
    return it != entities_.end() ? &(*it) : nullptr;
}

const Entity* Scene::FindEntityByName(const std::string& name) const {
    if (name.empty()) return nullptr;
    const auto it = std::find_if(entities_.begin(), entities_.end(),
        [&name](const Entity& e) { return e.name == name; });
    return it != entities_.end() ? &(*it) : nullptr;
}

void Scene::ReplaceContents(
    std::vector<Entity> entities,
    uint32_t nextId,
    LightingSettings lighting,
    PhysicsSettings physicsSettings) {
    entities_ = std::move(entities);
    uint32_t maxId = 0;
    for (const Entity& e : entities_) {
        maxId = std::max(maxId, e.id);
    }
    nextId_ = std::max(nextId, maxId + 1);
    lighting_ = lighting;
    physicsSettings_ = physicsSettings;
    RebuildIndexMap();
}

} // namespace Pi

#include "Core/PhysicsWorld.hpp"

#include "Core/Logger.hpp"
#include "Core/ModelLoader.hpp"

#include <DirectXMath.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <memory>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#if defined(PI_HAS_PHYSX) && PI_HAS_PHYSX

#ifndef PX_PHYSX_STATIC_LIB
#define PX_PHYSX_STATIC_LIB
#endif
#if !defined(NDEBUG) && !defined(_DEBUG)
#define NDEBUG
#endif

#ifdef _MSC_VER
#pragma warning(push, 0)
#endif
#include <PxPhysicsAPI.h>
#include <characterkinematic/PxControllerManager.h>
#include <characterkinematic/PxCapsuleController.h>
#include <cooking/PxCooking.h>
#include <extensions/PxDefaultAllocator.h>
#include <extensions/PxDefaultCpuDispatcher.h>
#include <extensions/PxDefaultErrorCallback.h>
#include <extensions/PxDefaultStreams.h>
#include <extensions/PxExtensionsAPI.h>
#include <extensions/PxRigidBodyExt.h>
#include <extensions/PxSimpleFactory.h>
#ifdef _MSC_VER
#pragma warning(pop)
#endif

using namespace physx;

namespace Pi {
namespace {

constexpr float kFixedStep = 1.0f / 60.0f;
constexpr int kMaxSubSteps = 4;
constexpr float kDegToRad = 3.14159265358979323846f / 180.0f;
constexpr float kRadToDeg = 180.0f / 3.14159265358979323846f;
constexpr float kTwoPi = 6.28318530717958647692f;

class PiPxErrorCallback final : public PxErrorCallback {
public:
    void reportError(PxErrorCode::Enum code, const char* message, const char* file, int line) override {
        (void)file;
        (void)line;
        if (!message) return;
        const std::string text = std::string("[PhysX] ") + message;
        if (code == PxErrorCode::eINVALID_PARAMETER ||
            code == PxErrorCode::eINVALID_OPERATION ||
            code == PxErrorCode::eOUT_OF_MEMORY ||
            code == PxErrorCode::eABORT ||
            code == PxErrorCode::eINTERNAL_ERROR) {
            Logger::Instance().Error(text);
        } else if (code == PxErrorCode::eDEBUG_WARNING || code == PxErrorCode::ePERF_WARNING) {
            Logger::Instance().Warn(text);
        } else {
            Logger::Instance().Info(text);
        }
    }
};

PxFilterFlags PiPhysXFilterShader(
    PxFilterObjectAttributes attributes0,
    PxFilterData filterData0,
    PxFilterObjectAttributes attributes1,
    PxFilterData filterData1,
    PxPairFlags& pairFlags,
    const void* constantBlock,
    PxU32 constantBlockSize) {
    (void)filterData0;
    (void)filterData1;
    (void)constantBlock;
    (void)constantBlockSize;

    if (PxFilterObjectIsTrigger(attributes0) || PxFilterObjectIsTrigger(attributes1)) {
        pairFlags = PxPairFlag::eTRIGGER_DEFAULT;
        return PxFilterFlag::eDEFAULT;
    }

    pairFlags = PxPairFlag::eCONTACT_DEFAULT |
                PxPairFlag::eNOTIFY_TOUCH_FOUND |
                PxPairFlag::eNOTIFY_CONTACT_POINTS;
    return PxFilterFlag::eDEFAULT;
}

class PiContactCallback final : public PxSimulationEventCallback {
public:
    void Clear() {
        std::lock_guard<std::mutex> lock(mutex_);
        events_.clear();
    }

    std::vector<CollisionEvent> DrainEvents() {
        std::lock_guard<std::mutex> lock(mutex_);
        std::vector<CollisionEvent> out;
        out.swap(events_);
        return out;
    }

    void onConstraintBreak(PxConstraintInfo*, PxU32) override {}
    void onWake(PxActor**, PxU32) override {}
    void onSleep(PxActor**, PxU32) override {}
    void onAdvance(const PxRigidBody* const*, const PxTransform*, const PxU32) override {}

    void onContact(const PxContactPairHeader& pairHeader, const PxContactPair* pairs, PxU32 nbPairs) override {
        if (pairHeader.flags & (PxContactPairHeaderFlag::eREMOVED_ACTOR_0 | PxContactPairHeaderFlag::eREMOVED_ACTOR_1)) {
            return;
        }
        const PxActor* actor0 = pairHeader.actors[0];
        const PxActor* actor1 = pairHeader.actors[1];
        if (!actor0 || !actor1) return;

        const uint32_t id0 = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(actor0->userData));
        const uint32_t id1 = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(actor1->userData));
        if (id0 == 0 || id1 == 0) return;

        const PxRigidBody* rb0 = actor0->is<PxRigidBody>();
        const PxRigidBody* rb1 = actor1->is<PxRigidBody>();

        for (PxU32 i = 0; i < nbPairs; ++i) {
            const PxContactPair& cp = pairs[i];
            if (cp.flags & (PxContactPairFlag::eREMOVED_SHAPE_0 | PxContactPairFlag::eREMOVED_SHAPE_1)) {
                continue;
            }
            if (!(cp.events & PxPairFlag::eNOTIFY_TOUCH_FOUND)) {
                continue;
            }
            PxContactPairPoint contacts[4];
            const PxU32 count = cp.extractContacts(contacts, 4);
            float maxImpact = 0.0f;
            for (PxU32 c = 0; c < count; ++c) {
                const PxVec3 p = contacts[c].position;
                const PxVec3 n = contacts[c].normal;
                const PxVec3 v0 = rb0 ? PxRigidBodyExt::getVelocityAtPos(*rb0, p) : PxVec3(0.0f);
                const PxVec3 v1 = rb1 ? PxRigidBodyExt::getVelocityAtPos(*rb1, p) : PxVec3(0.0f);
                const float relNormal = std::fabs((v0 - v1).dot(n));
                if (relNormal > maxImpact) maxImpact = relNormal;
            }
            if (maxImpact >= 0.75f) {
                std::lock_guard<std::mutex> lock(mutex_);
                events_.push_back({id0, id1, maxImpact, false});
            }
        }
    }

    void onTrigger(PxTriggerPair* pairs, PxU32 count) override {
        for (PxU32 i = 0; i < count; ++i) {
            const PxTriggerPair& tp = pairs[i];
            if (tp.flags & (PxTriggerPairFlag::eREMOVED_SHAPE_TRIGGER | PxTriggerPairFlag::eREMOVED_SHAPE_OTHER)) {
                continue;
            }
            if (!(tp.status & PxPairFlag::eNOTIFY_TOUCH_FOUND)) {
                continue;
            }
            const PxActor* a0 = tp.triggerActor;
            const PxActor* a1 = tp.otherActor;
            if (!a0 || !a1) continue;
            const uint32_t id0 = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(a0->userData));
            const uint32_t id1 = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(a1->userData));
            if (id0 == 0 || id1 == 0) continue;
            std::lock_guard<std::mutex> lock(mutex_);
            events_.push_back({id0, id1, 0.0f, true});
        }
    }

private:
    std::mutex mutex_;
    std::vector<CollisionEvent> events_;
};

class ExcludeActorQueryFilter final : public PxQueryFilterCallback {
public:
    explicit ExcludeActorQueryFilter(const PxRigidActor* exclude) : exclude_(exclude) {}

    PxQueryHitType::Enum preFilter(const PxFilterData&, const PxShape* shape, const PxRigidActor* actor, PxHitFlags&) override {
        if (!shape || !actor) return PxQueryHitType::eNONE;
        if (actor == exclude_) return PxQueryHitType::eNONE;
        if (shape->getFlags() & PxShapeFlag::eTRIGGER_SHAPE) return PxQueryHitType::eNONE;
        return PxQueryHitType::eBLOCK;
    }

    PxQueryHitType::Enum postFilter(const PxFilterData&, const PxQueryHit&, const PxShape*, const PxRigidActor*) override {
        return PxQueryHitType::eBLOCK;
    }

private:
    const PxRigidActor* exclude_;
};

PxQuat EulerDegToPxQuat(const std::array<float, 3>& deg) {
    const auto q = DirectX::XMQuaternionRotationRollPitchYaw(
        deg[0] * kDegToRad,
        deg[1] * kDegToRad,
        deg[2] * kDegToRad);
    DirectX::XMFLOAT4 f{};
    DirectX::XMStoreFloat4(&f, q);
    return PxQuat(f.x, f.y, f.z, f.w).getNormalized();
}

std::array<float, 3> PxQuatToEulerDeg(const PxQuat& q) {
    const auto dq = DirectX::XMVectorSet(q.x, q.y, q.z, q.w);
    const auto mat = DirectX::XMMatrixRotationQuaternion(dq);
    DirectX::XMFLOAT4X4 m{};
    DirectX::XMStoreFloat4x4(&m, mat);

    const float sinPitch = std::clamp(-m._32, -1.0f, 1.0f);
    const float pitch = std::asin(sinPitch);
    float yaw = 0.0f;
    float roll = 0.0f;

    if (std::cos(pitch) > 1e-4f) {
        yaw = std::atan2(m._31, m._33);
        roll = std::atan2(m._12, m._22);
    } else {
        yaw = std::atan2(-m._13, m._11);
        roll = 0.0f;
    }
    return {pitch * kRadToDeg, yaw * kRadToDeg, roll * kRadToDeg};
}

PxQuat ShortestArcQuat(const PxVec3& fromUnit, const PxVec3& toUnit) {
    const float d = std::clamp(fromUnit.dot(toUnit), -1.0f, 1.0f);
    if (d > 0.9999f) return PxQuat(PxIdentity);
    if (d < -0.9999f) {
        PxVec3 orth = fromUnit.cross(PxVec3(0.0f, 1.0f, 0.0f));
        if (orth.magnitudeSquared() < 1e-6f) orth = fromUnit.cross(PxVec3(0.0f, 0.0f, 1.0f));
        orth.normalize();
        return PxQuat(PxPi, orth);
    }
    const PxVec3 axis = fromUnit.cross(toUnit);
    return PxQuat(axis.x, axis.y, axis.z, 1.0f + d).getNormalized();
}

uint32_t FindEntityIdByName(const Scene& scene, const std::string& name) {
    if (name.empty()) return 0;
    for (const Entity& e : scene.Entities()) {
        if (e.name == name) return e.id;
    }
    return 0;
}

PxConvexMesh* CookConvexFromPoints(PxPhysics* physics, const std::vector<PxVec3>& pts, std::vector<PxConvexMesh*>& ownerList) {
    if (!physics || pts.size() < 4) return nullptr;
    PxConvexMeshDesc desc;
    desc.points.count = static_cast<PxU32>(pts.size());
    desc.points.stride = sizeof(PxVec3);
    desc.points.data = pts.data();
    desc.flags = PxConvexFlag::eCOMPUTE_CONVEX;
    desc.vertexLimit = 128;

    PxCookingParams params(physics->getTolerancesScale());
    PxDefaultMemoryOutputStream buf;
    PxConvexMeshCookingResult::Enum result = PxConvexMeshCookingResult::eFAILURE;
    if (!PxCookConvexMesh(params, desc, buf, &result)) {
        return nullptr;
    }
    PxDefaultMemoryInputData input(buf.getData(), buf.getSize());
    PxConvexMesh* mesh = physics->createConvexMesh(input);
    if (mesh) ownerList.push_back(mesh);
    return mesh;
}

PxTriangleMesh* CookTriangleMesh(PxPhysics* physics, const std::vector<PxVec3>& verts, const std::vector<uint32_t>& indices, std::vector<PxTriangleMesh*>& ownerList) {
    if (!physics || verts.size() < 3 || indices.size() < 3) return nullptr;
    PxTriangleMeshDesc desc;
    desc.points.count = static_cast<PxU32>(verts.size());
    desc.points.stride = sizeof(PxVec3);
    desc.points.data = verts.data();
    desc.triangles.count = static_cast<PxU32>(indices.size() / 3);
    desc.triangles.stride = 3 * sizeof(uint32_t);
    desc.triangles.data = indices.data();

    PxCookingParams params(physics->getTolerancesScale());
    params.meshPreprocessParams |= PxMeshPreprocessingFlag::eDISABLE_CLEAN_MESH;
    PxDefaultMemoryOutputStream buf;
    PxTriangleMeshCookingResult::Enum result = PxTriangleMeshCookingResult::eFAILURE;
    if (!PxCookTriangleMesh(params, desc, buf, &result)) {
        return nullptr;
    }
    PxDefaultMemoryInputData input(buf.getData(), buf.getSize());
    PxTriangleMesh* mesh = physics->createTriangleMesh(input);
    if (mesh) ownerList.push_back(mesh);
    return mesh;
}

std::vector<PxVec3> BuildCylinderPoints(float bottomR, float topR, float halfHeight, int segments = 16) {
    std::vector<PxVec3> pts;
    pts.reserve(static_cast<size_t>(segments) * 2u);
    for (int i = 0; i < segments; ++i) {
        const float a = (static_cast<float>(i) / static_cast<float>(segments)) * kTwoPi;
        const float c = std::cos(a);
        const float s = std::sin(a);
        pts.emplace_back(bottomR * c, -halfHeight, bottomR * s);
        pts.emplace_back(topR * c, +halfHeight, topR * s);
    }
    return pts;
}

PxTransform ComputeWorldPxTransform(const Scene& scene, const Entity& entity) {
    const TransformComponent wt = scene.ComputeWorldTransform(entity.id);
    return PxTransform(PxVec3(wt.position[0], wt.position[1], wt.position[2]), EulerDegToPxQuat(wt.rotationDeg));
}

void WriteWorldPoseToEntity(const Scene& scene, Entity& entity, const PxVec3& worldPos, const PxQuat* worldRot) {
    if (entity.parentId == 0) {
        entity.transform.position = {worldPos.x, worldPos.y, worldPos.z};
        if (worldRot) entity.transform.rotationDeg = PxQuatToEulerDeg(*worldRot);
        return;
    }
    const std::array<float, 16> pm = scene.ComputeWorldMatrix(entity.parentId);
    const DirectX::XMFLOAT4X4 pmf(pm.data());
    DirectX::XMVECTOR det{};
    const DirectX::XMMATRIX invParent = DirectX::XMMatrixInverse(&det, DirectX::XMLoadFloat4x4(&pmf));
    if (std::fabs(DirectX::XMVectorGetX(det)) > 1e-8f) {
        const DirectX::XMVECTOR lp = DirectX::XMVector3TransformCoord(
            DirectX::XMVectorSet(worldPos.x, worldPos.y, worldPos.z, 1.0f), invParent);
        DirectX::XMFLOAT3 lpf{};
        DirectX::XMStoreFloat3(&lpf, lp);
        entity.transform.position = {lpf.x, lpf.y, lpf.z};
    } else {
        entity.transform.position = {worldPos.x, worldPos.y, worldPos.z};
    }
    if (worldRot) {
        const TransformComponent pt = scene.ComputeWorldTransform(entity.parentId);
        const PxQuat pq = EulerDegToPxQuat(pt.rotationDeg);
        const PxQuat localQ = pq.getConjugate() * (*worldRot);
        entity.transform.rotationDeg = PxQuatToEulerDeg(localQ);
    }
}

PxShape* AttachShapeForEntity(
    PxPhysics* physics,
    PxRigidActor* actor,
    const Entity& entity,
    const std::array<float, 3>& worldScale,
    PxMaterial* material,
    std::vector<PxConvexMesh*>& convexMeshes,
    std::vector<PxTriangleMesh*>& triangleMeshes) {
    const float sx = std::max(0.02f, std::fabs(worldScale[0]));
    const float sy = std::max(0.02f, std::fabs(worldScale[1]));
    const float sz = std::max(0.02f, std::fabs(worldScale[2]));

    PhysicsShapeType shapeType = entity.physics.shapeType;
    if (shapeType == PhysicsShapeType::Auto) {
        switch (entity.primitive) {
        case PrimitiveType::Cube:       shapeType = PhysicsShapeType::Box; break;
        case PrimitiveType::Sphere:     shapeType = PhysicsShapeType::Sphere; break;
        case PrimitiveType::Pyramid:    shapeType = PhysicsShapeType::ConvexHull; break;
        case PrimitiveType::Plane:      shapeType = PhysicsShapeType::Plane; break;
        case PrimitiveType::CustomMesh:
            shapeType = (entity.physics.motionType == PhysicsMotionType::Static && !entity.vehicle.enabled)
                ? PhysicsShapeType::TriangleMesh
                : PhysicsShapeType::ConvexHull;
            break;
        default: shapeType = PhysicsShapeType::Box; break;
        }
    }

    const PxShapeFlags flags = entity.physics.isSensor
        ? (PxShapeFlag::eTRIGGER_SHAPE | PxShapeFlag::eSCENE_QUERY_SHAPE)
        : (PxShapeFlag::eSIMULATION_SHAPE | PxShapeFlag::eSCENE_QUERY_SHAPE);

    PxTransform localPose(PxIdentity);
    PxShape* created = nullptr;

    switch (shapeType) {
    case PhysicsShapeType::Box:
        created = physics->createShape(PxBoxGeometry(0.5f * sx, 0.5f * sy, 0.5f * sz), *material, true, flags);
        break;

    case PhysicsShapeType::Sphere:
        created = physics->createShape(PxSphereGeometry(0.5f * std::max({sx, sy, sz})), *material, true, flags);
        break;

    case PhysicsShapeType::Capsule: {
        const float radius = 0.5f * std::max(sx, sz);
        const float halfHeight = std::max(0.01f, 0.5f * sy - radius);
        localPose = PxTransform(PxQuat(PxHalfPi, PxVec3(0.0f, 0.0f, 1.0f)));
        created = physics->createShape(PxCapsuleGeometry(radius, halfHeight), *material, true, flags);
        break;
    }

    case PhysicsShapeType::Cylinder: {
        const float radius = 0.5f * std::max(sx, sz);
        const float halfHeight = 0.5f * sy;
        if (PxConvexMesh* cm = CookConvexFromPoints(physics, BuildCylinderPoints(radius, radius, halfHeight), convexMeshes)) {
            created = physics->createShape(PxConvexMeshGeometry(cm), *material, true, flags);
        }
        break;
    }

    case PhysicsShapeType::TaperedCylinder: {
        const float halfHeight = 0.5f * sy;
        const float bottomR = 0.5f * std::max(sx, sz);
        const float topR = std::max(0.02f, 0.5f * bottomR);
        if (PxConvexMesh* cm = CookConvexFromPoints(physics, BuildCylinderPoints(bottomR, topR, halfHeight), convexMeshes)) {
            created = physics->createShape(PxConvexMeshGeometry(cm), *material, true, flags);
        }
        break;
    }

    case PhysicsShapeType::Plane: {
        constexpr float halfThickness = 0.05f;
        localPose = PxTransform(PxVec3(0.0f, -halfThickness, 0.0f));
        created = physics->createShape(PxBoxGeometry(0.5f * sx, halfThickness, 0.5f * sz), *material, true, flags);
        break;
    }

    case PhysicsShapeType::TriangleMesh: {
        if (entity.primitive == PrimitiveType::CustomMesh && !entity.meshPath.empty()) {
            std::string err;
            auto mesh = ModelLoader::LoadCached(entity.meshPath, err);
            if (mesh && mesh->vertices.size() >= 3 && mesh->indices.size() >= 3) {
                const bool isStatic = (entity.physics.motionType == PhysicsMotionType::Static && !entity.vehicle.enabled);
                if (isStatic) {
                    std::vector<PxVec3> verts;
                    verts.reserve(mesh->vertices.size());
                    for (const auto& v : mesh->vertices) {
                        verts.emplace_back(v.position[0] * sx, v.position[1] * sy, v.position[2] * sz);
                    }
                    if (PxTriangleMesh* tm = CookTriangleMesh(physics, verts, mesh->indices, triangleMeshes)) {
                        created = physics->createShape(PxTriangleMeshGeometry(tm), *material, true, flags);
                    }
                } else {
                    // PhysX dynamic bodies cannot use non-kinematic triangle meshes; cook a convex hull fallback.
                    const size_t step = std::max<size_t>(1, mesh->vertices.size() / 128);
                    std::vector<PxVec3> pts;
                    pts.reserve(128);
                    for (size_t i = 0; i < mesh->vertices.size(); i += step) {
                        const auto& p = mesh->vertices[i].position;
                        pts.emplace_back(p[0] * sx, p[1] * sy, p[2] * sz);
                    }
                    if (PxConvexMesh* cm = CookConvexFromPoints(physics, pts, convexMeshes)) {
                        created = physics->createShape(PxConvexMeshGeometry(cm), *material, true, flags);
                    }
                }
            }
        }
        break;
    }

    case PhysicsShapeType::ConvexHull: {
        if (entity.primitive == PrimitiveType::Pyramid) {
            const float hx = 0.5f * sx;
            const float hy = 0.5f * sy;
            const float hz = 0.5f * sz;
            const std::vector<PxVec3> pts{
                PxVec3(0.0f, +hy, 0.0f),
                PxVec3(-hx, -hy, -hz),
                PxVec3(+hx, -hy, -hz),
                PxVec3(+hx, -hy, +hz),
                PxVec3(-hx, -hy, +hz)
            };
            if (PxConvexMesh* cm = CookConvexFromPoints(physics, pts, convexMeshes)) {
                created = physics->createShape(PxConvexMeshGeometry(cm), *material, true, flags);
            }
        } else if (entity.primitive == PrimitiveType::CustomMesh && !entity.meshPath.empty()) {
            std::string err;
            auto mesh = ModelLoader::LoadCached(entity.meshPath, err);
            if (mesh && !mesh->vertices.empty()) {
                const size_t step = std::max<size_t>(1, mesh->vertices.size() / 128);
                std::vector<PxVec3> pts;
                pts.reserve(128);
                for (size_t i = 0; i < mesh->vertices.size(); i += step) {
                    const auto& p = mesh->vertices[i].position;
                    pts.emplace_back(p[0] * sx, p[1] * sy, p[2] * sz);
                }
                if (PxConvexMesh* cm = CookConvexFromPoints(physics, pts, convexMeshes)) {
                    created = physics->createShape(PxConvexMeshGeometry(cm), *material, true, flags);
                }
                if (!created) {
                    const float cx = 0.5f * (mesh->boundsMin[0] + mesh->boundsMax[0]) * entity.transform.scale[0];
                    const float cy = 0.5f * (mesh->boundsMin[1] + mesh->boundsMax[1]) * entity.transform.scale[1];
                    const float cz = 0.5f * (mesh->boundsMin[2] + mesh->boundsMax[2]) * entity.transform.scale[2];
                    const float bx = std::max(0.02f, (mesh->boundsMax[0] - mesh->boundsMin[0]) * sx);
                    const float by = std::max(0.02f, (mesh->boundsMax[1] - mesh->boundsMin[1]) * sy);
                    const float bz = std::max(0.02f, (mesh->boundsMax[2] - mesh->boundsMin[2]) * sz);
                    localPose = PxTransform(PxVec3(cx, cy, cz));
                    created = physics->createShape(PxBoxGeometry(0.5f * bx, 0.5f * by, 0.5f * bz), *material, true, flags);
                }
            }
        }
        break;
    }

    default:
        break;
    }

    if (!created) {
        localPose = PxTransform(PxIdentity);
        created = physics->createShape(PxBoxGeometry(0.5f * sx, 0.5f * sy, 0.5f * sz), *material, true, flags);
    }
    if (!created) return nullptr;

    created->setLocalPose(localPose);
    created->setContactOffset(0.02f);
    created->setRestOffset(0.0f);
    actor->attachShape(*created);
    created->release(); // actor now holds the reference
    return created;
}

} // namespace

struct PhysicsWorld::Impl {
    struct VehicleWheelState {
        PxVec3 localMount{0.0f};
        bool grounded = false;
        float compression = 0.0f;
        float suspLength = 0.25f;
        float steerAngle = 0.0f;
        float spinAngle = 0.0f;
        PxVec3 worldPos{0.0f};
        PxQuat worldRot{PxIdentity};
    };

    struct VehicleRuntime {
        uint32_t entityId = 0;
        PxRigidDynamic* chassis = nullptr;
        float wheelRadius = 0.35f;
        float wheelWidth = 0.25f;
        float suspMin = 0.12f;
        float suspMax = 0.38f;
        float suspFreq = 1.65f;
        float suspDamp = 0.9f;
        float maxSteerDeg = 34.0f;
        float maxEngineTorque = 420.0f;
        float maxBrakeTorque = 1800.0f;
        float maxHandBrakeTorque = 2400.0f;
        bool fourWheelDrive = true;
        bool driveFromInput = true;
        float throttle = 0.0f;
        float brake = 0.0f;
        float steer = 0.0f;
        float smoothedSteer = 0.0f;
        bool handbrake = false;
        float engineRpm = 1000.0f;
        int gear = 1;
        int groundedWheels = 0;
        std::array<VehicleWheelState, 4> wheels{};
        std::array<uint32_t, 4> wheelEntityIds{0, 0, 0, 0};
    };

    struct CharacterRuntime {
        uint32_t entityId = 0;
        PxCapsuleController* controller = nullptr;
        float footOffset = 0.9f;
        float moveSpeed = 6.0f;
        float jumpSpeed = 5.5f;
        bool driveFromInput = true;
        std::array<float, 2> moveXZ{0.0f, 0.0f};
        bool jumpRequested = false;
        float verticalVelocity = 0.0f;
        bool grounded = false;
    };

    struct SoftBodyCloth {
        uint32_t entityId = 0;
        int width = 0;
        int height = 0;
        float spacing = 0.25f;
        float compliance = 0.0005f;
        std::vector<PxVec3> pos;
        std::vector<PxVec3> prevPos;
        std::vector<uint8_t> pinned;
        struct DistConstraint {
            uint32_t a = 0;
            uint32_t b = 0;
            float restLen = 0.0f;
        };
        std::vector<DistConstraint> links;
    };

    struct BuoyancyEntry {
        PxRigidDynamic* actor = nullptr;
        float surfaceY = 0.0f;
        float buoyancy = 1.15f;
    };

    struct GravityScaleEntry {
        PxRigidDynamic* actor = nullptr;
        float factor = 1.0f;
    };

    struct RagdollInstance {
        std::vector<PxRigidDynamic*> actors;
        std::vector<PxJoint*> joints;
    };

    bool running = false;
    float accumulator = 0.0f;
    int workerThreads = 2;

    PxDefaultAllocator allocator;
    PiPxErrorCallback errorCallback;
    PiContactCallback contactCallback;

    PxFoundation* foundation = nullptr;
    PxPhysics* physics = nullptr;
    PxDefaultCpuDispatcher* dispatcher = nullptr;
    PxScene* pxScene = nullptr;
    PxControllerManager* controllerManager = nullptr;
    PxMaterial* defaultMaterial = nullptr;

    std::vector<PxMaterial*> materials;
    std::vector<PxConvexMesh*> convexMeshes;
    std::vector<PxTriangleMesh*> triangleMeshes;
    std::unordered_map<uint32_t, PxRigidActor*> entityToActor;
    std::vector<PxJoint*> joints;
    std::vector<VehicleRuntime> vehicles;
    std::vector<CharacterRuntime> characters;
    std::unordered_map<uint32_t, SoftBodyCloth> softBodies;
    std::vector<BuoyancyEntry> buoyancies;
    std::vector<GravityScaleEntry> gravityScales;
    std::vector<RagdollInstance> ragdolls;
    CollisionCallback collisionCallback;

    void StepVehicles(float dt) {
        static constexpr float kGearRatios[6] = {3.10f, 2.20f, 1.65f, 1.28f, 1.02f, 0.82f};
        constexpr float kFinalDrive = 3.85f;
        const float maxDt = std::max(1e-4f, dt);

        for (auto& v : vehicles) {
            PxRigidDynamic* chassis = v.chassis;
            if (!chassis) continue;

            const PxTransform pose = chassis->getGlobalPose();
            const PxVec3 chassisRight = pose.q.rotate(PxVec3(1.0f, 0.0f, 0.0f));
            const PxVec3 chassisUp = pose.q.rotate(PxVec3(0.0f, 1.0f, 0.0f));
            const PxVec3 chassisFwd = pose.q.rotate(PxVec3(0.0f, 0.0f, 1.0f));
            const PxVec3 chassisVel = chassis->getLinearVelocity();
            const float fwdSpeed = chassisVel.dot(chassisFwd);
            const float mass = std::max(100.0f, chassis->getMass());

            // Smooth + speed-sensitive steering (positive steer = right turn in Pi LH coordinates)
            const float steerRate = (std::fabs(v.steer) > std::fabs(v.smoothedSteer)) ? 9.0f : 14.0f;
            v.smoothedSteer += (v.steer - v.smoothedSteer) * std::min(1.0f, steerRate * maxDt);
            const float speedAtten = 1.0f / (1.0f + std::max(0.0f, std::fabs(fwdSpeed) - 7.0f) * 0.065f);
            const float frontSteerRad = v.smoothedSteer * speedAtten * (v.maxSteerDeg * kDegToRad);

            float driveCmd = 0.0f;
            float brakeCmd = 0.0f;
            if (v.brake > 0.05f && fwdSpeed > 1.5f) {
                driveCmd = 0.0f;
                brakeCmd = v.brake;
            } else if (v.brake > 0.05f && fwdSpeed <= 1.5f) {
                driveCmd = -v.brake;
                brakeCmd = 0.0f;
            } else {
                driveCmd = v.throttle;
                brakeCmd = 0.0f;
            }

            // Simple 6-speed automatic gearbox telemetry + torque multiplier
            const float wheelCirc = kTwoPi * v.wheelRadius;
            const float wheelRpm = (std::fabs(fwdSpeed) / std::max(0.2f, wheelCirc)) * 60.0f;
            if (driveCmd < -0.05f) {
                v.gear = -1;
                v.engineRpm = std::clamp(1000.0f + wheelRpm * 2.90f * kFinalDrive, 1000.0f, 7600.0f);
            } else {
                if (v.gear < 1) v.gear = 1;
                float estRpm = wheelRpm * kGearRatios[v.gear - 1] * kFinalDrive;
                if (estRpm > 6600.0f && v.gear < 6) ++v.gear;
                else if (estRpm < 2600.0f && v.gear > 1) --v.gear;
                v.engineRpm = std::clamp(1000.0f + wheelRpm * kGearRatios[v.gear - 1] * kFinalDrive + std::fabs(driveCmd) * 650.0f, 1000.0f, 7600.0f);
            }

            const float gearRatio = (v.gear < 0) ? 2.90f : kGearRatios[std::clamp(v.gear - 1, 0, 5)];
            const float travel = std::max(0.05f, v.suspMax - v.suspMin);
            const float omega = kTwoPi * std::clamp(v.suspFreq, 1.3f, 2.2f);
            const float cornerMass = mass * 0.25f;
            const float springK = cornerMass * omega * omega;
            const float damperC = 2.0f * std::clamp(v.suspDamp, 0.7f, 1.25f) * std::sqrt(springK * cornerMass);
            const float rayLen = v.suspMax + v.wheelRadius;

            ExcludeActorQueryFilter filter(chassis);
            PxQueryFilterData qfd(PxQueryFlag::eSTATIC | PxQueryFlag::eDYNAMIC | PxQueryFlag::ePREFILTER);
            std::array<float, 4> suspForces{0.0f, 0.0f, 0.0f, 0.0f};
            std::array<PxVec3, 4> hitPoints{};
            std::array<PxVec3, 4> hitNormals{};
            int groundedCount = 0;

            for (int i = 0; i < 4; ++i) {
                auto& w = v.wheels[i];
                const bool isFront = (i < 2);
                w.steerAngle = isFront ? frontSteerRad : 0.0f;

                const PxVec3 mountWorld = pose.transform(w.localMount);
                PxRaycastBuffer hitBuf;
                const bool hit = pxScene->raycast(
                    mountWorld,
                    -chassisUp,
                    rayLen,
                    hitBuf,
                    PxHitFlag::ePOSITION | PxHitFlag::eNORMAL,
                    qfd,
                    &filter);

                if (hit && hitBuf.block.normal.y > 0.25f) {
                    w.grounded = true;
                    ++groundedCount;
                    const float dist = hitBuf.block.distance;
                    w.suspLength = std::clamp(dist - v.wheelRadius, v.suspMin, v.suspMax);
                    const float disp = v.suspMax - w.suspLength;
                    w.compression = std::clamp(disp / travel, 0.0f, 1.0f);

                    const PxVec3 ptVel = PxRigidBodyExt::getVelocityAtPos(*chassis, hitBuf.block.position);
                    const float velAlongUp = ptVel.dot(chassisUp);
                    const float fN = std::max(0.0f, springK * disp - damperC * velAlongUp);
                    suspForces[i] = fN;
                    hitPoints[i] = hitBuf.block.position;
                    hitNormals[i] = hitBuf.block.normal;
                } else {
                    w.grounded = false;
                    w.suspLength = v.suspMax;
                    w.compression = 0.0f;
                }

                // Update visual wheel pose
                w.spinAngle = std::fmod(w.spinAngle + (fwdSpeed / std::max(0.15f, v.wheelRadius)) * maxDt, kTwoPi * 64.0f);
                w.worldPos = mountWorld - chassisUp * w.suspLength;
                const PxQuat steerQ(w.steerAngle, PxVec3(0.0f, 1.0f, 0.0f));
                const PxQuat spinQ(w.spinAngle, PxVec3(1.0f, 0.0f, 0.0f));
                w.worldRot = (pose.q * steerQ * spinQ).getNormalized();
            }

            // Anti-roll bars (FL-FR and RL-RR) keep cornering planted without lifting inside wheels.
            constexpr float kAntiRollK = 1800.0f;
            const float arbFront = (v.wheels[0].compression - v.wheels[1].compression) * kAntiRollK;
            const float arbRear = (v.wheels[2].compression - v.wheels[3].compression) * kAntiRollK;
            if (v.wheels[0].grounded) suspForces[0] = std::max(0.0f, suspForces[0] + arbFront);
            if (v.wheels[1].grounded) suspForces[1] = std::max(0.0f, suspForces[1] - arbFront);
            if (v.wheels[2].grounded) suspForces[2] = std::max(0.0f, suspForces[2] + arbRear);
            if (v.wheels[3].grounded) suspForces[3] = std::max(0.0f, suspForces[3] - arbRear);

            const float drivenWheels = v.fourWheelDrive ? 4.0f : 2.0f;
            const PxVec3 forceOriginBase = pose.transform(PxVec3(0.0f, -0.36f, 0.0f));
            for (int i = 0; i < 4; ++i) {
                auto& w = v.wheels[i];
                if (!w.grounded) continue;

                const PxVec3 applyPos = pose.transform(PxVec3(w.localMount.x, -0.38f, w.localMount.z));
                PxRigidBodyExt::addForceAtPos(*chassis, hitNormals[i] * suspForces[i], applyPos, PxForceMode::eFORCE, true);

                const PxQuat steerQ(w.steerAngle, chassisUp);
                const PxVec3 wheelFwd = steerQ.rotate(chassisFwd).getNormalized();
                const PxVec3 wheelRight = steerQ.rotate(chassisRight).getNormalized();
                const PxVec3 ptVel = PxRigidBodyExt::getVelocityAtPos(*chassis, hitPoints[i]);
                const float vLong = ptVel.dot(wheelFwd);
                const float vLat = ptVel.dot(wheelRight);

                const bool isDriven = v.fourWheelDrive || (i >= 2);
                const bool isRear = (i >= 2);
                float longForce = 0.0f;
                if (isDriven && std::fabs(driveCmd) > 0.01f) {
                    const float wheelTorque = driveCmd * v.maxEngineTorque * gearRatio * kFinalDrive / drivenWheels;
                    longForce += wheelTorque / std::max(0.15f, v.wheelRadius);
                }
                if (brakeCmd > 0.01f) {
                    const float brakeF = (brakeCmd * v.maxBrakeTorque) / std::max(0.15f, v.wheelRadius);
                    longForce += -std::copysign(std::min(brakeF, std::fabs(vLong) * cornerMass / maxDt), vLong);
                }
                if (v.handbrake && isRear) {
                    const float hbF = v.maxHandBrakeTorque / std::max(0.15f, v.wheelRadius);
                    longForce += -std::copysign(std::min(hbF, std::fabs(vLong) * cornerMass / maxDt), vLong);
                }
                // Mild rolling resistance
                longForce -= vLong * (cornerMass * 0.18f);

                // Clamp longitudinal force to tire grip budget
                const float maxGripLong = suspForces[i] * 2.4f;
                longForce = std::clamp(longForce, -maxGripLong, maxGripLong);

                // Lateral grip (rear slightly stiffer for predictable stability; relaxed when handbrake drifts)
                float gripMul = isRear ? 5.6f : 4.6f;
                if (v.handbrake && isRear) gripMul = 0.9f;
                const float maxGripLat = suspForces[i] * gripMul;
                const float desiredLatF = -vLat * (cornerMass * 9.5f);
                const float latForce = std::clamp(desiredLatF, -maxGripLat, maxGripLat);

                const PxVec3 tireForce = wheelFwd * longForce + wheelRight * latForce;
                PxRigidBodyExt::addForceAtPos(*chassis, tireForce, applyPos, PxForceMode::eFORCE, true);
            }

            // Grounded lateral-skid stabilizer (off during handbrake drift)
            if (!v.handbrake && groundedCount >= 3) {
                PxVec3 vel = chassis->getLinearVelocity();
                const float latSpeed = vel.dot(chassisRight);
                vel -= chassisRight * (latSpeed * std::min(0.45f, 6.5f * maxDt));
                chassis->setLinearVelocity(vel);
            }

            // Gentle yaw damping when completely unsteered so straight-line tracking stays crisp
            if (groundedCount >= 2 && std::fabs(v.steer) < 0.02f && !v.handbrake) {
                PxVec3 angVel = chassis->getAngularVelocity();
                angVel.y *= std::max(0.0f, 1.0f - 2.2f * maxDt);
                chassis->setAngularVelocity(angVel);
            }

            (void)forceOriginBase;
            v.groundedWheels = groundedCount;
        }
    }

    void StepSoftBodies(float dt) {
        const PxVec3 gravity = pxScene ? pxScene->getGravity() : PxVec3(0.0f, -9.81f, 0.0f);
        const float dtSq = dt * dt;

        for (auto& [id, cloth] : softBodies) {
            (void)id;
            const size_t n = cloth.pos.size();
            for (size_t i = 0; i < n; ++i) {
                if (cloth.pinned[i]) continue;
                const PxVec3 vel = (cloth.pos[i] - cloth.prevPos[i]) * 0.99f;
                cloth.prevPos[i] = cloth.pos[i];
                cloth.pos[i] += vel + gravity * dtSq;
            }

            const float stiffness = std::clamp(1.0f / (1.0f + cloth.compliance * 100.0f), 0.2f, 1.0f);
            for (int iter = 0; iter < 5; ++iter) {
                for (const auto& link : cloth.links) {
                    PxVec3& pa = cloth.pos[link.a];
                    PxVec3& pb = cloth.pos[link.b];
                    const PxVec3 delta = pb - pa;
                    const float len = delta.magnitude();
                    if (len < 1e-6f) continue;
                    const float diff = ((len - link.restLen) / len) * stiffness;
                    const bool pinA = cloth.pinned[link.a] != 0;
                    const bool pinB = cloth.pinned[link.b] != 0;
                    if (pinA && pinB) continue;
                    if (pinA) {
                        pb -= delta * diff;
                    } else if (pinB) {
                        pa += delta * diff;
                    } else {
                        pa += delta * (0.5f * diff);
                        pb -= delta * (0.5f * diff);
                    }
                }
            }

            // Simple ground collision via PhysX downward raycast per vertex
            if (pxScene) {
                PxQueryFilterData qfd(PxQueryFlag::eSTATIC);
                for (size_t i = 0; i < n; ++i) {
                    if (cloth.pinned[i]) continue;
                    PxRaycastBuffer hit;
                    const PxVec3 start = cloth.pos[i] + PxVec3(0.0f, 0.2f, 0.0f);
                    if (pxScene->raycast(start, PxVec3(0.0f, -1.0f, 0.0f), 0.24f, hit, PxHitFlag::ePOSITION, qfd)) {
                        const float minY = hit.block.position.y + 0.03f;
                        if (cloth.pos[i].y < minY) {
                            cloth.pos[i].y = minY;
                        }
                    }
                }
            }
        }
    }

    void ShutdownSystem() {
        contactCallback.Clear();

        if (controllerManager) {
            controllerManager->purgeControllers();
            controllerManager->release();
            controllerManager = nullptr;
        }
        for (PxJoint* j : joints) {
            if (j) j->release();
        }
        joints.clear();

        for (auto& r : ragdolls) {
            for (PxJoint* j : r.joints) {
                if (j) j->release();
            }
            for (PxRigidDynamic* a : r.actors) {
                if (a) a->release();
            }
        }
        ragdolls.clear();

        for (auto& [id, actor] : entityToActor) {
            (void)id;
            if (actor) actor->release();
        }
        entityToActor.clear();

        for (PxTriangleMesh* tm : triangleMeshes) {
            if (tm) tm->release();
        }
        triangleMeshes.clear();

        for (PxConvexMesh* cm : convexMeshes) {
            if (cm) cm->release();
        }
        convexMeshes.clear();

        for (PxMaterial* m : materials) {
            if (m) m->release();
        }
        materials.clear();
        defaultMaterial = nullptr;

        vehicles.clear();
        characters.clear();
        softBodies.clear();
        buoyancies.clear();
        gravityScales.clear();

        if (pxScene) {
            pxScene->release();
            pxScene = nullptr;
        }
        if (dispatcher) {
            dispatcher->release();
            dispatcher = nullptr;
        }
        if (physics) {
            PxCloseExtensions();
            physics->release();
            physics = nullptr;
        }
        if (foundation) {
            foundation->release();
            foundation = nullptr;
        }

        running = false;
        accumulator = 0.0f;
    }

    VehicleRuntime* FindVehicle(uint32_t entityId) {
        for (auto& v : vehicles) {
            if (v.entityId == entityId) return &v;
        }
        return nullptr;
    }

    const VehicleRuntime* FindVehicle(uint32_t entityId) const {
        for (const auto& v : vehicles) {
            if (v.entityId == entityId) return &v;
        }
        return nullptr;
    }

    CharacterRuntime* FindCharacter(uint32_t entityId) {
        for (auto& c : characters) {
            if (c.entityId == entityId) return &c;
        }
        return nullptr;
    }

    const CharacterRuntime* FindCharacter(uint32_t entityId) const {
        for (const auto& c : characters) {
            if (c.entityId == entityId) return &c;
        }
        return nullptr;
    }
};

PhysicsWorld::PhysicsWorld() : impl_(std::make_unique<Impl>()) {}

PhysicsWorld::~PhysicsWorld() {
    Stop();
}

bool PhysicsWorld::Start(Scene& scene, std::string& outError) {
    Stop();

    impl_->foundation = PxCreateFoundation(PX_PHYSICS_VERSION, impl_->allocator, impl_->errorCallback);
    if (!impl_->foundation) {
        outError = "NVIDIA PhysX: PxCreateFoundation failed.";
        Logger::Instance().Error(outError);
        return false;
    }

    PxTolerancesScale scale;
    impl_->physics = PxCreatePhysics(PX_PHYSICS_VERSION, *impl_->foundation, scale, true, nullptr);
    if (!impl_->physics) {
        outError = "NVIDIA PhysX: PxCreatePhysics failed.";
        Logger::Instance().Error(outError);
        impl_->ShutdownSystem();
        return false;
    }

    if (!PxInitExtensions(*impl_->physics, nullptr)) {
        outError = "NVIDIA PhysX: PxInitExtensions failed.";
        Logger::Instance().Error(outError);
        impl_->ShutdownSystem();
        return false;
    }

    const unsigned hwThreads = std::thread::hardware_concurrency();
    impl_->workerThreads = static_cast<int>(std::clamp(hwThreads > 1 ? hwThreads - 1 : 1u, 1u, 8u));
    impl_->dispatcher = PxDefaultCpuDispatcherCreate(static_cast<PxU32>(impl_->workerThreads));
    if (!impl_->dispatcher) {
        outError = "NVIDIA PhysX: PxDefaultCpuDispatcherCreate failed.";
        Logger::Instance().Error(outError);
        impl_->ShutdownSystem();
        return false;
    }

    const auto& g = scene.Physics().gravity;
    PxSceneDesc sceneDesc(scale);
    sceneDesc.gravity = PxVec3(g[0], g[1], g[2]);
    sceneDesc.cpuDispatcher = impl_->dispatcher;
    sceneDesc.filterShader = PiPhysXFilterShader;
    sceneDesc.simulationEventCallback = &impl_->contactCallback;
    sceneDesc.flags |= PxSceneFlag::eENABLE_PCM | PxSceneFlag::eENABLE_CCD;

    impl_->pxScene = impl_->physics->createScene(sceneDesc);
    if (!impl_->pxScene) {
        outError = "NVIDIA PhysX: createScene failed.";
        Logger::Instance().Error(outError);
        impl_->ShutdownSystem();
        return false;
    }

    impl_->defaultMaterial = impl_->physics->createMaterial(0.6f, 0.55f, 0.1f);
    if (impl_->defaultMaterial) {
        impl_->materials.push_back(impl_->defaultMaterial);
    }

    uint32_t createdBodies = 0;

    // 1. Rigid bodies + buoyancy registrations
    for (const Entity& entity : scene.Entities()) {
        if (!entity.physics.enabled && !entity.vehicle.enabled) continue;
        if (entity.character.enabled || entity.softBody.enabled) continue;

        const float mu = std::clamp(entity.physics.friction, 0.0f, 2.0f);
        const float rest = std::clamp(entity.physics.restitution, 0.0f, 1.0f);
        PxMaterial* mat = impl_->physics->createMaterial(mu, mu * 0.9f, rest);
        if (!mat) mat = impl_->defaultMaterial;
        else impl_->materials.push_back(mat);

        const TransformComponent wt = scene.ComputeWorldTransform(entity.id);
        const PxTransform pose(
            PxVec3(wt.position[0], wt.position[1], wt.position[2]),
            EulerDegToPxQuat(wt.rotationDeg));

        const PhysicsMotionType effectiveMotion = entity.vehicle.enabled
            ? PhysicsMotionType::Dynamic
            : entity.physics.motionType;

        PxRigidActor* actor = nullptr;
        if (effectiveMotion == PhysicsMotionType::Static) {
            actor = impl_->physics->createRigidStatic(pose);
        } else {
            PxRigidDynamic* dyn = impl_->physics->createRigidDynamic(pose);
            if (dyn) {
                if (effectiveMotion == PhysicsMotionType::Kinematic) {
                    dyn->setRigidBodyFlag(PxRigidBodyFlag::eKINEMATIC, true);
                }
                dyn->setLinearDamping(std::clamp(entity.physics.linearDamping, 0.0f, 10.0f));
                dyn->setAngularDamping(entity.vehicle.enabled
                    ? std::max(0.8f, entity.physics.angularDamping)
                    : std::clamp(entity.physics.angularDamping, 0.0f, 10.0f));
                dyn->setSleepThreshold(
                    (entity.vehicle.enabled || !entity.physics.allowSleeping) ? 0.0f : 0.005f);
                if (entity.vehicle.enabled) {
                    dyn->setRigidBodyFlag(PxRigidBodyFlag::eENABLE_CCD, true);
                }
                if (effectiveMotion == PhysicsMotionType::Dynamic) {
                    if (entity.physics.gravityFactor == 0.0f) {
                        dyn->setActorFlag(PxActorFlag::eDISABLE_GRAVITY, true);
                    } else if (std::fabs(entity.physics.gravityFactor - 1.0f) > 1e-4f) {
                        impl_->gravityScales.push_back({dyn, entity.physics.gravityFactor});
                    }
                }
            }
            actor = dyn;
        }

        if (!actor) {
            outError = "NVIDIA PhysX failed to allocate actor for '" + entity.name + "'.";
            Logger::Instance().Error(outError);
            impl_->ShutdownSystem();
            return false;
        }

        if (!AttachShapeForEntity(impl_->physics, actor, entity, wt.scale, mat, impl_->convexMeshes, impl_->triangleMeshes)) {
            actor->release();
            outError = "NVIDIA PhysX failed to attach shape for '" + entity.name + "'.";
            Logger::Instance().Error(outError);
            impl_->ShutdownSystem();
            return false;
        }

        if (PxRigidDynamic* dyn = actor->is<PxRigidDynamic>()) {
            const float targetMass = std::max(0.01f, entity.vehicle.enabled ? std::max(entity.physics.mass, 900.0f) : entity.physics.mass);
            PxRigidBodyExt::setMassAndUpdateInertia(*dyn, targetMass);
            if (entity.vehicle.enabled) {
                // Lower center of mass to keep hard flat cornering planted.
                const float hy = std::max(0.25f, 0.5f * std::fabs(wt.scale[1]));
                dyn->setCMassLocalPose(PxTransform(PxVec3(0.0f, -std::max(0.25f, 0.5f * hy), 0.0f)));
            }
        }

        actor->userData = reinterpret_cast<void*>(static_cast<uintptr_t>(entity.id));
        impl_->pxScene->addActor(*actor);
        impl_->entityToActor[entity.id] = actor;
        ++createdBodies;

        if (entity.physics.buoyancyEnabled && effectiveMotion == PhysicsMotionType::Dynamic) {
            if (PxRigidDynamic* dyn = actor->is<PxRigidDynamic>()) {
                impl_->buoyancies.push_back({dyn, entity.physics.buoyancySurfaceY, entity.physics.buoyancyFactor});
            }
        }
    }

    // 2. Wheeled Vehicles (PhysX Raycast Suspension + Anti-Roll + 6-Speed Auto)
    for (const Entity& entity : scene.Entities()) {
        if (!entity.vehicle.enabled) continue;
        auto it = impl_->entityToActor.find(entity.id);
        if (it == impl_->entityToActor.end()) continue;
        PxRigidDynamic* chassis = it->second->is<PxRigidDynamic>();
        if (!chassis) continue;

        const VehicleComponent& vc = entity.vehicle;
        const TransformComponent vwt = scene.ComputeWorldTransform(entity.id);
        const float hx = std::max(0.5f, 0.5f * std::fabs(vwt.scale[0]));
        const float hy = std::max(0.25f, 0.5f * std::fabs(vwt.scale[1]));
        const float hz = std::max(0.9f, 0.5f * std::fabs(vwt.scale[2]));
        const float wx = hx * 0.92f;
        const float wy = -hy * 0.12f;
        const float wz = hz * 0.72f;

        Impl::VehicleRuntime vr;
        vr.entityId = entity.id;
        vr.chassis = chassis;
        vr.wheelRadius = std::max(0.1f, vc.wheelRadius);
        vr.wheelWidth = std::max(0.05f, vc.wheelWidth);
        vr.suspMin = std::max(0.05f, vc.suspensionMin);
        vr.suspMax = std::max(vr.suspMin + 0.05f, vc.suspensionMax);
        vr.suspFreq = vc.suspensionFrequency;
        vr.suspDamp = vc.suspensionDamping;
        vr.maxSteerDeg = vc.maxSteerAngleDeg;
        vr.maxEngineTorque = std::max(50.0f, vc.maxEngineTorque);
        vr.maxBrakeTorque = std::max(0.0f, vc.maxBrakeTorque);
        vr.maxHandBrakeTorque = std::max(0.0f, vc.maxHandBrakeTorque);
        vr.fourWheelDrive = vc.fourWheelDrive;
        vr.driveFromInput = vc.driveFromInput;
        vr.wheels[0].localMount = PxVec3(-wx, wy,  wz); // FL
        vr.wheels[1].localMount = PxVec3( wx, wy,  wz); // FR
        vr.wheels[2].localMount = PxVec3(-wx, wy, -wz); // RL
        vr.wheels[3].localMount = PxVec3( wx, wy, -wz); // RR
        vr.wheelEntityIds = {
            FindEntityIdByName(scene, vc.wheelEntityFL),
            FindEntityIdByName(scene, vc.wheelEntityFR),
            FindEntityIdByName(scene, vc.wheelEntityRL),
            FindEntityIdByName(scene, vc.wheelEntityRR)
        };
        impl_->vehicles.push_back(std::move(vr));
    }

    // 3. Character Controllers (PxControllerManager + PxCapsuleController)
    for (const Entity& entity : scene.Entities()) {
        if (!entity.character.enabled) continue;
        if (!impl_->controllerManager) {
            impl_->controllerManager = PxCreateControllerManager(*impl_->pxScene);
        }
        if (!impl_->controllerManager) continue;

        const CharacterComponent& cc = entity.character;
        const float r = std::max(0.1f, cc.radius);
        const float cylH = std::max(0.05f, cc.height - 2.0f * r);
        const float footOffset = 0.5f * cylH + r;

        PxCapsuleControllerDesc desc;
        desc.radius = r;
        desc.height = cylH;
        desc.material = impl_->defaultMaterial;
        desc.upDirection = PxVec3(0.0f, 1.0f, 0.0f);
        desc.slopeLimit = std::cos(std::clamp(cc.maxSlopeDeg, 5.0f, 85.0f) * kDegToRad);
        desc.stepOffset = std::min(0.35f, cylH * 0.6f);
        desc.contactOffset = 0.05f;
        const TransformComponent cwt = scene.ComputeWorldTransform(entity.id);
        desc.position = PxExtendedVec3(
            cwt.position[0],
            cwt.position[1] + footOffset,
            cwt.position[2]);

        PxController* rawCtrl = impl_->controllerManager->createController(desc);
        if (!rawCtrl) continue;
        if (PxRigidDynamic* actor = rawCtrl->getActor()) {
            actor->userData = reinterpret_cast<void*>(static_cast<uintptr_t>(entity.id));
        }

        Impl::CharacterRuntime cr;
        cr.entityId = entity.id;
        cr.controller = static_cast<PxCapsuleController*>(rawCtrl);
        cr.footOffset = footOffset;
        cr.moveSpeed = cc.moveSpeed;
        cr.jumpSpeed = cc.jumpSpeed;
        cr.driveFromInput = cc.driveFromInput;
        impl_->characters.push_back(std::move(cr));
    }

    // 4. SoftBody Cloth grids (Verlet/PBD colliding against PhysX scene)
    for (const Entity& entity : scene.Entities()) {
        if (!entity.softBody.enabled) continue;
        const SoftBodyComponent& sc = entity.softBody;
        const int w = std::clamp(sc.gridWidth, 2, 16);
        const int h = std::clamp(sc.gridHeight, 2, 16);
        const float spacing = std::max(0.05f, sc.cellSpacing);

        Impl::SoftBodyCloth cloth;
        cloth.entityId = entity.id;
        cloth.width = w;
        cloth.height = h;
        cloth.spacing = spacing;
        cloth.compliance = std::max(0.0f, sc.compliance);

        const PxTransform basePose = ComputeWorldPxTransform(scene, entity);

        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                const PxVec3 local(
                    (x - 0.5f * (w - 1)) * spacing,
                    (h - 1 - y) * spacing,
                    0.0f);
                const PxVec3 wp = basePose.transform(local);
                cloth.pos.push_back(wp);
                cloth.prevPos.push_back(wp);
                const bool pin = sc.pinTopCorners && (y == 0) && (x == 0 || x == w - 1);
                cloth.pinned.push_back(pin ? 1u : 0u);
            }
        }
        auto addLink = [&](int x0, int y0, int x1, int y1) {
            const uint32_t a = static_cast<uint32_t>(y0 * w + x0);
            const uint32_t b = static_cast<uint32_t>(y1 * w + x1);
            const float rest = (cloth.pos[b] - cloth.pos[a]).magnitude();
            cloth.links.push_back({a, b, rest});
        };
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                if (x + 1 < w) addLink(x, y, x + 1, y);
                if (y + 1 < h) addLink(x, y, x, y + 1);
                if (x + 1 < w && y + 1 < h) {
                    addLink(x, y, x + 1, y + 1);
                    addLink(x + 1, y, x, y + 1);
                }
            }
        }
        impl_->softBodies.emplace(entity.id, std::move(cloth));
    }

    // 5. Two-body Constraints (PxFixedJoint, PxDistanceJoint, PxRevoluteJoint, PxPrismaticJoint, PxSphericalJoint, PxD6Joint)
    for (const Entity& entity : scene.Entities()) {
        if (!entity.constraint.enabled || entity.constraint.type == ConstraintType::None) continue;
        auto itA = impl_->entityToActor.find(entity.id);
        if (itA == impl_->entityToActor.end()) continue;
        PxRigidActor* actorA = itA->second;

        PxRigidActor* actorB = nullptr;
        const uint32_t targetId = FindEntityIdByName(scene, entity.constraint.targetEntityName);
        if (targetId != 0) {
            if (auto itB = impl_->entityToActor.find(targetId); itB != impl_->entityToActor.end()) {
                actorB = itB->second;
            }
        }

        const ConstraintComponent& cc = entity.constraint;
        const PxVec3 worldAnchor = actorA->getGlobalPose().p +
            PxVec3(cc.anchorOffset[0], cc.anchorOffset[1], cc.anchorOffset[2]);
        PxVec3 axis(cc.axis[0], cc.axis[1], cc.axis[2]);
        axis = (axis.magnitudeSquared() > 1e-6f) ? axis.getNormalized() : PxVec3(0.0f, 1.0f, 0.0f);
        const PxQuat frameRot = ShortestArcQuat(PxVec3(1.0f, 0.0f, 0.0f), axis);
        const PxTransform worldFrame(worldAnchor, frameRot);

        const PxTransform localA = actorA->getGlobalPose().transformInv(worldFrame);
        const PxTransform localB = actorB ? actorB->getGlobalPose().transformInv(worldFrame) : worldFrame;

        PxJoint* created = nullptr;
        switch (cc.type) {
        case ConstraintType::Fixed:
            created = PxFixedJointCreate(*impl_->physics, actorA, localA, actorB, localB);
            break;

        case ConstraintType::Distance: {
            PxDistanceJoint* dj = PxDistanceJointCreate(*impl_->physics, actorA, localA, actorB, localB);
            if (dj) {
                if (cc.limitMax > cc.limitMin && cc.limitMin >= 0.0f) {
                    dj->setMinDistance(cc.limitMin);
                    dj->setMaxDistance(cc.limitMax);
                    dj->setDistanceJointFlag(PxDistanceJointFlag::eMIN_DISTANCE_ENABLED, true);
                    dj->setDistanceJointFlag(PxDistanceJointFlag::eMAX_DISTANCE_ENABLED, true);
                }
                if (cc.stiffness > 0.0f) {
                    dj->setStiffness(cc.stiffness);
                    dj->setDamping(cc.damping);
                    dj->setDistanceJointFlag(PxDistanceJointFlag::eSPRING_ENABLED, true);
                }
            }
            created = dj;
            break;
        }

        case ConstraintType::Hinge: {
            PxRevoluteJoint* rj = PxRevoluteJointCreate(*impl_->physics, actorA, localA, actorB, localB);
            if (rj && cc.limitMin < cc.limitMax) {
                rj->setLimit(PxJointAngularLimitPair(cc.limitMin * kDegToRad, cc.limitMax * kDegToRad));
                rj->setRevoluteJointFlag(PxRevoluteJointFlag::eLIMIT_ENABLED, true);
            }
            created = rj;
            break;
        }

        case ConstraintType::Slider: {
            PxPrismaticJoint* pj = PxPrismaticJointCreate(*impl_->physics, actorA, localA, actorB, localB);
            if (pj && cc.limitMin < cc.limitMax) {
                pj->setLimit(PxJointLinearLimitPair(impl_->physics->getTolerancesScale(), cc.limitMin, cc.limitMax));
                pj->setPrismaticJointFlag(PxPrismaticJointFlag::eLIMIT_ENABLED, true);
            }
            created = pj;
            break;
        }

        case ConstraintType::Point:
            created = PxSphericalJointCreate(*impl_->physics, actorA, localA, actorB, localB);
            break;

        case ConstraintType::Cone: {
            PxSphericalJoint* sj = PxSphericalJointCreate(*impl_->physics, actorA, localA, actorB, localB);
            if (sj) {
                const float halfCone = std::clamp(std::fabs(cc.limitMax) * kDegToRad, 0.05f, 3.0f);
                sj->setLimitCone(PxJointLimitCone(halfCone, halfCone));
                sj->setSphericalJointFlag(PxSphericalJointFlag::eLIMIT_ENABLED, true);
            }
            created = sj;
            break;
        }

        case ConstraintType::SwingTwist: {
            PxD6Joint* d6 = PxD6JointCreate(*impl_->physics, actorA, localA, actorB, localB);
            if (d6) {
                const float halfCone = std::clamp(std::fabs(cc.limitMax) * kDegToRad, 0.05f, 3.0f);
                const float maxTwist = PxPi - 0.01f;
                float lo = std::clamp(cc.limitMin * kDegToRad, -maxTwist, maxTwist);
                float hi = std::clamp(cc.limitMax * kDegToRad, -maxTwist, maxTwist);
                if (lo > hi) std::swap(lo, hi);
                if (hi - lo < 0.02f) {
                    lo = std::clamp(lo - 0.01f, -maxTwist, maxTwist);
                    hi = std::clamp(hi + 0.01f, -maxTwist, maxTwist);
                }
                d6->setMotion(PxD6Axis::eTWIST, PxD6Motion::eLIMITED);
                d6->setMotion(PxD6Axis::eSWING1, PxD6Motion::eLIMITED);
                d6->setMotion(PxD6Axis::eSWING2, PxD6Motion::eLIMITED);
                d6->setTwistLimit(PxJointAngularLimitPair(lo, hi));
                d6->setSwingLimit(PxJointLimitCone(halfCone, halfCone));
            }
            created = d6;
            break;
        }

        case ConstraintType::SixDOF: {
            PxD6Joint* d6 = PxD6JointCreate(*impl_->physics, actorA, localA, actorB, localB);
            if (d6) {
                d6->setMotion(PxD6Axis::eTWIST, PxD6Motion::eFREE);
                d6->setMotion(PxD6Axis::eSWING1, PxD6Motion::eFREE);
                d6->setMotion(PxD6Axis::eSWING2, PxD6Motion::eFREE);
            }
            created = d6;
            break;
        }

        default:
            break;
        }

        if (created) {
            impl_->joints.push_back(created);
        }
    }

    impl_->contactCallback.Clear();
    impl_->running = true;
    impl_->accumulator = 0.0f;

    Logger::Instance().Info(
        "NVIDIA PhysX " +
        std::to_string(PX_PHYSICS_VERSION_MAJOR) + "." +
        std::to_string(PX_PHYSICS_VERSION_MINOR) + "." +
        std::to_string(PX_PHYSICS_VERSION_BUGFIX) + " started (" +
        std::to_string(createdBodies) + " bodies, " +
        std::to_string(impl_->vehicles.size()) + " vehicles, " +
        std::to_string(impl_->characters.size()) + " characters, " +
        std::to_string(impl_->softBodies.size()) + " soft bodies, " +
        std::to_string(impl_->joints.size()) + " constraints, " +
        std::to_string(impl_->workerThreads) + " threads).");
    return true;
}

void PhysicsWorld::Stop() {
    if (!impl_->running && !impl_->foundation) {
        return;
    }
    impl_->ShutdownSystem();
    Logger::Instance().Info("NVIDIA PhysX stopped.");
}

void PhysicsWorld::Step(Scene& scene, float deltaTimeSec, const InputSystem* input) {
    if (!impl_->running || !impl_->pxScene) return;

    const float clampedDt = std::clamp(deltaTimeSec, 0.0f, 0.1f);
    impl_->accumulator += clampedDt;

    for (auto& v : impl_->vehicles) {
        if (v.driveFromInput && input) {
            v.throttle = input->GetThrottle();
            v.brake = input->GetBrake();
            v.steer = input->GetSteer();
            v.handbrake = input->GetHandbrake();
        }
    }

    // Update kinematic targets BEFORE stepping so kinematic bodies don't lag 1 step.
    for (const Entity& entity : scene.Entities()) {
        if (entity.physics.motionType != PhysicsMotionType::Kinematic || entity.vehicle.enabled) continue;
        if (auto it = impl_->entityToActor.find(entity.id); it != impl_->entityToActor.end() && it->second) {
            if (PxRigidDynamic* dyn = it->second->is<PxRigidDynamic>()) {
                dyn->setKinematicTarget(ComputeWorldPxTransform(scene, entity));
            }
        }
    }

    int steps = 0;
    while (impl_->accumulator >= kFixedStep && steps < kMaxSubSteps) {
        const PxVec3 gravity = impl_->pxScene->getGravity();

        // Custom per-entity gravity factors
        for (const auto& gs : impl_->gravityScales) {
            if (!gs.actor) continue;
            const PxVec3 deltaG = gravity * (gs.factor - 1.0f);
            gs.actor->addForce(deltaG * gs.actor->getMass(), PxForceMode::eFORCE, false);
        }

        // Water buoyancy forces + damping
        for (const auto& b : impl_->buoyancies) {
            if (!b.actor) continue;
            const float posY = b.actor->getGlobalPose().p.y;
            const float depth = b.surfaceY - posY;
            if (depth > 0.0f) {
                const float submerge = std::clamp(depth, 0.0f, 2.0f);
                const float upMag = b.actor->getMass() * std::fabs(gravity.y) * b.buoyancy * submerge;
                b.actor->addForce(PxVec3(0.0f, upMag, 0.0f), PxForceMode::eFORCE, true);
                PxVec3 vel = b.actor->getLinearVelocity();
                vel *= std::max(0.0f, 1.0f - 1.8f * kFixedStep);
                b.actor->setLinearVelocity(vel);
                PxVec3 ang = b.actor->getAngularVelocity();
                ang *= std::max(0.0f, 1.0f - 2.0f * kFixedStep);
                b.actor->setAngularVelocity(ang);
            }
        }

        // Step PhysX raycast vehicles
        impl_->StepVehicles(kFixedStep);

        // Step PxCapsuleController characters
        for (auto& cr : impl_->characters) {
            if (!cr.controller) continue;
            std::array<float, 2> moveXZ = cr.moveXZ;
            bool jump = cr.jumpRequested;
            cr.jumpRequested = false;
            if (cr.driveFromInput && input) {
                moveXZ = input->GetMoveAxes();
                jump = jump || input->GetJump();
            }

            if (cr.grounded) {
                cr.verticalVelocity = jump ? cr.jumpSpeed : -0.5f;
            } else {
                cr.verticalVelocity += gravity.y * kFixedStep;
            }

            const PxVec3 disp(moveXZ[0] * cr.moveSpeed * kFixedStep, cr.verticalVelocity * kFixedStep, moveXZ[1] * cr.moveSpeed * kFixedStep);
            const PxControllerCollisionFlags flags = cr.controller->move(disp, 0.001f, kFixedStep, PxControllerFilters());
            cr.grounded = flags.isSet(PxControllerCollisionFlag::eCOLLISION_DOWN);
            if (cr.grounded && cr.verticalVelocity < 0.0f) {
                cr.verticalVelocity = 0.0f;
            }
        }

        // Step PBD/Verlet cloth soft bodies
        impl_->StepSoftBodies(kFixedStep);

        impl_->pxScene->simulate(kFixedStep);
        impl_->pxScene->fetchResults(true);
        impl_->accumulator -= kFixedStep;
        ++steps;
    }

    if (steps == 0) return;

    // Sync rigid bodies & vehicles back to Scene
    for (Entity& entity : scene.EntitiesMutable()) {
        if (auto it = impl_->entityToActor.find(entity.id); it != impl_->entityToActor.end()) {
            PxRigidActor* actor = it->second;
            if (!actor) continue;
            if (entity.physics.motionType == PhysicsMotionType::Static && !entity.vehicle.enabled) continue;
            if (entity.physics.motionType == PhysicsMotionType::Kinematic && !entity.vehicle.enabled) continue;
            const PxTransform pose = actor->getGlobalPose();
            WriteWorldPoseToEntity(scene, entity, pose.p, &pose.q);
        }
    }

    // Sync character controller positions (capsule center -> entity feet)
    for (const auto& cr : impl_->characters) {
        if (!cr.controller) continue;
        if (Entity* e = scene.FindEntity(cr.entityId)) {
            const PxExtendedVec3 p = cr.controller->getPosition();
            const PxVec3 worldFoot(
                static_cast<float>(p.x),
                static_cast<float>(p.y) - cr.footOffset,
                static_cast<float>(p.z));
            WriteWorldPoseToEntity(scene, *e, worldFoot, nullptr);
        }
    }

    // Sync visual wheel entities
    for (const auto& v : impl_->vehicles) {
        for (uint32_t i = 0; i < 4; ++i) {
            if (v.wheelEntityIds[i] == 0) continue;
            if (Entity* wheelEntity = scene.FindEntity(v.wheelEntityIds[i])) {
                const auto& w = v.wheels[i];
                WriteWorldPoseToEntity(scene, *wheelEntity, w.worldPos, &w.worldRot);
            }
        }
    }

    auto events = impl_->contactCallback.DrainEvents();
    if (impl_->collisionCallback) {
        for (const CollisionEvent& ev : events) {
            impl_->collisionCallback(ev);
        }
    }
}

void PhysicsWorld::SetGravity(const std::array<float, 3>& gravity) {
    if (impl_->pxScene) {
        impl_->pxScene->setGravity(PxVec3(gravity[0], gravity[1], gravity[2]));
    }
}

bool PhysicsWorld::ApplyImpulse(uint32_t entityId, const std::array<float, 3>& impulse) {
    if (!impl_->running || !impl_->pxScene) return false;
    const auto it = impl_->entityToActor.find(entityId);
    if (it == impl_->entityToActor.end() || !it->second) return false;
    PxRigidDynamic* dyn = it->second->is<PxRigidDynamic>();
    if (!dyn || (dyn->getRigidBodyFlags() & PxRigidBodyFlag::eKINEMATIC)) return false;
    dyn->addForce(PxVec3(impulse[0], impulse[1], impulse[2]), PxForceMode::eIMPULSE, true);
    return true;
}

bool PhysicsWorld::ApplyAngularImpulse(uint32_t entityId, const std::array<float, 3>& impulse) {
    if (!impl_->running || !impl_->pxScene) return false;
    const auto it = impl_->entityToActor.find(entityId);
    if (it == impl_->entityToActor.end() || !it->second) return false;
    PxRigidDynamic* dyn = it->second->is<PxRigidDynamic>();
    if (!dyn || (dyn->getRigidBodyFlags() & PxRigidBodyFlag::eKINEMATIC)) return false;
    dyn->addTorque(PxVec3(impulse[0], impulse[1], impulse[2]), PxForceMode::eIMPULSE, true);
    return true;
}

bool PhysicsWorld::ApplyForce(uint32_t entityId, const std::array<float, 3>& force) {
    if (!impl_->running || !impl_->pxScene) return false;
    const auto it = impl_->entityToActor.find(entityId);
    if (it == impl_->entityToActor.end() || !it->second) return false;
    PxRigidDynamic* dyn = it->second->is<PxRigidDynamic>();
    if (!dyn || (dyn->getRigidBodyFlags() & PxRigidBodyFlag::eKINEMATIC)) return false;
    dyn->addForce(PxVec3(force[0], force[1], force[2]), PxForceMode::eFORCE, true);
    return true;
}

bool PhysicsWorld::ApplyTorque(uint32_t entityId, const std::array<float, 3>& torque) {
    if (!impl_->running || !impl_->pxScene) return false;
    const auto it = impl_->entityToActor.find(entityId);
    if (it == impl_->entityToActor.end() || !it->second) return false;
    PxRigidDynamic* dyn = it->second->is<PxRigidDynamic>();
    if (!dyn || (dyn->getRigidBodyFlags() & PxRigidBodyFlag::eKINEMATIC)) return false;
    dyn->addTorque(PxVec3(torque[0], torque[1], torque[2]), PxForceMode::eFORCE, true);
    return true;
}

bool PhysicsWorld::SetLinearVelocity(uint32_t entityId, const std::array<float, 3>& vel) {
    if (!impl_->running || !impl_->pxScene) return false;
    const auto it = impl_->entityToActor.find(entityId);
    if (it == impl_->entityToActor.end() || !it->second) return false;
    PxRigidDynamic* dyn = it->second->is<PxRigidDynamic>();
    if (!dyn || (dyn->getRigidBodyFlags() & PxRigidBodyFlag::eKINEMATIC)) return false;
    dyn->setLinearVelocity(PxVec3(vel[0], vel[1], vel[2]), true);
    return true;
}

std::array<float, 3> PhysicsWorld::GetLinearVelocity(uint32_t entityId) const {
    if (!impl_->running || !impl_->pxScene) return {0.0f, 0.0f, 0.0f};
    const auto it = impl_->entityToActor.find(entityId);
    if (it == impl_->entityToActor.end() || !it->second) return {0.0f, 0.0f, 0.0f};
    const PxRigidDynamic* dyn = it->second->is<PxRigidDynamic>();
    if (!dyn) return {0.0f, 0.0f, 0.0f};
    const PxVec3 v = dyn->getLinearVelocity();
    return {v.x, v.y, v.z};
}

bool PhysicsWorld::SetAngularVelocity(uint32_t entityId, const std::array<float, 3>& vel) {
    if (!impl_->running || !impl_->pxScene) return false;
    const auto it = impl_->entityToActor.find(entityId);
    if (it == impl_->entityToActor.end() || !it->second) return false;
    PxRigidDynamic* dyn = it->second->is<PxRigidDynamic>();
    if (!dyn || (dyn->getRigidBodyFlags() & PxRigidBodyFlag::eKINEMATIC)) return false;
    dyn->setAngularVelocity(PxVec3(vel[0], vel[1], vel[2]), true);
    return true;
}

std::array<float, 3> PhysicsWorld::GetAngularVelocity(uint32_t entityId) const {
    if (!impl_->running || !impl_->pxScene) return {0.0f, 0.0f, 0.0f};
    const auto it = impl_->entityToActor.find(entityId);
    if (it == impl_->entityToActor.end() || !it->second) return {0.0f, 0.0f, 0.0f};
    const PxRigidDynamic* dyn = it->second->is<PxRigidDynamic>();
    if (!dyn) return {0.0f, 0.0f, 0.0f};
    const PxVec3 v = dyn->getAngularVelocity();
    return {v.x, v.y, v.z};
}

bool PhysicsWorld::SetVehicleInput(uint32_t entityId, float throttle, float brake, float steer, bool handbrake) {
    auto* v = impl_->FindVehicle(entityId);
    if (!v) return false;
    v->driveFromInput = false;
    v->throttle = std::clamp(throttle, 0.0f, 1.0f);
    v->brake = std::clamp(brake, 0.0f, 1.0f);
    v->steer = std::clamp(steer, -1.0f, 1.0f);
    v->handbrake = handbrake;
    if (v->chassis) v->chassis->wakeUp();
    return true;
}

VehicleTelemetry PhysicsWorld::GetVehicleTelemetry(uint32_t entityId) const {
    VehicleTelemetry out{};
    const auto* v = impl_->FindVehicle(entityId);
    if (!v || !v->chassis) return out;
    out.valid = true;
    out.speedKmh = v->chassis->getLinearVelocity().magnitude() * 3.6f;
    out.engineRpm = v->engineRpm;
    out.gear = v->gear;
    out.groundedWheels = v->groundedWheels;
    return out;
}

bool PhysicsWorld::SetCharacterInput(uint32_t entityId, const std::array<float, 2>& moveXZ, bool jump) {
    auto* c = impl_->FindCharacter(entityId);
    if (!c) return false;
    c->driveFromInput = false;
    c->moveXZ = moveXZ;
    if (jump) c->jumpRequested = true;
    return true;
}

bool PhysicsWorld::IsCharacterGrounded(uint32_t entityId) const {
    const auto* c = impl_->FindCharacter(entityId);
    return c ? c->grounded : false;
}

uint32_t PhysicsWorld::GetSoftBodyVertexCount(uint32_t entityId) const {
    const auto it = impl_->softBodies.find(entityId);
    return (it != impl_->softBodies.end()) ? static_cast<uint32_t>(it->second.pos.size()) : 0u;
}

bool PhysicsWorld::GetSoftBodyVertexPosition(uint32_t entityId, uint32_t vertexIdx, std::array<float, 3>& outPos) const {
    const auto it = impl_->softBodies.find(entityId);
    if (it == impl_->softBodies.end() || vertexIdx >= it->second.pos.size()) return false;
    const PxVec3& p = it->second.pos[vertexIdx];
    outPos = {p.x, p.y, p.z};
    return true;
}

bool PhysicsWorld::SpawnRagdoll(const std::array<float, 3>& origin) {
    if (!impl_->running || !impl_->physics || !impl_->pxScene || !impl_->defaultMaterial) return false;

    const PxVec3 base(origin[0], origin[1], origin[2]);
    PxRigidDynamic* pelvis = PxCreateDynamic(*impl_->physics, PxTransform(base), PxBoxGeometry(0.18f, 0.12f, 0.12f), *impl_->defaultMaterial, 10.0f);
    PxRigidDynamic* spine = PxCreateDynamic(*impl_->physics, PxTransform(base + PxVec3(0.0f, 0.40f, 0.0f)), PxBoxGeometry(0.20f, 0.24f, 0.12f), *impl_->defaultMaterial, 12.0f);
    PxRigidDynamic* head = PxCreateDynamic(*impl_->physics, PxTransform(base + PxVec3(0.0f, 0.80f, 0.0f)), PxSphereGeometry(0.14f), *impl_->defaultMaterial, 5.0f);
    if (!pelvis || !spine || !head) {
        if (pelvis) pelvis->release();
        if (spine) spine->release();
        if (head) head->release();
        return false;
    }

    const PxQuat upTwist = ShortestArcQuat(PxVec3(1.0f, 0.0f, 0.0f), PxVec3(0.0f, 1.0f, 0.0f));
    const PxTransform waistWorld(base + PxVec3(0.0f, 0.15f, 0.0f), upTwist);
    PxD6Joint* j1 = PxD6JointCreate(
        *impl_->physics,
        pelvis, pelvis->getGlobalPose().transformInv(waistWorld),
        spine, spine->getGlobalPose().transformInv(waistWorld));
    if (j1) {
        j1->setMotion(PxD6Axis::eTWIST, PxD6Motion::eLIMITED);
        j1->setMotion(PxD6Axis::eSWING1, PxD6Motion::eLIMITED);
        j1->setMotion(PxD6Axis::eSWING2, PxD6Motion::eLIMITED);
        j1->setTwistLimit(PxJointAngularLimitPair(-0.4f, 0.4f));
        j1->setSwingLimit(PxJointLimitCone(0.6f, 0.6f));
    }

    const PxTransform neckWorld(base + PxVec3(0.0f, 0.65f, 0.0f), upTwist);
    PxD6Joint* j2 = PxD6JointCreate(
        *impl_->physics,
        spine, spine->getGlobalPose().transformInv(neckWorld),
        head, head->getGlobalPose().transformInv(neckWorld));
    if (j2) {
        j2->setMotion(PxD6Axis::eTWIST, PxD6Motion::eLIMITED);
        j2->setMotion(PxD6Axis::eSWING1, PxD6Motion::eLIMITED);
        j2->setMotion(PxD6Axis::eSWING2, PxD6Motion::eLIMITED);
        j2->setTwistLimit(PxJointAngularLimitPair(-0.7f, 0.7f));
        j2->setSwingLimit(PxJointLimitCone(0.7f, 0.7f));
    }

    impl_->pxScene->addActor(*pelvis);
    impl_->pxScene->addActor(*spine);
    impl_->pxScene->addActor(*head);

    Impl::RagdollInstance inst;
    inst.actors = {pelvis, spine, head};
    if (j1) inst.joints.push_back(j1);
    if (j2) inst.joints.push_back(j2);
    impl_->ragdolls.push_back(std::move(inst));
    Logger::Instance().Info("NVIDIA PhysX Ragdoll spawned (3 articulated bones, 2 PxD6Joints).");
    return true;
}

uint32_t PhysicsWorld::RagdollCount() const {
    return static_cast<uint32_t>(impl_->ragdolls.size());
}

RaycastHit PhysicsWorld::Raycast(
    const std::array<float, 3>& origin,
    const std::array<float, 3>& direction,
    float maxDistance) const {
    RaycastHit out{};
    if (!impl_->running || !impl_->pxScene) return out;

    PxVec3 dir(direction[0], direction[1], direction[2]);
    if (dir.magnitudeSquared() < 1e-8f) return out;
    dir.normalize();

    PxRaycastBuffer hitBuf;
    const PxQueryFilterData qfd(PxQueryFlag::eSTATIC | PxQueryFlag::eDYNAMIC);
    if (!impl_->pxScene->raycast(
            PxVec3(origin[0], origin[1], origin[2]),
            dir,
            std::max(0.01f, maxDistance),
            hitBuf,
            PxHitFlag::ePOSITION | PxHitFlag::eNORMAL,
            qfd)) {
        return out;
    }

    out.hit = true;
    out.distance = hitBuf.block.distance;
    out.point = {hitBuf.block.position.x, hitBuf.block.position.y, hitBuf.block.position.z};
    out.normal = {hitBuf.block.normal.x, hitBuf.block.normal.y, hitBuf.block.normal.z};
    if (hitBuf.block.actor) {
        out.entityId = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(hitBuf.block.actor->userData));
    }
    return out;
}

std::vector<uint32_t> PhysicsWorld::CollidePoint(const std::array<float, 3>& point) const {
    return OverlapSphere(point, 0.01f);
}

std::vector<uint32_t> PhysicsWorld::OverlapSphere(const std::array<float, 3>& center, float radius) const {
    std::vector<uint32_t> out;
    if (!impl_->running || !impl_->pxScene) return out;

    PxOverlapHit hits[64];
    PxOverlapBuffer buf(hits, 64);
    const PxSphereGeometry sphere(std::max(0.01f, radius));
    const PxTransform pose(PxVec3(center[0], center[1], center[2]));
    if (!impl_->pxScene->overlap(sphere, pose, buf)) {
        return out;
    }

    std::unordered_set<uint32_t> seen;
    for (PxU32 i = 0; i < buf.getNbAnyHits(); ++i) {
        const PxActor* actor = buf.getAnyHit(i).actor;
        if (!actor) continue;
        const uint32_t id = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(actor->userData));
        if (id != 0 && seen.insert(id).second) {
            out.push_back(id);
        }
    }
    return out;
}

void PhysicsWorld::SetCollisionCallback(CollisionCallback callback) {
    impl_->collisionCallback = std::move(callback);
}

bool PhysicsWorld::IsRunning() const {
    return impl_->running;
}

uint32_t PhysicsWorld::BodyCount() const {
    return static_cast<uint32_t>(impl_->entityToActor.size() + impl_->softBodies.size());
}

uint32_t PhysicsWorld::ActiveBodyCount() const {
    if (!impl_->pxScene) return 0;
    PxU32 count = 0;
    const PxU32 nb = impl_->pxScene->getNbActors(PxActorTypeFlag::eRIGID_DYNAMIC);
    std::vector<PxActor*> actors(nb);
    if (nb > 0) {
        impl_->pxScene->getActors(PxActorTypeFlag::eRIGID_DYNAMIC, actors.data(), nb);
        for (PxActor* a : actors) {
            if (const PxRigidDynamic* d = a->is<PxRigidDynamic>()) {
                if (!d->isSleeping()) ++count;
            }
        }
    }
    return count + static_cast<uint32_t>(impl_->softBodies.size());
}

uint32_t PhysicsWorld::VehicleCount() const {
    return static_cast<uint32_t>(impl_->vehicles.size());
}

uint32_t PhysicsWorld::CharacterCount() const {
    return static_cast<uint32_t>(impl_->characters.size());
}

uint32_t PhysicsWorld::SoftBodyCount() const {
    return static_cast<uint32_t>(impl_->softBodies.size());
}

uint32_t PhysicsWorld::ConstraintCount() const {
    return static_cast<uint32_t>(impl_->joints.size());
}

} // namespace Pi

#else // !PI_HAS_PHYSX

namespace Pi {

struct PhysicsWorld::Impl {
    bool running = false;
    CollisionCallback collisionCallback;
};

PhysicsWorld::PhysicsWorld() : impl_(std::make_unique<Impl>()) {}
PhysicsWorld::~PhysicsWorld() = default;
bool PhysicsWorld::Start(Scene&, std::string& outError) {
    outError = "NVIDIA PhysX SDK is not built on this target.";
    return false;
}
void PhysicsWorld::Stop() { impl_->running = false; }
void PhysicsWorld::Step(Scene&, float, const InputSystem*) {}
void PhysicsWorld::SetGravity(const std::array<float, 3>&) {}
bool PhysicsWorld::ApplyImpulse(uint32_t, const std::array<float, 3>&) { return false; }
bool PhysicsWorld::ApplyAngularImpulse(uint32_t, const std::array<float, 3>&) { return false; }
bool PhysicsWorld::ApplyForce(uint32_t, const std::array<float, 3>&) { return false; }
bool PhysicsWorld::ApplyTorque(uint32_t, const std::array<float, 3>&) { return false; }
bool PhysicsWorld::SetLinearVelocity(uint32_t, const std::array<float, 3>&) { return false; }
std::array<float, 3> PhysicsWorld::GetLinearVelocity(uint32_t) const { return {0.0f, 0.0f, 0.0f}; }
bool PhysicsWorld::SetAngularVelocity(uint32_t, const std::array<float, 3>&) { return false; }
std::array<float, 3> PhysicsWorld::GetAngularVelocity(uint32_t) const { return {0.0f, 0.0f, 0.0f}; }
bool PhysicsWorld::SetVehicleInput(uint32_t, float, float, float, bool) { return false; }
VehicleTelemetry PhysicsWorld::GetVehicleTelemetry(uint32_t) const { return {}; }
bool PhysicsWorld::SetCharacterInput(uint32_t, const std::array<float, 2>&, bool) { return false; }
bool PhysicsWorld::IsCharacterGrounded(uint32_t) const { return false; }
uint32_t PhysicsWorld::GetSoftBodyVertexCount(uint32_t) const { return 0; }
bool PhysicsWorld::GetSoftBodyVertexPosition(uint32_t, uint32_t, std::array<float, 3>&) const { return false; }
bool PhysicsWorld::SpawnRagdoll(const std::array<float, 3>&) { return false; }
uint32_t PhysicsWorld::RagdollCount() const { return 0; }
RaycastHit PhysicsWorld::Raycast(const std::array<float, 3>&, const std::array<float, 3>&, float) const { return {}; }
std::vector<uint32_t> PhysicsWorld::CollidePoint(const std::array<float, 3>&) const { return {}; }
std::vector<uint32_t> PhysicsWorld::OverlapSphere(const std::array<float, 3>&, float) const { return {}; }
void PhysicsWorld::SetCollisionCallback(CollisionCallback cb) { impl_->collisionCallback = std::move(cb); }
bool PhysicsWorld::IsRunning() const { return impl_->running; }
uint32_t PhysicsWorld::BodyCount() const { return 0; }
uint32_t PhysicsWorld::ActiveBodyCount() const { return 0; }
uint32_t PhysicsWorld::VehicleCount() const { return 0; }
uint32_t PhysicsWorld::CharacterCount() const { return 0; }
uint32_t PhysicsWorld::SoftBodyCount() const { return 0; }
uint32_t PhysicsWorld::ConstraintCount() const { return 0; }

} // namespace Pi

#endif

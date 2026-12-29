#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace Pi {

enum class PrimitiveType : uint32_t {
    Cube = 0,
    Sphere = 1,
    Pyramid = 2,
    Plane = 3,
    CustomMesh = 4,
    Capsule = 5,
    Cylinder = 6,
    Empty = 7
};

inline const char* PrimitiveTypeName(PrimitiveType type) {
    switch (type) {
    case PrimitiveType::Cube:       return "Cube";
    case PrimitiveType::Sphere:     return "Sphere";
    case PrimitiveType::Pyramid:    return "Pyramid";
    case PrimitiveType::Plane:      return "Plane";
    case PrimitiveType::CustomMesh: return "Custom Mesh";
    case PrimitiveType::Capsule:    return "Capsule";
    case PrimitiveType::Cylinder:   return "Cylinder";
    case PrimitiveType::Empty:      return "Empty";
    default:                        return "Cube";
    }
}

enum class LightType : uint8_t {
    Directional = 0,
    Point = 1,
    Spot = 2
};

enum class ParciPreset : uint8_t {
    Fire = 0,
    Smoke = 1,
    Sparks = 2,
    Snow = 3,
    MagicVortex = 4,
    Explosion = 5,
    Fountain = 6,
    Custom = 7
};

inline const char* ParciPresetName(ParciPreset preset) {
    switch (preset) {
    case ParciPreset::Fire:        return "Fire";
    case ParciPreset::Smoke:       return "Smoke";
    case ParciPreset::Sparks:      return "Sparks";
    case ParciPreset::Snow:        return "Snow";
    case ParciPreset::MagicVortex: return "Magic Vortex";
    case ParciPreset::Explosion:   return "Explosion";
    case ParciPreset::Fountain:    return "Fountain";
    case ParciPreset::Custom:      return "Custom";
    default:                       return "Fire";
    }
}

enum class ParciEmitShape : uint8_t {
    Point = 0,
    Sphere = 1,
    Box = 2,
    Cone = 3,
    Ring = 4
};

inline const char* ParciEmitShapeName(ParciEmitShape shape) {
    switch (shape) {
    case ParciEmitShape::Point:  return "Point";
    case ParciEmitShape::Sphere: return "Sphere";
    case ParciEmitShape::Box:    return "Box";
    case ParciEmitShape::Cone:   return "Cone";
    case ParciEmitShape::Ring:   return "Ring";
    default:                     return "Cone";
    }
}

enum class ParciParticleShape : uint8_t {
    SoftGlow = 0,
    SmokePuff = 1,
    SparkStreak = 2,
    RingWave = 3,
    StarFlare = 4
};

inline const char* ParciParticleShapeName(ParciParticleShape shape) {
    switch (shape) {
    case ParciParticleShape::SoftGlow:    return "Soft Glow";
    case ParciParticleShape::SmokePuff:   return "Smoke Puff";
    case ParciParticleShape::SparkStreak: return "Spark Streak";
    case ParciParticleShape::RingWave:    return "Ring Wave";
    case ParciParticleShape::StarFlare:   return "Star Flare";
    default:                              return "Soft Glow";
    }
}

struct ParciEmitterComponent {
    bool enabled = false;
    bool playInEditMode = true;
    ParciPreset preset = ParciPreset::Fire;
    ParciEmitShape emitShape = ParciEmitShape::Cone;
    ParciParticleShape particleShape = ParciParticleShape::SoftGlow;
    float shapeRadius = 0.35f;
    float coneAngleDeg = 24.0f;
    float emitRate = 65.0f;
    uint32_t burstCount = 48;
    float lifetimeMin = 0.6f;
    float lifetimeMax = 1.4f;
    float speedMin = 2.2f;
    float speedMax = 4.6f;
    float sizeStart = 0.38f;
    float sizeEnd = 1.10f;
    std::array<float, 4> colorStart{3.2f, 1.15f, 0.22f, 0.95f};
    std::array<float, 4> colorEnd{0.42f, 0.08f, 0.04f, 0.0f};
    float gravity = -2.6f;
    float drag = 0.85f;
    float turbulence = 1.5f;
    float bounce = 0.0f;
    float stretch = 0.0f;
    bool additive = true;
};

inline const char* LightTypeName(LightType type) {
    switch (type) {
    case LightType::Directional: return "Directional";
    case LightType::Point:       return "Point";
    case LightType::Spot:        return "Spot";
    default:                     return "Point";
    }
}

enum class PhysicsMotionType : uint8_t {
    Static = 0,
    Kinematic = 1,
    Dynamic = 2
};

inline const char* PhysicsMotionTypeName(PhysicsMotionType type) {
    switch (type) {
    case PhysicsMotionType::Static:    return "Static";
    case PhysicsMotionType::Kinematic: return "Kinematic";
    case PhysicsMotionType::Dynamic:   return "Dynamic";
    default:                           return "Static";
    }
}

enum class PhysicsShapeType : uint8_t {
    Auto = 0,
    Box = 1,
    Sphere = 2,
    Capsule = 3,
    Cylinder = 4,
    TaperedCylinder = 5,
    ConvexHull = 6,
    TriangleMesh = 7,
    Plane = 8
};

inline const char* PhysicsShapeTypeName(PhysicsShapeType type) {
    switch (type) {
    case PhysicsShapeType::Auto:            return "Auto";
    case PhysicsShapeType::Box:             return "Box";
    case PhysicsShapeType::Sphere:          return "Sphere";
    case PhysicsShapeType::Capsule:         return "Capsule";
    case PhysicsShapeType::Cylinder:        return "Cylinder";
    case PhysicsShapeType::TaperedCylinder: return "Tapered Cylinder";
    case PhysicsShapeType::ConvexHull:      return "Convex Hull";
    case PhysicsShapeType::TriangleMesh:    return "Triangle Mesh";
    case PhysicsShapeType::Plane:           return "Plane";
    default:                                return "Auto";
    }
}

enum class ConstraintType : uint8_t {
    None = 0,
    Fixed = 1,
    Distance = 2,
    Hinge = 3,
    Slider = 4,
    Point = 5,
    Cone = 6,
    SwingTwist = 7,
    SixDOF = 8
};

inline const char* ConstraintTypeName(ConstraintType type) {
    switch (type) {
    case ConstraintType::None:       return "None";
    case ConstraintType::Fixed:      return "Fixed";
    case ConstraintType::Distance:   return "Distance";
    case ConstraintType::Hinge:      return "Hinge";
    case ConstraintType::Slider:     return "Slider";
    case ConstraintType::Point:      return "Point";
    case ConstraintType::Cone:       return "Cone";
    case ConstraintType::SwingTwist: return "Swing-Twist";
    case ConstraintType::SixDOF:     return "SixDOF";
    default:                         return "None";
    }
}

enum class CameraMode : uint8_t {
    FreeOrbit = 0,
    FollowChase = 1,
    FirstPerson = 2,
    LookAt = 3
};

inline const char* CameraModeName(CameraMode mode) {
    switch (mode) {
    case CameraMode::FreeOrbit:   return "Transform (Camera)";
    case CameraMode::FollowChase: return "Follow Chase";
    case CameraMode::FirstPerson: return "First Person";
    case CameraMode::LookAt:      return "Look At";
    default:                      return "Transform (Camera)";
    }
}

enum class UiElementType : uint8_t {
    Panel = 0,
    Label = 1,
    ProgressBar = 2,
    Crosshair = 3
};

inline const char* UiElementTypeName(UiElementType type) {
    switch (type) {
    case UiElementType::Panel:       return "Panel";
    case UiElementType::Label:       return "Label";
    case UiElementType::ProgressBar: return "Progress Bar";
    case UiElementType::Crosshair:   return "Crosshair";
    default:                         return "Panel";
    }
}

struct UiElementComponent {
    bool enabled = false;
    UiElementType type = UiElementType::Panel;
    float x = 0.04f;
    float y = 0.04f;
    float width = 0.22f;
    float height = 0.05f;
    std::array<float, 4> color{0.07f, 0.09f, 0.14f, 0.78f};
    std::array<float, 4> accentColor{0.224f, 0.459f, 0.839f, 1.0f};
    std::string text = "UI Label";
    float value = 0.75f;
    float fontScale = 1.0f;
    bool showInEdit = true;
};

enum class AiBehaviorMode : uint8_t {
    Idle = 0,
    Patrol = 1,
    ChasePerceived = 2,
    BehaviorTree = 3
};

inline const char* AiBehaviorModeName(AiBehaviorMode m) {
    switch (m) {
    case AiBehaviorMode::Idle:           return "Idle";
    case AiBehaviorMode::Patrol:         return "Patrol";
    case AiBehaviorMode::ChasePerceived: return "Chase Perceived";
    case AiBehaviorMode::BehaviorTree:   return "Behavior Tree";
    default:                             return "Idle";
    }
}

struct AiComponent {
    bool enabled = false;
    float sightRange = 18.0f;
    float sightHalfAngleDeg = 42.0f;
    float hearingRange = 12.0f;
    float moveSpeed = 3.5f;
    AiBehaviorMode behaviorMode = AiBehaviorMode::Patrol;
    bool isStimulusSource = false;
    std::string patrolTargetName;
    int teamId = 1;
};

struct TransformComponent {
    std::array<float, 3> position{0.0f, 0.0f, 0.0f};
    std::array<float, 3> rotationDeg{0.0f, 0.0f, 0.0f};
    std::array<float, 3> scale{1.0f, 1.0f, 1.0f};
};

struct MaterialComponent {
    std::array<float, 3> baseColor{0.78f, 0.80f, 0.84f};
    float roughness = 0.45f;
    float metallic = 0.10f;
    std::string texturePath;
    std::string normalMapPath;
    std::string roughnessMapPath;
    std::string aoMapPath;
    std::string materialAssetPath;
    std::array<float, 3> emissiveColor{0.0f, 0.0f, 0.0f};
    float emissiveIntensity = 0.0f;
    float noiseStrength = 0.0f;
    float noiseScale = 6.0f;
    std::array<float, 3> sssColor{1.0f, 0.35f, 0.22f};
    float sssStrength = 0.0f;
    bool planarReflective = false;
    float reflectivity = 0.0f;
    bool isWater = false;
    float waveSpeed = 1.0f;
    float waveScale = 0.35f;
    float waveStrength = 0.28f;
};

struct PhysicsComponent {
    bool enabled = false;
    PhysicsMotionType motionType = PhysicsMotionType::Dynamic;
    PhysicsShapeType shapeType = PhysicsShapeType::Auto;
    float mass = 1.0f;
    float friction = 0.5f;
    float restitution = 0.35f;
    float linearDamping = 0.05f;
    float angularDamping = 0.05f;
    bool isSensor = false;
    float gravityFactor = 1.0f;
    bool allowSleeping = true;
    bool buoyancyEnabled = false;
    float buoyancySurfaceY = 0.0f;
    float buoyancyFactor = 1.15f;
};

struct VehicleComponent {
    bool enabled = false;
    float wheelRadius = 0.36f;
    float wheelWidth = 0.24f;
    float suspensionMin = 0.12f;
    float suspensionMax = 0.42f;
    float suspensionFrequency = 1.8f;
    float suspensionDamping = 0.6f;
    float maxSteerAngleDeg = 32.0f;
    float maxEngineTorque = 550.0f;
    float maxBrakeTorque = 1500.0f;
    float maxHandBrakeTorque = 4000.0f;
    bool fourWheelDrive = true;
    bool driveFromInput = true;
    std::string wheelEntityFL;
    std::string wheelEntityFR;
    std::string wheelEntityRL;
    std::string wheelEntityRR;
};

struct CharacterComponent {
    bool enabled = false;
    float radius = 0.35f;
    float height = 1.8f;
    float maxSlopeDeg = 50.0f;
    float moveSpeed = 6.0f;
    float jumpSpeed = 5.5f;
    bool driveFromInput = true;
};

struct SoftBodyComponent {
    bool enabled = false;
    int gridWidth = 6;
    int gridHeight = 6;
    float cellSpacing = 0.35f;
    bool pinTopCorners = true;
    float compliance = 0.0001f;
};

struct ConstraintComponent {
    bool enabled = false;
    ConstraintType type = ConstraintType::None;
    std::string targetEntityName;
    std::array<float, 3> anchorOffset{0.0f, 0.0f, 0.0f};
    std::array<float, 3> axis{0.0f, 1.0f, 0.0f};
    float limitMin = -45.0f;
    float limitMax = 45.0f;
    float stiffness = 0.0f;
    float damping = 0.0f;
};

struct CameraComponent {
    bool enabled = false;
    bool isMain = true;
    CameraMode mode = CameraMode::FollowChase;
    float fovDeg = 60.0f;
    float nearPlane = 0.1f;
    float farPlane = 300.0f;
    std::string targetEntityName;
    std::array<float, 3> followOffset{0.0f, 2.6f, -6.2f};
    std::array<float, 3> lookAtOffset{0.0f, 0.9f, 0.0f};
    float smoothSpeed = 7.5f;
};

struct LightComponent {
    bool enabled = false;
    LightType type = LightType::Point;
    std::array<float, 3> color{1.0f, 0.96f, 0.90f};
    float intensity = 2.6f;
    float range = 14.0f;
    float spotAngleDeg = 35.0f;
    bool castShadows = true;
};

enum class AudioBus : uint8_t {
    Master = 0,
    Music = 1,
    SFX = 2,
    Ambient = 3
};

inline const char* AudioBusName(AudioBus bus) {
    switch (bus) {
    case AudioBus::Master:  return "Master";
    case AudioBus::Music:   return "Music";
    case AudioBus::SFX:     return "SFX";
    case AudioBus::Ambient: return "Ambient";
    default:                return "Master";
    }
}

struct AudioComponent {
    bool enabled = false;
    std::string clipPath;
    float volume = 0.85f;
    float pitch = 1.0f;
    bool loop = false;
    bool playOnStart = false;
    bool spatial = true;
    float minDistance = 1.0f;
    float maxDistance = 25.0f;
    AudioBus bus = AudioBus::SFX;
    bool isReverbVolume = false;
    float reverbMix = 0.35f;
    float lowPassHz = 20000.0f;
};

struct SpriteComponent {
    bool enabled = false;
    std::string texturePath;
    int cols = 1;
    int rows = 1;
    float fps = 8.0f;
    int frame = 0;
    bool billboard = true;
    float width = 2.0f;
    float height = 2.0f;
    std::array<float, 4> tint{1.0f, 1.0f, 1.0f, 1.0f};
    bool playing = true;
};

struct ScriptComponent {
    bool enabled = false;
    std::string scriptPath; // .muss, .lua, or .piblueprint
    bool runOnStart = true;
};

struct AnimationComponent {
    bool enabled = false;
    std::string clipPath; // .pianim
    bool playOnStart = true;
    bool loop = true;
    float speed = 1.0f;
};

struct SplineComponent {
    bool enabled = false;
    bool closedLoop = false;
    bool followInPlay = false;
    bool orientToPath = true;
    bool pingPong = false;
    float speed = 4.0f;
    std::vector<std::array<float, 3>> points;
};

struct Entity {
    uint32_t id = 0;
    uint32_t parentId = 0;
    std::string name;
    std::string tag;
    bool visible = true;
    PrimitiveType primitive = PrimitiveType::Cube;
    std::string meshPath;
    TransformComponent transform;
    MaterialComponent material;
    PhysicsComponent physics;
    VehicleComponent vehicle;
    CharacterComponent character;
    SoftBodyComponent softBody;
    ConstraintComponent constraint;
    CameraComponent camera;
    LightComponent light;
    AudioComponent audio;
    ScriptComponent script;
    ParciEmitterComponent parci;
    AnimationComponent animation;
    SplineComponent spline;
    UiElementComponent ui;
    AiComponent ai;
    SpriteComponent sprite;
};

struct LightingSettings {
    float sunAzimuthDeg = 42.0f;
    float sunElevationDeg = 52.0f;
    std::array<float, 3> sunColor{1.0f, 0.96f, 0.90f};
    float sunIntensity = 2.6f;
    float ambientIntensity = 0.28f;
    std::array<float, 3> backgroundColor{0.10f, 0.11f, 0.14f};
    bool shadowsEnabled = true;
    float shadowStrength = 0.85f;
    bool bloomEnabled = true;
    float bloomThreshold = 1.0f;
    float bloomIntensity = 0.42f;
    bool planarReflectionEnabled = true;
    bool acesEnabled = true;
    float exposure = 1.0f;
    float fogDensity = 0.0f;
    float shadowOrthoSize = 28.0f;
    bool skyEnabled = true;
    bool cloudsEnabled = true;
    float cloudCoverage = 0.52f;
    float cloudDensity = 0.72f;
    float cloudAltitude = 1400.0f;
    float cloudWindSpeed = 14.0f;
    bool ssaoEnabled = true;
    float ssaoIntensity = 0.50f;
    float ssaoRadius = 0.85f;
    float colorSaturation = 1.02f;
    float colorContrast = 1.01f;
    float colorTemperature = 0.0f;
    float vignetteIntensity = 0.16f;
    float sunShaftIntensity = 0.14f;
    bool grassEnabled = false;
    std::string grassHeightmapPath;
    float grassHalfExtent = 60.0f;
    float grassMinY = 0.0f;
    float grassMaxY = 24.0f;
    bool dayCycleEnabled = false;
    float timeOfDayHours = 14.5f;
    float dayCycleSpeed = 0.25f;
};

struct PhysicsSettings {
    std::array<float, 3> gravity{0.0f, -9.81f, 0.0f};
};

class Scene {
public:
    Scene();

    void ResetToDefault();
    void Clear();

    Entity& CreateEntity(const std::string& name, PrimitiveType type);
    Entity* DuplicateEntity(uint32_t id);
    bool DeleteEntity(uint32_t id);

    // Hierarchy (Scene Graph) & Tags
    bool SetParent(uint32_t childId, uint32_t parentId);
    bool IsDescendantOf(uint32_t entityId, uint32_t ancestorId) const;
    std::vector<uint32_t> GetChildren(uint32_t parentId) const;
    void CollectSubtree(uint32_t rootId, std::vector<uint32_t>& outIds) const;
    std::array<float, 16> ComputeWorldMatrix(uint32_t entityId) const;
    TransformComponent ComputeWorldTransform(uint32_t entityId) const;
    bool IsWorldVisible(uint32_t entityId) const;
    std::vector<uint32_t> FindEntitiesByTag(const std::string& tag) const;

    Entity* FindEntity(uint32_t id);
    const Entity* FindEntity(uint32_t id) const;
    Entity* FindEntityByName(const std::string& name);
    const Entity* FindEntityByName(const std::string& name) const;

    const std::vector<Entity>& Entities() const { return entities_; }
    std::vector<Entity>& EntitiesMutable() { return entities_; }

    void ReplaceContents(
        std::vector<Entity> entities,
        uint32_t nextId,
        LightingSettings lighting,
        PhysicsSettings physicsSettings);

    LightingSettings& Lighting() { return lighting_; }
    const LightingSettings& Lighting() const { return lighting_; }

    PhysicsSettings& Physics() { return physicsSettings_; }
    const PhysicsSettings& Physics() const { return physicsSettings_; }

    uint32_t NextId() const { return nextId_; }

private:
    std::string MakeUniqueName(const std::string& baseName) const;
    void RebuildIndexMap();

    std::vector<Entity> entities_;
    std::unordered_map<uint32_t, size_t> idToIndex_;
    LightingSettings lighting_;
    PhysicsSettings physicsSettings_;
    uint32_t nextId_ = 1;
};

} // namespace Pi

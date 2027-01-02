#include "Core/SceneSerializer.hpp"
#include "Core/PakVfs.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <fstream>
#include <sstream>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace Pi {

namespace {

constexpr uint32_t kSceneMagic = 0x43534950u;  // "PISC" little-endian
constexpr uint32_t kPrefabMagic = 0x46525050u; // "PPRF" little-endian
constexpr uint32_t kSceneVersionV1 = 1u;
constexpr uint32_t kSceneVersionV2 = 2u;
constexpr uint32_t kSceneVersionV3 = 3u;
constexpr uint32_t kSceneVersionV4 = 4u;
constexpr uint32_t kSceneVersionV5 = 5u;
constexpr uint32_t kSceneVersionV6 = 6u;
constexpr uint32_t kSceneVersionV7 = 7u;
constexpr uint32_t kSceneVersionV8 = 8u;
constexpr uint32_t kSceneVersionV9 = 9u;
constexpr uint32_t kSceneVersionV10 = 10u;
constexpr uint32_t kSceneVersionV11 = 11u;
constexpr uint32_t kSceneVersionV12 = 12u;
constexpr uint32_t kSceneVersionV13 = 13u;
constexpr uint32_t kSceneVersionV14 = 14u;
constexpr uint32_t kSceneVersionV15 = 15u;
constexpr uint32_t kSceneVersionV16 = 16u;
constexpr uint32_t kSceneVersionV17 = 17u;
constexpr uint32_t kSceneVersionV18 = 18u; // Chunked format: [chunkId:u32][chunkSize:u32][payload]

constexpr uint32_t MakeFourCC(char a, char b, char c, char d) {
    return static_cast<uint32_t>(static_cast<uint8_t>(a)) |
           (static_cast<uint32_t>(static_cast<uint8_t>(b)) << 8) |
           (static_cast<uint32_t>(static_cast<uint8_t>(c)) << 16) |
           (static_cast<uint32_t>(static_cast<uint8_t>(d)) << 24);
}
constexpr uint32_t kChunkLight = MakeFourCC('L', 'G', 'H', 'T');
constexpr uint32_t kChunkPhys  = MakeFourCC('P', 'H', 'Y', 'S');
constexpr uint32_t kChunkEnt   = MakeFourCC('E', 'N', 'T', 'T');
constexpr uint32_t kChunkEnd   = MakeFourCC('E', 'N', 'D', '!');

template <typename T>
void WriteVal(std::ostream& os, const T& value) {
    os.write(reinterpret_cast<const char*>(&value), sizeof(T));
}

template <typename T>
bool ReadVal(std::istream& is, T& value) {
    is.read(reinterpret_cast<char*>(&value), sizeof(T));
    return static_cast<bool>(is);
}

void WriteString(std::ostream& os, const std::string& str) {
    const uint32_t len = static_cast<uint32_t>(str.size());
    WriteVal(os, len);
    if (len > 0) {
        os.write(str.data(), len);
    }
}

bool ReadString(std::istream& is, std::string& str) {
    uint32_t len = 0;
    if (!ReadVal(is, len)) {
        return false;
    }
    if (len > 1024u * 1024u) {
        return false;
    }
    str.resize(len);
    if (len > 0) {
        is.read(str.data(), len);
        return static_cast<bool>(is);
    }
    return true;
}

void WriteEntityV12(std::ostream& os, const Entity& e) {
    WriteVal(os, e.id);
    WriteString(os, e.name);
    const uint8_t visibleByte = e.visible ? 1u : 0u;
    WriteVal(os, visibleByte);
    const uint32_t primValue = static_cast<uint32_t>(e.primitive);
    WriteVal(os, primValue);
    WriteVal(os, e.transform.position);
    WriteVal(os, e.transform.rotationDeg);
    WriteVal(os, e.transform.scale);
    WriteVal(os, e.material.baseColor);
    WriteVal(os, e.material.roughness);
    WriteVal(os, e.material.metallic);
    WriteString(os, e.material.texturePath);
    WriteString(os, e.meshPath);

    // Physics (v2)
    WriteVal(os, static_cast<uint8_t>(e.physics.enabled ? 1u : 0u));
    WriteVal(os, static_cast<uint8_t>(e.physics.motionType));
    WriteVal(os, e.physics.mass);
    WriteVal(os, e.physics.friction);
    WriteVal(os, e.physics.restitution);
    WriteVal(os, e.physics.linearDamping);
    WriteVal(os, e.physics.angularDamping);

    // Audio (v2)
    WriteVal(os, static_cast<uint8_t>(e.audio.enabled ? 1u : 0u));
    WriteString(os, e.audio.clipPath);
    WriteVal(os, e.audio.volume);
    WriteVal(os, e.audio.pitch);
    WriteVal(os, static_cast<uint8_t>(e.audio.loop ? 1u : 0u));
    WriteVal(os, static_cast<uint8_t>(e.audio.playOnStart ? 1u : 0u));
    WriteVal(os, static_cast<uint8_t>(e.audio.spatial ? 1u : 0u));
    WriteVal(os, e.audio.minDistance);
    WriteVal(os, e.audio.maxDistance);

    // Script (v5)
    WriteVal(os, static_cast<uint8_t>(e.script.enabled ? 1u : 0u));
    WriteString(os, e.script.scriptPath);
    WriteVal(os, static_cast<uint8_t>(e.script.runOnStart ? 1u : 0u));

    // Extended PhysX Physics + Vehicle + Character + SoftBody + Constraint + Camera (v6)
    WriteVal(os, static_cast<uint8_t>(e.physics.shapeType));
    WriteVal(os, static_cast<uint8_t>(e.physics.isSensor ? 1u : 0u));
    WriteVal(os, e.physics.gravityFactor);
    WriteVal(os, static_cast<uint8_t>(e.physics.allowSleeping ? 1u : 0u));
    WriteVal(os, static_cast<uint8_t>(e.physics.buoyancyEnabled ? 1u : 0u));
    WriteVal(os, e.physics.buoyancySurfaceY);
    WriteVal(os, e.physics.buoyancyFactor);

    WriteVal(os, static_cast<uint8_t>(e.vehicle.enabled ? 1u : 0u));
    WriteVal(os, e.vehicle.wheelRadius);
    WriteVal(os, e.vehicle.wheelWidth);
    WriteVal(os, e.vehicle.suspensionMin);
    WriteVal(os, e.vehicle.suspensionMax);
    WriteVal(os, e.vehicle.suspensionFrequency);
    WriteVal(os, e.vehicle.suspensionDamping);
    WriteVal(os, e.vehicle.maxSteerAngleDeg);
    WriteVal(os, e.vehicle.maxEngineTorque);
    WriteVal(os, e.vehicle.maxBrakeTorque);
    WriteVal(os, e.vehicle.maxHandBrakeTorque);
    WriteVal(os, static_cast<uint8_t>(e.vehicle.fourWheelDrive ? 1u : 0u));
    WriteVal(os, static_cast<uint8_t>(e.vehicle.driveFromInput ? 1u : 0u));
    WriteString(os, e.vehicle.wheelEntityFL);
    WriteString(os, e.vehicle.wheelEntityFR);
    WriteString(os, e.vehicle.wheelEntityRL);
    WriteString(os, e.vehicle.wheelEntityRR);

    WriteVal(os, static_cast<uint8_t>(e.character.enabled ? 1u : 0u));
    WriteVal(os, e.character.radius);
    WriteVal(os, e.character.height);
    WriteVal(os, e.character.maxSlopeDeg);
    WriteVal(os, e.character.moveSpeed);
    WriteVal(os, e.character.jumpSpeed);
    WriteVal(os, static_cast<uint8_t>(e.character.driveFromInput ? 1u : 0u));

    WriteVal(os, static_cast<uint8_t>(e.softBody.enabled ? 1u : 0u));
    WriteVal(os, e.softBody.gridWidth);
    WriteVal(os, e.softBody.gridHeight);
    WriteVal(os, e.softBody.cellSpacing);
    WriteVal(os, static_cast<uint8_t>(e.softBody.pinTopCorners ? 1u : 0u));
    WriteVal(os, e.softBody.compliance);

    WriteVal(os, static_cast<uint8_t>(e.constraint.enabled ? 1u : 0u));
    WriteVal(os, static_cast<uint8_t>(e.constraint.type));
    WriteString(os, e.constraint.targetEntityName);
    WriteVal(os, e.constraint.anchorOffset);
    WriteVal(os, e.constraint.axis);
    WriteVal(os, e.constraint.limitMin);
    WriteVal(os, e.constraint.limitMax);
    WriteVal(os, e.constraint.stiffness);
    WriteVal(os, e.constraint.damping);

    WriteVal(os, static_cast<uint8_t>(e.camera.enabled ? 1u : 0u));
    WriteVal(os, static_cast<uint8_t>(e.camera.isMain ? 1u : 0u));
    WriteVal(os, static_cast<uint8_t>(e.camera.mode));
    WriteVal(os, e.camera.fovDeg);
    WriteVal(os, e.camera.nearPlane);
    WriteVal(os, e.camera.farPlane);
    WriteString(os, e.camera.targetEntityName);
    WriteVal(os, e.camera.followOffset);
    WriteVal(os, e.camera.lookAtOffset);
    WriteVal(os, e.camera.smoothSpeed);

    // Extended PBR Material (v7)
    WriteString(os, e.material.normalMapPath);
    WriteString(os, e.material.roughnessMapPath);
    WriteString(os, e.material.aoMapPath);
    WriteVal(os, e.material.emissiveColor);
    WriteVal(os, e.material.emissiveIntensity);
    WriteVal(os, e.material.noiseStrength);
    WriteVal(os, e.material.noiseScale);
    WriteVal(os, e.material.sssColor);
    WriteVal(os, e.material.sssStrength);
    WriteVal(os, static_cast<uint8_t>(e.material.planarReflective ? 1u : 0u));
    WriteVal(os, e.material.reflectivity);

    // Light Component (v8)
    WriteVal(os, static_cast<uint8_t>(e.light.enabled ? 1u : 0u));
    WriteVal(os, static_cast<uint8_t>(e.light.type));
    WriteVal(os, e.light.color);
    WriteVal(os, e.light.intensity);
    WriteVal(os, e.light.range);
    WriteVal(os, e.light.spotAngleDeg);
    WriteVal(os, static_cast<uint8_t>(e.light.castShadows ? 1u : 0u));

    // Parci Particle Engine Component (v11)
    const ParciEmitterComponent& pc = e.parci;
    WriteVal(os, static_cast<uint8_t>(pc.enabled ? 1u : 0u));
    WriteVal(os, static_cast<uint8_t>(pc.playInEditMode ? 1u : 0u));
    WriteVal(os, static_cast<uint8_t>(pc.preset));
    WriteVal(os, static_cast<uint8_t>(pc.emitShape));
    WriteVal(os, static_cast<uint8_t>(pc.particleShape));
    WriteVal(os, pc.shapeRadius);
    WriteVal(os, pc.coneAngleDeg);
    WriteVal(os, pc.emitRate);
    WriteVal(os, pc.burstCount);
    WriteVal(os, pc.lifetimeMin);
    WriteVal(os, pc.lifetimeMax);
    WriteVal(os, pc.speedMin);
    WriteVal(os, pc.speedMax);
    WriteVal(os, pc.sizeStart);
    WriteVal(os, pc.sizeEnd);
    WriteVal(os, pc.colorStart);
    WriteVal(os, pc.colorEnd);
    WriteVal(os, pc.gravity);
    WriteVal(os, pc.drag);
    WriteVal(os, pc.turbulence);
    WriteVal(os, pc.bounce);
    WriteVal(os, pc.stretch);
    WriteVal(os, static_cast<uint8_t>(pc.additive ? 1u : 0u));

    // Scene Graph, Tag, Material Asset, Animation (v12)
    WriteVal(os, e.parentId);
    WriteString(os, e.tag);
    WriteString(os, e.material.materialAssetPath);
    WriteVal(os, static_cast<uint8_t>(e.animation.enabled ? 1u : 0u));
    WriteString(os, e.animation.clipPath);
    WriteVal(os, static_cast<uint8_t>(e.animation.playOnStart ? 1u : 0u));
    WriteVal(os, static_cast<uint8_t>(e.animation.loop ? 1u : 0u));
    WriteVal(os, e.animation.speed);

    // Spline path (v13)
    WriteVal(os, static_cast<uint8_t>(e.spline.enabled ? 1u : 0u));
    WriteVal(os, static_cast<uint8_t>(e.spline.closedLoop ? 1u : 0u));
    WriteVal(os, static_cast<uint8_t>(e.spline.followInPlay ? 1u : 0u));
    WriteVal(os, static_cast<uint8_t>(e.spline.orientToPath ? 1u : 0u));
    WriteVal(os, static_cast<uint8_t>(e.spline.pingPong ? 1u : 0u));
    WriteVal(os, e.spline.speed);
    const uint32_t ptCount = static_cast<uint32_t>(e.spline.points.size());
    WriteVal(os, ptCount);
    for (const auto& pt : e.spline.points) {
        WriteVal(os, pt);
    }

    // Water material (v14)
    WriteVal(os, static_cast<uint8_t>(e.material.isWater ? 1u : 0u));
    WriteVal(os, e.material.waveSpeed);
    WriteVal(os, e.material.waveScale);
    WriteVal(os, e.material.waveStrength);

    // Engine-native Game UI Canvas element (v16)
    WriteVal(os, static_cast<uint8_t>(e.ui.enabled ? 1u : 0u));
    WriteVal(os, static_cast<uint8_t>(e.ui.type));
    WriteVal(os, e.ui.x);
    WriteVal(os, e.ui.y);
    WriteVal(os, e.ui.width);
    WriteVal(os, e.ui.height);
    WriteVal(os, e.ui.color);
    WriteVal(os, e.ui.accentColor);
    WriteString(os, e.ui.text);
    WriteVal(os, e.ui.value);
    WriteVal(os, e.ui.fontScale);
    WriteVal(os, static_cast<uint8_t>(e.ui.showInEdit ? 1u : 0u));

    // v17: AI Perception Component, Audio Submix/DSP fields, Paper 2D Sprite Component
    WriteVal(os, static_cast<uint8_t>(e.ai.enabled ? 1u : 0u));
    WriteVal(os, e.ai.sightRange);
    WriteVal(os, e.ai.sightHalfAngleDeg);
    WriteVal(os, e.ai.hearingRange);
    WriteVal(os, e.ai.moveSpeed);
    WriteVal(os, static_cast<uint8_t>(e.ai.behaviorMode));
    WriteVal(os, static_cast<uint8_t>(e.ai.isStimulusSource ? 1u : 0u));
    WriteString(os, e.ai.patrolTargetName);
    WriteVal(os, static_cast<int32_t>(e.ai.teamId));

    WriteVal(os, static_cast<uint8_t>(e.audio.bus));
    WriteVal(os, static_cast<uint8_t>(e.audio.isReverbVolume ? 1u : 0u));
    WriteVal(os, e.audio.reverbMix);
    WriteVal(os, e.audio.lowPassHz);

    WriteVal(os, static_cast<uint8_t>(e.sprite.enabled ? 1u : 0u));
    WriteString(os, e.sprite.texturePath);
    WriteVal(os, static_cast<int32_t>(e.sprite.cols));
    WriteVal(os, static_cast<int32_t>(e.sprite.rows));
    WriteVal(os, e.sprite.fps);
    WriteVal(os, static_cast<int32_t>(e.sprite.frame));
    WriteVal(os, static_cast<uint8_t>(e.sprite.billboard ? 1u : 0u));
    WriteVal(os, e.sprite.width);
    WriteVal(os, e.sprite.height);
    WriteVal(os, e.sprite.tint);
    WriteVal(os, static_cast<uint8_t>(e.sprite.playing ? 1u : 0u));
}

bool ReadEntityVersioned(std::istream& file, uint32_t version, uint32_t index, Entity& e, std::string& outError) {
    uint8_t visibleByte = 1;
    uint32_t primValue = 0;

    if (!ReadVal(file, e.id) ||
        !ReadString(file, e.name) ||
        !ReadVal(file, visibleByte) ||
        !ReadVal(file, primValue) ||
        !ReadVal(file, e.transform.position) ||
        !ReadVal(file, e.transform.rotationDeg) ||
        !ReadVal(file, e.transform.scale) ||
        !ReadVal(file, e.material.baseColor) ||
        !ReadVal(file, e.material.roughness) ||
        !ReadVal(file, e.material.metallic)) {
        outError = "Truncated entity record at index " + std::to_string(index);
        return false;
    }

    if (primValue > static_cast<uint32_t>(PrimitiveType::Empty)) {
        outError = "Unknown primitive type id: " + std::to_string(primValue);
        return false;
    }

    e.visible = (visibleByte != 0);
    e.primitive = static_cast<PrimitiveType>(primValue);
    e.material.roughness = std::clamp(e.material.roughness, 0.04f, 1.0f);
    e.material.metallic = std::clamp(e.material.metallic, 0.0f, 1.0f);

    if (version >= kSceneVersionV3) {
        if (!ReadString(file, e.material.texturePath)) {
            outError = "Truncated material texture path at entity index " + std::to_string(index);
            return false;
        }
    }
    if (version >= kSceneVersionV4) {
        if (!ReadString(file, e.meshPath)) {
            outError = "Truncated custom mesh path at entity index " + std::to_string(index);
            return false;
        }
    }
    if (version >= kSceneVersionV2) {
        uint8_t physEnabled = 0;
        uint8_t motionByte = 0;
        if (!ReadVal(file, physEnabled) ||
            !ReadVal(file, motionByte) ||
            !ReadVal(file, e.physics.mass) ||
            !ReadVal(file, e.physics.friction) ||
            !ReadVal(file, e.physics.restitution) ||
            !ReadVal(file, e.physics.linearDamping) ||
            !ReadVal(file, e.physics.angularDamping)) {
            outError = "Truncated physics component at entity index " + std::to_string(index);
            return false;
        }
        if (motionByte > static_cast<uint8_t>(PhysicsMotionType::Dynamic)) {
            outError = "Unknown physics motion type: " + std::to_string(motionByte);
            return false;
        }
        e.physics.enabled = (physEnabled != 0);
        e.physics.motionType = static_cast<PhysicsMotionType>(motionByte);
        e.physics.mass = std::max(0.01f, e.physics.mass);
        e.physics.friction = std::clamp(e.physics.friction, 0.0f, 2.0f);
        e.physics.restitution = std::clamp(e.physics.restitution, 0.0f, 1.0f);
        e.physics.linearDamping = std::clamp(e.physics.linearDamping, 0.0f, 10.0f);
        e.physics.angularDamping = std::clamp(e.physics.angularDamping, 0.0f, 10.0f);

        uint8_t audioEnabled = 0, audioLoop = 0, audioPlayOnStart = 0, audioSpatial = 1;
        if (!ReadVal(file, audioEnabled) ||
            !ReadString(file, e.audio.clipPath) ||
            !ReadVal(file, e.audio.volume) ||
            !ReadVal(file, e.audio.pitch) ||
            !ReadVal(file, audioLoop) ||
            !ReadVal(file, audioPlayOnStart) ||
            !ReadVal(file, audioSpatial) ||
            !ReadVal(file, e.audio.minDistance) ||
            !ReadVal(file, e.audio.maxDistance)) {
            outError = "Truncated audio component at entity index " + std::to_string(index);
            return false;
        }
        e.audio.enabled = (audioEnabled != 0);
        e.audio.loop = (audioLoop != 0);
        e.audio.playOnStart = (audioPlayOnStart != 0);
        e.audio.spatial = (audioSpatial != 0);
        e.audio.volume = std::clamp(e.audio.volume, 0.0f, 2.0f);
        e.audio.pitch = std::clamp(e.audio.pitch, 0.1f, 4.0f);
        e.audio.minDistance = std::max(0.05f, e.audio.minDistance);
        e.audio.maxDistance = std::max(e.audio.minDistance + 0.1f, e.audio.maxDistance);
    }

    if (version >= kSceneVersionV5) {
        uint8_t scriptEnabled = 0, scriptRunOnStart = 1;
        if (!ReadVal(file, scriptEnabled) ||
            !ReadString(file, e.script.scriptPath) ||
            !ReadVal(file, scriptRunOnStart)) {
            outError = "Truncated script component at entity index " + std::to_string(index);
            return false;
        }
        e.script.enabled = (scriptEnabled != 0);
        e.script.runOnStart = (scriptRunOnStart != 0);
    }

    if (version >= kSceneVersionV6) {
        uint8_t shapeByte = 0, isSensor = 0, allowSleep = 1, buoyEn = 0;
        if (!ReadVal(file, shapeByte) ||
            !ReadVal(file, isSensor) ||
            !ReadVal(file, e.physics.gravityFactor) ||
            !ReadVal(file, allowSleep) ||
            !ReadVal(file, buoyEn) ||
            !ReadVal(file, e.physics.buoyancySurfaceY) ||
            !ReadVal(file, e.physics.buoyancyFactor)) {
            outError = "Truncated extended physics block at entity index " + std::to_string(index);
            return false;
        }
        e.physics.shapeType = static_cast<PhysicsShapeType>(std::min<uint8_t>(shapeByte, static_cast<uint8_t>(PhysicsShapeType::Plane)));
        e.physics.isSensor = (isSensor != 0);
        e.physics.allowSleeping = (allowSleep != 0);
        e.physics.buoyancyEnabled = (buoyEn != 0);

        uint8_t vEn = 0, v4wd = 1, vDrive = 1;
        if (!ReadVal(file, vEn) ||
            !ReadVal(file, e.vehicle.wheelRadius) ||
            !ReadVal(file, e.vehicle.wheelWidth) ||
            !ReadVal(file, e.vehicle.suspensionMin) ||
            !ReadVal(file, e.vehicle.suspensionMax) ||
            !ReadVal(file, e.vehicle.suspensionFrequency) ||
            !ReadVal(file, e.vehicle.suspensionDamping) ||
            !ReadVal(file, e.vehicle.maxSteerAngleDeg) ||
            !ReadVal(file, e.vehicle.maxEngineTorque) ||
            !ReadVal(file, e.vehicle.maxBrakeTorque) ||
            !ReadVal(file, e.vehicle.maxHandBrakeTorque) ||
            !ReadVal(file, v4wd) ||
            !ReadVal(file, vDrive) ||
            !ReadString(file, e.vehicle.wheelEntityFL) ||
            !ReadString(file, e.vehicle.wheelEntityFR) ||
            !ReadString(file, e.vehicle.wheelEntityRL) ||
            !ReadString(file, e.vehicle.wheelEntityRR)) {
            outError = "Truncated vehicle block at entity index " + std::to_string(index);
            return false;
        }
        e.vehicle.enabled = (vEn != 0);
        e.vehicle.fourWheelDrive = (v4wd != 0);
        e.vehicle.driveFromInput = (vDrive != 0);

        uint8_t chEn = 0, chDrive = 1;
        if (!ReadVal(file, chEn) ||
            !ReadVal(file, e.character.radius) ||
            !ReadVal(file, e.character.height) ||
            !ReadVal(file, e.character.maxSlopeDeg) ||
            !ReadVal(file, e.character.moveSpeed) ||
            !ReadVal(file, e.character.jumpSpeed) ||
            !ReadVal(file, chDrive)) {
            outError = "Truncated character block at entity index " + std::to_string(index);
            return false;
        }
        e.character.enabled = (chEn != 0);
        e.character.driveFromInput = (chDrive != 0);

        uint8_t sbEn = 0, sbPin = 1;
        if (!ReadVal(file, sbEn) ||
            !ReadVal(file, e.softBody.gridWidth) ||
            !ReadVal(file, e.softBody.gridHeight) ||
            !ReadVal(file, e.softBody.cellSpacing) ||
            !ReadVal(file, sbPin) ||
            !ReadVal(file, e.softBody.compliance)) {
            outError = "Truncated soft body block at entity index " + std::to_string(index);
            return false;
        }
        e.softBody.enabled = (sbEn != 0);
        e.softBody.pinTopCorners = (sbPin != 0);

        uint8_t ctEn = 0, ctType = 0;
        if (!ReadVal(file, ctEn) ||
            !ReadVal(file, ctType) ||
            !ReadString(file, e.constraint.targetEntityName) ||
            !ReadVal(file, e.constraint.anchorOffset) ||
            !ReadVal(file, e.constraint.axis) ||
            !ReadVal(file, e.constraint.limitMin) ||
            !ReadVal(file, e.constraint.limitMax) ||
            !ReadVal(file, e.constraint.stiffness) ||
            !ReadVal(file, e.constraint.damping)) {
            outError = "Truncated constraint block at entity index " + std::to_string(index);
            return false;
        }
        e.constraint.enabled = (ctEn != 0);
        e.constraint.type = static_cast<ConstraintType>(std::min<uint8_t>(ctType, static_cast<uint8_t>(ConstraintType::SixDOF)));

        uint8_t camEn = 0, camMain = 1, camMode = 1;
        if (!ReadVal(file, camEn) ||
            !ReadVal(file, camMain) ||
            !ReadVal(file, camMode) ||
            !ReadVal(file, e.camera.fovDeg) ||
            !ReadVal(file, e.camera.nearPlane) ||
            !ReadVal(file, e.camera.farPlane) ||
            !ReadString(file, e.camera.targetEntityName) ||
            !ReadVal(file, e.camera.followOffset) ||
            !ReadVal(file, e.camera.lookAtOffset) ||
            !ReadVal(file, e.camera.smoothSpeed)) {
            outError = "Truncated camera block at entity index " + std::to_string(index);
            return false;
        }
        e.camera.enabled = (camEn != 0);
        e.camera.isMain = (camMain != 0);
        e.camera.mode = static_cast<CameraMode>(std::min<uint8_t>(camMode, static_cast<uint8_t>(CameraMode::LookAt)));
    }

    if (version >= kSceneVersionV7) {
        uint8_t planarRefl = 0;
        if (!ReadString(file, e.material.normalMapPath) ||
            !ReadString(file, e.material.roughnessMapPath) ||
            !ReadString(file, e.material.aoMapPath) ||
            !ReadVal(file, e.material.emissiveColor) ||
            !ReadVal(file, e.material.emissiveIntensity) ||
            !ReadVal(file, e.material.noiseStrength) ||
            !ReadVal(file, e.material.noiseScale) ||
            !ReadVal(file, e.material.sssColor) ||
            !ReadVal(file, e.material.sssStrength) ||
            !ReadVal(file, planarRefl) ||
            !ReadVal(file, e.material.reflectivity)) {
            outError = "Truncated v7 PBR material block at entity index " + std::to_string(index);
            return false;
        }
        e.material.planarReflective = (planarRefl != 0);
        e.material.reflectivity = std::clamp(e.material.reflectivity, 0.0f, 1.0f);
    }

    if (version >= kSceneVersionV8) {
        uint8_t lEn = 0, lType = 1, lCast = 1;
        if (!ReadVal(file, lEn) ||
            !ReadVal(file, lType) ||
            !ReadVal(file, e.light.color) ||
            !ReadVal(file, e.light.intensity) ||
            !ReadVal(file, e.light.range) ||
            !ReadVal(file, e.light.spotAngleDeg) ||
            !ReadVal(file, lCast)) {
            outError = "Truncated v8 light component at entity index " + std::to_string(index);
            return false;
        }
        e.light.enabled = (lEn != 0);
        e.light.type = static_cast<LightType>(std::min<uint8_t>(lType, static_cast<uint8_t>(LightType::Spot)));
        e.light.castShadows = (lCast != 0);
    }

    if (version >= kSceneVersionV11) {
        uint8_t pEn = 0, pEdit = 1, pPreset = 0, pEmit = 3, pShape = 0, pAdd = 1;
        ParciEmitterComponent& pc = e.parci;
        if (!ReadVal(file, pEn) || !ReadVal(file, pEdit) || !ReadVal(file, pPreset) ||
            !ReadVal(file, pEmit) || !ReadVal(file, pShape) ||
            !ReadVal(file, pc.shapeRadius) || !ReadVal(file, pc.coneAngleDeg) ||
            !ReadVal(file, pc.emitRate) || !ReadVal(file, pc.burstCount) ||
            !ReadVal(file, pc.lifetimeMin) || !ReadVal(file, pc.lifetimeMax) ||
            !ReadVal(file, pc.speedMin) || !ReadVal(file, pc.speedMax) ||
            !ReadVal(file, pc.sizeStart) || !ReadVal(file, pc.sizeEnd) ||
            !ReadVal(file, pc.colorStart) || !ReadVal(file, pc.colorEnd) ||
            !ReadVal(file, pc.gravity) || !ReadVal(file, pc.drag) ||
            !ReadVal(file, pc.turbulence) || !ReadVal(file, pc.bounce) ||
            !ReadVal(file, pc.stretch) || !ReadVal(file, pAdd)) {
            outError = "Truncated v11 Parci particle block at entity index " + std::to_string(index);
            return false;
        }
        pc.enabled = (pEn != 0);
        pc.playInEditMode = (pEdit != 0);
        pc.preset = static_cast<ParciPreset>(std::min<uint8_t>(pPreset, static_cast<uint8_t>(ParciPreset::Custom)));
        pc.emitShape = static_cast<ParciEmitShape>(std::min<uint8_t>(pEmit, static_cast<uint8_t>(ParciEmitShape::Ring)));
        pc.particleShape = static_cast<ParciParticleShape>(std::min<uint8_t>(pShape, static_cast<uint8_t>(ParciParticleShape::StarFlare)));
        pc.additive = (pAdd != 0);
    }

    if (version >= kSceneVersionV12) {
        uint8_t aEn = 0, aPlay = 1, aLoop = 1;
        if (!ReadVal(file, e.parentId) ||
            !ReadString(file, e.tag) ||
            !ReadString(file, e.material.materialAssetPath) ||
            !ReadVal(file, aEn) ||
            !ReadString(file, e.animation.clipPath) ||
            !ReadVal(file, aPlay) ||
            !ReadVal(file, aLoop) ||
            !ReadVal(file, e.animation.speed)) {
            outError = "Truncated v12 hierarchy/tag/animation block at entity index " + std::to_string(index);
            return false;
        }
        e.animation.enabled = (aEn != 0);
        e.animation.playOnStart = (aPlay != 0);
        e.animation.loop = (aLoop != 0);
        e.animation.speed = std::clamp(e.animation.speed, 0.0f, 16.0f);
    }

    if (version >= kSceneVersionV13) {
        uint8_t sEn = 0, sClosed = 0, sFollow = 0, sOrient = 1, sPing = 0;
        uint32_t ptCount = 0;
        if (!ReadVal(file, sEn) || !ReadVal(file, sClosed) || !ReadVal(file, sFollow) ||
            !ReadVal(file, sOrient) || !ReadVal(file, sPing) || !ReadVal(file, e.spline.speed) ||
            !ReadVal(file, ptCount) || ptCount > 4096u) {
            outError = "Truncated v13 spline component at entity index " + std::to_string(index);
            return false;
        }
        e.spline.enabled = (sEn != 0);
        e.spline.closedLoop = (sClosed != 0);
        e.spline.followInPlay = (sFollow != 0);
        e.spline.orientToPath = (sOrient != 0);
        e.spline.pingPong = (sPing != 0);
        e.spline.points.resize(ptCount);
        for (uint32_t pi = 0; pi < ptCount; ++pi) {
            if (!ReadVal(file, e.spline.points[pi])) {
                outError = "Truncated spline point at entity index " + std::to_string(index);
                return false;
            }
        }
    }

    if (version >= kSceneVersionV14) {
        uint8_t waterByte = 0;
        if (!ReadVal(file, waterByte) ||
            !ReadVal(file, e.material.waveSpeed) ||
            !ReadVal(file, e.material.waveScale) ||
            !ReadVal(file, e.material.waveStrength)) {
            outError = "Truncated v14 water material block at entity index " + std::to_string(index);
            return false;
        }
        e.material.isWater = (waterByte != 0);
        e.material.waveSpeed = std::clamp(e.material.waveSpeed, 0.0f, 10.0f);
        e.material.waveScale = std::clamp(e.material.waveScale, 0.02f, 5.0f);
        e.material.waveStrength = std::clamp(e.material.waveStrength, 0.0f, 2.0f);
    }

    if (version >= kSceneVersionV16) {
        uint8_t uiEn = 0, uiType = 0, uiShowEdit = 1;
        if (!ReadVal(file, uiEn) ||
            !ReadVal(file, uiType) ||
            !ReadVal(file, e.ui.x) ||
            !ReadVal(file, e.ui.y) ||
            !ReadVal(file, e.ui.width) ||
            !ReadVal(file, e.ui.height) ||
            !ReadVal(file, e.ui.color) ||
            !ReadVal(file, e.ui.accentColor) ||
            !ReadString(file, e.ui.text) ||
            !ReadVal(file, e.ui.value) ||
            !ReadVal(file, e.ui.fontScale) ||
            !ReadVal(file, uiShowEdit)) {
            outError = "Truncated v16 UI element block at entity index " + std::to_string(index);
            return false;
        }
        e.ui.enabled = (uiEn != 0);
        e.ui.type = static_cast<UiElementType>(std::min<uint8_t>(uiType, 3u));
        e.ui.value = std::clamp(e.ui.value, 0.0f, 1.0f);
        e.ui.fontScale = std::clamp(e.ui.fontScale, 0.2f, 6.0f);
        e.ui.showInEdit = (uiShowEdit != 0);
    }

    if (version >= kSceneVersionV17) {
        uint8_t aiEn = 0, aiMode = 0, aiStim = 0;
        int32_t aiTeam = 1;
        if (!ReadVal(file, aiEn) ||
            !ReadVal(file, e.ai.sightRange) ||
            !ReadVal(file, e.ai.sightHalfAngleDeg) ||
            !ReadVal(file, e.ai.hearingRange) ||
            !ReadVal(file, e.ai.moveSpeed) ||
            !ReadVal(file, aiMode) ||
            !ReadVal(file, aiStim) ||
            !ReadString(file, e.ai.patrolTargetName) ||
            !ReadVal(file, aiTeam)) {
            outError = "Truncated v17 AI block at entity index " + std::to_string(index);
            return false;
        }
        e.ai.enabled = (aiEn != 0);
        e.ai.behaviorMode = static_cast<AiBehaviorMode>(std::min<uint8_t>(aiMode, 3u));
        e.ai.isStimulusSource = (aiStim != 0);
        e.ai.teamId = aiTeam;

        uint8_t busByte = 2, isRevByte = 0;
        if (!ReadVal(file, busByte) ||
            !ReadVal(file, isRevByte) ||
            !ReadVal(file, e.audio.reverbMix) ||
            !ReadVal(file, e.audio.lowPassHz)) {
            outError = "Truncated v17 audio DSP block at entity index " + std::to_string(index);
            return false;
        }
        e.audio.bus = static_cast<AudioBus>(std::min<uint8_t>(busByte, 3u));
        e.audio.isReverbVolume = (isRevByte != 0);
        e.audio.reverbMix = std::clamp(e.audio.reverbMix, 0.0f, 1.0f);
        e.audio.lowPassHz = std::clamp(e.audio.lowPassHz, 200.0f, 20000.0f);

        uint8_t spEn = 0, spBB = 1, spPlay = 1;
        int32_t spCols = 1, spRows = 1, spFrame = 0;
        if (!ReadVal(file, spEn) ||
            !ReadString(file, e.sprite.texturePath) ||
            !ReadVal(file, spCols) ||
            !ReadVal(file, spRows) ||
            !ReadVal(file, e.sprite.fps) ||
            !ReadVal(file, spFrame) ||
            !ReadVal(file, spBB) ||
            !ReadVal(file, e.sprite.width) ||
            !ReadVal(file, e.sprite.height) ||
            !ReadVal(file, e.sprite.tint) ||
            !ReadVal(file, spPlay)) {
            outError = "Truncated v17 sprite block at entity index " + std::to_string(index);
            return false;
        }
        e.sprite.enabled = (spEn != 0);
        e.sprite.cols = std::max(1, spCols);
        e.sprite.rows = std::max(1, spRows);
        e.sprite.frame = std::max(0, spFrame);
        e.sprite.billboard = (spBB != 0);
        e.sprite.width = std::max(0.05f, e.sprite.width);
        e.sprite.height = std::max(0.05f, e.sprite.height);
        e.sprite.playing = (spPlay != 0);
    }

    return true;
}

} // namespace

bool SceneSerializer::SaveToFile(const Scene& scene, const std::string& filePath, std::string& outError) {
    std::ofstream file(filePath, std::ios::binary | std::ios::trunc);
    if (!file.is_open()) {
        outError = "Failed to open file for writing: " + filePath;
        return false;
    }

    auto writeChunk = [&](uint32_t chunkId, const std::string& payload) {
        WriteVal(file, chunkId);
        const uint32_t sz = static_cast<uint32_t>(payload.size());
        WriteVal(file, sz);
        if (sz > 0) file.write(payload.data(), sz);
    };

    // v18 chunked container header (v1..v17 are frozen legacy append-only formats).
    WriteVal(file, kSceneMagic);
    WriteVal(file, kSceneVersionV18);
    WriteVal(file, scene.NextId());

    // LGHT chunk
    {
        std::ostringstream lbuf(std::ios::binary);
        const LightingSettings& l = scene.Lighting();
        WriteVal(lbuf, l.sunAzimuthDeg);
        WriteVal(lbuf, l.sunElevationDeg);
        WriteVal(lbuf, l.sunColor);
        WriteVal(lbuf, l.sunIntensity);
        WriteVal(lbuf, l.ambientIntensity);
        WriteVal(lbuf, l.backgroundColor);
        WriteVal(lbuf, static_cast<uint8_t>(l.shadowsEnabled ? 1u : 0u));
        WriteVal(lbuf, l.shadowStrength);
        WriteVal(lbuf, static_cast<uint8_t>(l.bloomEnabled ? 1u : 0u));
        WriteVal(lbuf, l.bloomThreshold);
        WriteVal(lbuf, l.bloomIntensity);
        WriteVal(lbuf, static_cast<uint8_t>(l.planarReflectionEnabled ? 1u : 0u));
        WriteVal(lbuf, static_cast<uint8_t>(l.acesEnabled ? 1u : 0u));
        WriteVal(lbuf, l.exposure);
        WriteVal(lbuf, l.fogDensity);
        WriteVal(lbuf, l.shadowOrthoSize);
        WriteVal(lbuf, static_cast<uint8_t>(l.skyEnabled ? 1u : 0u));
        WriteVal(lbuf, static_cast<uint8_t>(l.cloudsEnabled ? 1u : 0u));
        WriteVal(lbuf, l.cloudCoverage);
        WriteVal(lbuf, l.cloudDensity);
        WriteVal(lbuf, l.cloudAltitude);
        WriteVal(lbuf, l.cloudWindSpeed);
        WriteVal(lbuf, static_cast<uint8_t>(l.ssaoEnabled ? 1u : 0u));
        WriteVal(lbuf, l.ssaoIntensity);
        WriteVal(lbuf, l.ssaoRadius);
        WriteVal(lbuf, l.colorSaturation);
        WriteVal(lbuf, l.colorContrast);
        WriteVal(lbuf, l.colorTemperature);
        WriteVal(lbuf, l.vignetteIntensity);
        WriteVal(lbuf, l.sunShaftIntensity);
        WriteVal(lbuf, static_cast<uint8_t>(l.grassEnabled ? 1u : 0u));
        WriteString(lbuf, l.grassHeightmapPath);
        WriteVal(lbuf, l.grassHalfExtent);
        WriteVal(lbuf, l.grassMinY);
        WriteVal(lbuf, l.grassMaxY);
        WriteVal(lbuf, static_cast<uint8_t>(l.dayCycleEnabled ? 1u : 0u));
        WriteVal(lbuf, l.timeOfDayHours);
        WriteVal(lbuf, l.dayCycleSpeed);
        writeChunk(kChunkLight, lbuf.str());
    }

    // PHYS chunk
    {
        std::ostringstream pbuf(std::ios::binary);
        const PhysicsSettings& ps = scene.Physics();
        WriteVal(pbuf, ps.gravity);
        writeChunk(kChunkPhys, pbuf.str());
    }

    // One ENTT chunk per entity (unknown future chunks are cleanly skipped by v18 readers).
    for (const Entity& e : scene.Entities()) {
        std::ostringstream ebuf(std::ios::binary);
        WriteEntityV12(ebuf, e);
        writeChunk(kChunkEnt, ebuf.str());
    }

    // END! sentinel chunk
    WriteVal(file, kChunkEnd);
    WriteVal(file, static_cast<uint32_t>(0));

    if (!file.good()) {
        outError = "I/O error while writing scene file: " + filePath;
        return false;
    }
    return true;
}

bool SceneSerializer::LoadFromFile(Scene& scene, const std::string& filePath, std::string& outError) {
    std::vector<uint8_t> sceneBytes;
    if (!PakVfs::ReadFileOrDisk(filePath, sceneBytes, outError)) {
        outError = "Failed to open scene file: " + filePath;
        return false;
    }
    std::string rawStr(sceneBytes.begin(), sceneBytes.end());
    std::istringstream file(rawStr, std::ios::binary);

    uint32_t magic = 0;
    uint32_t version = 0;
    uint32_t nextId = 1;
    if (!ReadVal(file, magic) || !ReadVal(file, version) || !ReadVal(file, nextId)) {
        outError = "Scene file header is truncated: " + filePath;
        return false;
    }
    if (magic != kSceneMagic) {
        outError = "Invalid scene file signature (expected PISC): " + filePath;
        return false;
    }
    if (version < kSceneVersionV1 || version > kSceneVersionV18) {
        outError = "Unsupported scene format version: " + std::to_string(version);
        return false;
    }

    auto readLightingTail = [&](std::istream& is, uint32_t ver, LightingSettings& lighting) -> bool {
        if (!ReadVal(is, lighting.sunAzimuthDeg) ||
            !ReadVal(is, lighting.sunElevationDeg) ||
            !ReadVal(is, lighting.sunColor) ||
            !ReadVal(is, lighting.sunIntensity) ||
            !ReadVal(is, lighting.ambientIntensity) ||
            !ReadVal(is, lighting.backgroundColor)) {
            outError = "Scene lighting block is corrupted.";
            return false;
        }
        if (ver >= kSceneVersionV7) {
            uint8_t shEn = 1, blEn = 1, prEn = 1, acEn = 1;
            if (!ReadVal(is, shEn) || !ReadVal(is, lighting.shadowStrength) ||
                !ReadVal(is, blEn) || !ReadVal(is, lighting.bloomThreshold) ||
                !ReadVal(is, lighting.bloomIntensity) || !ReadVal(is, prEn) ||
                !ReadVal(is, acEn) || !ReadVal(is, lighting.exposure)) {
                outError = "Scene v7 lighting/post-process block is corrupted.";
                return false;
            }
            lighting.shadowsEnabled = (shEn != 0);
            lighting.bloomEnabled = (blEn != 0);
            lighting.planarReflectionEnabled = (prEn != 0);
            lighting.acesEnabled = (acEn != 0);
        }
        if (ver >= kSceneVersionV9) {
            if (!ReadVal(is, lighting.fogDensity) || !ReadVal(is, lighting.shadowOrthoSize)) {
                outError = "Scene v9 fog/shadow block is corrupted.";
                return false;
            }
        }
        if (ver >= kSceneVersionV10) {
            uint8_t skyEn = 1, cldEn = 1;
            if (!ReadVal(is, skyEn) || !ReadVal(is, cldEn) ||
                !ReadVal(is, lighting.cloudCoverage) || !ReadVal(is, lighting.cloudDensity) ||
                !ReadVal(is, lighting.cloudAltitude) || !ReadVal(is, lighting.cloudWindSpeed)) {
                outError = "Scene v10 sky/cloud block is corrupted.";
                return false;
            }
            lighting.skyEnabled = (skyEn != 0);
            lighting.cloudsEnabled = (cldEn != 0);
        }
        if (ver >= kSceneVersionV12) {
            uint8_t ssaoEn = 1;
            if (!ReadVal(is, ssaoEn) || !ReadVal(is, lighting.ssaoIntensity) ||
                !ReadVal(is, lighting.ssaoRadius) || !ReadVal(is, lighting.colorSaturation) ||
                !ReadVal(is, lighting.colorContrast) || !ReadVal(is, lighting.colorTemperature) ||
                !ReadVal(is, lighting.vignetteIntensity) || !ReadVal(is, lighting.sunShaftIntensity)) {
                outError = "Scene v12 SSAO/color-grading block is corrupted.";
                return false;
            }
            lighting.ssaoEnabled = (ssaoEn != 0);
            lighting.ssaoIntensity = std::clamp(lighting.ssaoIntensity, 0.0f, 2.0f);
            lighting.ssaoRadius = std::clamp(lighting.ssaoRadius, 0.05f, 4.0f);
            lighting.colorSaturation = std::clamp(lighting.colorSaturation, 0.0f, 2.5f);
            lighting.colorContrast = std::clamp(lighting.colorContrast, 0.25f, 2.5f);
            lighting.colorTemperature = std::clamp(lighting.colorTemperature, -1.0f, 1.0f);
            lighting.vignetteIntensity = std::clamp(lighting.vignetteIntensity, 0.0f, 1.0f);
            lighting.sunShaftIntensity = std::clamp(lighting.sunShaftIntensity, 0.0f, 2.0f);
        }
        if (ver >= kSceneVersionV14) {
            uint8_t grEn = 0;
            if (!ReadVal(is, grEn) || !ReadString(is, lighting.grassHeightmapPath) ||
                !ReadVal(is, lighting.grassHalfExtent) || !ReadVal(is, lighting.grassMinY) ||
                !ReadVal(is, lighting.grassMaxY)) {
                outError = "Scene v14 terrain grass block is corrupted.";
                return false;
            }
            lighting.grassEnabled = (grEn != 0);
            lighting.grassHalfExtent = std::max(1.0f, lighting.grassHalfExtent);
        }
        if (ver >= kSceneVersionV15) {
            uint8_t dcEn = 0;
            if (!ReadVal(is, dcEn) || !ReadVal(is, lighting.timeOfDayHours) ||
                !ReadVal(is, lighting.dayCycleSpeed)) {
                outError = "Scene v15 time-of-day block is corrupted.";
                return false;
            }
            lighting.dayCycleEnabled = (dcEn != 0);
            lighting.dayCycleSpeed = std::clamp(lighting.dayCycleSpeed, 0.0f, 12.0f);
        }
        return true;
    };

    // v18 Chunked Reader (forward-compatible: skips any unknown chunks safely)
    if (version == kSceneVersionV18) {
        LightingSettings lighting{};
        PhysicsSettings physicsSettings{};
        std::vector<Entity> entities;
        const size_t totalBytes = rawStr.size();
        constexpr uint32_t kMaxChunkBytes = 256u * 1024u * 1024u;

        while (true) {
            uint32_t chunkId = 0;
            uint32_t chunkSize = 0;
            if (!ReadVal(file, chunkId) || !ReadVal(file, chunkSize)) break;
            if (chunkId == kChunkEnd) break;
            const std::streamoff curPos = file.tellg();
            if (curPos < 0 || chunkSize > kMaxChunkBytes ||
                static_cast<size_t>(curPos) + static_cast<size_t>(chunkSize) > totalBytes) {
                outError = "Corrupt v18 scene chunk exceeds file bounds.";
                return false;
            }

            if (chunkId == kChunkLight) {
                std::string payload(chunkSize, '\0');
                if (chunkSize > 0 && !file.read(payload.data(), chunkSize)) {
                    outError = "Truncated LGHT chunk in v18 scene.";
                    return false;
                }
                std::istringstream cs(payload, std::ios::binary);
                if (!readLightingTail(cs, kSceneVersionV17, lighting)) return false;
            } else if (chunkId == kChunkPhys) {
                std::string payload(chunkSize, '\0');
                if (chunkSize > 0 && !file.read(payload.data(), chunkSize)) {
                    outError = "Truncated PHYS chunk in v18 scene.";
                    return false;
                }
                std::istringstream cs(payload, std::ios::binary);
                if (!ReadVal(cs, physicsSettings.gravity)) {
                    outError = "Corrupt PHYS chunk in v18 scene.";
                    return false;
                }
            } else if (chunkId == kChunkEnt) {
                if (entities.size() >= 100000u) {
                    outError = "Entity limit exceeded in v18 scene.";
                    return false;
                }
                std::string payload(chunkSize, '\0');
                if (chunkSize > 0 && !file.read(payload.data(), chunkSize)) {
                    outError = "Truncated ENTT chunk in v18 scene.";
                    return false;
                }
                std::istringstream cs(payload, std::ios::binary);
                Entity e;
                if (!ReadEntityVersioned(cs, kSceneVersionV17, static_cast<uint32_t>(entities.size()), e, outError)) {
                    return false;
                }
                entities.push_back(std::move(e));
            } else {
                // Unknown future chunk: skip cleanly!
                file.seekg(static_cast<std::streamoff>(chunkSize), std::ios::cur);
            }
        }

        scene.ReplaceContents(std::move(entities), nextId, lighting, physicsSettings);
        return true;
    }

    // Frozen Legacy Reader (v1..v17)
    LightingSettings lighting{};
    if (!readLightingTail(file, version, lighting)) {
        return false;
    }

    PhysicsSettings physicsSettings{};
    if (version >= kSceneVersionV2) {
        if (!ReadVal(file, physicsSettings.gravity)) {
            outError = "Scene physics settings block is corrupted.";
            return false;
        }
    }

    uint32_t count = 0;
    if (!ReadVal(file, count) || count > 100000u) {
        outError = "Invalid entity count in scene file.";
        return false;
    }

    std::vector<Entity> entities;
    entities.reserve(count);
    for (uint32_t i = 0; i < count; ++i) {
        Entity e;
        if (!ReadEntityVersioned(file, version, i, e, outError)) {
            return false;
        }
        entities.push_back(std::move(e));
    }

    scene.ReplaceContents(std::move(entities), nextId, lighting, physicsSettings);
    return true;
}

bool SceneSerializer::SavePrefab(const Scene& scene, uint32_t rootEntityId, const std::string& filePath, std::string& outError) {
    const Entity* root = scene.FindEntity(rootEntityId);
    if (!root) {
        outError = "Prefab root entity not found: " + std::to_string(rootEntityId);
        return false;
    }

    std::vector<uint32_t> subtreeIds;
    scene.CollectSubtree(rootEntityId, subtreeIds);
    if (subtreeIds.empty()) {
        outError = "Prefab subtree is empty.";
        return false;
    }

    std::ofstream file(filePath, std::ios::binary | std::ios::trunc);
    if (!file.is_open()) {
        outError = "Failed to open prefab file for writing: " + filePath;
        return false;
    }

    WriteVal(file, kPrefabMagic);
    WriteVal(file, kSceneVersionV17);
    WriteVal(file, rootEntityId);
    WriteVal(file, static_cast<uint32_t>(subtreeIds.size()));

    for (uint32_t eid : subtreeIds) {
        const Entity* e = scene.FindEntity(eid);
        if (!e) continue;
        Entity copy = *e;
        if (eid == rootEntityId) {
            copy.parentId = 0;
            copy.transform.position = {0.0f, 0.0f, 0.0f};
        }
        WriteEntityV12(file, copy);
    }

    if (!file.good()) {
        outError = "I/O error while writing prefab file: " + filePath;
        return false;
    }
    return true;
}

bool SceneSerializer::SpawnPrefab(Scene& scene, const std::string& filePath, const std::array<float, 3>& spawnPos, uint32_t& outRootId, std::string& outError) {
    outRootId = 0;
    std::vector<uint8_t> bytes;
    if (!PakVfs::ReadFileOrDisk(filePath, bytes, outError)) {
        outError = "Failed to open prefab file: " + filePath;
        return false;
    }
    std::string rawStr(bytes.begin(), bytes.end());
    std::istringstream file(rawStr, std::ios::binary);

    uint32_t magic = 0;
    uint32_t version = 0;
    uint32_t oldRootId = 0;
    uint32_t count = 0;
    if (!ReadVal(file, magic) || !ReadVal(file, version) || !ReadVal(file, oldRootId) || !ReadVal(file, count)) {
        outError = "Prefab header is truncated: " + filePath;
        return false;
    }
    if (magic != kPrefabMagic) {
        outError = "Invalid prefab file signature (expected PPRF): " + filePath;
        return false;
    }
    if (version < kSceneVersionV12 || version > kSceneVersionV17) {
        outError = "Unsupported prefab version: " + std::to_string(version);
        return false;
    }
    if (count == 0 || count > 10000u) {
        outError = "Invalid entity count in prefab file.";
        return false;
    }

    std::vector<Entity> loaded;
    loaded.reserve(count);
    for (uint32_t i = 0; i < count; ++i) {
        Entity e;
        if (!ReadEntityVersioned(file, version, i, e, outError)) {
            return false;
        }
        loaded.push_back(std::move(e));
    }

    std::unordered_map<uint32_t, uint32_t> idMap;
    std::unordered_map<std::string, std::string> nameMap;
    std::unordered_set<std::string> usedNames;
    for (const Entity& existing : scene.Entities()) {
        usedNames.insert(existing.name);
    }

    auto makeUnique = [&](const std::string& base) -> std::string {
        if (!usedNames.count(base)) {
            usedNames.insert(base);
            return base;
        }
        for (uint32_t suffix = 2; suffix < 100000; ++suffix) {
            std::string cand = base + " " + std::to_string(suffix);
            if (!usedNames.count(cand)) {
                usedNames.insert(cand);
                return cand;
            }
        }
        std::string fb = base + " " + std::to_string(scene.NextId());
        usedNames.insert(fb);
        return fb;
    };

    for (const Entity& src : loaded) {
        Entity& created = scene.CreateEntity(makeUnique(src.name), src.primitive);
        const uint32_t assignedId = created.id;
        const std::string assignedName = created.name;
        created = src;
        created.id = assignedId;
        created.name = assignedName;
        idMap[src.id] = assignedId;
        nameMap[src.name] = assignedName;
        if (src.id == oldRootId) {
            created.parentId = 0;
            created.transform.position[0] = spawnPos[0];
            created.transform.position[1] = spawnPos[1];
            created.transform.position[2] = spawnPos[2];
            outRootId = assignedId;
        }
    }

    // Remap internal parentId links and internal entity-name references (constraints, wheels, cameras)
    for (const Entity& src : loaded) {
        auto it = idMap.find(src.id);
        if (it == idMap.end()) continue;
        Entity* dst = scene.FindEntity(it->second);
        if (!dst) continue;
        if (src.id != oldRootId) {
            auto pit = idMap.find(src.parentId);
            dst->parentId = (pit != idMap.end()) ? pit->second : outRootId;
        }
        auto remapName = [&](std::string& ref) {
            if (auto nit = nameMap.find(ref); nit != nameMap.end()) {
                ref = nit->second;
            }
        };
        remapName(dst->constraint.targetEntityName);
        remapName(dst->camera.targetEntityName);
        remapName(dst->vehicle.wheelEntityFL);
        remapName(dst->vehicle.wheelEntityFR);
        remapName(dst->vehicle.wheelEntityRL);
        remapName(dst->vehicle.wheelEntityRR);
    }

    if (outRootId == 0 && !loaded.empty()) {
        outRootId = idMap[loaded.front().id];
    }
    return true;
}

} // namespace Pi

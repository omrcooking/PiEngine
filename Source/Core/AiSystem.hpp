#pragma once

#include "Core/Scene.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace Pi {

class NavGrid;
class RecastNavMesh;

// -----------------------------------------------------------------------------
// Behavior Tree Core (Sequence, Selector, Inverter, Condition, Action)
// -----------------------------------------------------------------------------
enum class BTStatus : uint8_t {
    Success = 0,
    Failure = 1,
    Running = 2
};

struct BTBlackboard {
    std::unordered_map<std::string, float> numbers;
    std::unordered_map<std::string, bool> flags;
    std::unordered_map<std::string, uint32_t> entityIds;
    std::unordered_map<std::string, std::array<float, 3>> vectors;

    void SetFloat(const std::string& k, float v) { numbers[k] = v; }
    float GetFloat(const std::string& k, float fb = 0.0f) const {
        const auto it = numbers.find(k); return it != numbers.end() ? it->second : fb;
    }
    void SetBool(const std::string& k, bool v) { flags[k] = v; }
    bool GetBool(const std::string& k, bool fb = false) const {
        const auto it = flags.find(k); return it != flags.end() ? it->second : fb;
    }
    void SetEntity(const std::string& k, uint32_t id) { entityIds[k] = id; }
    uint32_t GetEntity(const std::string& k, uint32_t fb = 0) const {
        const auto it = entityIds.find(k); return it != entityIds.end() ? it->second : fb;
    }
    void SetVec3(const std::string& k, const std::array<float, 3>& v) { vectors[k] = v; }
    std::array<float, 3> GetVec3(const std::string& k, const std::array<float, 3>& fb = {0, 0, 0}) const {
        const auto it = vectors.find(k); return it != vectors.end() ? it->second : fb;
    }
};

struct BTContext {
    Scene* scene = nullptr;
    Entity* self = nullptr;
    const NavGrid* navGrid = nullptr;
    BTBlackboard* blackboard = nullptr;
    float dtSec = 0.0f;
};

class BTNode {
public:
    explicit BTNode(std::string name = {}) : name_(std::move(name)) {}
    virtual ~BTNode() = default;
    virtual BTStatus Tick(BTContext& ctx) = 0;
    const std::string& Name() const { return name_; }
protected:
    std::string name_;
};

class BTSequence : public BTNode {
public:
    explicit BTSequence(std::string name = "Sequence") : BTNode(std::move(name)) {}
    void AddChild(std::shared_ptr<BTNode> child) { children_.push_back(std::move(child)); }
    BTStatus Tick(BTContext& ctx) override;
private:
    std::vector<std::shared_ptr<BTNode>> children_;
};

class BTSelector : public BTNode {
public:
    explicit BTSelector(std::string name = "Selector") : BTNode(std::move(name)) {}
    void AddChild(std::shared_ptr<BTNode> child) { children_.push_back(std::move(child)); }
    BTStatus Tick(BTContext& ctx) override;
private:
    std::vector<std::shared_ptr<BTNode>> children_;
};

class BTInverter : public BTNode {
public:
    BTInverter(std::shared_ptr<BTNode> child, std::string name = "Inverter")
        : BTNode(std::move(name)), child_(std::move(child)) {}
    BTStatus Tick(BTContext& ctx) override;
private:
    std::shared_ptr<BTNode> child_;
};

class BTCondition : public BTNode {
public:
    using Pred = std::function<bool(BTContext&)>;
    BTCondition(std::string name, Pred pred) : BTNode(std::move(name)), pred_(std::move(pred)) {}
    BTStatus Tick(BTContext& ctx) override { return (pred_ && pred_(ctx)) ? BTStatus::Success : BTStatus::Failure; }
private:
    Pred pred_;
};

class BTAction : public BTNode {
public:
    using Fn = std::function<BTStatus(BTContext&)>;
    BTAction(std::string name, Fn fn) : BTNode(std::move(name)), fn_(std::move(fn)) {}
    BTStatus Tick(BTContext& ctx) override { return fn_ ? fn_(ctx) : BTStatus::Failure; }
private:
    Fn fn_;
};

// -----------------------------------------------------------------------------
// AI Perception & Agent Runtime
// -----------------------------------------------------------------------------
enum class AiSenseKind : uint8_t {
    Sight   = 0,
    Hearing = 1
};

struct AiNoiseEvent {
    std::array<float, 3> position{0.0f, 0.0f, 0.0f};
    float radius = 12.0f;
    uint32_t sourceEntityId = 0;
    float timeRemaining = 1.5f;
};

struct AiPerceptionRecord {
    uint32_t targetId = 0;
    AiSenseKind sense = AiSenseKind::Sight;
    bool perceived = false;
    std::array<float, 3> lastKnownPos{0.0f, 0.0f, 0.0f};
    float distance = 0.0f;
};

struct AiAgentState {
    uint32_t perceivedTargetId = 0;
    AiSenseKind lastSense = AiSenseKind::Sight;
    std::array<float, 3> lastKnownPos{0.0f, 0.0f, 0.0f};
    std::string activeNodeName = "Idle";
    BTBlackboard blackboard;
    std::shared_ptr<BTNode> tree;
    bool hasPatrolGoal = false;
    std::array<float, 3> patrolOrigin{0.0f, 0.0f, 0.0f};
    bool headingToTarget = true;
};

class AiSystem {
public:
    using PerceptionCallback = std::function<void(uint32_t observerId, const AiPerceptionRecord& record)>;

    void Reset();
    void SetPerceptionCallback(PerceptionCallback cb) { onPerception_ = std::move(cb); }
    void SetBehaviorTree(uint32_t entityId, std::shared_ptr<BTNode> root);
    void SetNavMesh3D(const RecastNavMesh* navMesh3D) { navMesh3D_ = navMesh3D; }
    const RecastNavMesh* GetNavMesh3D() const { return navMesh3D_; }
    bool QueryPath3D(const std::array<float, 3>& start, const std::array<float, 3>& end, std::vector<std::array<float, 3>>& outWaypoints) const;

    void EmitNoise(const std::array<float, 3>& position, float radius, uint32_t sourceEntityId = 0, float durationSec = 1.25f);
    void Step(Scene& scene, const NavGrid* navGrid, float dtSec);

    uint32_t GetPerceivedTarget(uint32_t observerId) const;
    std::string GetActiveNodeName(uint32_t observerId) const;
    const std::vector<AiNoiseEvent>& ActiveNoises() const { return noises_; }
    const AiAgentState* GetAgentState(uint32_t entityId) const;

    // Static geometry helper used by both AI perception and DX12 debug cone renderer
    static bool IsPointInSightCone(
        const std::array<float, 3>& observerPos,
        float observerYawDeg,
        float sightRange,
        float halfAngleDeg,
        const std::array<float, 3>& targetPos,
        float* outDistance = nullptr);

private:
    void MoveEntityToward(Entity& e, const std::array<float, 3>& goal, float speed, const NavGrid* navGrid, float dtSec);

    std::unordered_map<uint32_t, AiAgentState> agents_;
    std::vector<AiNoiseEvent> noises_;
    PerceptionCallback onPerception_;
    const RecastNavMesh* navMesh3D_ = nullptr;
};

} // namespace Pi

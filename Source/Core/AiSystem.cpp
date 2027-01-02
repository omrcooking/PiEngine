#include "Core/AiSystem.hpp"
#include "Core/NavGrid.hpp"
#include "Core/RecastNavMesh.hpp"

#include <algorithm>
#include <cmath>

namespace Pi {

namespace {
constexpr float kDegToRad = 3.14159265359f / 180.0f;
constexpr float kRadToDeg = 180.0f / 3.14159265359f;
} // namespace

BTStatus BTSequence::Tick(BTContext& ctx) {
    for (auto& c : children_) {
        if (!c) continue;
        const BTStatus s = c->Tick(ctx);
        if (s != BTStatus::Success) return s;
    }
    return BTStatus::Success;
}

BTStatus BTSelector::Tick(BTContext& ctx) {
    for (auto& c : children_) {
        if (!c) continue;
        const BTStatus s = c->Tick(ctx);
        if (s != BTStatus::Failure) return s;
    }
    return BTStatus::Failure;
}

BTStatus BTInverter::Tick(BTContext& ctx) {
    if (!child_) return BTStatus::Failure;
    const BTStatus s = child_->Tick(ctx);
    if (s == BTStatus::Success) return BTStatus::Failure;
    if (s == BTStatus::Failure) return BTStatus::Success;
    return BTStatus::Running;
}

void AiSystem::Reset() {
    agents_.clear();
    noises_.clear();
}

void AiSystem::SetBehaviorTree(uint32_t entityId, std::shared_ptr<BTNode> root) {
    agents_[entityId].tree = std::move(root);
}

void AiSystem::EmitNoise(const std::array<float, 3>& position, float radius, uint32_t sourceEntityId, float durationSec) {
    if (radius <= 0.05f) return;
    AiNoiseEvent ev;
    ev.position = position;
    ev.radius = radius;
    ev.sourceEntityId = sourceEntityId;
    ev.timeRemaining = std::max(0.15f, durationSec);
    noises_.push_back(ev);
    if (noises_.size() > 64) {
        noises_.erase(noises_.begin());
    }
}

bool AiSystem::IsPointInSightCone(
    const std::array<float, 3>& observerPos,
    float observerYawDeg,
    float sightRange,
    float halfAngleDeg,
    const std::array<float, 3>& targetPos,
    float* outDistance) {
    const float dx = targetPos[0] - observerPos[0];
    const float dy = targetPos[1] - observerPos[1];
    const float dz = targetPos[2] - observerPos[2];
    const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (outDistance) *outDistance = dist;
    if (dist > sightRange || dist < 1e-4f) return false;

    const float horizLen = std::sqrt(dx * dx + dz * dz);
    if (horizLen < 1e-4f) return true;
    const float yawRad = observerYawDeg * kDegToRad;
    const float fwdX = std::sin(yawRad);
    const float fwdZ = std::cos(yawRad);
    const float dot = (dx * fwdX + dz * fwdZ) / horizLen;
    const float minCos = std::cos(std::clamp(halfAngleDeg, 5.0f, 180.0f) * kDegToRad);
    return dot >= minCos;
}

void AiSystem::MoveEntityToward(Entity& e, const std::array<float, 3>& goal, float speed, const NavGrid* navGrid, float dtSec) {
    std::array<float, 3> steerGoal = goal;
    if (navGrid && navGrid->IsBaked()) {
        std::vector<std::array<float, 3>> path;
        if (navGrid->FindPath(e.transform.position, goal, path) && path.size() >= 2) {
            steerGoal = path[1];
        }
    }
    const float dx = steerGoal[0] - e.transform.position[0];
    const float dz = steerGoal[2] - e.transform.position[2];
    const float dist = std::sqrt(dx * dx + dz * dz);
    if (dist < 0.25f) return;
    const float step = std::min(dist, std::max(0.0f, speed) * dtSec);
    e.transform.position[0] += (dx / dist) * step;
    e.transform.position[2] += (dz / dist) * step;
    e.transform.rotationDeg[1] = std::atan2(dx, dz) * kRadToDeg;
}

void AiSystem::Step(Scene& scene, const NavGrid* navGrid, float dtSec) {
    const float dt = std::clamp(dtSec, 0.0f, 0.25f);

    // Collect stimulus sources
    struct StimulusRef {
        uint32_t id = 0;
        std::array<float, 3> pos{};
        int teamId = 0;
    };
    std::vector<StimulusRef> stimuli;
    for (const Entity& e : scene.Entities()) {
        if (e.ai.isStimulusSource && e.visible) {
            stimuli.push_back({e.id, e.transform.position, e.ai.teamId});
        }
    }

    std::vector<uint32_t> agentIds;
    agentIds.reserve(scene.Entities().size());
    for (const Entity& e : scene.Entities()) {
        if (e.ai.enabled) agentIds.push_back(e.id);
    }

    for (const uint32_t agentId : agentIds) {
        Entity* ep = scene.FindEntity(agentId);
        if (!ep || !ep->ai.enabled) continue;
        auto& st = agents_[ep->id];
        if (!st.hasPatrolGoal) {
            st.patrolOrigin = ep->transform.position;
            st.hasPatrolGoal = true;
            st.headingToTarget = true;
        }

        const uint32_t prevTarget = st.perceivedTargetId;
        uint32_t bestTarget = 0;
        AiSenseKind bestSense = AiSenseKind::Sight;
        float bestDist = 1e9f;
        std::array<float, 3> bestPos{};

        // 1. Sight cone perception
        for (const auto& s : stimuli) {
            if (s.id == ep->id || (s.teamId != 0 && s.teamId == ep->ai.teamId)) continue;
            float dist = 0.0f;
            if (IsPointInSightCone(ep->transform.position, ep->transform.rotationDeg[1],
                                   ep->ai.sightRange, ep->ai.sightHalfAngleDeg, s.pos, &dist)) {
                if (dist < bestDist) {
                    bestDist = dist;
                    bestTarget = s.id;
                    bestSense = AiSenseKind::Sight;
                    bestPos = s.pos;
                }
            }
        }

        // 2. Hearing perception (noise events within hearingRange + noise radius)
        if (bestTarget == 0 && ep->ai.hearingRange > 0.1f) {
            for (const auto& n : noises_) {
                if (n.sourceEntityId == ep->id) continue;
                const float dx = n.position[0] - ep->transform.position[0];
                const float dy = n.position[1] - ep->transform.position[1];
                const float dz = n.position[2] - ep->transform.position[2];
                const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
                if (dist <= ep->ai.hearingRange + n.radius && dist < bestDist) {
                    bestDist = dist;
                    bestTarget = n.sourceEntityId != 0 ? n.sourceEntityId : 0xFFFFFFFFu;
                    bestSense = AiSenseKind::Hearing;
                    bestPos = n.position;
                }
            }
        }

        const bool changed = (bestTarget != prevTarget);
        st.perceivedTargetId = bestTarget;
        st.lastSense = bestSense;
        if (bestTarget != 0) {
            st.lastKnownPos = bestPos;
            st.blackboard.SetBool("HasTarget", true);
            st.blackboard.SetEntity("TargetId", bestTarget);
            st.blackboard.SetVec3("TargetPos", bestPos);
        } else {
            st.blackboard.SetBool("HasTarget", false);
            st.blackboard.SetEntity("TargetId", 0);
        }

        if (changed && onPerception_) {
            AiPerceptionRecord rec;
            rec.targetId = bestTarget != 0 ? bestTarget : prevTarget;
            rec.sense = bestSense;
            rec.perceived = (bestTarget != 0);
            rec.lastKnownPos = st.lastKnownPos;
            rec.distance = (bestTarget != 0) ? bestDist : 0.0f;
            onPerception_(agentId, rec);
            // Re-fetch entity pointer in case perception callback mutated scene.Entities()
            ep = scene.FindEntity(agentId);
            if (!ep || !ep->ai.enabled) continue;
        }

        // 3. Execute behavior
        if (ep->ai.behaviorMode == AiBehaviorMode::BehaviorTree && st.tree) {
            BTContext bctx;
            bctx.scene = &scene;
            bctx.self = ep;
            bctx.navGrid = navGrid;
            bctx.blackboard = &st.blackboard;
            bctx.dtSec = dt;
            st.tree->Tick(bctx);
            st.activeNodeName = st.tree->Name();
        } else if (ep->ai.behaviorMode == AiBehaviorMode::ChasePerceived) {
            if (bestTarget != 0) {
                st.activeNodeName = (bestSense == AiSenseKind::Sight) ? "Chase(Sight)" : "Investigate(Hear)";
                MoveEntityToward(*ep, st.lastKnownPos, ep->ai.moveSpeed, navGrid, dt);
            } else {
                st.activeNodeName = "Scan";
            }
        } else if (ep->ai.behaviorMode == AiBehaviorMode::Patrol) {
            if (bestTarget != 0) {
                st.activeNodeName = "Alert";
                MoveEntityToward(*ep, st.lastKnownPos, ep->ai.moveSpeed * 1.15f, navGrid, dt);
            } else if (!ep->ai.patrolTargetName.empty()) {
                if (const Entity* tgt = scene.FindEntityByName(ep->ai.patrolTargetName)) {
                    const std::array<float, 3> goal = st.headingToTarget ? tgt->transform.position : st.patrolOrigin;
                    const float dx = goal[0] - ep->transform.position[0];
                    const float dz = goal[2] - ep->transform.position[2];
                    if (dx * dx + dz * dz < 0.5f) {
                        st.headingToTarget = !st.headingToTarget;
                    }
                    st.activeNodeName = "Patrol";
                    MoveEntityToward(*ep, goal, ep->ai.moveSpeed, navGrid, dt);
                } else {
                    st.activeNodeName = "Idle(MissingPatrol)";
                }
            } else {
                st.activeNodeName = "Idle";
            }
        } else {
            st.activeNodeName = (bestTarget != 0) ? "Perceived" : "Idle";
        }
    }

    // Decay active noise events
    for (auto it = noises_.begin(); it != noises_.end(); ) {
        it->timeRemaining -= dt;
        if (it->timeRemaining <= 0.0f) it = noises_.erase(it);
        else ++it;
    }
}

uint32_t AiSystem::GetPerceivedTarget(uint32_t observerId) const {
    const auto it = agents_.find(observerId);
    return (it != agents_.end()) ? it->second.perceivedTargetId : 0;
}

std::string AiSystem::GetActiveNodeName(uint32_t observerId) const {
    const auto it = agents_.find(observerId);
    return (it != agents_.end()) ? it->second.activeNodeName : "Idle";
}

const AiAgentState* AiSystem::GetAgentState(uint32_t entityId) const {
    const auto it = agents_.find(entityId);
    return (it != agents_.end()) ? &it->second : nullptr;
}

bool AiSystem::QueryPath3D(
    const std::array<float, 3>& start,
    const std::array<float, 3>& end,
    std::vector<std::array<float, 3>>& outWaypoints) const {
    if (!navMesh3D_ || !navMesh3D_->IsBuilt()) return false;
    return navMesh3D_->FindPath(start, end, outWaypoints);
}

} // namespace Pi

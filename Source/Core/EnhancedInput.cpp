#include "Core/EnhancedInput.hpp"

#include <algorithm>
#include <cmath>

namespace Pi {

EnhancedInputManager::EnhancedInputManager() {
    RegisterDefaultContexts();
}

void EnhancedInputManager::ClearContexts() {
    contexts_.clear();
    states_.clear();
}

void EnhancedInputManager::RegisterDefaultContexts() {
    ClearContexts();
    auto& ctx = AddOrGetContext("DefaultMovement", 0);
    ctx.enabled = true;

    BindKey("DefaultMovement", "Move", KeyCode::W, InputActionType::Axis2D, InputTriggerType::Down, {}, true);
    BindKey("DefaultMovement", "Move", KeyCode::S, InputActionType::Axis2D, InputTriggerType::Down, {{InputModifierKind::Negate, 1.0f}}, true);
    BindKey("DefaultMovement", "Move", KeyCode::D, InputActionType::Axis2D, InputTriggerType::Down, {}, false);
    BindKey("DefaultMovement", "Move", KeyCode::A, InputActionType::Axis2D, InputTriggerType::Down, {{InputModifierKind::Negate, 1.0f}}, false);
    BindAxisGamepad("DefaultMovement", "Move", InputSourceKind::GamepadAxisX, {{InputModifierKind::Deadzone, 0.14f}}, false, InputActionType::Axis2D);
    BindAxisGamepad("DefaultMovement", "Move", InputSourceKind::GamepadAxisY, {{InputModifierKind::Deadzone, 0.14f}}, true, InputActionType::Axis2D);

    BindKey("DefaultMovement", "MoveForward", KeyCode::W, InputActionType::Axis1D, InputTriggerType::Down, {});
    BindKey("DefaultMovement", "MoveForward", KeyCode::S, InputActionType::Axis1D, InputTriggerType::Down, {{InputModifierKind::Negate, 1.0f}});
    BindKey("DefaultMovement", "MoveRight", KeyCode::D, InputActionType::Axis1D, InputTriggerType::Down, {});
    BindKey("DefaultMovement", "MoveRight", KeyCode::A, InputActionType::Axis1D, InputTriggerType::Down, {{InputModifierKind::Negate, 1.0f}});

    BindKey("DefaultMovement", "Jump", KeyCode::Space, InputActionType::Digital, InputTriggerType::Pressed);
    BindKey("DefaultMovement", "Sprint", KeyCode::Shift, InputActionType::Digital, InputTriggerType::Down);
    BindKey("DefaultMovement", "Interact", KeyCode::E, InputActionType::Digital, InputTriggerType::Pressed);
}

InputMappingContext& EnhancedInputManager::AddOrGetContext(const std::string& name, int priority) {
    for (auto& c : contexts_) {
        if (c.name == name) {
            if (c.priority != priority) {
                c.priority = priority;
                std::stable_sort(contexts_.begin(), contexts_.end(), [](const InputMappingContext& a, const InputMappingContext& b) {
                    return a.priority > b.priority;
                });
                for (auto& item : contexts_) {
                    if (item.name == name) return item;
                }
            }
            return c;
        }
    }
    InputMappingContext c;
    c.name = name;
    c.priority = priority;
    c.enabled = true;
    contexts_.push_back(std::move(c));
    std::stable_sort(contexts_.begin(), contexts_.end(), [](const InputMappingContext& a, const InputMappingContext& b) {
        return a.priority > b.priority;
    });
    for (auto& item : contexts_) {
        if (item.name == name) return item;
    }
    return contexts_.front();
}

bool EnhancedInputManager::SetContextEnabled(const std::string& name, bool enabled) {
    for (auto& c : contexts_) {
        if (c.name == name) {
            c.enabled = enabled;
            return true;
        }
    }
    return false;
}

bool EnhancedInputManager::IsContextEnabled(const std::string& name) const {
    for (const auto& c : contexts_) {
        if (c.name == name) return c.enabled;
    }
    return false;
}

bool EnhancedInputManager::BindKey(const std::string& contextName, const std::string& actionName,
                                   KeyCode key, InputActionType type, InputTriggerType trigger,
                                   std::vector<InputModifier> modifiers, bool swizzleToY) {
    InputMappingContext* ctx = nullptr;
    for (auto& c : contexts_) {
        if (c.name == contextName) { ctx = &c; break; }
    }
    if (!ctx) ctx = &AddOrGetContext(contextName, 0);
    InputBinding b;
    b.actionName = actionName;
    b.type = type;
    b.trigger = trigger;
    b.source = InputSourceKind::Key;
    b.key = key;
    b.modifiers = std::move(modifiers);
    b.swizzleToY = swizzleToY;
    ctx->bindings.push_back(std::move(b));
    return true;
}

bool EnhancedInputManager::BindAxisGamepad(const std::string& contextName, const std::string& actionName,
                                           InputSourceKind axisSource,
                                           std::vector<InputModifier> modifiers, bool swizzleToY,
                                           InputActionType type) {
    InputMappingContext* ctx = nullptr;
    for (auto& c : contexts_) {
        if (c.name == contextName) { ctx = &c; break; }
    }
    if (!ctx) ctx = &AddOrGetContext(contextName, 0);
    InputBinding b;
    b.actionName = actionName;
    b.type = swizzleToY ? InputActionType::Axis2D : type;
    b.trigger = InputTriggerType::Down;
    b.source = axisSource;
    b.modifiers = std::move(modifiers);
    b.swizzleToY = swizzleToY;
    ctx->bindings.push_back(std::move(b));
    return true;
}

float EnhancedInputManager::ApplyModifiers(float raw, const std::vector<InputModifier>& mods) const {
    float v = raw;
    for (const auto& m : mods) {
        switch (m.kind) {
        case InputModifierKind::Deadzone: {
            const float dz = std::clamp(m.param, 0.0f, 0.95f);
            const float av = std::fabs(v);
            if (av < dz) v = 0.0f;
            else v = ((v > 0.0f) ? 1.0f : -1.0f) * ((av - dz) / (1.0f - dz));
            break;
        }
        case InputModifierKind::Scale:
            v *= m.param;
            break;
        case InputModifierKind::Negate:
            v = -v;
            break;
        case InputModifierKind::Clamp:
            v = std::clamp(v, -std::fabs(m.param), std::fabs(m.param));
            break;
        }
    }
    return v;
}

float EnhancedInputManager::ReadBindingRaw(const InputBinding& b, const InputSystem& input) const {
    const GamepadState gp = (input.GamepadCount() > 0) ? input.GetGamepad(0) : GamepadState{};
    switch (b.source) {
    case InputSourceKind::Key:          return input.IsKeyDown(b.key) ? 1.0f : 0.0f;
    case InputSourceKind::MouseButton:  return input.IsMouseButtonDown(b.mouseButton) ? 1.0f : 0.0f;
    case InputSourceKind::GamepadAxisX: return gp.leftStickX;
    case InputSourceKind::GamepadAxisY: return -gp.leftStickY;
    case InputSourceKind::GamepadRT:    return gp.rightTrigger;
    case InputSourceKind::GamepadLT:    return gp.leftTrigger;
    case InputSourceKind::GamepadSouth: return gp.buttonSouth ? 1.0f : 0.0f;
    case InputSourceKind::GamepadEast:  return gp.buttonEast ? 1.0f : 0.0f;
    case InputSourceKind::GamepadWest:  return gp.buttonWest ? 1.0f : 0.0f;
    case InputSourceKind::GamepadNorth: return gp.buttonNorth ? 1.0f : 0.0f;
    }
    return 0.0f;
}

void EnhancedInputManager::Evaluate(const InputSystem& input, float dtSec) {
    const float dt = std::max(0.0f, dtSec);
    // Reset per-frame accumulators, preserving prevActive and holdElapsed
    for (auto& [name, st] : states_) {
        st.prevActive = st.active;
        st.active = false;
        st.triggered = false;
        st.released = false;
        st.value = {0.0f, 0.0f};
    }

    std::unordered_map<std::string, InputTriggerType> actionTriggers;
    std::unordered_map<std::string, float> actionHoldTimes;

    // Contexts are already sorted by descending priority.
    // Record raw contributions per action; highest priority active digital binding wins.
    for (const auto& ctx : contexts_) {
        if (!ctx.enabled) continue;
        for (const auto& b : ctx.bindings) {
            auto& st = states_[b.actionName];
            st.type = b.type;
            if (actionTriggers.find(b.actionName) == actionTriggers.end()) {
                actionTriggers[b.actionName] = b.trigger;
                actionHoldTimes[b.actionName] = b.holdSeconds;
            }
            const float v = ApplyModifiers(ReadBindingRaw(b, input), b.modifiers);
            if (b.type == InputActionType::Axis2D) {
                if (b.swizzleToY) st.value[1] = std::clamp(st.value[1] + v, -1.0f, 1.0f);
                else st.value[0] = std::clamp(st.value[0] + v, -1.0f, 1.0f);
                if (std::fabs(v) > 0.001f) st.active = true;
            } else {
                if (std::fabs(v) > std::fabs(st.value[0])) st.value[0] = v;
                if (std::fabs(v) > 0.001f) st.active = true;
            }
        }
    }

    for (auto& [name, st] : states_) {
        const InputTriggerType trig = actionTriggers.count(name) ? actionTriggers[name] : InputTriggerType::Down;
        const float holdReq = actionHoldTimes.count(name) ? actionHoldTimes[name] : 0.35f;
        if (st.active) st.holdElapsed += dt;
        else st.holdElapsed = 0.0f;

        st.released = (!st.active && st.prevActive);
        switch (trig) {
        case InputTriggerType::Down:     st.triggered = st.active; break;
        case InputTriggerType::Pressed:  st.triggered = (st.active && !st.prevActive); break;
        case InputTriggerType::Released: st.triggered = st.released; break;
        case InputTriggerType::Hold:     st.triggered = (st.active && st.holdElapsed >= holdReq); break;
        }
    }
}

bool EnhancedInputManager::IsActionTriggered(const std::string& actionName) const {
    const auto it = states_.find(actionName);
    return (it != states_.end()) ? it->second.triggered : false;
}

bool EnhancedInputManager::IsActionDown(const std::string& actionName) const {
    const auto it = states_.find(actionName);
    return (it != states_.end()) ? it->second.active : false;
}

bool EnhancedInputManager::WasActionReleased(const std::string& actionName) const {
    const auto it = states_.find(actionName);
    return (it != states_.end()) ? it->second.released : false;
}

float EnhancedInputManager::GetAxis1D(const std::string& actionName) const {
    const auto it = states_.find(actionName);
    return (it != states_.end()) ? it->second.value[0] : 0.0f;
}

std::array<float, 2> EnhancedInputManager::GetAxis2D(const std::string& actionName) const {
    const auto it = states_.find(actionName);
    return (it != states_.end()) ? it->second.value : std::array<float, 2>{0.0f, 0.0f};
}

std::vector<std::string> EnhancedInputManager::ContextNames() const {
    std::vector<std::string> out;
    out.reserve(contexts_.size());
    for (const auto& c : contexts_) out.push_back(c.name);
    return out;
}

} // namespace Pi

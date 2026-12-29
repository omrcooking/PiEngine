#pragma once

#include "Core/InputSystem.hpp"

#include <array>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace Pi {

enum class InputActionType : uint8_t {
    Digital = 0,
    Axis1D  = 1,
    Axis2D  = 2
};

enum class InputTriggerType : uint8_t {
    Down     = 0,
    Pressed  = 1,
    Released = 2,
    Hold     = 3
};

enum class InputModifierKind : uint8_t {
    Deadzone = 0,
    Scale    = 1,
    Negate   = 2,
    Clamp    = 3
};

struct InputModifier {
    InputModifierKind kind = InputModifierKind::Scale;
    float param = 1.0f; // deadzone threshold or scale factor
};

enum class InputSourceKind : uint8_t {
    Key          = 0,
    MouseButton  = 1,
    GamepadAxisX = 2,
    GamepadAxisY = 3,
    GamepadRT    = 4,
    GamepadLT    = 5,
    GamepadSouth = 6,
    GamepadEast  = 7,
    GamepadWest  = 8,
    GamepadNorth = 9
};

struct InputBinding {
    std::string actionName;
    InputActionType type = InputActionType::Digital;
    InputTriggerType trigger = InputTriggerType::Down;
    InputSourceKind source = InputSourceKind::Key;
    KeyCode key = KeyCode::Unknown;
    MouseButton mouseButton = MouseButton::Left;
    bool swizzleToY = false; // for Axis2D
    float holdSeconds = 0.35f;
    std::vector<InputModifier> modifiers;
};

struct InputMappingContext {
    std::string name;
    int priority = 0;
    bool enabled = true;
    std::vector<InputBinding> bindings;
};

struct InputActionState {
    InputActionType type = InputActionType::Digital;
    std::array<float, 2> value{0.0f, 0.0f};
    bool active = false;
    bool prevActive = false;
    bool triggered = false;
    bool released = false;
    float holdElapsed = 0.0f;
};

class EnhancedInputManager {
public:
    EnhancedInputManager();

    void RegisterDefaultContexts();
    void ClearContexts();

    InputMappingContext& AddOrGetContext(const std::string& name, int priority = 0);
    bool SetContextEnabled(const std::string& name, bool enabled);
    bool IsContextEnabled(const std::string& name) const;
    bool BindKey(const std::string& contextName, const std::string& actionName,
                 KeyCode key, InputActionType type = InputActionType::Digital,
                 InputTriggerType trigger = InputTriggerType::Down,
                 std::vector<InputModifier> modifiers = {},
                 bool swizzleToY = false);
    bool BindAxisGamepad(const std::string& contextName, const std::string& actionName,
                         InputSourceKind axisSource,
                         std::vector<InputModifier> modifiers = {},
                         bool swizzleToY = false,
                         InputActionType type = InputActionType::Axis1D);

    void Evaluate(const InputSystem& input, float dtSec);

    bool IsActionTriggered(const std::string& actionName) const;
    bool IsActionDown(const std::string& actionName) const;
    bool WasActionReleased(const std::string& actionName) const;
    float GetAxis1D(const std::string& actionName) const;
    std::array<float, 2> GetAxis2D(const std::string& actionName) const;
    std::vector<std::string> ContextNames() const;

private:
    float ApplyModifiers(float raw, const std::vector<InputModifier>& mods) const;
    float ReadBindingRaw(const InputBinding& b, const InputSystem& input) const;

    std::vector<InputMappingContext> contexts_;
    std::unordered_map<std::string, InputActionState> states_;
};

} // namespace Pi

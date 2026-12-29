#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <string>

namespace Pi {

enum class KeyCode : uint16_t {
    Unknown = 0,
    A, B, C, D, E, F, G, H, I, J, K, L, M,
    N, O, P, Q, R, S, T, U, V, W, X, Y, Z,
    Num0, Num1, Num2, Num3, Num4, Num5, Num6, Num7, Num8, Num9,
    Up, Down, Left, Right,
    Space, Shift, Ctrl, Alt, Enter, Escape, Tab, Backspace, Delete, Home,
    F1, F2, F3, F4, F5, F6, F7, F8, F9, F10, F11, F12,
    Count
};

enum class MouseButton : uint8_t {
    Left = 0,
    Right = 1,
    Middle = 2,
    Count = 3
};

struct GamepadState {
    bool connected = false;
    uint32_t instanceId = 0;
    std::string name;
    float leftStickX = 0.0f;
    float leftStickY = 0.0f;
    float rightStickX = 0.0f;
    float rightStickY = 0.0f;
    float leftTrigger = 0.0f;
    float rightTrigger = 0.0f;
    bool buttonSouth = false;  // A / Cross
    bool buttonEast = false;   // B / Circle
    bool buttonWest = false;   // X / Square
    bool buttonNorth = false;  // Y / Triangle
    bool leftShoulder = false;
    bool rightShoulder = false;
    bool dpadUp = false;
    bool dpadDown = false;
    bool dpadLeft = false;
    bool dpadRight = false;
    bool start = false;
    bool back = false;
};

class InputSystem {
public:
    InputSystem();
    ~InputSystem();

    InputSystem(const InputSystem&) = delete;
    InputSystem& operator=(const InputSystem&) = delete;

    bool Initialize(std::string& outError);
    void Shutdown();
    bool IsInitialized() const;
    std::string BackendVersion() const;

    // Call once per frame before reading input. Pumps SDL3 events & updates edge transitions.
    void Poll();
    // Call at end of frame to clear per-frame pressed/released/delta values.
    void EndFrame();

    // Host window (Qt6) event feeds so keyboard & mouse always work inside the embedded DX12 viewport.
    void FeedKey(KeyCode key, bool down);
    void FeedMouseButton(MouseButton button, bool down);
    void FeedMouseMove(float x, float y);
    void FeedMouseWheel(float deltaSteps);
    void ClearKeyboardAndMouse();

    // Keyboard queries
    bool IsKeyDown(KeyCode key) const;
    bool WasKeyPressed(KeyCode key) const;
    bool WasKeyReleased(KeyCode key) const;
    bool IsKeyDownByName(const std::string& name) const;
    static KeyCode KeyFromName(const std::string& name);

    // Mouse queries
    bool IsMouseButtonDown(MouseButton button) const;
    std::array<float, 2> MousePosition() const { return mousePos_; }
    std::array<float, 2> MouseDelta() const { return mouseDelta_; }
    float MouseWheelDelta() const { return wheelDelta_; }

    // SDL3 Gamepad queries & haptics
    uint32_t GamepadCount() const;
    GamepadState GetGamepad(uint32_t index = 0) const;
    void SetDeadzone(float deadzone);
    float GetDeadzone() const { return deadzone_; }
    bool Rumble(float lowFreq01, float highFreq01, uint32_t durationMs, uint32_t gamepadIndex = 0);

    // Ready-to-use game/vehicle/character driving axes (keyboard + SDL3 gamepad merged)
    float GetThrottle() const;   // 0..1 (W / Up / RT)
    float GetBrake() const;      // 0..1 (S / Down / LT)
    float GetSteer() const;      // -1..1 (A/D, Left/Right, LeftStickX)
    bool GetHandbrake() const;   // Space / South / East
    bool GetJump() const;        // Space / South
    bool GetBoost() const;       // Shift / RightShoulder
    std::array<float, 2> GetMoveAxes() const; // (right, forward) clamped

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;

    std::array<bool, static_cast<size_t>(KeyCode::Count)> keysDown_{};
    std::array<bool, static_cast<size_t>(KeyCode::Count)> keysPrev_{};
    std::array<bool, static_cast<size_t>(MouseButton::Count)> mouseDown_{};
    std::array<float, 2> mousePos_{0.0f, 0.0f};
    std::array<float, 2> mouseLastPos_{0.0f, 0.0f};
    std::array<float, 2> mouseDelta_{0.0f, 0.0f};
    bool hasMousePos_ = false;
    float wheelDelta_ = 0.0f;
    float deadzone_ = 0.14f;
};

} // namespace Pi

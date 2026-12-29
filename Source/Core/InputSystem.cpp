#include "Core/InputSystem.hpp"
#include "Core/Logger.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <string>
#include <vector>

namespace Pi {

namespace {

float ApplyDeadzone(float value, float deadzone) {
    const float absVal = std::fabs(value);
    if (absVal <= deadzone) {
        return 0.0f;
    }
    const float sign = value < 0.0f ? -1.0f : 1.0f;
    return sign * std::clamp((absVal - deadzone) / std::max(0.01f, 1.0f - deadzone), 0.0f, 1.0f);
}

float NormAxis(Sint16 raw) {
    return std::clamp(static_cast<float>(raw) / 32767.0f, -1.0f, 1.0f);
}

std::string UpperAscii(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
        [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    return s;
}

} // namespace

struct InputSystem::Impl {
    struct PadEntry {
        SDL_JoystickID id = 0;
        SDL_Gamepad* handle = nullptr;
        GamepadState state{};
    };

    bool initialized = false;
    std::vector<PadEntry> pads;

    void OpenGamepad(SDL_JoystickID id) {
        for (const auto& p : pads) {
            if (p.id == id) return;
        }
        SDL_Gamepad* gp = SDL_OpenGamepad(id);
        if (!gp) {
            return;
        }
        PadEntry entry;
        entry.id = id;
        entry.handle = gp;
        entry.state.connected = true;
        entry.state.instanceId = static_cast<uint32_t>(id);
        const char* name = SDL_GetGamepadName(gp);
        entry.state.name = name ? name : "SDL3 Gamepad";
        Logger::Instance().Info("SDL3 gamepad connected: " + entry.state.name);
        pads.push_back(std::move(entry));
    }

    void CloseGamepad(SDL_JoystickID id) {
        auto it = std::find_if(pads.begin(), pads.end(),
            [id](const PadEntry& p) { return p.id == id; });
        if (it != pads.end()) {
            Logger::Instance().Info("SDL3 gamepad disconnected: " + it->state.name);
            if (it->handle) {
                SDL_CloseGamepad(it->handle);
            }
            pads.erase(it);
        }
    }

    void UpdatePadStates(float deadzone) {
        for (auto& p : pads) {
            if (!p.handle) continue;
            auto& s = p.state;
            s.leftStickX = ApplyDeadzone(NormAxis(SDL_GetGamepadAxis(p.handle, SDL_GAMEPAD_AXIS_LEFTX)), deadzone);
            s.leftStickY = ApplyDeadzone(NormAxis(SDL_GetGamepadAxis(p.handle, SDL_GAMEPAD_AXIS_LEFTY)), deadzone);
            s.rightStickX = ApplyDeadzone(NormAxis(SDL_GetGamepadAxis(p.handle, SDL_GAMEPAD_AXIS_RIGHTX)), deadzone);
            s.rightStickY = ApplyDeadzone(NormAxis(SDL_GetGamepadAxis(p.handle, SDL_GAMEPAD_AXIS_RIGHTY)), deadzone);
            s.leftTrigger = std::clamp(NormAxis(SDL_GetGamepadAxis(p.handle, SDL_GAMEPAD_AXIS_LEFT_TRIGGER)), 0.0f, 1.0f);
            s.rightTrigger = std::clamp(NormAxis(SDL_GetGamepadAxis(p.handle, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER)), 0.0f, 1.0f);

            s.buttonSouth = SDL_GetGamepadButton(p.handle, SDL_GAMEPAD_BUTTON_SOUTH);
            s.buttonEast = SDL_GetGamepadButton(p.handle, SDL_GAMEPAD_BUTTON_EAST);
            s.buttonWest = SDL_GetGamepadButton(p.handle, SDL_GAMEPAD_BUTTON_WEST);
            s.buttonNorth = SDL_GetGamepadButton(p.handle, SDL_GAMEPAD_BUTTON_NORTH);
            s.leftShoulder = SDL_GetGamepadButton(p.handle, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER);
            s.rightShoulder = SDL_GetGamepadButton(p.handle, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER);
            s.dpadUp = SDL_GetGamepadButton(p.handle, SDL_GAMEPAD_BUTTON_DPAD_UP);
            s.dpadDown = SDL_GetGamepadButton(p.handle, SDL_GAMEPAD_BUTTON_DPAD_DOWN);
            s.dpadLeft = SDL_GetGamepadButton(p.handle, SDL_GAMEPAD_BUTTON_DPAD_LEFT);
            s.dpadRight = SDL_GetGamepadButton(p.handle, SDL_GAMEPAD_BUTTON_DPAD_RIGHT);
            s.start = SDL_GetGamepadButton(p.handle, SDL_GAMEPAD_BUTTON_START);
            s.back = SDL_GetGamepadButton(p.handle, SDL_GAMEPAD_BUTTON_BACK);
        }
    }
};

InputSystem::InputSystem() : impl_(std::make_unique<Impl>()) {}

InputSystem::~InputSystem() {
    Shutdown();
}

bool InputSystem::Initialize(std::string& outError) {
    if (impl_->initialized) {
        return true;
    }

    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    if (!SDL_InitSubSystem(SDL_INIT_EVENTS | SDL_INIT_JOYSTICK | SDL_INIT_GAMEPAD)) {
        outError = std::string("SDL3 input initialization failed: ") + SDL_GetError();
        Logger::Instance().Error(outError);
        return false;
    }

    impl_->initialized = true;

    int count = 0;
    SDL_JoystickID* ids = SDL_GetGamepads(&count);
    if (ids) {
        for (int i = 0; i < count; ++i) {
            impl_->OpenGamepad(ids[i]);
        }
        SDL_free(ids);
    }

    Logger::Instance().Info(
        "SDL3 input initialized (" + BackendVersion() + ", gamepads: " +
        std::to_string(impl_->pads.size()) + ")");
    return true;
}

void InputSystem::Shutdown() {
    if (!impl_->initialized) {
        return;
    }
    for (auto& p : impl_->pads) {
        if (p.handle) {
            SDL_CloseGamepad(p.handle);
        }
    }
    impl_->pads.clear();
    SDL_QuitSubSystem(SDL_INIT_EVENTS | SDL_INIT_JOYSTICK | SDL_INIT_GAMEPAD);
    impl_->initialized = false;
}

bool InputSystem::IsInitialized() const {
    return impl_->initialized;
}

std::string InputSystem::BackendVersion() const {
    const int ver = SDL_GetVersion();
    const int major = SDL_VERSIONNUM_MAJOR(ver);
    const int minor = SDL_VERSIONNUM_MINOR(ver);
    const int micro = SDL_VERSIONNUM_MICRO(ver);
    return "SDL " + std::to_string(major) + "." + std::to_string(minor) + "." + std::to_string(micro);
}

void InputSystem::Poll() {
    if (impl_->initialized) {
        SDL_Event ev{};
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_EVENT_GAMEPAD_ADDED) {
                impl_->OpenGamepad(ev.gdevice.which);
            } else if (ev.type == SDL_EVENT_GAMEPAD_REMOVED) {
                impl_->CloseGamepad(ev.gdevice.which);
            }
        }
        impl_->UpdatePadStates(deadzone_);
    }

    if (hasMousePos_) {
        mouseDelta_[0] = mousePos_[0] - mouseLastPos_[0];
        mouseDelta_[1] = mousePos_[1] - mouseLastPos_[1];
        mouseLastPos_ = mousePos_;
    } else {
        mouseDelta_ = {0.0f, 0.0f};
    }
}

void InputSystem::EndFrame() {
    keysPrev_ = keysDown_;
    mouseDelta_ = {0.0f, 0.0f};
    wheelDelta_ = 0.0f;
}

void InputSystem::FeedKey(KeyCode key, bool down) {
    const size_t idx = static_cast<size_t>(key);
    if (idx < keysDown_.size()) {
        keysDown_[idx] = down;
    }
}

void InputSystem::FeedMouseButton(MouseButton button, bool down) {
    const size_t idx = static_cast<size_t>(button);
    if (idx < mouseDown_.size()) {
        mouseDown_[idx] = down;
    }
}

void InputSystem::FeedMouseMove(float x, float y) {
    mousePos_ = {x, y};
    if (!hasMousePos_) {
        mouseLastPos_ = mousePos_;
        hasMousePos_ = true;
    }
}

void InputSystem::FeedMouseWheel(float deltaSteps) {
    wheelDelta_ += deltaSteps;
}

void InputSystem::ClearKeyboardAndMouse() {
    keysDown_.fill(false);
    mouseDown_.fill(false);
    mouseDelta_ = {0.0f, 0.0f};
    wheelDelta_ = 0.0f;
}

bool InputSystem::IsKeyDown(KeyCode key) const {
    const size_t idx = static_cast<size_t>(key);
    return idx < keysDown_.size() ? keysDown_[idx] : false;
}

bool InputSystem::WasKeyPressed(KeyCode key) const {
    const size_t idx = static_cast<size_t>(key);
    return idx < keysDown_.size() ? (keysDown_[idx] && !keysPrev_[idx]) : false;
}

bool InputSystem::WasKeyReleased(KeyCode key) const {
    const size_t idx = static_cast<size_t>(key);
    return idx < keysDown_.size() ? (!keysDown_[idx] && keysPrev_[idx]) : false;
}

KeyCode InputSystem::KeyFromName(const std::string& name) {
    const std::string u = UpperAscii(name);
    if (u.size() == 1 && u[0] >= 'A' && u[0] <= 'Z') {
        return static_cast<KeyCode>(static_cast<uint16_t>(KeyCode::A) + (u[0] - 'A'));
    }
    if (u.size() == 1 && u[0] >= '0' && u[0] <= '9') {
        return static_cast<KeyCode>(static_cast<uint16_t>(KeyCode::Num0) + (u[0] - '0'));
    }
    if (u == "UP")        return KeyCode::Up;
    if (u == "DOWN")      return KeyCode::Down;
    if (u == "LEFT")      return KeyCode::Left;
    if (u == "RIGHT")     return KeyCode::Right;
    if (u == "SPACE")     return KeyCode::Space;
    if (u == "SHIFT")     return KeyCode::Shift;
    if (u == "CTRL")      return KeyCode::Ctrl;
    if (u == "ALT")       return KeyCode::Alt;
    if (u == "ENTER")     return KeyCode::Enter;
    if (u == "ESCAPE" || u == "ESC") return KeyCode::Escape;
    if (u == "TAB")       return KeyCode::Tab;
    if (u == "BACKSPACE") return KeyCode::Backspace;
    if (u == "DELETE")    return KeyCode::Delete;
    if (u == "HOME")      return KeyCode::Home;
    if (u == "F1") return KeyCode::F1;
    if (u == "F2") return KeyCode::F2;
    if (u == "F3") return KeyCode::F3;
    if (u == "F4") return KeyCode::F4;
    if (u == "F5") return KeyCode::F5;
    if (u == "F6") return KeyCode::F6;
    if (u == "F7") return KeyCode::F7;
    if (u == "F8") return KeyCode::F8;
    if (u == "F9") return KeyCode::F9;
    if (u == "F10") return KeyCode::F10;
    if (u == "F11") return KeyCode::F11;
    if (u == "F12") return KeyCode::F12;
    return KeyCode::Unknown;
}

bool InputSystem::IsKeyDownByName(const std::string& name) const {
    return IsKeyDown(KeyFromName(name));
}

bool InputSystem::IsMouseButtonDown(MouseButton button) const {
    const size_t idx = static_cast<size_t>(button);
    return idx < mouseDown_.size() ? mouseDown_[idx] : false;
}

uint32_t InputSystem::GamepadCount() const {
    return static_cast<uint32_t>(impl_->pads.size());
}

GamepadState InputSystem::GetGamepad(uint32_t index) const {
    if (index >= impl_->pads.size()) {
        return {};
    }
    return impl_->pads[index].state;
}

void InputSystem::SetDeadzone(float deadzone) {
    deadzone_ = std::clamp(deadzone, 0.0f, 0.6f);
}

bool InputSystem::Rumble(float lowFreq01, float highFreq01, uint32_t durationMs, uint32_t gamepadIndex) {
    if (!impl_->initialized || gamepadIndex >= impl_->pads.size() || !impl_->pads[gamepadIndex].handle) {
        return false;
    }
    const Uint16 low = static_cast<Uint16>(std::clamp(lowFreq01, 0.0f, 1.0f) * 65535.0f);
    const Uint16 high = static_cast<Uint16>(std::clamp(highFreq01, 0.0f, 1.0f) * 65535.0f);
    return SDL_RumbleGamepad(impl_->pads[gamepadIndex].handle, low, high, durationMs);
}

float InputSystem::GetThrottle() const {
    float val = (IsKeyDown(KeyCode::W) || IsKeyDown(KeyCode::Up)) ? 1.0f : 0.0f;
    if (!impl_->pads.empty()) {
        val = std::max(val, impl_->pads[0].state.rightTrigger);
    }
    return val;
}

float InputSystem::GetBrake() const {
    float val = (IsKeyDown(KeyCode::S) || IsKeyDown(KeyCode::Down)) ? 1.0f : 0.0f;
    if (!impl_->pads.empty()) {
        val = std::max(val, impl_->pads[0].state.leftTrigger);
    }
    return val;
}

float InputSystem::GetSteer() const {
    float val = 0.0f;
    if (IsKeyDown(KeyCode::D) || IsKeyDown(KeyCode::Right)) val += 1.0f;
    if (IsKeyDown(KeyCode::A) || IsKeyDown(KeyCode::Left))  val -= 1.0f;
    if (!impl_->pads.empty()) {
        const auto& gp = impl_->pads[0].state;
        if (std::fabs(gp.leftStickX) > std::fabs(val)) {
            val = gp.leftStickX;
        }
        if (gp.dpadRight) val = 1.0f;
        if (gp.dpadLeft)  val = -1.0f;
    }
    return std::clamp(val, -1.0f, 1.0f);
}

bool InputSystem::GetHandbrake() const {
    if (IsKeyDown(KeyCode::Space)) return true;
    if (!impl_->pads.empty()) {
        const auto& gp = impl_->pads[0].state;
        if (gp.buttonSouth || gp.buttonEast) return true;
    }
    return false;
}

bool InputSystem::GetJump() const {
    if (IsKeyDown(KeyCode::Space)) return true;
    if (!impl_->pads.empty() && impl_->pads[0].state.buttonSouth) return true;
    return false;
}

bool InputSystem::GetBoost() const {
    if (IsKeyDown(KeyCode::Shift)) return true;
    if (!impl_->pads.empty() && impl_->pads[0].state.rightShoulder) return true;
    return false;
}

std::array<float, 2> InputSystem::GetMoveAxes() const {
    float right = GetSteer();
    float fwd = 0.0f;
    if (IsKeyDown(KeyCode::W) || IsKeyDown(KeyCode::Up))    fwd += 1.0f;
    if (IsKeyDown(KeyCode::S) || IsKeyDown(KeyCode::Down))  fwd -= 1.0f;
    if (!impl_->pads.empty()) {
        const auto& gp = impl_->pads[0].state;
        if (std::fabs(gp.leftStickY) > std::fabs(fwd)) {
            fwd = -gp.leftStickY;
        }
        if (gp.dpadUp)   fwd = 1.0f;
        if (gp.dpadDown) fwd = -1.0f;
    }
    const float len = std::sqrt(right * right + fwd * fwd);
    if (len > 1.0f) {
        right /= len;
        fwd /= len;
    }
    return {right, fwd};
}

} // namespace Pi

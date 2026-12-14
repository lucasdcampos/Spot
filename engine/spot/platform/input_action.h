#pragma once

#include "spot/core/math/vector.h"
#include "spot/platform/keys.h"

#include <array>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Spot {

class Archive;
class InputState;

enum class InputActionType : std::uint8_t {
    Button,
    Axis,
    Vector2,
};

enum class InputSource : std::uint8_t {
    Key,
    MouseButton,
    MouseMotion,  // code = InputAxes; right/up positive
    Scroll,       // code = InputAxes; right/away positive
    GamepadButton,
    GamepadAxis,
    GamepadStick, // code 0 = left, 1 = right
    Composite,
};

enum class InputAxes : std::uint8_t { Both, X, Y };

struct InputControl {
    InputSource source = InputSource::Key;
    int code = 0;

    static InputControl Of(Key key) { return {InputSource::Key, static_cast<int>(key)}; }
    static InputControl Of(MouseButton button) { return {InputSource::MouseButton, static_cast<int>(button)}; }
    static InputControl Of(GamepadButton button) { return {InputSource::GamepadButton, static_cast<int>(button)}; }
    static InputControl Of(GamepadAxis axis) { return {InputSource::GamepadAxis, static_cast<int>(axis)}; }
    static InputControl MouseMotion(InputAxes axes = InputAxes::Both) {
        return {InputSource::MouseMotion, static_cast<int>(axes)};
    }
    static InputControl Scroll(InputAxes axes = InputAxes::Both) {
        return {InputSource::Scroll, static_cast<int>(axes)};
    }
    static InputControl GamepadStick(int stick) { return {InputSource::GamepadStick, stick}; }

    std::string GetName() const;
    void Serialize(Archive& archive);
    friend bool operator==(const InputControl&, const InputControl&) = default;
};

struct InputBinding {
    InputControl control;
    // Composite parts: {up, down, left, right} for Vector2, or {positive, negative} for Axis.
    std::array<InputControl, 4> parts = {};
    float deadZone = 0.0f;
    float scale = 1.0f;
    bool invertX = false;
    bool invertY = false;

    static InputBinding Of(InputControl control) { return {.control = control}; }
    static InputBinding Composite(InputControl up, InputControl down, InputControl left, InputControl right);
    static InputBinding Composite(InputControl positive, InputControl negative);

    void Serialize(Archive& archive);
    friend bool operator==(const InputBinding&, const InputBinding&) = default;
};

struct InputAction {
    std::string name;
    InputActionType type = InputActionType::Button;
    std::vector<InputBinding> bindings = {};
    std::vector<InputBinding> defaultBindings = {};
    float pressPoint = 0.5f;

    InputAction& Bind(InputBinding binding);
    InputAction& Bind(InputControl control) { return Bind(InputBinding::Of(control)); }
    void Serialize(Archive& archive);
};

class InputActionMap {
public:
    InputAction& Add(std::string name, InputActionType type);
    bool Remove(std::string_view name);
    InputAction* Find(std::string_view name);
    const InputAction* Find(std::string_view name) const;
    std::span<const InputAction> GetActions() const { return m_actions; }
    std::vector<InputAction>& GetActions() { return m_actions; }

    // InputState::AnyGamepad (-1) reads all gamepads.
    int GetGamepad() const { return m_gamepad; }
    void SetGamepad(int gamepad) { m_gamepad = gamepad; }

    void Update(const InputState& state);

    void SetDefaults();
    // Replaces a binding's control, or part [0..3] of a composite when part >= 0.
    bool Rebind(std::string_view action, std::size_t binding, InputControl control, int part = -1);
    bool IsRebound(std::string_view action) const;
    void ResetBindings();
    bool ResetBindings(std::string_view action);
    std::string SaveRebindsToString() const;
    bool LoadRebindsFromString(std::string_view text);
    bool SaveRebinds(const std::filesystem::path& file) const;
    bool LoadRebinds(const std::filesystem::path& file);

    bool IsDown(std::string_view action) const;
    bool IsPressed(std::string_view action) const;
    bool IsReleased(std::string_view action) const;
    float GetValue(std::string_view action) const;
    Vector2 GetVector2(std::string_view action) const;

    void Serialize(Archive& archive);

private:
    struct State {
        bool down = false;
        bool pressed = false;
        bool released = false;
        Vector2 value = {};
    };

    const State* FindState(std::string_view action) const;

    std::vector<InputAction> m_actions;
    std::vector<State> m_states;
    int m_gamepad = -1;
};

// Returns the control pressed this frame (key, mouse/gamepad button, or gamepad axis > 0.5) for rebinding UI.
std::optional<InputControl> FindPressedControl(const InputState& state);

} // namespace Spot

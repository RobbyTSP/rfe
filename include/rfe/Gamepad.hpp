#pragma once
#include <array>
#include <cstdint>
#include <string>

namespace rfe {

// ============================================================================
// RFE Beta 0.8.7: Native Linux evdev Gamepad / Controller + FF_RUMBLE Haptics
//   - Zero external dependencies (reads /dev/input/event* directly via kernel)
//   - Supports Xbox 360/One/Series, DualShock 4, DualSense & generic HID pads
//   - Hot-plug auto-detection, radial deadzone calibration & Force-Feedback Rumble
// ============================================================================
enum class GamepadButton : uint8_t {
    South = 0, // Xbox A / PlayStation Cross
    East,      // Xbox B / PlayStation Circle
    West,      // Xbox X / PlayStation Square
    North,     // Xbox Y / PlayStation Triangle
    LB,        // L1
    RB,        // R1
    Back,      // View / Share / Select
    Start,     // Menu / Options
    Guide,     // Xbox / PS Home
    LStick,    // L3
    RStick,    // R3
    DPadUp,
    DPadDown,
    DPadLeft,
    DPadRight,
    Count
};

struct GamepadState {
    bool connected = false;
    bool rumbleSupported = false;
    std::string name;
    std::string devicePath;

    // Calibrated sticks in [-1, +1] (radial deadzone applied; +Y = down on hardware, inverted to +Y = up/forward? -> leftY: +1 = stick UP, -1 = stick DOWN!)
    float leftX = 0.0f;
    float leftY = 0.0f;
    float rightX = 0.0f;
    float rightY = 0.0f;

    // Analog triggers in [0, 1]
    float leftTrigger = 0.0f;
    float rightTrigger = 0.0f;

    // D-Pad discrete [-1, 0, +1]
    int8_t dpadX = 0;
    int8_t dpadY = 0;

    std::array<bool, static_cast<size_t>(GamepadButton::Count)> buttons{};
    std::array<bool, static_cast<size_t>(GamepadButton::Count)> prevButtons{};
};

class Gamepad {
public:
    Gamepad() = default;
    ~Gamepad();

    Gamepad(const Gamepad&) = delete;
    Gamepad& operator=(const Gamepad&) = delete;

    // Attempt immediate scan of /dev/input/event* (safe even when no controller is plugged in)
    bool init(float stickDeadzone = 0.14f);
    void shutdown();

    // Poll evdev events & auto-scan for hot-plugged controllers when disconnected
    void poll(float dt);

    // Trigger kernel FF_RUMBLE haptic feedback (lowFreq = heavy motor, highFreq = light motor)
    bool setRumble(float lowFreq01, float highFreq01, float durationSec = 0.25f);
    void stopRumble();

    bool isConnected() const { return state_.connected; }
    bool rumbleSupported() const { return state_.rumbleSupported; }
    const GamepadState& state() const { return state_; }

    bool isButtonDown(GamepadButton b) const;
    bool wasButtonPressed(GamepadButton b) const;

    // Pure math helper (also unit-testable headless): radial deadzone rescaling
    static void applyRadialDeadzone(float rawX, float rawY, float deadzone, float& outX, float& outY);

private:
    struct AxisCalib {
        bool valid = false;
        int32_t minVal = -32768;
        int32_t maxVal = 32767;
        int32_t flat = 0;
    };

    bool scanAndConnect();
    bool tryOpenDevice(const std::string& path);
    void disconnect();
    float normalizeAxisSigned(int32_t raw, const AxisCalib& cal) const;
    float normalizeAxisTrigger(int32_t raw, const AxisCalib& cal) const;

    int fd_ = -1;
    int ffEffectId_ = -1;
    float deadzone_ = 0.14f;
    float rescanTimer_ = 0.0f;
    float rumbleRemaining_ = 0.0f;

    float rawLX_ = 0.0f, rawLY_ = 0.0f;
    float rawRX_ = 0.0f, rawRY_ = 0.0f;

    bool useDualShockRightStickAxes_ = false; // Fallback when ABS_RX/ABS_RY absent (uses ABS_Z/ABS_RZ)
    AxisCalib calLX_{}, calLY_{}, calRX_{}, calRY_{}, calLT_{}, calRT_{};
    GamepadState state_{};
};

} // namespace rfe

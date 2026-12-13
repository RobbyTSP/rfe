#include "rfe/Gamepad.hpp"
#include "rfe/Logger.hpp"

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstring>
#include <fcntl.h>
#include <filesystem>
#include <linux/input.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include <vector>

namespace rfe {
namespace {

inline bool testBit(const uint8_t* bits, size_t bit) {
    return (bits[bit / 8] & (1u << (bit % 8))) != 0;
}

} // namespace

Gamepad::~Gamepad() {
    shutdown();
}

void Gamepad::applyRadialDeadzone(float rawX, float rawY, float deadzone, float& outX, float& outY) {
    float dz = std::clamp(deadzone, 0.0f, 0.6f);
    float mag = std::sqrt(rawX * rawX + rawY * rawY);
    if (mag <= dz || mag < 1e-6f) {
        outX = 0.0f;
        outY = 0.0f;
        return;
    }
    float scaled = std::clamp((mag - dz) / (1.0f - dz), 0.0f, 1.0f);
    float factor = scaled / mag;
    outX = std::clamp(rawX * factor, -1.0f, 1.0f);
    outY = std::clamp(rawY * factor, -1.0f, 1.0f);
}

bool Gamepad::init(float stickDeadzone) {
    shutdown();
    deadzone_ = std::clamp(stickDeadzone, 0.04f, 0.45f);
    rescanTimer_ = 0.0f;
    bool found = scanAndConnect();
    if (!found) {
        RFE_LOG("Gamepad", "Native Linux evdev initialized (no controller currently plugged in; hot-plug active)");
    }
    return true;
}

void Gamepad::shutdown() {
    disconnect();
}

void Gamepad::disconnect() {
    if (fd_ >= 0) {
        stopRumble();
        if (ffEffectId_ >= 0) {
            ioctl(fd_, EVIOCRMFF, ffEffectId_);
            ffEffectId_ = -1;
        }
        close(fd_);
        fd_ = -1;
    }
    rawLX_ = rawLY_ = rawRX_ = rawRY_ = 0.0f;
    rumbleRemaining_ = 0.0f;
    state_ = {};
}

bool Gamepad::scanAndConnect() {
    std::error_code ec;
    if (!std::filesystem::exists("/dev/input", ec)) return false;

    std::vector<std::string> candidates;
    for (const auto& entry : std::filesystem::directory_iterator("/dev/input", ec)) {
        if (ec) break;
        std::string fname = entry.path().filename().string();
        if (fname.rfind("event", 0) == 0) {
            candidates.push_back(entry.path().string());
        }
    }
    std::sort(candidates.begin(), candidates.end());

    for (const auto& path : candidates) {
        if (tryOpenDevice(path)) return true;
    }
    return false;
}

bool Gamepad::tryOpenDevice(const std::string& path) {
    bool writable = true;
    int fd = open(path.c_str(), O_RDWR | O_NONBLOCK);
    if (fd < 0) {
        writable = false;
        fd = open(path.c_str(), O_RDONLY | O_NONBLOCK);
        if (fd < 0) return false;
    }

    uint8_t evBits[(EV_MAX + 7) / 8]{};
    uint8_t keyBits[(KEY_MAX + 7) / 8]{};
    uint8_t absBits[(ABS_MAX + 7) / 8]{};
    uint8_t ffBits[(FF_MAX + 7) / 8]{};

    if (ioctl(fd, EVIOCGBIT(0, sizeof(evBits)), evBits) < 0) {
        close(fd);
        return false;
    }
    bool hasKey = testBit(evBits, EV_KEY);
    bool hasAbs = testBit(evBits, EV_ABS);
    if (!hasKey || !hasAbs) {
        close(fd);
        return false;
    }

    ioctl(fd, EVIOCGBIT(EV_KEY, sizeof(keyBits)), keyBits);
    ioctl(fd, EVIOCGBIT(EV_ABS, sizeof(absBits)), absBits);

    // Real gamepads expose BTN_GAMEPAD (BTN_SOUTH / BTN_A) or BTN_JOYSTICK + ABS_X & ABS_Y
    bool isGamepad = (testBit(keyBits, BTN_SOUTH) || testBit(keyBits, BTN_JOYSTICK))
                  && testBit(absBits, ABS_X) && testBit(absBits, ABS_Y);
    if (!isGamepad) {
        close(fd);
        return false;
    }

    char devName[128] = "Linux evdev Gamepad";
    ioctl(fd, EVIOCGNAME(sizeof(devName)), devName);
    devName[sizeof(devName) - 1] = '\0';

    auto readAbs = [&](int code, AxisCalib& outCal) {
        outCal = {};
        if (!testBit(absBits, static_cast<size_t>(code))) return;
        struct input_absinfo info{};
        if (ioctl(fd, EVIOCGABS(code), &info) == 0 && info.maximum > info.minimum) {
            outCal.valid = true;
            outCal.minVal = info.minimum;
            outCal.maxVal = info.maximum;
            outCal.flat = info.flat;
        }
    };

    readAbs(ABS_X, calLX_);
    readAbs(ABS_Y, calLY_);
    readAbs(ABS_RX, calRX_);
    readAbs(ABS_RY, calRY_);
    readAbs(ABS_Z, calLT_);
    readAbs(ABS_RZ, calRT_);

    // DualShock / generic USB pads sometimes map right stick to ABS_Z / ABS_RZ if ABS_RX / ABS_RY don't exist
    useDualShockRightStickAxes_ = (!calRX_.valid && !calRY_.valid && calLT_.valid && calRT_.valid);
    if (useDualShockRightStickAxes_) {
        calRX_ = calLT_;
        calRY_ = calRT_;
        calLT_.valid = false;
        calRT_.valid = false;
    }
    if (!calLT_.valid) readAbs(ABS_BRAKE, calLT_);
    if (!calRT_.valid) readAbs(ABS_GAS, calRT_);

    bool rumbleOk = false;
    if (writable && testBit(evBits, EV_FF)) {
        if (ioctl(fd, EVIOCGBIT(EV_FF, sizeof(ffBits)), ffBits) >= 0) {
            rumbleOk = testBit(ffBits, FF_RUMBLE);
        }
    }

    fd_ = fd;
    ffEffectId_ = -1;
    state_ = {};
    state_.connected = true;
    state_.rumbleSupported = rumbleOk;
    state_.name = devName;
    state_.devicePath = path;

    RFE_LOG("Gamepad", "Connected native Linux evdev controller: '%s' (%s | FF_RUMBLE: %s)",
            state_.name.c_str(), path.c_str(), rumbleOk ? "YES" : "NO");
    return true;
}

float Gamepad::normalizeAxisSigned(int32_t raw, const AxisCalib& cal) const {
    if (!cal.valid || cal.maxVal <= cal.minVal) return 0.0f;
    const double minD = static_cast<double>(cal.minVal);
    const double maxD = static_cast<double>(cal.maxVal);
    const double rawD = static_cast<double>(raw);
    const double mid = 0.5 * (minD + maxD);
    const double halfSpan = 0.5 * (maxD - minD);
    return static_cast<float>(std::clamp((rawD - mid) / halfSpan, -1.0, 1.0));
}

float Gamepad::normalizeAxisTrigger(int32_t raw, const AxisCalib& cal) const {
    if (!cal.valid || cal.maxVal <= cal.minVal) return 0.0f;
    const double minD = static_cast<double>(cal.minVal);
    const double maxD = static_cast<double>(cal.maxVal);
    const double rawD = static_cast<double>(raw);
    return static_cast<float>(std::clamp((rawD - minD) / (maxD - minD), 0.0, 1.0));
}

void Gamepad::poll(float dt) {
    state_.prevButtons = state_.buttons;

    if (fd_ < 0) {
        rescanTimer_ -= dt;
        if (rescanTimer_ <= 0.0f) {
            rescanTimer_ = 2.0f;
            scanAndConnect();
        }
        return;
    }

    if (rumbleRemaining_ > 0.0f) {
        rumbleRemaining_ = std::max(0.0f, rumbleRemaining_ - dt);
    }

    struct input_event ev{};
    while (true) {
        ssize_t n = read(fd_, &ev, sizeof(ev));
        if (n < 0) {
            if (errno == EINTR) continue;
            if (errno == EAGAIN || errno == EWOULDBLOCK) break;
            // Device unplugged or I/O error
            RFE_LOG("Gamepad", "Controller '%s' disconnected", state_.name.c_str());
            disconnect();
            return;
        }
        if (n == 0) {
            RFE_LOG("Gamepad", "Controller '%s' disconnected (EOF)", state_.name.c_str());
            disconnect();
            return;
        }
        if (n != static_cast<ssize_t>(sizeof(ev))) break;

        if (ev.type == EV_KEY) {
            bool pressed = (ev.value != 0);
            auto setBtn = [&](GamepadButton b) {
                state_.buttons[static_cast<size_t>(b)] = pressed;
            };
            switch (ev.code) {
                case BTN_SOUTH:  setBtn(GamepadButton::South); break;
                case BTN_EAST:   setBtn(GamepadButton::East); break;
                case BTN_WEST:   setBtn(GamepadButton::West); break;
                case BTN_NORTH:  setBtn(GamepadButton::North); break;
                case BTN_TL:     setBtn(GamepadButton::LB); break;
                case BTN_TR:     setBtn(GamepadButton::RB); break;
                case BTN_TL2:    state_.leftTrigger = pressed ? 1.0f : 0.0f; break;
                case BTN_TR2:    state_.rightTrigger = pressed ? 1.0f : 0.0f; break;
                case BTN_SELECT: setBtn(GamepadButton::Back); break;
                case BTN_START:  setBtn(GamepadButton::Start); break;
                case BTN_MODE:   setBtn(GamepadButton::Guide); break;
                case BTN_THUMBL: setBtn(GamepadButton::LStick); break;
                case BTN_THUMBR: setBtn(GamepadButton::RStick); break;
                case BTN_DPAD_UP:    setBtn(GamepadButton::DPadUp); break;
                case BTN_DPAD_DOWN:  setBtn(GamepadButton::DPadDown); break;
                case BTN_DPAD_LEFT:  setBtn(GamepadButton::DPadLeft); break;
                case BTN_DPAD_RIGHT: setBtn(GamepadButton::DPadRight); break;
                default: break;
            }
        } else if (ev.type == EV_ABS) {
            switch (ev.code) {
                case ABS_X:  rawLX_ = normalizeAxisSigned(ev.value, calLX_); break;
                case ABS_Y:  rawLY_ = -normalizeAxisSigned(ev.value, calLY_); break; // +1 = UP/Forward
                case ABS_RX: rawRX_ = normalizeAxisSigned(ev.value, calRX_); break;
                case ABS_RY: rawRY_ = normalizeAxisSigned(ev.value, calRY_); break;
                case ABS_Z:
                    if (useDualShockRightStickAxes_) rawRX_ = normalizeAxisSigned(ev.value, calRX_);
                    else state_.leftTrigger = normalizeAxisTrigger(ev.value, calLT_);
                    break;
                case ABS_RZ:
                    if (useDualShockRightStickAxes_) rawRY_ = normalizeAxisSigned(ev.value, calRY_);
                    else state_.rightTrigger = normalizeAxisTrigger(ev.value, calRT_);
                    break;
                case ABS_BRAKE: state_.leftTrigger = normalizeAxisTrigger(ev.value, calLT_); break;
                case ABS_GAS:   state_.rightTrigger = normalizeAxisTrigger(ev.value, calRT_); break;
                case ABS_HAT0X:
                    state_.dpadX = static_cast<int8_t>(std::clamp(ev.value, -1, 1));
                    state_.buttons[static_cast<size_t>(GamepadButton::DPadLeft)]  = (ev.value < 0);
                    state_.buttons[static_cast<size_t>(GamepadButton::DPadRight)] = (ev.value > 0);
                    break;
                case ABS_HAT0Y:
                    state_.dpadY = static_cast<int8_t>(std::clamp(ev.value, -1, 1));
                    state_.buttons[static_cast<size_t>(GamepadButton::DPadUp)]   = (ev.value < 0);
                    state_.buttons[static_cast<size_t>(GamepadButton::DPadDown)] = (ev.value > 0);
                    break;
                default: break;
            }
        }
    }

    applyRadialDeadzone(rawLX_, rawLY_, deadzone_, state_.leftX, state_.leftY);
    applyRadialDeadzone(rawRX_, rawRY_, deadzone_, state_.rightX, state_.rightY);
}

bool Gamepad::setRumble(float lowFreq01, float highFreq01, float durationSec) {
    if (fd_ < 0 || !state_.rumbleSupported) return false;

    uint16_t strong = static_cast<uint16_t>(std::clamp(lowFreq01, 0.0f, 1.0f) * 65535.0f);
    uint16_t weak   = static_cast<uint16_t>(std::clamp(highFreq01, 0.0f, 1.0f) * 65535.0f);
    uint16_t ms     = static_cast<uint16_t>(std::clamp(durationSec, 0.02f, 5.0f) * 1000.0f);

    struct ff_effect eff{};
    eff.type = FF_RUMBLE;
    eff.id = static_cast<int16_t>(ffEffectId_); // -1 allocates new slot; >=0 updates existing slot in-place
    eff.u.rumble.strong_magnitude = strong;
    eff.u.rumble.weak_magnitude   = weak;
    eff.replay.length = ms;
    eff.replay.delay  = 0;

    if (ioctl(fd_, EVIOCSFF, &eff) < 0) {
        return false;
    }
    ffEffectId_ = eff.id;

    struct input_event play{};
    play.type = EV_FF;
    play.code = static_cast<uint16_t>(ffEffectId_);
    play.value = 1;
    if (write(fd_, &play, sizeof(play)) < 0) {
        return false;
    }
    rumbleRemaining_ = durationSec;
    return true;
}

void Gamepad::stopRumble() {
    if (fd_ < 0 || ffEffectId_ < 0) return;
    struct input_event stop{};
    stop.type = EV_FF;
    stop.code = static_cast<uint16_t>(ffEffectId_);
    stop.value = 0;
    ssize_t ignored = write(fd_, &stop, sizeof(stop));
    (void)ignored;
    rumbleRemaining_ = 0.0f;
}

bool Gamepad::isButtonDown(GamepadButton b) const {
    const size_t idx = static_cast<size_t>(b);
    if (idx >= state_.buttons.size()) return false;
    return state_.buttons[idx];
}

bool Gamepad::wasButtonPressed(GamepadButton b) const {
    const size_t idx = static_cast<size_t>(b);
    if (idx >= state_.buttons.size()) return false;
    return state_.buttons[idx] && !state_.prevButtons[idx];
}

} // namespace rfe

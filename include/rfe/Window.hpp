#pragma once
#include <cstdint>
#include <functional>
#include <string>

// Forward-declare X11 types to keep global headers clean
struct _XDisplay;
typedef struct _XDisplay Display;
typedef unsigned long XID;
typedef XID X11Window;
typedef unsigned long Atom;
typedef XID Cursor;

namespace rfe {

enum class Key : uint16_t {
    Unknown = 0,
    W, A, S, D,
    E, Q, F, G, H, J, K, L, M, N, P, T, V, C, B, R, X, U, I,
    Space, LShift, LCtrl, Tab, Escape, Enter, Backspace, Up, Down,
    LeftBracket, RightBracket,
    F2, F3, F4, F5, F6, F7, F8, F9, F10, F11, F12,
    Num1, Num2, Num3, Num4, Num5, Num6,
    Count
};

struct WindowEvents {
    bool quit = false;
    bool resized = false;
    double mouseDX = 0.0;
    double mouseDY = 0.0;
    int wheelDelta = 0;
    bool leftClick = false;
    bool enterPressed = false;
    bool backspacePressed = false;
    std::string textInput;
};

class Window {
public:
    Window() = default;
    ~Window();

    Window(const Window&) = delete;
    Window& operator=(const Window&) = delete;

    bool init(const std::string& title, uint32_t width, uint32_t height);
    void shutdown();

    // Polls all pending X11 + XInput2 raw-motion events; invokes onKeyPress for non-repeat keydowns
    void pollEvents(WindowEvents& outEvents, const std::function<void(Key)>& onKeyPress);
    void waitEvent();

    void setMouseCaptured(bool captured);
    bool isMouseCaptured() const { return mouseCaptured_; }
    bool hasFocus() const { return hasFocus_; }
    bool shouldClose() const { return shouldClose_; }

    bool isKeyDown(Key k) const;
    bool isMouseButtonDown(int button) const; // 1 = LMB, 3 = RMB
    float mouseX() const { return mouseX_; }
    float mouseY() const { return mouseY_; }

    // RFE 0.8.6: Native X11 Borderless Fullscreen [F11], HiDPI detection & EWMH window controls
    void setFullscreen(bool fullscreen);
    void toggleFullscreen() { setFullscreen(!fullscreen_); }
    bool isFullscreen() const { return fullscreen_; }
    void setTitle(const std::string& title);

    float dpi() const { return dpi_; }
    float dpiScale() const { return dpiScale_; }
    uint32_t screenWidth() const { return screenW_; }
    uint32_t screenHeight() const { return screenH_; }
    const char* backendName() const { return "Native X11"; }

    uint32_t width() const { return width_; }
    uint32_t height() const { return height_; }

    Display* x11Display() const { return display_; }
    X11Window x11Window() const { return window_; }

private:
    Display* display_ = nullptr;
    X11Window window_ = 0;
    Atom wmDelete_ = 0;
    Atom netWmPing_ = 0;
    Atom netWmState_ = 0;
    Atom netWmStateFullscreen_ = 0;
    Atom netWmName_ = 0;
    Atom utf8String_ = 0;
    Cursor hiddenCursor_ = 0;
    int xiOpcode_ = -1;

    uint32_t width_ = 1440;
    uint32_t height_ = 900;
    uint32_t windowedW_ = 1440;
    uint32_t windowedH_ = 900;
    uint32_t screenW_ = 1920;
    uint32_t screenH_ = 1080;
    float dpi_ = 96.0f;
    float dpiScale_ = 1.0f;
    bool fullscreen_ = false;
    bool mouseCaptured_ = false;
    bool hasFocus_ = true;
    bool shouldClose_ = false;
    bool keys_[static_cast<size_t>(Key::Count)]{};
    bool mouseButtons_[8]{};
    float mouseX_ = 0.0f;
    float mouseY_ = 0.0f;
};

} // namespace rfe

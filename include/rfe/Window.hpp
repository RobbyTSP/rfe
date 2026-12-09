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
    Space, LShift, LCtrl, Tab, Escape,
    LeftBracket, RightBracket,
    F3, F4, F5, F6, F7, F8,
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

    bool isKeyDown(Key k) const;
    bool isMouseButtonDown(int button) const; // 1 = LMB, 3 = RMB
    float mouseX() const { return mouseX_; }
    float mouseY() const { return mouseY_; }

    uint32_t width() const { return width_; }
    uint32_t height() const { return height_; }

    Display* x11Display() const { return display_; }
    X11Window x11Window() const { return window_; }

private:
    Display* display_ = nullptr;
    X11Window window_ = 0;
    Atom wmDelete_ = 0;
    Cursor hiddenCursor_ = 0;
    int xiOpcode_ = -1;

    uint32_t width_ = 1440;
    uint32_t height_ = 900;
    bool mouseCaptured_ = false;
    bool hasFocus_ = true;
    bool keys_[static_cast<size_t>(Key::Count)]{};
    bool mouseButtons_[8]{};
    float mouseX_ = 0.0f;
    float mouseY_ = 0.0f;
};

} // namespace rfe

#include "rfe/Window.hpp"
#include "rfe/Logger.hpp"

#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>
#include <X11/extensions/XInput2.h>
#include <cstring>
#include <iostream>

namespace rfe {

namespace {

Key keysymToRfeKey(KeySym ks) {
    switch (ks) {
        case XK_w: case XK_W: return Key::W;
        case XK_a: case XK_A: return Key::A;
        case XK_s: case XK_S: return Key::S;
        case XK_d: case XK_D: return Key::D;
        case XK_e: case XK_E: return Key::E;
        case XK_q: case XK_Q: return Key::Q;
        case XK_f: case XK_F: return Key::F;
        case XK_g: case XK_G: return Key::G;
        case XK_h: case XK_H: return Key::H;
        case XK_j: case XK_J: return Key::J;
        case XK_k: case XK_K: return Key::K;
        case XK_l: case XK_L: return Key::L;
        case XK_m: case XK_M: return Key::M;
        case XK_n: case XK_N: return Key::N;
        case XK_p: case XK_P: return Key::P;
        case XK_t: case XK_T: return Key::T;
        case XK_v: case XK_V: return Key::V;
        case XK_c: case XK_C: return Key::C;
        case XK_b: case XK_B: return Key::B;
        case XK_r: case XK_R: return Key::R;
        case XK_x: case XK_X: return Key::X;
        case XK_u: case XK_U: return Key::U;
        case XK_i: case XK_I: return Key::I;
        case XK_space:        return Key::Space;
        case XK_Shift_L:      return Key::LShift;
        case XK_Control_L:
        case XK_Control_R:    return Key::LCtrl;
        case XK_Tab:          return Key::Tab;
        case XK_Escape:       return Key::Escape;
        case XK_bracketleft:  return Key::LeftBracket;
        case XK_bracketright: return Key::RightBracket;
        case XK_F3:           return Key::F3;
        case XK_F4:           return Key::F4;
        case XK_F5:           return Key::F5;
        case XK_F6:           return Key::F6;
        case XK_F7:           return Key::F7;
        case XK_F8:           return Key::F8;
        case XK_1:            return Key::Num1;
        case XK_2:            return Key::Num2;
        case XK_3:            return Key::Num3;
        case XK_4:            return Key::Num4;
        case XK_5:            return Key::Num5;
        case XK_6:            return Key::Num6;
        default:              return Key::Unknown;
    }
}

} // namespace

Window::~Window() {
    shutdown();
}

bool Window::init(const std::string& title, uint32_t width, uint32_t height) {
    width_ = width;
    height_ = height;

    display_ = XOpenDisplay(nullptr);
    if (!display_) {
        std::cerr << "[RFE] XOpenDisplay failed (is DISPLAY set?)\n";
        return false;
    }

    int screen = DefaultScreen(display_);
    ::Window root = RootWindow(display_, screen);

    XSetWindowAttributes swa{};
    swa.background_pixel = BlackPixel(display_, screen);
    swa.event_mask = ExposureMask | StructureNotifyMask | FocusChangeMask
                   | KeyPressMask | KeyReleaseMask
                   | ButtonPressMask | ButtonReleaseMask | PointerMotionMask;

    window_ = XCreateWindow(
        display_, root,
        0, 0, width_, height_, 0,
        CopyFromParent, InputOutput, CopyFromParent,
        CWBackPixel | CWEventMask, &swa
    );
    if (!window_) {
        std::cerr << "[RFE] XCreateWindow failed\n";
        XCloseDisplay(display_);
        display_ = nullptr;
        return false;
    }

    XStoreName(display_, window_, title.c_str());

    wmDelete_ = XInternAtom(display_, "WM_DELETE_WINDOW", False);
    XSetWMProtocols(display_, window_, &wmDelete_, 1);

    // Create 1x1 invisible cursor for captured FPS mouse mode
    char zero = 0;
    Pixmap blank = XCreateBitmapFromData(display_, window_, &zero, 1, 1);
    if (blank != None) {
        XColor dummy{};
        hiddenCursor_ = XCreatePixmapCursor(display_, blank, blank, &dummy, &dummy, 0, 0);
        XFreePixmap(display_, blank);
    }

    // Query XInput2 for zero-latency raw hardware mouse deltas (XI_RawMotion)
    int evBase = 0, errBase = 0;
    if (XQueryExtension(display_, "XInputExtension", &xiOpcode_, &evBase, &errBase)) {
        int major = 2, minor = 0;
        if (XIQueryVersion(display_, &major, &minor) == Success) {
            XIEventMask mask{};
            unsigned char maskBytes[XIMaskLen(XI_LASTEVENT)]{};
            mask.deviceid = XIAllMasterDevices;
            mask.mask_len = sizeof(maskBytes);
            mask.mask = maskBytes;
            XISetMask(maskBytes, XI_RawMotion);
            XISelectEvents(display_, root, &mask, 1);
            RFE_LOG("Window", "Native X11 + XInput2 (%d.%d) raw mouse initialized (%ux%u)", major, minor, width_, height_);
        } else {
            xiOpcode_ = -1;
        }
    } else {
        xiOpcode_ = -1;
    }

    XMapWindow(display_, window_);
    XFlush(display_);
    return true;
}

void Window::shutdown() {
    if (display_) {
        setMouseCaptured(false);
        if (hiddenCursor_) {
            XFreeCursor(display_, hiddenCursor_);
            hiddenCursor_ = 0;
        }
        if (window_) {
            XDestroyWindow(display_, window_);
            window_ = 0;
        }
        XCloseDisplay(display_);
        display_ = nullptr;
    }
}

void Window::setMouseCaptured(bool captured) {
    if (!display_ || !window_) return;
    if (mouseCaptured_ == captured) return;
    if (captured) {
        XDefineCursor(display_, window_, hiddenCursor_);
        int res = XGrabPointer(display_, window_, True,
                               ButtonPressMask | ButtonReleaseMask | PointerMotionMask,
                               GrabModeAsync, GrabModeAsync, window_, hiddenCursor_, CurrentTime);
        if (res != GrabSuccess && res != GrabNotViewable) {
            XUndefineCursor(display_, window_);
            mouseCaptured_ = false;
            XFlush(display_);
            return;
        }
        mouseCaptured_ = true;
    } else {
        mouseCaptured_ = false;
        XUngrabPointer(display_, CurrentTime);
        XUndefineCursor(display_, window_);
    }
    XFlush(display_);
}

void Window::pollEvents(WindowEvents& outEvents, const std::function<void(Key)>& onKeyPress) {
    outEvents = WindowEvents{};
    if (!display_) return;

    while (XPending(display_) > 0) {
        XEvent ev;
        XNextEvent(display_, &ev);

        if (ev.type == GenericEvent && xiOpcode_ >= 0 && ev.xcookie.extension == xiOpcode_) {
            if (XGetEventData(display_, &ev.xcookie)) {
                if (ev.xcookie.evtype == XI_RawMotion && mouseCaptured_) {
                    auto* raw = static_cast<XIRawEvent*>(ev.xcookie.data);
                    double* vals = raw->raw_values;
                    int valIdx = 0;
                    for (int i = 0; i < raw->valuators.mask_len * 8; ++i) {
                        if (XIMaskIsSet(raw->valuators.mask, i)) {
                            if (i == 0) outEvents.mouseDX += vals[valIdx];
                            else if (i == 1) outEvents.mouseDY += vals[valIdx];
                            ++valIdx;
                        }
                    }
                }
                XFreeEventData(display_, &ev.xcookie);
            }
            continue;
        }

        switch (ev.type) {
            case ClientMessage:
                if (static_cast<Atom>(ev.xclient.data.l[0]) == wmDelete_) {
                    outEvents.quit = true;
                }
                break;

            case MapNotify:
                if (mouseCaptured_) {
                    XDefineCursor(display_, window_, hiddenCursor_);
                    XGrabPointer(display_, window_, True,
                                 ButtonPressMask | ButtonReleaseMask | PointerMotionMask,
                                 GrabModeAsync, GrabModeAsync, window_, hiddenCursor_, CurrentTime);
                }
                break;

            case ConfigureNotify:
                if (static_cast<uint32_t>(ev.xconfigure.width) != width_ ||
                    static_cast<uint32_t>(ev.xconfigure.height) != height_) {
                    width_ = static_cast<uint32_t>(ev.xconfigure.width);
                    height_ = static_cast<uint32_t>(ev.xconfigure.height);
                    outEvents.resized = true;
                }
                break;

            case FocusIn:
                hasFocus_ = true;
                break;

            case FocusOut:
                hasFocus_ = false;
                setMouseCaptured(false);
                std::memset(keys_, 0, sizeof(keys_));
                std::memset(mouseButtons_, 0, sizeof(mouseButtons_));
                break;

            case KeyPress: {
                KeySym ks = XLookupKeysym(&ev.xkey, 0);
                Key k = keysymToRfeKey(ks);
                if (k != Key::Unknown) {
                    bool wasDown = keys_[static_cast<size_t>(k)];
                    keys_[static_cast<size_t>(k)] = true;
                    if (!wasDown && onKeyPress) onKeyPress(k);
                }
                break;
            }

            case KeyRelease: {
                // Ignore X11 synthetic auto-repeat KeyRelease immediately followed by matching KeyPress
                if (XEventsQueued(display_, QueuedAfterReading) > 0) {
                    XEvent nextEv;
                    XPeekEvent(display_, &nextEv);
                    if (nextEv.type == KeyPress &&
                        nextEv.xkey.time == ev.xkey.time &&
                        nextEv.xkey.keycode == ev.xkey.keycode) {
                        XNextEvent(display_, &nextEv); // Consume repeated KeyPress
                        break;
                    }
                }
                KeySym ks = XLookupKeysym(&ev.xkey, 0);
                Key k = keysymToRfeKey(ks);
                if (k != Key::Unknown) {
                    keys_[static_cast<size_t>(k)] = false;
                }
                break;
            }

            case ButtonPress:
                mouseX_ = static_cast<float>(ev.xbutton.x);
                mouseY_ = static_cast<float>(ev.xbutton.y);
                if (ev.xbutton.button == Button4) {
                    outEvents.wheelDelta += 1;
                } else if (ev.xbutton.button == Button5) {
                    outEvents.wheelDelta -= 1;
                } else if (ev.xbutton.button < 8) {
                    mouseButtons_[ev.xbutton.button] = true;
                    if (ev.xbutton.button == Button1) outEvents.leftClick = true;
                }
                break;

            case ButtonRelease:
                mouseX_ = static_cast<float>(ev.xbutton.x);
                mouseY_ = static_cast<float>(ev.xbutton.y);
                if (ev.xbutton.button < 8) {
                    mouseButtons_[ev.xbutton.button] = false;
                }
                break;

            case MotionNotify:
                mouseX_ = static_cast<float>(ev.xmotion.x);
                mouseY_ = static_cast<float>(ev.xmotion.y);
                // Fallback mouse-look if XInput2 is unavailable on this X11 server
                if (xiOpcode_ < 0 && mouseCaptured_) {
                    int cx = static_cast<int>(width_ / 2);
                    int cy = static_cast<int>(height_ / 2);
                    int dx = ev.xmotion.x - cx;
                    int dy = ev.xmotion.y - cy;
                    if (dx != 0 || dy != 0) {
                        outEvents.mouseDX += static_cast<double>(dx);
                        outEvents.mouseDY += static_cast<double>(dy);
                        XWarpPointer(display_, None, window_, 0, 0, 0, 0, cx, cy);
                    }
                }
                break;

            default:
                break;
        }
    }
}

void Window::waitEvent() {
    if (!display_) return;
    XEvent ev;
    // Peek without dropping ClientMessage/KeyRelease/FocusOut events; consume only ConfigureNotify
    XPeekEvent(display_, &ev);
    if (ev.type == ConfigureNotify) {
        XNextEvent(display_, &ev);
        width_ = static_cast<uint32_t>(ev.xconfigure.width);
        height_ = static_cast<uint32_t>(ev.xconfigure.height);
    }
}

bool Window::isKeyDown(Key k) const {
    size_t idx = static_cast<size_t>(k);
    if (idx >= static_cast<size_t>(Key::Count)) return false;
    return keys_[idx];
}

bool Window::isMouseButtonDown(int button) const {
    if (button < 0 || button >= 8) return false;
    return mouseButtons_[button];
}

} // namespace rfe

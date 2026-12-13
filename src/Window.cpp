#include "rfe/Window.hpp"
#include "rfe/Logger.hpp"

#include <X11/Xlib.h>
#include <X11/Xatom.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>
#include <X11/extensions/XInput2.h>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <unistd.h>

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
        case XK_Return:
        case XK_KP_Enter:     return Key::Enter;
        case XK_BackSpace:    return Key::Backspace;
        case XK_Up:           return Key::Up;
        case XK_Down:         return Key::Down;
        case XK_bracketleft:  return Key::LeftBracket;
        case XK_bracketright: return Key::RightBracket;
        case XK_F2:           return Key::F2;
        case XK_F3:           return Key::F3;
        case XK_F4:           return Key::F4;
        case XK_F5:           return Key::F5;
        case XK_F6:           return Key::F6;
        case XK_F7:           return Key::F7;
        case XK_F8:           return Key::F8;
        case XK_F9:           return Key::F9;
        case XK_F10:          return Key::F10;
        case XK_F11:          return Key::F11;
        case XK_F12:          return Key::F12;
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
    windowedW_ = width;
    windowedH_ = height;
    fullscreen_ = false;
    shouldClose_ = false;

    display_ = XOpenDisplay(nullptr);
    if (!display_) {
        std::cerr << "[RFE] XOpenDisplay failed (is DISPLAY set?)\n";
        return false;
    }

    int screen = DefaultScreen(display_);
    ::Window root = RootWindow(display_, screen);
    screenW_ = static_cast<uint32_t>(std::max(1, DisplayWidth(display_, screen)));
    screenH_ = static_cast<uint32_t>(std::max(1, DisplayHeight(display_, screen)));

    // RFE 0.8.6: Detect native X11 HiDPI scale via Xft.dpi (RESOURCE_MANAGER), GDK/QT hints, or physical monitor DPI
    dpi_ = 96.0f;
    bool foundDpi = false;
    if (const char* rms = XResourceManagerString(display_)) {
        const char* p = std::strstr(rms, "Xft.dpi:");
        if (p) {
            float parsed = std::strtof(p + 8, nullptr);
            if (parsed >= 72.0f && parsed <= 384.0f) {
                dpi_ = parsed;
                foundDpi = true;
            }
        }
    }
    if (!foundDpi) {
        const char* envScale = std::getenv("GDK_SCALE");
        if (!envScale) envScale = std::getenv("QT_SCALE_FACTOR");
        if (envScale) {
            float sc = std::strtof(envScale, nullptr);
            if (sc >= 1.0f && sc <= 3.0f) {
                dpi_ = sc * 96.0f;
                foundDpi = true;
            }
        }
    }
    if (!foundDpi) {
        int mmW = DisplayWidthMM(display_, screen);
        if (mmW > 40) {
            float physDpi = static_cast<float>(screenW_) * 25.4f / static_cast<float>(mmW);
            if (physDpi >= 130.0f && physDpi <= 320.0f) {
                dpi_ = physDpi;
            }
        }
    }
    dpiScale_ = std::clamp(std::round((dpi_ / 96.0f) * 4.0f) * 0.25f, 1.0f, 2.5f);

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

    // EWMH atoms for Borderless Fullscreen [F11], UTF-8 title, WM_CLASS & _NET_WM_PING responsiveness
    wmDelete_ = XInternAtom(display_, "WM_DELETE_WINDOW", False);
    netWmPing_ = XInternAtom(display_, "_NET_WM_PING", False);
    netWmState_ = XInternAtom(display_, "_NET_WM_STATE", False);
    netWmStateFullscreen_ = XInternAtom(display_, "_NET_WM_STATE_FULLSCREEN", False);
    netWmName_ = XInternAtom(display_, "_NET_WM_NAME", False);
    utf8String_ = XInternAtom(display_, "UTF8_STRING", False);

    Atom protocols[2] = {wmDelete_, netWmPing_};
    XSetWMProtocols(display_, window_, protocols, 2);

    XClassHint classHint{};
    char resName[] = "rfe_app";
    char resClass[] = "RocollyFoxyEngine";
    classHint.res_name = resName;
    classHint.res_class = resClass;
    XSetClassHint(display_, window_, &classHint);

    Atom netWmPid = XInternAtom(display_, "_NET_WM_PID", False);
    unsigned long pidVal = static_cast<unsigned long>(getpid());
    XChangeProperty(display_, window_, netWmPid, XA_CARDINAL, 32, PropModeReplace,
                    reinterpret_cast<const unsigned char*>(&pidVal), 1);

    setTitle(title);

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
            RFE_LOG("Window", "Native X11 + XInput2 (%d.%d) raw mouse initialized (%ux%u | screen %ux%u | DPI %.0f %.2fx)",
                    major, minor, width_, height_, screenW_, screenH_, dpi_, dpiScale_);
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

void Window::setTitle(const std::string& title) {
    if (!display_ || !window_) return;
    XStoreName(display_, window_, title.c_str());
    if (netWmName_ && utf8String_) {
        XChangeProperty(display_, window_, netWmName_, utf8String_, 8, PropModeReplace,
                        reinterpret_cast<const unsigned char*>(title.c_str()),
                        static_cast<int>(title.size()));
    }
    XFlush(display_);
}

void Window::setFullscreen(bool fullscreen) {
    if (!display_ || !window_) return;
    if (fullscreen_ == fullscreen) return;

    if (fullscreen) {
        windowedW_ = width_;
        windowedH_ = height_;
    }
    fullscreen_ = fullscreen;

    int screen = DefaultScreen(display_);
    ::Window root = RootWindow(display_, screen);
    if (netWmState_ && netWmStateFullscreen_) {
        XEvent xev{};
        xev.xclient.type = ClientMessage;
        xev.xclient.window = window_;
        xev.xclient.message_type = netWmState_;
        xev.xclient.format = 32;
        xev.xclient.data.l[0] = fullscreen ? 1L : 0L; // _NET_WM_STATE_ADD : _NET_WM_STATE_REMOVE
        xev.xclient.data.l[1] = static_cast<long>(netWmStateFullscreen_);
        xev.xclient.data.l[2] = 0L;
        xev.xclient.data.l[3] = 1L; // normal application source
        xev.xclient.data.l[4] = 0L;
        XSendEvent(display_, root, False, SubstructureRedirectMask | SubstructureNotifyMask, &xev);
    } else {
        // Minimal WM fallback without EWMH support
        XResizeWindow(display_, window_, fullscreen ? screenW_ : windowedW_, fullscreen ? screenH_ : windowedH_);
    }
    XFlush(display_);
    RFE_LOG("Window", "Borderless Fullscreen %s (native X11 EWMH)", fullscreen ? "ENABLED" : "DISABLED");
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
    if (shouldClose_) outEvents.quit = true;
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
                    shouldClose_ = true;
                    outEvents.quit = true;
                } else if (netWmPing_ && static_cast<Atom>(ev.xclient.data.l[0]) == netWmPing_) {
                    // Respond to EWMH _NET_WM_PING so Linux compositors always know RFE is responsive
                    XEvent reply = ev;
                    reply.xclient.window = RootWindow(display_, DefaultScreen(display_));
                    XSendEvent(display_, reply.xclient.window, False,
                               SubstructureNotifyMask | SubstructureRedirectMask, &reply);
                    XFlush(display_);
                }
                break;

            case DestroyNotify:
                shouldClose_ = true;
                outEvents.quit = true;
                break;

            case MapNotify:
                if (mouseCaptured_) {
                    XDefineCursor(display_, window_, hiddenCursor_);
                    int res = XGrabPointer(display_, window_, True,
                                           ButtonPressMask | ButtonReleaseMask | PointerMotionMask,
                                           GrabModeAsync, GrabModeAsync, window_, hiddenCursor_, CurrentTime);
                    if (res != GrabSuccess) {
                        XUndefineCursor(display_, window_);
                        mouseCaptured_ = false;
                    }
                    XFlush(display_);
                }
                break;

            case ConfigureNotify: {
                uint32_t newW = static_cast<uint32_t>(std::max(0, ev.xconfigure.width));
                uint32_t newH = static_cast<uint32_t>(std::max(0, ev.xconfigure.height));
                if (newW != width_ || newH != height_) {
                    width_ = newW;
                    height_ = newH;
                    outEvents.resized = true;
                }
                break;
            }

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
                char txtBuf[16]{};
                KeySym txtKs = NoSymbol;
                int txtLen = XLookupString(&ev.xkey, txtBuf, sizeof(txtBuf) - 1, &txtKs, nullptr);
                if (txtKs == XK_BackSpace) {
                    outEvents.backspacePressed = true;
                } else if (txtKs == XK_Return || txtKs == XK_KP_Enter) {
                    outEvents.enterPressed = true;
                } else if (txtLen > 0) {
                    for (int ci = 0; ci < txtLen; ++ci) {
                        unsigned char ch = static_cast<unsigned char>(txtBuf[ci]);
                        if (ch >= 0x20 && ch < 0x7F) {
                            outEvents.textInput.push_back(static_cast<char>(ch));
                        }
                    }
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
    XEvent ev{};
    XNextEvent(display_, &ev);
    switch (ev.type) {
        case ConfigureNotify:
            width_ = static_cast<uint32_t>(std::max(0, ev.xconfigure.width));
            height_ = static_cast<uint32_t>(std::max(0, ev.xconfigure.height));
            break;

        case ClientMessage:
            if (static_cast<Atom>(ev.xclient.data.l[0]) == wmDelete_) {
                shouldClose_ = true;
            } else if (netWmPing_ && static_cast<Atom>(ev.xclient.data.l[0]) == netWmPing_) {
                XEvent reply = ev;
                reply.xclient.window = RootWindow(display_, DefaultScreen(display_));
                XSendEvent(display_, reply.xclient.window, False,
                           SubstructureNotifyMask | SubstructureRedirectMask, &reply);
                XFlush(display_);
            }
            break;

        case DestroyNotify:
            shouldClose_ = true;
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

        default:
            break;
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

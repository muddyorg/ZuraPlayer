// X11 XDND drag source. Opens its own Xlib connection and uses a private
// unmapped source window so SDL's X11 event queue is never disturbed. Blocks
// until the drop is finished/cancelled, mirroring the Windows OLE source.

#include "platform/DragSourceX11.h"

#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/cursorfont.h>
#include <X11/keysym.h>
#include <poll.h>

#include <chrono>
#include <cstdint>
#include <string>
#include <vector>

#include "platform/Pal.h"

namespace platform {
namespace {

using Clock = std::chrono::steady_clock;

double secondsSince(Clock::time_point start) {
    return std::chrono::duration<double>(Clock::now() - start).count();
}

struct Atoms {
    Atom aware = 0;
    Atom enter = 0;
    Atom position = 0;
    Atom status = 0;
    Atom leave = 0;
    Atom drop = 0;
    Atom finished = 0;
    Atom selection = 0;
    Atom actionCopy = 0;
    Atom uriList = 0;
    Atom utf8String = 0;
    Atom textPlain = 0;
    Atom textPlainUtf8 = 0;
    Atom targets = 0;
};

int ignoreXError(Display*, XErrorEvent*) { return 0; }

std::string encodeUriPath(const std::string& utf8) {
    static const char* kHex = "0123456789ABCDEF";
    std::string out = "file://";
    for (unsigned char c : utf8) {
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
            c == '/' || c == '-' || c == '_' || c == '.' || c == '~') {
            out.push_back(char(c));
        } else {
            out.push_back('%');
            out.push_back(kHex[c >> 4]);
            out.push_back(kHex[c & 0x0F]);
        }
    }
    return out;
}

void sendClientMessage(Display* dpy, Window target, Atom type, long d0, long d1, long d2,
                       long d3, long d4) {
    if (!target) return;
    XEvent ev{};
    ev.xclient.type = ClientMessage;
    ev.xclient.display = dpy;
    ev.xclient.window = target;
    ev.xclient.message_type = type;
    ev.xclient.format = 32;
    ev.xclient.data.l[0] = d0;
    ev.xclient.data.l[1] = d1;
    ev.xclient.data.l[2] = d2;
    ev.xclient.data.l[3] = d3;
    ev.xclient.data.l[4] = d4;
    XSendEvent(dpy, target, False, NoEventMask, &ev);
    XFlush(dpy);
}

// Returns the advertised XDND version, or 0 when the window is not aware.
int xdndAwareVersion(Display* dpy, Window window, Atom awareAtom) {
    Atom actualType = 0;
    int actualFormat = 0;
    unsigned long count = 0;
    unsigned long remaining = 0;
    unsigned char* data = nullptr;
    if (XGetWindowProperty(dpy, window, awareAtom, 0, 1, False, AnyPropertyType, &actualType,
                           &actualFormat, &count, &remaining, &data) != Success ||
        !data) {
        return 0;
    }
    int version = 0;
    if (count >= 1 && actualFormat == 32) version = int(*reinterpret_cast<long*>(data));
    XFree(data);
    return version;
}

struct Target {
    Window window = 0;
    int version = 0;
};

// Finds the deepest window under the pointer, then walks up to the nearest
// XdndAware ancestor (WM frames are not aware, the client window is).
Target findTarget(Display* dpy, Window root, const Atoms& atoms, unsigned long excludeWindow) {
    Target result;
    Window rootReturn = 0;
    Window child = 0;
    int rootX = 0;
    int rootY = 0;
    int winX = 0;
    int winY = 0;
    unsigned int mask = 0;
    if (!XQueryPointer(dpy, root, &rootReturn, &child, &rootX, &rootY, &winX, &winY, &mask)) {
        return result;
    }
    Window window = root;
    while (true) {
        Window rr = 0;
        Window next = 0;
        int rx = 0, ry = 0, wx = 0, wy = 0;
        unsigned int m = 0;
        if (!XQueryPointer(dpy, window, &rr, &next, &rx, &ry, &wx, &wy, &m) || !next) break;
        window = next;
    }
    while (window && window != root) {
        const int version = window == excludeWindow ? 0 : xdndAwareVersion(dpy, window, atoms.aware);
        if (version > 0) {
            result.window = window;
            result.version = version;
            return result;
        }
        Window rootReturn2 = 0;
        Window parent = 0;
        Window* children = nullptr;
        unsigned int count = 0;
        if (!XQueryTree(dpy, window, &rootReturn2, &parent, &children, &count)) break;
        if (children) XFree(children);
        window = parent;
    }
    return result;
}

void sendSelectionNotify(Display* dpy, const XSelectionRequestEvent& request, Atom property) {
    XEvent ev{};
    ev.xselection.type = SelectionNotify;
    ev.xselection.display = request.display;
    ev.xselection.requestor = request.requestor;
    ev.xselection.selection = request.selection;
    ev.xselection.target = request.target;
    ev.xselection.property = property;
    ev.xselection.time = request.time;
    XSendEvent(dpy, request.requestor, False, NoEventMask, &ev);
    XFlush(dpy);
}

// Reads a real server timestamp by generating a PropertyNotify on our private
// window. Used when no pointer event time is available (a valid timestamp is
// expected by focus-stealing prevention in some drop targets).
Time currentServerTime(Display* dpy, Window window, Atom scratch) {
    XSelectInput(dpy, window, PropertyChangeMask);
    long value = 1;
    XChangeProperty(dpy, window, scratch, XA_CARDINAL, 32, PropModeReplace,
                    reinterpret_cast<unsigned char*>(&value), 1);
    XSync(dpy, False);
    for (int i = 0; i < 32; ++i) {
        if (XPending(dpy) <= 0) {
            XSync(dpy, False);
            if (XPending(dpy) <= 0) break;
        }
        XEvent ev{};
        XNextEvent(dpy, &ev);
        if (ev.type == PropertyNotify && ev.xproperty.window == window &&
            ev.xproperty.atom == scratch) {
            return ev.xproperty.time;
        }
    }
    return CurrentTime;
}

}  // namespace

bool startFileDragX11(const std::vector<std::wstring>& paths, unsigned long excludeWindow) {
    if (paths.empty()) return false;

    std::string uriList;
    std::string plainText;
    for (const std::wstring& path : paths) {
        const std::string utf8 = pal::toUtf8(path);
        if (utf8.empty()) continue;
        uriList += encodeUriPath(utf8);
        uriList += "\r\n";
        if (!plainText.empty()) plainText += '\n';
        plainText += utf8;
    }
    if (uriList.empty()) return false;

    Display* dpy = XOpenDisplay(nullptr);
    if (!dpy) return false;

    int (*previousHandler)(Display*, XErrorEvent*) = XSetErrorHandler(ignoreXError);

    const int screen = DefaultScreen(dpy);
    const Window root = RootWindow(dpy, screen);
    const Window source = XCreateSimpleWindow(dpy, root, 0, 0, 1, 1, 0, 0, 0);

    Atoms a;
    a.aware = XInternAtom(dpy, "XdndAware", False);
    a.enter = XInternAtom(dpy, "XdndEnter", False);
    a.position = XInternAtom(dpy, "XdndPosition", False);
    a.status = XInternAtom(dpy, "XdndStatus", False);
    a.leave = XInternAtom(dpy, "XdndLeave", False);
    a.drop = XInternAtom(dpy, "XdndDrop", False);
    a.finished = XInternAtom(dpy, "XdndFinished", False);
    a.selection = XInternAtom(dpy, "XdndSelection", False);
    a.actionCopy = XInternAtom(dpy, "XdndActionCopy", False);
    a.uriList = XInternAtom(dpy, "text/uri-list", False);
    a.utf8String = XInternAtom(dpy, "UTF8_STRING", False);
    a.textPlain = XInternAtom(dpy, "text/plain", False);
    a.textPlainUtf8 = XInternAtom(dpy, "text/plain;charset=utf-8", False);
    a.targets = XInternAtom(dpy, "TARGETS", False);

    // Advertise our protocol version on the source window.
    long sourceVersion = 5;
    XChangeProperty(dpy, source, a.aware, XA_ATOM, 32, PropModeReplace,
                    reinterpret_cast<unsigned char*>(&sourceVersion), 1);

    XSetSelectionOwner(dpy, a.selection, source, CurrentTime);
    if (XGetSelectionOwner(dpy, a.selection) != source) {
        XDestroyWindow(dpy, source);
        XCloseDisplay(dpy);
        XSetErrorHandler(previousHandler);
        return false;
    }

    Cursor cursor = XCreateFontCursor(dpy, XC_fleur);
    const bool grabbed =
        XGrabPointer(dpy, root, False,
                     PointerMotionMask | ButtonReleaseMask | ButtonPressMask, GrabModeAsync,
                     GrabModeAsync, None, cursor, CurrentTime) == GrabSuccess;

    bool currentAccepted = false;
    bool finished = false;

    auto handleEvent = [&](XEvent& ev) {
        if (ev.type == ClientMessage) {
            if (ev.xclient.message_type == a.status &&
                Window(ev.xclient.data.l[0]) == source) {
                currentAccepted = (ev.xclient.data.l[1] & 1) != 0;
            } else if (ev.xclient.message_type == a.finished &&
                       Window(ev.xclient.data.l[0]) == source) {
                finished = true;
            }
            return;
        }
        if (ev.type != SelectionRequest) return;
        XSelectionRequestEvent& req = ev.xselectionrequest;
        if (req.selection != a.selection) {
            sendSelectionNotify(dpy, req, None);
            return;
        }
        Atom property = req.property != None ? req.property : req.target;
        if (req.target == a.targets) {
            Atom supported[] = {a.uriList, a.utf8String, a.textPlain, a.textPlainUtf8};
            XChangeProperty(dpy, req.requestor, property, XA_ATOM, 32, PropModeReplace,
                            reinterpret_cast<unsigned char*>(supported),
                            int(sizeof(supported) / sizeof(supported[0])));
        } else if (req.target == a.uriList) {
            XChangeProperty(dpy, req.requestor, property, req.target, 8, PropModeReplace,
                            reinterpret_cast<const unsigned char*>(uriList.data()),
                            int(uriList.size()));
        } else if (req.target == a.utf8String || req.target == a.textPlain ||
                   req.target == a.textPlainUtf8) {
            XChangeProperty(dpy, req.requestor, property, req.target, 8, PropModeReplace,
                            reinterpret_cast<const unsigned char*>(plainText.data()),
                            int(plainText.size()));
        } else {
            sendSelectionNotify(dpy, req, None);
            return;
        }
        sendSelectionNotify(dpy, req, property);
    };

    auto sendEnter = [&](Window target) {
        // One type (text/uri-list) fits in the inline type list of XdndEnter.
        sendClientMessage(dpy, target, a.enter, long(source), (5L << 24), long(a.uriList), 0, 0);
    };
    auto sendPosition = [&](Window target, int x, int y, Time time) {
        const long packed = ((long(x) & 0xFFFF) << 16) | (long(y) & 0xFFFF);
        sendClientMessage(dpy, target, a.position, long(source), 0, packed, long(time),
                          long(a.actionCopy));
    };
    auto sendLeave = [&](Window target) {
        sendClientMessage(dpy, target, a.leave, long(source), 0, 0, 0, 0);
    };

    int pointerX = 0;
    int pointerY = 0;
    bool buttonDown = true;
    {
        Window rr = 0, child = 0;
        int rx = 0, ry = 0, wx = 0, wy = 0;
        unsigned int mask = 0;
        if (XQueryPointer(dpy, root, &rr, &child, &rx, &ry, &wx, &wy, &mask)) {
            pointerX = rx;
            pointerY = ry;
            buttonDown = (mask & Button1Mask) != 0;
        }
    }
    Time lastTime = currentServerTime(dpy, source, XInternAtom(dpy, "ZURA_DRAG_TIME", False));
    int lastSentX = pointerX;
    int lastSentY = pointerY;

    Window currentTarget = 0;
    int currentVersion = 0;
    Target target = findTarget(dpy, root, a, excludeWindow);
    currentTarget = target.window;
    currentVersion = target.version;
    currentAccepted = false;
    if (currentTarget) {
        sendEnter(currentTarget);
        sendPosition(currentTarget, pointerX, pointerY, lastTime);
    }

    bool cancelled = false;
    Clock::time_point lastTargetProbe = Clock::now();
    Clock::time_point lastPositionSend = lastTargetProbe;
    Clock::time_point lastEscapeCheck = lastTargetProbe;
    bool escapeDown = false;

    while (true) {
        while (XPending(dpy) > 0) {
            XEvent ev{};
            XNextEvent(dpy, &ev);
            if (ev.type == MotionNotify) {
                pointerX = ev.xmotion.x_root;
                pointerY = ev.xmotion.y_root;
                lastTime = ev.xmotion.time;
            } else if (ev.type == ButtonRelease && ev.xbutton.button == Button1) {
                pointerX = ev.xbutton.x_root;
                pointerY = ev.xbutton.y_root;
                lastTime = ev.xbutton.time;
                buttonDown = false;
            } else {
                handleEvent(ev);
            }
        }

        if (!grabbed) {
            Window rr = 0, child = 0;
            int rx = 0, ry = 0, wx = 0, wy = 0;
            unsigned int mask = 0;
            if (XQueryPointer(dpy, root, &rr, &child, &rx, &ry, &wx, &wy, &mask)) {
                if (rx != pointerX || ry != pointerY) {
                    pointerX = rx;
                    pointerY = ry;
                }
                buttonDown = (mask & Button1Mask) != 0;
            } else {
                buttonDown = false;
            }
        }

        // Escape cancels the drag; polling keymap avoids a keyboard grab.
        if (secondsSince(lastEscapeCheck) >= 0.04) {
            lastEscapeCheck = Clock::now();
            char keys[32]{};
            XQueryKeymap(dpy, keys);
            const KeyCode esc = XKeysymToKeycode(dpy, XK_Escape);
            escapeDown = (static_cast<unsigned char>(keys[esc >> 3]) & (1u << (esc & 7u))) != 0;
        }
        if (escapeDown) {
            cancelled = true;
            break;
        }

        const bool moved = pointerX != lastSentX || pointerY != lastSentY;
        const double sinceProbe = secondsSince(lastTargetProbe);
        if ((moved && sinceProbe >= 0.016) || sinceProbe >= 0.1) {
            lastTargetProbe = Clock::now();
            Target found = findTarget(dpy, root, a, excludeWindow);
            if (found.window != currentTarget) {
                if (currentTarget) sendLeave(currentTarget);
                currentTarget = found.window;
                currentVersion = found.version;
                currentAccepted = false;
                if (currentTarget) {
                    sendEnter(currentTarget);
                    sendPosition(currentTarget, pointerX, pointerY, lastTime);
                    lastSentX = pointerX;
                    lastSentY = pointerY;
                    lastPositionSend = lastTargetProbe;
                }
            } else if (moved && currentTarget &&
                       secondsSince(lastPositionSend) >= 0.016) {
                sendPosition(currentTarget, pointerX, pointerY, lastTime);
                lastSentX = pointerX;
                lastSentY = pointerY;
                lastPositionSend = Clock::now();
            }
        }

        if (!buttonDown) break;

        pollfd pfd{ConnectionNumber(dpy), POLLIN, 0};
        poll(&pfd, 1, grabbed ? 8 : 4);
    }

    const bool dropped = !cancelled && currentTarget && currentAccepted;
    if (dropped) {
        sendClientMessage(dpy, currentTarget, a.drop, long(source), 0, long(lastTime), 0, 0);
    } else if (currentTarget) {
        sendLeave(currentTarget);
    }

    if (dropped) {
        // Keep serving SelectionRequest until the target reports completion.
        // Targets older than XDND v5 never send XdndFinished; finish once the
        // request burst goes quiet or a short grace period passes.
        const Clock::time_point dropStart = Clock::now();
        bool servedRequest = false;
        Clock::time_point lastRequest = dropStart;
        while (secondsSince(dropStart) < 2.0) {
            while (XPending(dpy) > 0) {
                XEvent ev{};
                XNextEvent(dpy, &ev);
                if (ev.type == SelectionRequest) {
                    servedRequest = true;
                    lastRequest = Clock::now();
                }
                handleEvent(ev);
            }
            if (finished) break;
            if (secondsSince(dropStart) > 0.05) {
                if (servedRequest && secondsSince(lastRequest) > 0.4) break;
                if (!servedRequest && currentVersion < 5 && secondsSince(dropStart) > 0.5)
                    break;
            }
            pollfd pfd{ConnectionNumber(dpy), POLLIN, 0};
            poll(&pfd, 1, 10);
        }
    }

    if (grabbed) XUngrabPointer(dpy, CurrentTime);
    if (cursor) XFreeCursor(dpy, cursor);
    XDestroyWindow(dpy, source);
    XCloseDisplay(dpy);
    XSetErrorHandler(previousHandler);
    return true;
}

}  // namespace platform

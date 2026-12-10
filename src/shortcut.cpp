#include "shortcut.h"

#include <QSocketNotifier>

#include <X11/XKBlib.h>
#include <X11/keysym.h>

#include <set>

namespace {
bool grabFailed = false;
int captureError(Display *, XErrorEvent *)
{
    grabFailed = true;
    return 0;
}

bool keyDown(const char (&keys)[32], KeyCode key)
{
    return key && (keys[key / 8] & (1 << (key % 8)));
}
}

struct Shortcut::Connection {
    Display *display = XOpenDisplay(nullptr);
    std::unique_ptr<QSocketNotifier> notifier;
    KeyCode tab = 0;
    KeyCode leftControl = 0;
    KeyCode rightControl = 0;

    ~Connection()
    {
        notifier.reset();
        if (display) {
            XCloseDisplay(display);
        }
    }
};

Shortcut::Shortcut() = default;
Shortcut::~Shortcut() = default;

bool Shortcut::grab()
{
    if (qgetenv("XDG_SESSION_TYPE") == "wayland") {
        return false;
    }
    auto connection = std::make_unique<Connection>();
    auto *display = connection->display;
    if (!display) {
        return false;
    }

    connection->tab = XKeysymToKeycode(display, XK_Tab);
    connection->leftControl = XKeysymToKeycode(display, XK_Control_L);
    connection->rightControl = XKeysymToKeycode(display, XK_Control_R);
    if (!connection->tab || (!connection->leftControl && !connection->rightControl)) {
        return false;
    }
    Bool supported = False;
    XkbSetDetectableAutoRepeat(display, True, &supported);

    std::set<unsigned int> masks{ControlMask, ControlMask | LockMask};
    if (auto *mapping = XGetModifierMapping(display)) {
        for (auto symbol : {XK_Num_Lock, XK_Scroll_Lock}) {
            const auto code = XKeysymToKeycode(display, symbol);
            for (int i = 0; code && i < 8 * mapping->max_keypermod; ++i) {
                if (mapping->modifiermap[i] == code) {
                    const auto previous = masks;
                    for (auto mask : previous) {
                        masks.insert(mask | (1u << (i / mapping->max_keypermod)));
                    }
                }
            }
        }
        XFreeModifiermap(mapping);
    }

    grabFailed = false;
    auto previousHandler = XSetErrorHandler(captureError);
    for (auto mask : masks) {
        XGrabKey(display, connection->tab, mask, DefaultRootWindow(display),
                 False, GrabModeAsync, GrabModeAsync);
    }
    XSync(display, False);
    XSetErrorHandler(previousHandler);
    if (grabFailed) {
        return false;
    }

    x_ = std::move(connection);
    x_->notifier = std::make_unique<QSocketNotifier>(ConnectionNumber(display), QSocketNotifier::Read);
    const auto finish = [this] {
        releaseCheck_.stop();
        active_ = false;
        released();
    };
    connect(x_->notifier.get(), &QSocketNotifier::activated, this, [this, display, supported, finish] {
        while (XPending(display)) {
            XEvent event;
            XNextEvent(display, &event);
            if (event.type == KeyPress && event.xkey.keycode == x_->tab &&
                (event.xkey.state & ControlMask) && !active_) {
                if (!supported) {
                    releaseCheck_.start();
                }
                active_ = true;
                pressed();
            } else if (active_ && supported && event.type == KeyRelease) {
                if (event.xkey.keycode == x_->tab) {
                    finish();
                } else if (event.xkey.keycode == x_->leftControl || event.xkey.keycode == x_->rightControl) {
                    const auto other = event.xkey.keycode == x_->leftControl ? x_->rightControl : x_->leftControl;
                    char keys[32]{};
                    XQueryKeymap(display, keys);
                    if (!keyDown(keys, other)) {
                        finish();
                    }
                }
            }
        }
    });

    releaseCheck_.setInterval(15);
    if (!supported) {
        connect(&releaseCheck_, &QTimer::timeout, this, [this, display, finish] {
            char keys[32]{};
            XQueryKeymap(display, keys);
            if (!keyDown(keys, x_->tab) ||
                (!keyDown(keys, x_->leftControl) && !keyDown(keys, x_->rightControl))) {
                finish();
            }
        });
    }
    return true;
}

#include "shortcut.h"

#include <glib-unix.h>
#include <X11/XKBlib.h>
#include <X11/keysym.h>

struct Shortcut {
    Display *display;
    KeyCode tab, left, right;
    gboolean detectable, active;
    guint watch, poll;
    void (*event)(gboolean, gpointer);
    gpointer data;
};

static gboolean grab_failed;

static int capture_error(Display *display, XErrorEvent *error)
{
    (void)display;
    (void)error;
    grab_failed = TRUE;
    return 0;
}

static gboolean key_down(const char *keys, KeyCode key)
{
    return key && (keys[key / 8] & (1 << (key % 8)));
}

static void finish(Shortcut *shortcut)
{
    shortcut->active = FALSE;
    g_clear_handle_id(&shortcut->poll, g_source_remove);
    shortcut->event(FALSE, shortcut->data);
}

static gboolean poll_release(gpointer data)
{
    Shortcut *shortcut = data;
    char keys[32];
    XQueryKeymap(shortcut->display, keys);
    if (key_down(keys, shortcut->tab) &&
        (key_down(keys, shortcut->left) || key_down(keys, shortcut->right)))
        return G_SOURCE_CONTINUE;
    finish(shortcut);
    return G_SOURCE_REMOVE;
}

static gboolean process_events(int fd, GIOCondition condition, gpointer data)
{
    (void)fd;
    Shortcut *shortcut = data;
    if (condition & (G_IO_HUP | G_IO_ERR)) {
        shortcut->watch = 0;
        return G_SOURCE_REMOVE;
    }
    while (XPending(shortcut->display)) {
        XEvent event;
        XNextEvent(shortcut->display, &event);
        KeyCode key = event.xkey.keycode;
        if (event.type == KeyPress && !shortcut->active && key == shortcut->tab &&
            (event.xkey.state & ControlMask)) {
            shortcut->active = TRUE;
            if (!shortcut->detectable)
                shortcut->poll = g_timeout_add(15, poll_release, shortcut);
            shortcut->event(TRUE, shortcut->data);
        } else if (event.type == KeyRelease && shortcut->active && shortcut->detectable) {
            if (key == shortcut->tab) {
                finish(shortcut);
            } else if (key == shortcut->left || key == shortcut->right) {
                char keys[32];
                XQueryKeymap(shortcut->display, keys);
                if (!key_down(keys, key == shortcut->left ? shortcut->right : shortcut->left))
                    finish(shortcut);
            }
        }
    }
    return G_SOURCE_CONTINUE;
}

Shortcut *shortcut_grab(void (*event)(gboolean, gpointer), gpointer data)
{
    if (g_strcmp0(g_getenv("XDG_SESSION_TYPE"), "wayland") == 0)
        return NULL;
    Display *display = XOpenDisplay(NULL);
    if (!display)
        return NULL;

    Shortcut *shortcut = g_new0(Shortcut, 1);
    shortcut->display = display;
    shortcut->event = event;
    shortcut->data = data;
    shortcut->tab = XKeysymToKeycode(display, XK_Tab);
    shortcut->left = XKeysymToKeycode(display, XK_Control_L);
    shortcut->right = XKeysymToKeycode(display, XK_Control_R);
    if (!shortcut->tab || (!shortcut->left && !shortcut->right)) {
        shortcut_free(shortcut);
        return NULL;
    }
    Bool supported = False;
    XkbSetDetectableAutoRepeat(display, True, &supported);
    shortcut->detectable = supported;

    unsigned int locks = LockMask;
    XModifierKeymap *mapping = XGetModifierMapping(display);
    if (mapping) {
        KeyCode num = XKeysymToKeycode(display, XK_Num_Lock);
        KeyCode scroll = XKeysymToKeycode(display, XK_Scroll_Lock);
        for (int i = 0; i < 8 * mapping->max_keypermod; ++i) {
            KeyCode code = mapping->modifiermap[i];
            if (code && (code == num || code == scroll))
                locks |= 1u << (i / mapping->max_keypermod);
        }
        XFreeModifiermap(mapping);
    }

    grab_failed = FALSE;
    XErrorHandler previous = XSetErrorHandler(capture_error);
    for (unsigned int mask = locks;; mask = (mask - 1) & locks) {
        XGrabKey(display, shortcut->tab, mask | ControlMask, DefaultRootWindow(display),
                 False, GrabModeAsync, GrabModeAsync);
        if (!mask)
            break;
    }
    XSync(display, False);
    XSetErrorHandler(previous);
    if (grab_failed) {
        shortcut_free(shortcut);
        return NULL;
    }
    shortcut->watch = g_unix_fd_add(ConnectionNumber(display), G_IO_IN | G_IO_ERR | G_IO_HUP,
                                    process_events, shortcut);
    return shortcut;
}

void shortcut_free(Shortcut *shortcut)
{
    if (shortcut) {
        g_clear_handle_id(&shortcut->poll, g_source_remove);
        g_clear_handle_id(&shortcut->watch, g_source_remove);
        XCloseDisplay(shortcut->display);
        g_free(shortcut);
    }
}

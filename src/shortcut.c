#include "shortcut.h"

#include <glib-unix.h>
#include <X11/XKBlib.h>
#include <X11/XF86keysym.h>
#include <X11/keysym.h>

struct Shortcut {
    Display *display;
    KeyCode key;
    unsigned int modifiers, locks;
    XModifierKeymap *mapping;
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

static gboolean modifiers_down(const Shortcut *shortcut, const char *keys, KeyCode released)
{
    unsigned int down = 0;
    int width = shortcut->mapping->max_keypermod;
    for (int i = 0; i < 8 * width; ++i) {
        KeyCode code = shortcut->mapping->modifiermap[i];
        if (code != released && key_down(keys, code))
            down |= 1u << (i / width);
    }
    return (down & shortcut->modifiers) == shortcut->modifiers;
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
    if (key_down(keys, shortcut->key) && modifiers_down(shortcut, keys, 0))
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
        if (event.type == KeyPress && !shortcut->active && key == shortcut->key &&
            (event.xkey.state & 0xffu & ~shortcut->locks) == shortcut->modifiers) {
            shortcut->active = TRUE;
            if (!shortcut->detectable)
                shortcut->poll = g_timeout_add(15, poll_release, shortcut);
            shortcut->event(TRUE, shortcut->data);
        } else if (event.type == KeyRelease && shortcut->active && shortcut->detectable) {
            char keys[32];
            XQueryKeymap(shortcut->display, keys);
            if (key == shortcut->key || !modifiers_down(shortcut, keys, key))
                finish(shortcut);
        }
    }
    return G_SOURCE_CONTINUE;
}

static KeySym binding_keysym(const char *key)
{
    static const struct { const char *name; KeySym symbol; } aliases[] = {
        {"Space", XK_space}, {"Plus", XK_plus}, {"Esc", XK_Escape},
        {"Backspace", XK_BackSpace}, {"Ins", XK_Insert}, {"Del", XK_Delete},
        {"PgUp", XK_Page_Up}, {"PgDown", XK_Page_Down},
        {"CapsLock", XK_Caps_Lock}, {"NumLock", XK_Num_Lock}, {"ScrollLock", XK_Scroll_Lock},
        {"Print", XK_Print}, {"SysReq", XK_Sys_Req}
    };
    for (guint i = 0; i < G_N_ELEMENTS(aliases); ++i) {
        if (g_str_equal(key, aliases[i].name))
            return aliases[i].symbol;
    }
    gunichar unicode = g_utf8_get_char_validated(key, -1);
    if (g_unichar_validate(unicode) && g_unichar_isprint(unicode) && *g_utf8_next_char(key) == '\0')
        return unicode <= 0xff ? unicode : 0x01000000u | unicode;
    return XStringToKeysym(key);
}

Shortcut *shortcut_grab(const char *binding, void (*event)(gboolean, gpointer), gpointer data)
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
    g_auto(GStrv) parts = g_strsplit(binding, "+", 0);
    guint last = g_strv_length(parts);
    if (last < 2) {
        shortcut_free(shortcut);
        return NULL;
    }
    --last;
    shortcut->key = XKeysymToKeycode(display, binding_keysym(parts[last]));
    shortcut->mapping = XGetModifierMapping(display);
    if (!shortcut->key || !shortcut->mapping) {
        shortcut_free(shortcut);
        return NULL;
    }

    for (guint i = 0; i < last; ++i) {
        unsigned int mask = 0;
        if (g_str_equal(parts[i], "Ctrl"))
            mask = ControlMask;
        else if (g_str_equal(parts[i], "Shift"))
            mask = ShiftMask;
        else if (g_str_equal(parts[i], "Alt"))
            mask = XkbKeysymToModifiers(display, XK_Alt_L) | XkbKeysymToModifiers(display, XK_Alt_R);
        else if (g_str_equal(parts[i], "Super"))
            mask = XkbKeysymToModifiers(display, XK_Super_L) | XkbKeysymToModifiers(display, XK_Super_R);
        if (!mask || (mask & (mask - 1)) || (shortcut->modifiers & mask)) {
            shortcut_free(shortcut);
            return NULL;
        }
        shortcut->modifiers |= mask;
    }

    unsigned int consumed;
    KeySym effective_key;
    if (XkbLookupKeySym(display, shortcut->key, shortcut->modifiers, &consumed, &effective_key) &&
        effective_key >= XF86XK_Switch_VT_1 && effective_key <= XF86XK_Switch_VT_12) {
        shortcut_free(shortcut);
        return NULL;
    }

    Bool supported = False;
    XkbSetDetectableAutoRepeat(display, True, &supported);
    shortcut->detectable = supported;
    shortcut->locks = (LockMask | XkbKeysymToModifiers(display, XK_Num_Lock) |
                       XkbKeysymToModifiers(display, XK_Scroll_Lock)) & ~shortcut->modifiers;

    grab_failed = FALSE;
    XErrorHandler previous = XSetErrorHandler(capture_error);
    for (unsigned int mask = shortcut->locks;; mask = (mask - 1) & shortcut->locks) {
        XGrabKey(display, shortcut->key, mask | shortcut->modifiers, DefaultRootWindow(display),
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
        if (shortcut->mapping)
            XFreeModifiermap(shortcut->mapping);
        XCloseDisplay(shortcut->display);
        g_free(shortcut);
    }
}

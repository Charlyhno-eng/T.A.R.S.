#include "tray.h"

#define WATCHER "org.kde.StatusNotifierWatcher"
#define WATCHER_PATH "/StatusNotifierWatcher"
#define ITEM_PATH "/StatusNotifierItem"

static const char item_xml[] =
    "<node><interface name='org.kde.StatusNotifierItem'>"
    "<property name='Category' type='s' access='read'/>"
    "<property name='Id' type='s' access='read'/>"
    "<property name='Title' type='s' access='read'/>"
    "<property name='Status' type='s' access='read'/>"
    "<property name='ItemIsMenu' type='b' access='read'/>"
    "<property name='IconPixmap' type='a(iiay)' access='read'/>"
    "<property name='Menu' type='o' access='read'/>"
    "<method name='Activate'><arg type='i'/><arg type='i'/></method>"
    "<method name='ContextMenu'><arg type='i'/><arg type='i'/></method>"
    "</interface></node>";

struct Tray {
    GDBusConnection *bus;
    GDBusNodeInfo *info;
    GVariant *icon;
    guint item, watch;
    void (*activate)(gpointer);
    void (*menu)(gpointer);
    gpointer data;
};

static void method(GDBusConnection *connection, const char *sender, const char *path,
                   const char *interface, const char *name, GVariant *args,
                   GDBusMethodInvocation *invocation, gpointer data)
{
    (void)connection; (void)sender; (void)path; (void)interface; (void)args;
    Tray *tray = data;
    if (g_str_equal(name, "Activate"))
        tray->activate(tray->data);
    else
        tray->menu(tray->data);
    g_dbus_method_invocation_return_value(invocation, NULL);
}

static GVariant *property(GDBusConnection *connection, const char *sender, const char *path,
                          const char *interface, const char *name, GError **error, gpointer data)
{
    (void)connection; (void)sender; (void)path; (void)interface; (void)error;
    Tray *tray = data;
    if (g_str_equal(name, "Category")) return g_variant_new_string("ApplicationStatus");
    if (g_str_equal(name, "Id")) return g_variant_new_string("tars");
    if (g_str_equal(name, "Title")) return g_variant_new_string("T.A.R.S.");
    if (g_str_equal(name, "Status")) return g_variant_new_string("Active");
    if (g_str_equal(name, "ItemIsMenu")) return g_variant_new_boolean(FALSE);
    if (g_str_equal(name, "IconPixmap")) return g_variant_ref(tray->icon);
    return g_variant_new_object_path("/NO_DBUSMENU");
}

static void watcher_appeared(GDBusConnection *bus, const char *name, const char *owner, gpointer data)
{
    (void)name; (void)owner; (void)data;
    g_dbus_connection_call(bus, WATCHER, WATCHER_PATH, WATCHER, "RegisterStatusNotifierItem",
                           g_variant_new("(s)", ITEM_PATH), NULL, G_DBUS_CALL_FLAGS_NO_AUTO_START,
                           1000, NULL, NULL, NULL);
}

Tray *tray_start(const char *icon_path, void (*activate)(gpointer), void (*menu)(gpointer), gpointer data)
{
    g_autoptr(GDBusConnection) bus = g_bus_get_sync(G_BUS_TYPE_SESSION, NULL, NULL);
    if (!bus)
        return NULL;
    g_autoptr(GVariant) result = g_dbus_connection_call_sync(bus, WATCHER, WATCHER_PATH,
        "org.freedesktop.DBus.Properties", "Get",
        g_variant_new("(ss)", WATCHER, "IsStatusNotifierHostRegistered"), G_VARIANT_TYPE("(v)"),
        G_DBUS_CALL_FLAGS_NO_AUTO_START, 1000, NULL, NULL);
    if (!result)
        return NULL;
    g_autoptr(GVariant) host = NULL;
    g_variant_get(result, "(v)", &host);
    if (!g_variant_is_of_type(host, G_VARIANT_TYPE_BOOLEAN) || !g_variant_get_boolean(host))
        return NULL;

    g_autofree char *pixels = NULL;
    gsize size;
    if (!g_file_get_contents(icon_path, &pixels, &size, NULL) || size != 32 * 32 * 4)
        return NULL;
    Tray *tray = g_new0(Tray, 1);
    tray->bus = g_steal_pointer(&bus);
    tray->activate = activate;
    tray->menu = menu;
    tray->data = data;
    GVariant *bytes = g_variant_new_fixed_array(G_VARIANT_TYPE_BYTE, pixels, size, 1);
    GVariant *pixmap = g_variant_new("(ii@ay)", 32, 32, bytes);
    tray->icon = g_variant_ref_sink(g_variant_new_array(G_VARIANT_TYPE("(iiay)"), &pixmap, 1));
    tray->info = g_dbus_node_info_new_for_xml(item_xml, NULL);
    static const GDBusInterfaceVTable vtable = {.method_call = method, .get_property = property};
    tray->item = g_dbus_connection_register_object(tray->bus, ITEM_PATH, tray->info->interfaces[0],
                                                   &vtable, tray, NULL, NULL);
    if (!tray->item) {
        tray_free(tray);
        return NULL;
    }
    g_autoptr(GVariant) registered = g_dbus_connection_call_sync(tray->bus, WATCHER, WATCHER_PATH,
        WATCHER, "RegisterStatusNotifierItem", g_variant_new("(s)", ITEM_PATH),
        G_VARIANT_TYPE_UNIT, G_DBUS_CALL_FLAGS_NO_AUTO_START, 1000, NULL, NULL);
    if (!registered) {
        tray_free(tray);
        return NULL;
    }
    // The initial registration succeeded. Watch for a restarted tray host.
    tray->watch = g_bus_watch_name_on_connection(tray->bus, WATCHER, G_BUS_NAME_WATCHER_FLAGS_NONE,
                                                watcher_appeared, NULL, NULL, NULL);
    return tray;
}

void tray_free(Tray *tray)
{
    if (!tray)
        return;
    if (tray->watch)
        g_bus_unwatch_name(tray->watch);
    if (tray->item)
        g_dbus_connection_unregister_object(tray->bus, tray->item);
    g_dbus_node_info_unref(tray->info);
    g_variant_unref(tray->icon);
    g_object_unref(tray->bus);
    g_free(tray);
}

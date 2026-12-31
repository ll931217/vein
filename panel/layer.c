// GTK layer-shell is optional for i3 users. Load it only in a Wayland session.
#include <gtk/gtk.h>
#include <gdk/gdkwayland.h>
#include <dlfcn.h>

static gboolean (*supported)(void);
static void (*init)(GtkWindow *);
static void (*set_namespace)(GtkWindow *, const char *);
static void (*set_layer)(GtkWindow *, int);
static void (*set_monitor)(GtkWindow *, GdkMonitor *);
static void (*anchor)(GtkWindow *, int, gboolean);
static void (*margin)(GtkWindow *, int, int);
static void (*zone)(GtkWindow *, int);
static void (*keyboard)(GtkWindow *, int);

static gboolean load_layer(void) {
    static void *lib;
    if (!lib) {
        lib = dlopen("libgtk-layer-shell.so.0", RTLD_NOW | RTLD_LOCAL);
        if (!lib) return FALSE;
        supported = dlsym(lib, "gtk_layer_is_supported");
        init = dlsym(lib, "gtk_layer_init_for_window");
        set_namespace = dlsym(lib, "gtk_layer_set_namespace");
        set_layer = dlsym(lib, "gtk_layer_set_layer");
        set_monitor = dlsym(lib, "gtk_layer_set_monitor");
        anchor = dlsym(lib, "gtk_layer_set_anchor");
        margin = dlsym(lib, "gtk_layer_set_margin");
        zone = dlsym(lib, "gtk_layer_set_exclusive_zone");
        keyboard = dlsym(lib, "gtk_layer_set_keyboard_mode");
    }
    return supported && init && set_namespace && set_layer && set_monitor &&
           anchor && margin && zone && keyboard && supported();
}

// D-Bus releases the names even on a crash. A panel replaces its predecessor
// on another output, while a second request on the same output toggles it off.
static gboolean closed;
static void lost(GDBusConnection *c G_GNUC_UNUSED, const char *sender G_GNUC_UNUSED,
                 const char *path G_GNUC_UNUSED, const char *iface G_GNUC_UNUSED,
                 const char *signal G_GNUC_UNUSED, GVariant *args G_GNUC_UNUSED,
                 gpointer data G_GNUC_UNUSED) {
    closed = TRUE;
}

static guint claim(GDBusConnection *bus, const char *name, guint flags) {
    g_autoptr(GVariant) result = g_dbus_connection_call_sync(bus, "org.freedesktop.DBus",
        "/org/freedesktop/DBus", "org.freedesktop.DBus", "RequestName",
        g_variant_new("(su)", name, flags | G_BUS_NAME_OWNER_FLAGS_DO_NOT_QUEUE),
        G_VARIANT_TYPE("(u)"), G_DBUS_CALL_FLAGS_NONE, 500, NULL, NULL);
    guint code = 0;
    if (result) g_variant_get(result, "(u)", &code);
    return code;
}

int vein_layer_start(int panel, const char *output) {
    GdkDisplay *display = gdk_display_get_default();
    if (!GDK_IS_WAYLAND_DISPLAY(display) || !load_layer()) {
        g_printerr("Vein requires gtk-layer-shell and a Wayland layer-shell compositor\n");
        return -1;
    }
    const char *session = g_getenv("HYPRLAND_INSTANCE_SIGNATURE");
    g_autofree char *name = g_strdup_printf("dev.atria.Vein.%s_%u", panel ? "Panel" : "Bar",
                                            g_str_hash(session ? session : ""));
    GDBusConnection *bus = g_bus_get_sync(G_BUS_TYPE_SESSION, NULL, NULL);
    if (!bus) return -1;
    if (!panel) return claim(bus, name, 0) == 1;
    g_dbus_connection_signal_subscribe(bus, "org.freedesktop.DBus", "org.freedesktop.DBus",
        "NameLost", "/org/freedesktop/DBus", name, 0, lost, NULL, NULL);
    g_autofree char *local = g_strdup_printf("%s.Output_%u", name, g_str_hash(output));
    guint previous = claim(bus, local, 0);
    if (!previous || claim(bus, name, G_BUS_NAME_OWNER_FLAGS_ALLOW_REPLACEMENT |
                                      G_BUS_NAME_OWNER_FLAGS_REPLACE) != 1) return -1;
    return previous == 1;
}

static gboolean key(GtkWidget *w G_GNUC_UNUSED, GdkEventKey *event, gpointer data G_GNUC_UNUSED) {
    if (event->keyval != GDK_KEY_Escape) return FALSE;
    closed = TRUE;
    return TRUE;
}

int vein_layer_closed(void) { return closed; }

int vein_layer_bind(GtkWindow *window, int x, int y, int panel, int height) {
    GdkDisplay *display = gdk_display_get_default();
    GdkMonitor *monitor = gdk_display_get_monitor_at_point(display, x, y);
    if (!monitor) return 0;
    GdkRectangle rect;
    gdk_monitor_get_geometry(monitor, &rect);
    if (rect.x != x || rect.y != y) return 0;
    enum { LEFT, RIGHT, TOP, BOTTOM };
    enum { LAYER_TOP = 2, OVERLAY = 3, ON_DEMAND = 2 };
    gtk_window_set_decorated(window, FALSE);
    init(window);
    set_namespace(window, panel ? "vein-panel" : "vein-bar");
    set_monitor(window, monitor);
    set_layer(window, panel ? OVERLAY : LAYER_TOP);
    anchor(window, BOTTOM, TRUE);
    anchor(window, LEFT, TRUE);
    if (panel) {
        int width, height_hint;
        gtk_window_get_default_size(window, &width, &height_hint);
        gtk_widget_set_size_request(GTK_WIDGET(window), width, height_hint);
        zone(window, -1);
        margin(window, LEFT, 8);
        margin(window, BOTTOM, height + 8);
        keyboard(window, ON_DEMAND);
        g_signal_connect(window, "key-press-event", G_CALLBACK(key), NULL);
    } else {
        anchor(window, RIGHT, TRUE);
        zone(window, height);
    }
    return rect.width;
}

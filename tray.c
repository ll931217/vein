// Single-main-context bridge for SNI, GdkPixbuf and native DBusMenu popups.
// The bar never waits on an app's D-Bus calls. Cache one image per live item.
#include <gtk/gtk.h>
#include <libdbusmenu-gtk/menu.h>
#include <sys/stat.h>
#include <unistd.h>

#define WATCH "org.kde.StatusNotifierWatcher"
#define PATH_W "/StatusNotifierWatcher"
#define ITEM "org.kde.StatusNotifierItem"
#define PROPS "org.freedesktop.DBus.Properties"
#define REGISTERED "RegisteredStatusNotifierItems"
#define SIZE 18
#define LIMIT 64

static const char xml[] = "<node><interface name='" WATCH "'>"
                          "<method name='RegisterStatusNotifierItem'><arg type='s' direction='in'/></method>"
                          "<method name='RegisterStatusNotifierHost'><arg type='s' direction='in'/></method>"
                          "<property name='" REGISTERED "' type='as' access='read'/>"
                          "<property name='IsStatusNotifierHostRegistered' type='b' access='read'/>"
                          "<property name='ProtocolVersion' type='i' access='read'/>"
                          "<signal name='StatusNotifierItemRegistered'><arg type='s'/></signal>"
                          "<signal name='StatusNotifierItemUnregistered'><arg type='s'/></signal>"
                          "<signal name='StatusNotifierHostRegistered'/></interface></node>";

typedef struct {
    char *key, *name, *path, *menu_path;
    GdkPixbuf *image;
    GtkWidget *menu;
    guint watch, signals, properties;
    gboolean pending, again, visible, menu_only;
} Item;

static GDBusConnection *bus;
static GList *items;
static gboolean dirty, owner;
static char host[96];

static Item *find(const char *key) {
    for (GList *l = items; l; l = l->next) {
        Item *i = l->data;
        if (g_str_equal(i->key, key)) return i;
    }
    return NULL;
}

static Item *slot(int n) {
    for (GList *l = items; l; l = l->next) {
        Item *i = l->data;
        if (i->visible && n-- == 0) return i;
    }
    return NULL;
}

static GdkPixbuf *pixmaps(GVariant *props, const char *key) {
    g_autoptr(GVariant) list = g_variant_lookup_value(props, key, G_VARIANT_TYPE("a(iiay)"));
    if (!list) return NULL;
    GdkPixbuf *best = NULL;
    int distance = G_MAXINT;
    for (gsize n = 0; n < MIN(48, g_variant_n_children(list)); n++) {
        int w, h;
        g_autoptr(GVariant) bytes = NULL;
        g_variant_get_child(list, n, "(ii@ay)", &w, &h, &bytes);
        if (w < 1 || h < 1 || w > 512 || h > 512 || g_variant_get_size(bytes) != (gsize)w * h * 4) continue;
        int diff = abs(MAX(w, h) - SIZE);
        if (diff >= distance) continue;
        distance = diff;
        const guint8 *src = g_variant_get_data(bytes);
        g_autoptr(GdkPixbuf) orig = gdk_pixbuf_new(GDK_COLORSPACE_RGB, TRUE, 8, w, h);
        guint8 *out = gdk_pixbuf_get_pixels(orig);
        for (int p = 0; p < 4 * w * h; p += 4) {
            memcpy(out + p, src + p + 1, 3);
            out[p + 3] = src[p];
        }
        g_clear_object(&best);
        best = gdk_pixbuf_scale_simple(orig, MAX(1, w * SIZE / MAX(w, h)), MAX(1, h * SIZE / MAX(w, h)),
                                       GDK_INTERP_BILINEAR);
    }
    return best;
}

static GdkPixbuf *icon(GVariant *props, gboolean attention) {
    const char *name = "", *dir = "";
    g_variant_lookup(props, attention ? "AttentionIconName" : "IconName", "&s", &name);
    g_variant_lookup(props, "IconThemePath", "&s", &dir);
    GdkPixbuf *image = NULL;
    if (g_path_is_absolute(name)) {
        struct stat st;
        if (!stat(name, &st) && S_ISREG(st.st_mode) && st.st_size <= 8 * 1024 * 1024)
            image = gdk_pixbuf_new_from_file_at_scale(name, SIZE, SIZE, TRUE, NULL);
    } else if (*name && !strchr(name, '/')) {
        g_autoptr(GtkIconTheme) theme = g_object_ref(gtk_icon_theme_get_default());
        if (g_path_is_absolute(dir)) {
            g_clear_object(&theme);
            theme = gtk_icon_theme_new();
            gtk_icon_theme_prepend_search_path(theme, dir);
        }
        g_autoptr(GtkIconInfo) info = gtk_icon_theme_lookup_icon(theme, name, SIZE, GTK_ICON_LOOKUP_FORCE_SIZE);
        GdkRGBA fg = {1, 1, 1, 1};
        if (info) image = gtk_icon_info_load_symbolic(info, &fg, NULL, NULL, NULL, NULL, NULL);
    }
    if (!image) image = pixmaps(props, attention ? "AttentionIconPixmap" : "IconPixmap");
    return image;
}

static void clear_menu(Item *i) {
    if (i->menu) gtk_widget_destroy(i->menu);
    g_clear_object(&i->menu);
    g_clear_pointer(&i->menu_path, g_free);
}

static void refresh(Item *i);
static void loaded(GObject *object, GAsyncResult *result, gpointer data) {
    g_autofree char *key = data;
    g_autoptr(GVariant) reply = g_dbus_connection_call_finish(G_DBUS_CONNECTION(object), result, NULL);
    Item *i = find(key);
    if (!i) return;
    i->pending = FALSE;
    if (i->again) {
        i->again = FALSE;
        refresh(i);
    }
    if (!reply) return;
    g_autoptr(GVariant) props = g_variant_get_child_value(reply, 0);
    const char *status = "", *menu = NULL;
    g_variant_lookup(props, "Status", "&s", &status);
    g_variant_lookup(props, "Menu", "&o", &menu);
    if (menu && (!strcmp(menu, "/NO_DBUSMENU") || !strcmp(menu, "/"))) menu = NULL;
    if (g_strcmp0(i->menu_path, menu)) {
        clear_menu(i);
        i->menu_path = g_strdup(menu);
        if (menu) i->menu = g_object_ref_sink(GTK_WIDGET(dbusmenu_gtkmenu_new(i->name, i->menu_path)));
    }
    i->menu_only = menu != NULL;
    g_variant_lookup(props, "ItemIsMenu", "b", &i->menu_only);
    i->visible = strcmp(status, "Passive") != 0;
    g_clear_object(&i->image);
    if (!strcmp(status, "NeedsAttention")) i->image = icon(props, TRUE);
    if (!i->image) i->image = icon(props, FALSE);
    dirty = TRUE;
}

static void refresh(Item *i) {
    if (i->pending) {
        i->again = TRUE;
        return;
    }
    i->pending = TRUE;
    g_dbus_connection_call(bus, i->name, i->path, PROPS, "GetAll", g_variant_new("(s)", ITEM),
                           G_VARIANT_TYPE("(a{sv})"), G_DBUS_CALL_FLAGS_NO_AUTO_START, 2000, NULL, loaded,
                           g_strdup(i->key));
}

#define SIGNAL_ARGS                                                                                            \
    GDBusConnection *c, const char *sender, const char *path, const char *iface, const char *signal,           \
        GVariant *params, gpointer data
static void changed(SIGNAL_ARGS) {
    (void)c;
    (void)sender;
    (void)path;
    (void)iface;
    (void)params;
    Item *i = find(data);
    if (i && (g_str_has_prefix(signal, "New") || !strcmp(signal, "PropertiesChanged"))) refresh(i);
}

static void announce(const char *signal, const char *key) {
    if (owner)
        g_dbus_connection_emit_signal(bus, NULL, PATH_W, WATCH, signal, key ? g_variant_new("(s)", key) : NULL,
                                      NULL);
}

static void remove_key(const char *key) {
    Item *i = find(key);
    if (!i) return;
    items = g_list_remove(items, i);
    announce("StatusNotifierItemUnregistered", key);
    g_dbus_connection_signal_unsubscribe(bus, i->signals);
    g_dbus_connection_signal_unsubscribe(bus, i->properties);
    g_bus_unwatch_name(i->watch);
    clear_menu(i);
    g_clear_object(&i->image);
    g_free(i->name);
    g_free(i->path);
    g_free(i->key);
    g_free(i);
    dirty = TRUE;
}

static void vanished(GDBusConnection *c, const char *name, gpointer data) {
    (void)c;
    (void)name;
    remove_key(data);
}

static gboolean add(const char *service, const char *sender) {
    const char *path = strchr(service, '/');
    g_autofree char *name = path == service ? g_strdup(sender)
                            : path          ? g_strndup(service, path - service)
                                            : g_strdup(service);
    if (!path) path = "/StatusNotifierItem";
    if (!name || !g_dbus_is_name(name) || !g_variant_is_object_path(path)) return FALSE;
    g_autofree char *key = g_strconcat(name, path, NULL);
    if (find(key)) return TRUE;
    if (g_list_length(items) >= LIMIT) return FALSE;
    Item *i = g_new0(Item, 1);
    i->key = g_strdup(key);
    i->name = g_strdup(name);
    i->path = g_strdup(path);
    items = g_list_append(items, i);
    i->watch = g_bus_watch_name_on_connection(bus, name, 0, NULL, vanished, g_strdup(key), g_free);
    i->signals = g_dbus_connection_signal_subscribe(bus, name, ITEM, NULL, path, NULL, 0, changed,
                                                    g_strdup(key), g_free);
    i->properties = g_dbus_connection_signal_subscribe(bus, name, PROPS, "PropertiesChanged", path, ITEM, 0,
                                                       changed, g_strdup(key), g_free);
    refresh(i);
    announce("StatusNotifierItemRegistered", key);
    return TRUE;
}

static GVariant *property(GDBusConnection *c, const char *sender, const char *path, const char *iface,
                          const char *key, GError **err, gpointer data) {
    (void)c;
    (void)sender;
    (void)path;
    (void)iface;
    (void)err;
    (void)data;
    if (!strcmp(key, "ProtocolVersion")) return g_variant_new_int32(0);
    if (!strcmp(key, "IsStatusNotifierHostRegistered")) return g_variant_new_boolean(TRUE);
    GVariantBuilder b;
    g_variant_builder_init(&b, G_VARIANT_TYPE("as"));
    for (GList *l = items; l; l = l->next)
        g_variant_builder_add(&b, "s", ((Item *)l->data)->key);
    return g_variant_builder_end(&b);
}

static void method(GDBusConnection *c, const char *sender, const char *path, const char *iface,
                   const char *name, GVariant *args, GDBusMethodInvocation *inv, gpointer data) {
    (void)c;
    (void)path;
    (void)iface;
    (void)data;
    const char *service;
    g_variant_get(args, "(&s)", &service);
    if (!strcmp(name, "RegisterStatusNotifierHost"))
        announce("StatusNotifierHostRegistered", NULL);
    else if (!add(service, sender)) {
        g_dbus_method_invocation_return_error(inv, G_DBUS_ERROR, G_DBUS_ERROR_INVALID_ARGS,
                                              "Invalid or excessive tray items");
        return;
    }
    g_dbus_method_invocation_return_value(inv, NULL);
}

static void watch_signal(SIGNAL_ARGS) {
    (void)c;
    (void)sender;
    (void)path;
    (void)iface;
    (void)data;
    if (owner || !g_variant_is_of_type(params, G_VARIANT_TYPE("(s)"))) return;
    const char *service;
    g_variant_get(params, "(&s)", &service);
    if (!strcmp(signal, "StatusNotifierItemRegistered")) add(service, NULL);
    if (!strcmp(signal, "StatusNotifierItemUnregistered")) remove_key(service);
}

static void seed(GObject *object, GAsyncResult *res, gpointer data) {
    (void)object;
    (void)data;
    g_autoptr(GVariant) reply = g_dbus_connection_call_finish(bus, res, NULL);
    if (!reply) return;
    g_autoptr(GVariant) list = NULL;
    g_variant_get(reply, "(v)", &list);
    if (!g_variant_is_of_type(list, G_VARIANT_TYPE("as"))) return;
    GVariantIter iter;
    const char *key;
    g_variant_iter_init(&iter, list);
    while (g_variant_iter_next(&iter, "&s", &key))
        add(key, NULL);
}

// Queue behind any existing watcher. Keep items through the handoff so
// non-re-registering clients survive an Eww shutdown.
static void acquired(GDBusConnection *c, const char *name, gpointer data) {
    (void)c;
    (void)name;
    (void)data;
    owner = TRUE;
    announce("StatusNotifierHostRegistered", NULL);
}
static void lost(GDBusConnection *c, const char *name, gpointer data) {
    (void)name;
    (void)data;
    owner = FALSE;
    if (!c) return;
    g_dbus_connection_call(c, WATCH, PATH_W, WATCH, "RegisterStatusNotifierHost", g_variant_new("(s)", host),
                           NULL, 0, 2000, NULL, NULL, NULL);
    g_dbus_connection_call(c, WATCH, PATH_W, PROPS, "Get", g_variant_new("(ss)", WATCH, REGISTERED),
                           G_VARIANT_TYPE("(v)"), 0, 2000, NULL, seed, NULL);
}

static void start(void) {
    if (!gtk_init_check(NULL, NULL)) return;
    bus = g_bus_get_sync(G_BUS_TYPE_SESSION, NULL, NULL);
    if (!bus) return;
    g_dbus_connection_set_exit_on_close(bus, FALSE);
    static const GDBusInterfaceVTable vtable = {.method_call = method, .get_property = property};
    g_autoptr(GDBusNodeInfo) info = g_dbus_node_info_new_for_xml(xml, NULL);
    if (!g_dbus_connection_register_object(bus, PATH_W, info->interfaces[0], &vtable, NULL, NULL, NULL)) return;
    g_snprintf(host, sizeof host, "org.freedesktop.StatusNotifierHost-%d-1", getpid());
    g_bus_own_name_on_connection(bus, host, 0, NULL, NULL, NULL, NULL);
    g_dbus_connection_signal_subscribe(bus, WATCH, WATCH, NULL, PATH_W, NULL, 0, watch_signal, NULL, NULL);
    g_bus_own_name_on_connection(bus, WATCH, 0, acquired, lost, NULL, NULL);
}

int vein_tray_dispatch(void) {
    static gboolean started;
    if (!started) {
        started = TRUE;
        start();
    }
    for (int n = 0; n < 48 && g_main_context_iteration(NULL, FALSE); n++) {
    }
    gboolean changed_state = dirty;
    dirty = FALSE;
    return changed_state;
}

int vein_tray_count(void) {
    int count = 0;
    for (GList *l = items; l; l = l->next)
        count += ((Item *)l->data)->visible;
    return count;
}

void vein_tray_paint(cairo_t *ctx, int index, int x, int y) {
    Item *i = slot(index);
    if (!i) return;
    cairo_save(ctx);
    if (i->image) {
        gdk_cairo_set_source_pixbuf(ctx, i->image, x - gdk_pixbuf_get_width(i->image) / 2,
                                    y - gdk_pixbuf_get_height(i->image) / 2);
        cairo_paint(ctx);
    } else {
        cairo_set_source_rgb(ctx, 1, 1, 1);
        cairo_set_line_width(ctx, 1);
        cairo_rectangle(ctx, x - 6.5, y - 6.5, 13, 13);
        cairo_stroke(ctx);
    }
    cairo_restore(ctx);
}

extern GdkWindow *vein_wayland_anchor(void);

void vein_tray_activate(int index, const char *action, int x, int y, int delta) {
    Item *i = slot(index);
    if (!i) return;
    if (i->menu && (!strcmp(action, "ContextMenu") || (i->menu_only && !strcmp(action, "Activate")))) {
        GdkWindow *root = vein_wayland_anchor();
        if (!root) root = gdk_get_default_root_window();
        GdkRectangle anchor = {x, y, 1, 1};
        GdkEvent *event = gdk_event_new(GDK_BUTTON_PRESS);
        event->button.window = g_object_ref(root);
        event->button.button = !strcmp(action, "Activate") ? 1 : 3;
        event->button.x_root = x;
        event->button.y_root = y;
        gdk_event_set_device(event,
                             gdk_seat_get_pointer(gdk_display_get_default_seat(gdk_display_get_default())));
        gtk_menu_popup_at_rect(GTK_MENU(i->menu), root, &anchor, GDK_GRAVITY_NORTH_EAST, GDK_GRAVITY_SOUTH_EAST,
                               event);
        gdk_event_free(event);
        return;
    }
    GVariant *args = delta ? g_variant_new("(is)", delta, "vertical") : g_variant_new("(ii)", x, y);
    g_dbus_connection_call(bus, i->name, i->path, ITEM, action, args, NULL, G_DBUS_CALL_FLAGS_NO_AUTO_START,
                           2000, NULL, NULL, NULL);
}

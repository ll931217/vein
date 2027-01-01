// Both subscriptions dispatch on the tray's GLib thread. No worker thread
// touches Blood state. Only snapshots of the last reported values cross FFI.
#include <X11/XKBlib.h>
#include <gio/gio.h>
#include <gdk/gdkwayland.h>
#include <pulse/glib-mainloop.h>
#include <pulse/pulseaudio.h>

typedef struct {
    int32_t level, muted, paused;
} DesktopStatus;

static DesktopStatus latest = {-1, 0, -1};
static pa_glib_mainloop *loop;
static pa_context *audio;
static guint retry;
static uint32_t sink = PA_INVALID_INDEX;
static unsigned generation;

static void drop(pa_operation *op) {
    if (op) pa_operation_unref(op);
}

static void unavailable(void) {
    latest.level = -1;
    latest.muted = 0;
    sink = PA_INVALID_INDEX;
}

static void sink_info(pa_context *ctx, const pa_sink_info *info, int end, void *token) {
    if (ctx != audio || GPOINTER_TO_UINT(token) != generation || end > 0) return;
    if (!info) {
        unavailable();
        return;
    }
    sink = info->index;
    latest.level = (int32_t)((100ULL * pa_cvolume_avg(&info->volume) + PA_VOLUME_NORM / 2) / PA_VOLUME_NORM);
    latest.muted = !!info->mute;
}

static void server_info(pa_context *ctx, const pa_server_info *info, void *token) {
    if (ctx != audio || GPOINTER_TO_UINT(token) != generation) return;
    if (!info || !info->default_sink_name) {
        unavailable();
        return;
    }
    drop(pa_context_get_sink_info_by_name(ctx, info->default_sink_name, sink_info, token));
}

static void follow_default(pa_context *ctx) {
    sink = PA_INVALID_INDEX;
    drop(pa_context_get_server_info(ctx, server_info, GUINT_TO_POINTER(++generation)));
}

static void event(pa_context *ctx, pa_subscription_event_type_t type, uint32_t index, void *data) {
    (void)data;
    if ((type & PA_SUBSCRIPTION_EVENT_FACILITY_MASK) == PA_SUBSCRIPTION_EVENT_SERVER ||
        sink == PA_INVALID_INDEX || (index == sink && (type & PA_SUBSCRIPTION_EVENT_TYPE_MASK) == PA_SUBSCRIPTION_EVENT_REMOVE)) {
        follow_default(ctx);
    } else if (index == sink) {
        drop(pa_context_get_sink_info_by_index(ctx, index, sink_info, GUINT_TO_POINTER(++generation)));
    }
}

static gboolean connect_audio(gpointer data);

static void reconnect(void) {
    unavailable();
    if (!retry) retry = g_timeout_add_seconds(3, connect_audio, NULL);
}

static void connection(pa_context *ctx, void *data) {
    (void)data;
    switch (pa_context_get_state(ctx)) {
    case PA_CONTEXT_READY:
        pa_context_set_subscribe_callback(ctx, event, NULL);
        drop(pa_context_subscribe(ctx, PA_SUBSCRIPTION_MASK_SERVER | PA_SUBSCRIPTION_MASK_SINK, NULL, NULL));
        follow_default(ctx);
        break;
    case PA_CONTEXT_FAILED:
    case PA_CONTEXT_TERMINATED:
        reconnect();
        break;
    default:
        break;
    }
}

static gboolean connect_audio(gpointer data) {
    (void)data;
    retry = 0;
    if (audio) {
        pa_context_set_state_callback(audio, NULL, NULL);
        pa_context_unref(audio);
    }
    audio = pa_context_new(pa_glib_mainloop_get_api(loop), "Vein");
    if (audio) pa_context_set_state_callback(audio, connection, NULL);
    if (!audio || pa_context_connect(audio, NULL, PA_CONTEXT_NOAUTOSPAWN, NULL) < 0) reconnect();
    return G_SOURCE_REMOVE;
}

static void read_pause(GDBusProxy *proxy) {
    const char *property = !g_strcmp0(g_dbus_proxy_get_interface_name(proxy), "app.hokum.Daemon")
        ? "DoNotDisturb" : "paused";
    g_autoptr(GVariant) value = g_dbus_proxy_get_cached_property(proxy, property);
    latest.paused = value && g_variant_is_of_type(value, G_VARIANT_TYPE_BOOLEAN)
        ? g_variant_get_boolean(value) : -1;
}

static void properties_changed(GDBusProxy *proxy, GVariant *changes,
                               const gchar *const *invalidated, gpointer data) {
    (void)changes;
    (void)invalidated;
    (void)data;
    read_pause(proxy);
}

static void owner_changed(GObject *object, GParamSpec *property, gpointer data) {
    (void)property;
    (void)data;
    read_pause(G_DBUS_PROXY(object));
}

static void proxy_ready(GObject *source, GAsyncResult *result, gpointer data) {
    (void)source;
    (void)data;
    // The proxy lives for the lifetime of the bar and tracks owner changes.
    GDBusProxy *proxy = g_dbus_proxy_new_for_bus_finish(result, NULL);
    if (!proxy) return;
    g_signal_connect(proxy, "g-properties-changed", G_CALLBACK(properties_changed), NULL);
    g_signal_connect(proxy, "notify::g-name-owner", G_CALLBACK(owner_changed), NULL);
    read_pause(proxy);
}

// Coalesce atomic file replacement events on the existing GLib loop.
static unsigned desktop_changes;

static void desktop_changed(GFileMonitor *watch, GFile *file, GFile *other,
                            GFileMonitorEvent event_type, gpointer data) {
    (void)watch;
    (void)event_type;
    (void)data;
    g_autofree char *name = g_file_get_basename(other ? other : file);
    if (!g_strcmp0(name, "theme.json")) desktop_changes |= 4;
    if (!g_strcmp0(name, "profile") || !g_strcmp0(name, "background")) desktop_changes |= 1;
    if (!g_strcmp0(name, "apps.json") || !g_strcmp0(name, "workspaces.json") ||
        !g_strcmp0(name, "unread") || !g_strcmp0(name, "agents") ||
        !g_strcmp0(name, "attention") || !g_strcmp0(name, "api.json")) desktop_changes |= 2;
}

unsigned vein_status_changes(void) {
    unsigned changes = desktop_changes;
    desktop_changes = 0;
    return changes;
}

void vein_status_start(void) {
    g_autofree char *path = g_build_filename(g_get_user_runtime_dir(), "atria", NULL);
    g_autoptr(GFile) dir = g_file_new_for_path(path);
    GFileMonitor *watch = g_file_monitor_directory(dir, G_FILE_MONITOR_WATCH_MOVES, NULL, NULL);
    if (watch) g_signal_connect(watch, "changed", G_CALLBACK(desktop_changed), NULL);
    loop = pa_glib_mainloop_new(NULL);
    if (loop) connect_audio(NULL);
    gboolean wayland = GDK_IS_WAYLAND_DISPLAY(gdk_display_get_default());
    g_dbus_proxy_new_for_bus(G_BUS_TYPE_SESSION,
        G_DBUS_PROXY_FLAGS_DO_NOT_AUTO_START | G_DBUS_PROXY_FLAGS_GET_INVALIDATED_PROPERTIES,
        NULL, "org.freedesktop.Notifications",
        wayland ? "/app/hokum/Daemon" : "/org/freedesktop/Notifications",
        wayland ? "app.hokum.Daemon" : "org.dunstproject.cmd0", NULL, proxy_ready, NULL);
}

DesktopStatus vein_status_snapshot(void) {
    return latest;
}

// Subscribe to modifier changes without grabbing shortcuts or reading keycodes.
int vein_status_modifiers(Display *display) {
    int opcode, base, error, major = XkbMajorVersion, minor = XkbMinorVersion;
    if (!XkbQueryExtension(display, &opcode, &base, &error, &major, &minor)) return 0;
    return XkbSelectEventDetails(display, XkbUseCoreKbd, XkbStateNotify,
                                XkbModifierStateMask, XkbModifierStateMask) ? base : 0;
}

int vein_status_super(const XkbEvent *event) {
    if (event->any.xkb_type != XkbStateNotify) return -1;
    return !!(event->state.mods & Mod4Mask);
}

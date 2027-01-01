// GTK dispatch, Cairo buffers, and Hyprland's event socket. Blood owns all
// rendering, workspace state and commands, just as it does on i3.
#include <gtk/gtk.h>
#include <errno.h>
#include <stdint.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

extern int vein_layer_bind(GtkWindow *, int, int, int, int);
typedef struct {
    uintptr_t window;
    int32_t x, y;
    uint32_t button;
} Pointer;

static Pointer queue[64];
static size_t pending;
static GdkWindow *source;

static gboolean pointer(GtkWidget *widget, GdkEvent *event, gpointer user G_GNUC_UNUSED) {
    Pointer p = {.window = (uintptr_t)widget};
    switch (event->type) {
    case GDK_BUTTON_RELEASE:
        p.button = event->button.button;
        break;
    case GDK_SCROLL:
        if (event->scroll.direction == GDK_SCROLL_UP) p.button = 4;
        else if (event->scroll.direction == GDK_SCROLL_DOWN) p.button = 5;
        else return FALSE;
        break;
    case GDK_LEAVE_NOTIFY: p.x = -1; break;
    case GDK_MOTION_NOTIFY: break;
    default: return FALSE;
    }
    if (p.x != -1) {
        double x, y;
        if (!gdk_event_get_coords(event, &x, &y)) return FALSE;
        p.x = (int)x;
        p.y = (int)y;
    }
    if (!p.button && pending && queue[pending-1].window == p.window && !queue[pending-1].button)
        pending--;
    if (pending < G_N_ELEMENTS(queue)) queue[pending++] = p;
    return TRUE;
}

int vein_wayland_next(Pointer *p) {
    if (!pending) return 0;
    *p = queue[0];
    --pending;
    memmove(queue, queue + 1, pending * sizeof(*p));
    source = gtk_widget_get_window(GTK_WIDGET(p->window));
    return 1;
}

// GtkMenu cannot attach a Wayland popup to the synthetic root window.
GdkWindow *vein_wayland_anchor(void) { return source; }

static void painted(GdkFrameClock *clock, gpointer data) {
    GtkWidget *bar = data;
    g_signal_handlers_disconnect_by_func(clock, G_CALLBACK(painted), bar);
    const char *path = g_object_get_data(G_OBJECT(bar), "ready-path");
    if (path) g_file_set_contents(path, "1", 1, NULL);
}

static gboolean paint(GtkWidget *widget, cairo_t *cr, gpointer surface) {
    cairo_set_source_surface(cr, surface, 0, 0);
    cairo_paint(cr);
    if (g_object_steal_data(G_OBJECT(widget), "await-paint"))
        g_signal_connect_object(gtk_widget_get_frame_clock(widget), "after-paint",
                                G_CALLBACK(painted), widget, 0);
    return TRUE;
}

static void release(gpointer surface) { cairo_surface_destroy(surface); }

static gboolean remap;

static void removed(GtkWidget *widget, gpointer data G_GNUC_UNUSED) {
    if (source == gtk_widget_get_window(widget)) source = NULL;
    for (size_t i = 0; i < pending;) {
        if (queue[i].window == (uintptr_t)widget) queue[i] = queue[--pending];
        else ++i;
    }
    remap = TRUE;
}

uintptr_t vein_wayland_bar(int x, int y, int width, int height) {
    GtkWidget *bar = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    const char *dir = g_getenv("ATRIA_BAR_READY_DIR");
    if (dir && g_path_is_absolute(dir))
        g_object_set_data_full(G_OBJECT(bar), "ready-path",
            g_strdup_printf("%s/%d_%d", dir, x, y), g_free);
    gtk_window_set_title(GTK_WINDOW(bar), "Vein");
    if (vein_layer_bind(GTK_WINDOW(bar), x, y, 0, height) != width) {
        gtk_widget_destroy(bar);
        return 0;
    }
    gtk_widget_set_size_request(bar, 1, height);
    cairo_surface_t *surface = cairo_image_surface_create(CAIRO_FORMAT_RGB24, width, height);
    g_object_set_data_full(G_OBJECT(bar), "buffer", surface, release);
    g_signal_connect(bar, "draw", G_CALLBACK(paint), surface);
    gtk_widget_add_events(bar, GDK_POINTER_MOTION_MASK | GDK_BUTTON_PRESS_MASK |
        GDK_BUTTON_RELEASE_MASK | GDK_LEAVE_NOTIFY_MASK | GDK_SCROLL_MASK);
    g_signal_connect(bar, "event", G_CALLBACK(pointer), NULL);
    g_signal_connect(bar, "destroy", G_CALLBACK(removed), NULL);
    // Keep one reference until Blood drops its bar, even after output removal.
    g_object_ref(bar);
    gtk_widget_show(bar);
    return (uintptr_t)bar;
}

void vein_wayland_destroy(GtkWidget *widget) {
    g_signal_handlers_disconnect_by_func(widget, G_CALLBACK(removed), NULL);
    removed(widget, NULL);
    gtk_widget_destroy(widget);
    g_object_unref(widget);
}

cairo_surface_t *vein_wayland_buffer(GtkWidget *widget) {
    if (g_object_get_data(G_OBJECT(widget), "ready-path") &&
        !g_object_get_data(G_OBJECT(widget), "first-buffer")) {
        g_object_set_data(G_OBJECT(widget), "first-buffer", GINT_TO_POINTER(1));
        g_object_set_data(G_OBJECT(widget), "await-paint", GINT_TO_POINTER(1));
    }
    gtk_widget_queue_draw(widget);
    return cairo_surface_reference(g_object_get_data(G_OBJECT(widget), "buffer"));
}

static int connect_events(void) {
    const char *instance = g_getenv("HYPRLAND_INSTANCE_SIGNATURE");
    if (!instance || strchr(instance, '/')) return -1;
    struct sockaddr_un address = {.sun_family = AF_UNIX};
    int n = g_snprintf(address.sun_path, sizeof address.sun_path,
        "%s/hypr/%s/.socket2.sock", g_get_user_runtime_dir(), instance);
    if (n < 0 || (size_t)n >= sizeof address.sun_path) return -1;
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (fd >= 0 && connect(fd, (struct sockaddr *)&address, sizeof address)) {
        close(fd);
        return -1;
    }
    return fd;
}

// Coalesce bursts, preserve partial lines, and ignore title updates. A missed
// event is recovered by the existing periodic sample.
int vein_wayland_changed(void) {
    static int fd = -1;
    static gint64 retry;
    static char prefix[48];
    static size_t used;
    int changed = remap;
    remap = FALSE;
    if (fd < 0 && g_get_monotonic_time() >= retry) {
        fd = connect_events();
        retry = g_get_monotonic_time() + 3000000;
        used = 0;
    }
    for (int i = 0; fd >= 0 && i < 8; ++i) {
        char buf[4096];
        ssize_t count = recv(fd, buf, sizeof buf, MSG_DONTWAIT);
        if (count < 0 && (errno == EAGAIN || errno == EINTR)) break;
        if (count <= 0) {
            close(fd);
            fd = -1;
            break;
        }
        for (ssize_t j = 0; j < count; ++j) {
            if (buf[j] == '\n') {
                prefix[used] = '\0';
                if (g_str_has_prefix(prefix, "workspace") || g_str_has_prefix(prefix, "focusedmon") ||
                    g_str_has_prefix(prefix, "monitor") || g_str_has_prefix(prefix, "createworkspace") ||
                    g_str_has_prefix(prefix, "destroyworkspace") || g_str_has_prefix(prefix, "moveworkspace") ||
                    g_str_has_prefix(prefix, "configreloaded")) changed = 1;
                used = 0;
            } else if (used < sizeof prefix - 1) prefix[used++] = buf[j];
        }
    }
    return changed;
}

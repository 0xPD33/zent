/*
 * zent - Single-file distraction-free GTK4 Wayland text editor.
 *
 * Build:
 *   gcc -std=c11 -O2 -Wall -Wextra zent.c $(pkg-config --cflags --libs gtk4) -lm -o zent
 */

#define _DEFAULT_SOURCE

#include <errno.h>
#include <fcntl.h>
#include <gtk/gtk.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define APP_ID "dev.zent.editor"
#define SIDE_MARGIN 28
#define TOP_MARGIN 24
#define BOTTOM_MARGIN 120
#define DEFAULT_FONT_PX 18
#define MIN_FONT_PX 10
#define MAX_FONT_PX 48
#define AUTOSAVE_DELAY_SEC 1
#define FORCE_CLOSE_WINDOW_MS 5000

#define CARET_TAU_SEC 0.028
#define CARET_BASE_WIDTH 2.0
#define CARET_MAX_STRETCH 4.0
#define BREATHE_DELAY_US 500000

typedef struct ZenApp ZenApp;
typedef struct ZenWindow ZenWindow;

struct ZenApp {
    GtkApplication *gtk_app;
    GtkCssProvider *theme_css;
    GList *windows;
    gboolean dark;
    guint next_win_id;

    /* Pre-read stdin data when launched with a non-TTY stdin pipe. */
    gboolean has_stdin;
    char *stdin_text;
    char *stdin_target_path;
};

struct ZenWindow {
    ZenApp *app;
    guint id;

    GtkWindow *window;
    GtkWidget *overlay;
    GtkWidget *scrolled;
    GtkTextView *view;
    GtkWidget *caret_layer;
    GtkWidget *pill;
    GtkCssProvider *font_css;

    char *target_path;
    gboolean is_scratchpad;
    gboolean dirty;
    gboolean force_close_armed;
    int font_px;

    guint autosave_id;
    guint pill_hide_id;
    guint force_close_id;
    guint reveal_id;

    /* Custom caret state in GtkTextView buffer coordinates. */
    gboolean caret_init;
    double cur_x;
    double cur_y;
    double cur_h;
    double vel_stretch;
    double caret_alpha;
    gint64 last_tick_us;
    gint64 last_activity_us;
};

static gboolean animations_enabled(void) {
    GtkSettings *settings = gtk_settings_get_default();
    gboolean enabled = TRUE;
    g_object_get(settings, "gtk-enable-animations", &enabled, NULL);
    return enabled;
}

static gboolean detect_dark_scheme(GtkSettings *settings) {
    /*
     * Read gtk-interface-color-scheme dynamically so binaries compiled on GTK 4.14
     * still honor GTK 4.20+ desktop portal color-scheme changes at runtime.
     */
    if (g_object_class_find_property(G_OBJECT_GET_CLASS(settings), "gtk-interface-color-scheme") != NULL) {
        int scheme = 0;
        g_object_get(settings, "gtk-interface-color-scheme", &scheme, NULL);
        if (scheme == 2) { /* GTK_INTERFACE_COLOR_SCHEME_DARK */
            return TRUE;
        }
        if (scheme == 3) { /* GTK_INTERFACE_COLOR_SCHEME_LIGHT */
            return FALSE;
        }
    }

    gboolean prefer_dark = FALSE;
    g_object_get(settings, "gtk-application-prefer-dark-theme", &prefer_dark, NULL);
    return prefer_dark;
}

static void apply_theme_css(ZenApp *app) {
    GtkSettings *settings = gtk_settings_get_default();
    app->dark = detect_dark_scheme(settings);
    gboolean anim = animations_enabled();

    const char *bg = app->dark ? "#18181b" : "#faf9f6";
    const char *fg = app->dark ? "#e4e4e7" : "#1c1917";
    const char *sel_bg = app->dark ? "#3f3f46" : "#e7e5e4";
    const char *pill_bg = app->dark ? "rgba(39, 39, 42, 0.92)" : "rgba(231, 229, 228, 0.92)";
    const char *pill_border = app->dark ? "rgba(255, 255, 255, 0.08)" : "rgba(0, 0, 0, 0.08)";
    const char *err_bg = app->dark ? "rgba(127, 29, 29, 0.94)" : "rgba(254, 226, 226, 0.96)";
    const char *err_fg = app->dark ? "#fecaca" : "#991b1b";

    const char *theme_trans = anim
        ? "transition: background-color 240ms cubic-bezier(0.25, 1, 0.5, 1), color 240ms cubic-bezier(0.25, 1, 0.5, 1);"
        : "transition: none;";
    const char *canvas_trans = anim
        ? "transition: opacity 180ms cubic-bezier(0.25, 1, 0.5, 1);"
        : "transition: none;";
    const char *enter_state = anim
        ? "opacity: 0;"
        : "opacity: 1;";
    const char *pill_exit_trans = anim
        ? "transition: opacity 130ms cubic-bezier(0.5, 0, 0.75, 0), transform 130ms cubic-bezier(0.5, 0, 0.75, 0);"
        : "transition: opacity 100ms linear;";
    const char *pill_enter_trans = anim
        ? "transition: opacity 180ms cubic-bezier(0.25, 1, 0.5, 1), transform 180ms cubic-bezier(0.25, 1, 0.5, 1);"
        : "transition: opacity 120ms linear;";
    const char *pill_hidden_tf = anim ? "transform: translateY(6px) scale(0.96);" : "transform: none;";
    const char *err_anim = anim
        ? "animation: zen-error-shake 220ms cubic-bezier(0.25, 1, 0.5, 1);"
        : "animation: none;";

    char css_buf[4096];
    snprintf(
        css_buf,
        sizeof(css_buf),
        "@keyframes zen-error-shake {"
        "  0%%   { transform: translateX(0px); }"
        "  25%%  { transform: translateX(-4px); }"
        "  55%%  { transform: translateX(4px); }"
        "  80%%  { transform: translateX(-2px); }"
        "  100%% { transform: translateX(0px); }"
        "}"
        "window, scrolledwindow, textview, textview text {"
        "  background-color: %s;"
        "  color: %s;"
        "  caret-color: transparent;"
        "  %s"
        "}"
        "overlay.zen-canvas {"
        "  opacity: 1;"
        "  %s"
        "}"
        "overlay.zen-canvas.zen-entering {"
        "  %s"
        "}"
        "textview {"
        "  font-family: 'Inter', sans-serif;"
        "}"
        "textview text selection {"
        "  background-color: %s;"
        "  color: %s;"
        "}"
        "scrollbar slider {"
        "  background-color: alpha(%s, 0.22);"
        "  min-width: 6px;"
        "  border-radius: 3px;"
        "}"
        "label.zen-pill {"
        "  background-color: %s;"
        "  color: %s;"
        "  border: 1px solid %s;"
        "  border-radius: 999px;"
        "  padding: 6px 14px;"
        "  font-family: 'Inter', sans-serif;"
        "  font-size: 13px;"
        "  opacity: 0;"
        "  %s"
        "  %s"
        "}"
        "label.zen-pill.zen-pill-visible {"
        "  opacity: 1;"
        "  transform: translateY(0px) scale(1);"
        "  %s"
        "}"
        "label.zen-pill.zen-pill-error {"
        "  background-color: %s;"
        "  color: %s;"
        "  %s"
        "}",
        bg, fg, theme_trans,
        canvas_trans,
        enter_state,
        sel_bg, fg,
        fg,
        pill_bg, fg, pill_border, pill_hidden_tf, pill_exit_trans,
        pill_enter_trans,
        err_bg, err_fg, err_anim
    );

    gtk_css_provider_load_from_string(app->theme_css, css_buf);

    for (GList *l = app->windows; l != NULL; l = l->next) {
        ZenWindow *w = l->data;
        gtk_widget_queue_draw(w->caret_layer);
    }
}

static void apply_window_font(ZenWindow *w) {
    char css_buf[128];
    snprintf(css_buf, sizeof(css_buf), "#zent-view-%u { font-size: %dpx; }", w->id, w->font_px);
    gtk_css_provider_load_from_string(w->font_css, css_buf);

    int line_gap = w->font_px / 3;
    gtk_text_view_set_pixels_inside_wrap(w->view, line_gap);
    gtk_text_view_set_pixels_below_lines(w->view, line_gap);
    gtk_widget_queue_draw(w->caret_layer);
}

static void on_settings_changed(GObject *obj, GParamSpec *pspec, gpointer user_data) {
    (void)obj;
    (void)pspec;
    apply_theme_css(user_data);
}

/* ---------- UTF-8 & file I/O helpers ---------- */

static gboolean validate_utf8_no_nul(const char *buf, gsize len) {
    if (len > 0 && memchr(buf, '\0', len) != NULL) {
        return FALSE;
    }
    return g_utf8_validate(buf, (gssize)len, NULL);
}

static gboolean read_all_fd(int fd, char **out_buf, gsize *out_len, char **out_err) {
    GByteArray *arr = g_byte_array_new();
    unsigned char chunk[8192];

    for (;;) {
        ssize_t n = read(fd, chunk, sizeof(chunk));
        if (n > 0) {
            g_byte_array_append(arr, chunk, (guint)n);
        } else if (n == 0) {
            break;
        } else if (errno == EINTR) {
            continue;
        } else {
            if (out_err) {
                *out_err = g_strdup(g_strerror(errno));
            }
            g_byte_array_unref(arr);
            return FALSE;
        }
    }

    gsize len = arr->len;
    unsigned char nul = '\0';
    g_byte_array_append(arr, &nul, 1);
    *out_buf = (char *)g_byte_array_free(arr, FALSE);
    if (out_len) {
        *out_len = len;
    }
    return TRUE;
}

static char *get_scratchpad_path(void) {
    const char *data_home = g_get_user_data_dir();
    return g_build_filename(data_home, "zent", "scratch.txt", NULL);
}

static char *resolve_target_path(const char *raw_path, const char *cwd) {
    char *joined = g_path_is_absolute(raw_path)
        ? g_strdup(raw_path)
        : g_build_filename(cwd, raw_path, NULL);

    /* Resolve symlinks when the target already exists so atomic rename updates the link target. */
    char resolved[PATH_MAX];
    if (realpath(joined, resolved) != NULL) {
        g_free(joined);
        return g_strdup(resolved);
    }

    char *canon = g_canonicalize_filename(joined, NULL);
    g_free(joined);
    return canon;
}

static gboolean load_utf8_file(const char *path, gboolean allow_missing, char **out_text, char **out_err) {
    *out_text = NULL;

    struct stat st;
    if (stat(path, &st) != 0) {
        if (errno == ENOENT && allow_missing) {
            *out_text = g_strdup("");
            return TRUE;
        }
        *out_err = g_strdup_printf("Cannot open '%s': %s", path, g_strerror(errno));
        return FALSE;
    }

    if (S_ISDIR(st.st_mode)) {
        *out_err = g_strdup_printf("Cannot open '%s': Is a directory", path);
        return FALSE;
    }

    char *contents = NULL;
    gsize len = 0;
    GError *gerr = NULL;
    if (!g_file_get_contents(path, &contents, &len, &gerr)) {
        *out_err = g_strdup_printf("Cannot read '%s': %s", path, gerr->message);
        g_error_free(gerr);
        return FALSE;
    }

    if (!validate_utf8_no_nul(contents, len)) {
        g_free(contents);
        *out_err = g_strdup_printf("Cannot open '%s': File is not valid UTF-8 text", path);
        return FALSE;
    }

    *out_text = contents;
    return TRUE;
}

static gboolean write_all_fd(int fd, const char *data, gsize len) {
    gsize off = 0;
    while (off < len) {
        ssize_t n = write(fd, data + off, len - off);
        if (n > 0) {
            off += (gsize)n;
        } else if (n < 0 && errno == EINTR) {
            continue;
        } else {
            return FALSE;
        }
    }
    return TRUE;
}

static gboolean atomic_save_file(const char *path, gboolean create_parents, const char *text, gsize len, char **out_err) {
    char *dir = g_path_get_dirname(path);

    if (create_parents) {
        if (g_mkdir_with_parents(dir, 0700) != 0) {
            *out_err = g_strdup(g_strerror(errno));
            g_free(dir);
            return FALSE;
        }
    }

    /* Reject writes into a read-only target before creating a temp file next to it. */
    struct stat existing_st;
    gboolean has_existing = (stat(path, &existing_st) == 0);
    if (has_existing) {
        if (S_ISDIR(existing_st.st_mode)) {
            *out_err = g_strdup("Target is a directory");
            g_free(dir);
            return FALSE;
        }
        if (access(path, W_OK) != 0) {
            *out_err = g_strdup(g_strerror(errno));
            g_free(dir);
            return FALSE;
        }
    }

    char *tmp_path = g_build_filename(dir, ".zent-tmp-XXXXXX", NULL);
    g_free(dir);

    int fd = mkstemp(tmp_path);
    if (fd < 0) {
        *out_err = g_strdup(g_strerror(errno));
        g_free(tmp_path);
        return FALSE;
    }

    if (!write_all_fd(fd, text, len)) {
        int saved_errno = errno;
        close(fd);
        unlink(tmp_path);
        *out_err = g_strdup(g_strerror(saved_errno));
        g_free(tmp_path);
        return FALSE;
    }

    if (fsync(fd) != 0) {
        int saved_errno = errno;
        close(fd);
        unlink(tmp_path);
        *out_err = g_strdup(g_strerror(saved_errno));
        g_free(tmp_path);
        return FALSE;
    }

    if (close(fd) != 0) {
        int saved_errno = errno;
        unlink(tmp_path);
        *out_err = g_strdup(g_strerror(saved_errno));
        g_free(tmp_path);
        return FALSE;
    }

    if (has_existing) {
        (void)chmod(tmp_path, existing_st.st_mode & 07777);
    } else {
        (void)chmod(tmp_path, 0644);
    }

    if (rename(tmp_path, path) != 0) {
        int saved_errno = errno;
        unlink(tmp_path);
        *out_err = g_strdup(g_strerror(saved_errno));
        g_free(tmp_path);
        return FALSE;
    }

    g_free(tmp_path);
    return TRUE;
}

/* ---------- Transient feedback pill ---------- */

static gboolean hide_pill_cb(gpointer user_data) {
    ZenWindow *w = user_data;
    w->pill_hide_id = 0;
    gtk_widget_remove_css_class(w->pill, "zen-pill-visible");
    gtk_widget_remove_css_class(w->pill, "zen-pill-error");
    return G_SOURCE_REMOVE;
}

static void show_pill(ZenWindow *w, const char *text, gboolean is_error, guint duration_ms) {
    if (w->pill_hide_id != 0) {
        g_source_remove(w->pill_hide_id);
        w->pill_hide_id = 0;
    }
    gtk_label_set_text(GTK_LABEL(w->pill), text);
    gtk_widget_remove_css_class(w->pill, "zen-pill-error");
    if (is_error) {
        gtk_widget_add_css_class(w->pill, "zen-pill-error");
    }
    gtk_widget_add_css_class(w->pill, "zen-pill-visible");
    w->pill_hide_id = g_timeout_add(duration_ms, hide_pill_cb, w);
}

/* ---------- Persistence state machine ---------- */

static void disarm_force_close(ZenWindow *w) {
    w->force_close_armed = FALSE;
    if (w->force_close_id != 0) {
        g_source_remove(w->force_close_id);
        w->force_close_id = 0;
    }
}

static gboolean force_close_expire_cb(gpointer user_data) {
    ZenWindow *w = user_data;
    w->force_close_id = 0;
    w->force_close_armed = FALSE;
    return G_SOURCE_REMOVE;
}

static gboolean save_window(ZenWindow *w, char **out_err) {
    if (!w->target_path) {
        if (out_err) {
            *out_err = g_strdup("No file path");
        }
        return FALSE;
    }

    GtkTextBuffer *buf = gtk_text_view_get_buffer(w->view);
    GtkTextIter start, end;
    gtk_text_buffer_get_bounds(buf, &start, &end);
    char *text = gtk_text_buffer_get_text(buf, &start, &end, FALSE);
    gsize len = strlen(text);

    char *err = NULL;
    gboolean ok = atomic_save_file(w->target_path, w->is_scratchpad, text, len, &err);
    g_free(text);

    if (ok) {
        w->dirty = FALSE;
        disarm_force_close(w);
        return TRUE;
    }

    if (out_err) {
        *out_err = err;
    } else {
        g_free(err);
    }
    return FALSE;
}

static gboolean autosave_cb(gpointer user_data) {
    ZenWindow *w = user_data;
    w->autosave_id = 0;

    if (!w->dirty || !w->target_path) {
        return G_SOURCE_REMOVE;
    }

    char *err = NULL;
    if (!save_window(w, &err)) {
        char *msg = g_strdup_printf("Save failed: %s", err ? err : "Unknown error");
        show_pill(w, msg, TRUE, FORCE_CLOSE_WINDOW_MS);
        g_free(msg);
        g_free(err);
    }
    return G_SOURCE_REMOVE;
}

static void schedule_autosave(ZenWindow *w) {
    if (!w->target_path) {
        return;
    }
    if (w->autosave_id != 0) {
        g_source_remove(w->autosave_id);
    }
    w->autosave_id = g_timeout_add_seconds(AUTOSAVE_DELAY_SEC, autosave_cb, w);
}

static void on_buffer_changed(GtkTextBuffer *buf, gpointer user_data) {
    (void)buf;
    ZenWindow *w = user_data;
    w->dirty = TRUE;
    disarm_force_close(w);
    schedule_autosave(w);
}

/* ---------- Smooth custom caret overlay ---------- */

static void draw_caret(GtkDrawingArea *area, cairo_t *cr, int width, int height, gpointer user_data) {
    (void)area;
    ZenWindow *w = user_data;

    if (!w->caret_init || !gtk_window_is_active(w->window)) {
        return;
    }

    int wx = 0;
    int wy = 0;
    gtk_text_view_buffer_to_window_coords(
        w->view,
        GTK_TEXT_WINDOW_WIDGET,
        (int)llround(w->cur_x),
        (int)llround(w->cur_y),
        &wx,
        &wy
    );

    graphene_point_t src = GRAPHENE_POINT_INIT((float)wx, (float)wy);
    graphene_point_t dst = GRAPHENE_POINT_INIT((float)wx, (float)wy);
    if (!gtk_widget_compute_point(GTK_WIDGET(w->view), w->caret_layer, &src, &dst)) {
        return;
    }

    double draw_x = dst.x;
    double draw_y = dst.y + 1.0;
    double draw_h = w->cur_h - 2.0;
    if (draw_h < 6.0) {
        draw_h = w->font_px;
    }
    if (draw_y + draw_h < 0 || draw_y > height || draw_x < -16 || draw_x > width + 16) {
        return;
    }

    double caret_w = CARET_BASE_WIDTH + fabs(w->vel_stretch);
    if (w->vel_stretch < 0.0) {
        draw_x += w->vel_stretch;
    }

    double r = w->app->dark ? 0.957 : 0.110;
    double g = w->app->dark ? 0.957 : 0.098;
    double b = w->app->dark ? 0.961 : 0.090;
    double radius = 1.0;

    cairo_save(cr);
    cairo_set_source_rgba(cr, r, g, b, w->caret_alpha);
    cairo_new_sub_path(cr);
    cairo_arc(cr, draw_x + caret_w - radius, draw_y + radius, radius, -G_PI_2, 0);
    cairo_arc(cr, draw_x + caret_w - radius, draw_y + draw_h - radius, radius, 0, G_PI_2);
    cairo_arc(cr, draw_x + radius, draw_y + draw_h - radius, radius, G_PI_2, G_PI);
    cairo_arc(cr, draw_x + radius, draw_y + radius, radius, G_PI, 3.0 * G_PI_2);
    cairo_close_path(cr);
    cairo_fill(cr);
    cairo_restore(cr);
}

static gboolean on_caret_tick(GtkWidget *widget, GdkFrameClock *clock, gpointer user_data) {
    (void)widget;
    ZenWindow *w = user_data;

    if (!gtk_window_is_active(w->window)) {
        w->last_tick_us = 0;
        return G_SOURCE_CONTINUE;
    }

    gint64 now_us = gdk_frame_clock_get_frame_time(clock);
    double dt = 0.016;
    if (w->last_tick_us > 0 && now_us > w->last_tick_us) {
        dt = (double)(now_us - w->last_tick_us) / 1000000.0;
        if (dt > 0.05) {
            dt = 0.05;
        }
    }
    w->last_tick_us = now_us;

    GdkRectangle target = {0};
    gtk_text_view_get_cursor_locations(w->view, NULL, &target, NULL);

    gboolean anim = animations_enabled();
    if (!w->caret_init) {
        /* Wait for GtkTextView's first Pango layout pass so initial caret never jumps. */
        if (target.height <= 0) {
            return G_SOURCE_CONTINUE;
        }
        w->cur_x = target.x;
        w->cur_y = target.y;
        w->cur_h = (double)target.height;
        w->vel_stretch = 0.0;
        w->caret_alpha = 1.0;
        w->last_activity_us = now_us;
        w->caret_init = TRUE;
        gtk_widget_queue_draw(w->caret_layer);
        return G_SOURCE_CONTINUE;
    }

    double target_h = target.height > 0 ? (double)target.height : w->cur_h;

    double dx = (double)target.x - w->cur_x;
    double dy = (double)target.y - w->cur_y;
    double dh = target_h - w->cur_h;
    gboolean moving = (fabs(dx) > 0.25 || fabs(dy) > 0.25 || fabs(dh) > 0.25);

    if (!anim) {
        if (moving || w->caret_alpha != 1.0 || w->vel_stretch != 0.0) {
            w->cur_x = target.x;
            w->cur_y = target.y;
            w->cur_h = target_h;
            w->vel_stretch = 0.0;
            w->caret_alpha = 1.0;
            gtk_widget_queue_draw(w->caret_layer);
        }
        return G_SOURCE_CONTINUE;
    }

    if (moving) {
        double alpha = 1.0 - exp(-dt / CARET_TAU_SEC);
        double step_x = dx * alpha;
        w->cur_x += step_x;
        w->cur_y += dy * alpha;
        w->cur_h += dh * alpha;

        double stretch = step_x * 0.35;
        if (stretch > CARET_MAX_STRETCH) stretch = CARET_MAX_STRETCH;
        if (stretch < -CARET_MAX_STRETCH) stretch = -CARET_MAX_STRETCH;
        w->vel_stretch = stretch;
        w->caret_alpha = 1.0;
        w->last_activity_us = now_us;
        gtk_widget_queue_draw(w->caret_layer);
        return G_SOURCE_CONTINUE;
    }

    w->cur_x = target.x;
    w->cur_y = target.y;
    w->cur_h = target_h;
    w->vel_stretch = 0.0;

    gint64 idle_us = now_us - w->last_activity_us;
    if (idle_us > BREATHE_DELAY_US) {
        double phase = (double)(idle_us - BREATHE_DELAY_US) / 1100000.0;
        w->caret_alpha = 0.625 + 0.375 * cos(phase * 2.0 * G_PI);
        gtk_widget_queue_draw(w->caret_layer);
    } else if (w->caret_alpha != 1.0) {
        w->caret_alpha = 1.0;
        gtk_widget_queue_draw(w->caret_layer);
    }

    return G_SOURCE_CONTINUE;
}

static void on_cursor_activity(GObject *obj, GParamSpec *pspec, gpointer user_data) {
    (void)obj;
    (void)pspec;
    ZenWindow *w = user_data;
    w->last_activity_us = g_get_monotonic_time();
    w->caret_alpha = 1.0;
    gtk_widget_queue_draw(w->caret_layer);
}

static void on_scroll_changed(GtkAdjustment *adj, gpointer user_data) {
    (void)adj;
    ZenWindow *w = user_data;
    gtk_widget_queue_draw(w->caret_layer);
}

static void on_window_active_changed(GObject *obj, GParamSpec *pspec, gpointer user_data) {
    (void)obj;
    (void)pspec;
    ZenWindow *w = user_data;
    if (gtk_window_is_active(w->window)) {
        w->last_activity_us = g_get_monotonic_time();
        w->caret_alpha = 1.0;
    }
    gtk_widget_queue_draw(w->caret_layer);
}

static gboolean finish_canvas_reveal(gpointer user_data) {
    ZenWindow *w = user_data;
    w->reveal_id = 0;
    gtk_widget_remove_css_class(w->overlay, "zen-entering");
    return G_SOURCE_REMOVE;
}

/* ---------- Input controllers & window lifecycle ---------- */

static void on_secondary_click(GtkGestureClick *gesture, int n_press, double x, double y, gpointer user_data) {
    (void)n_press;
    (void)x;
    (void)y;
    (void)user_data;
    /* Suppress GtkTextView's built-in right-click popup menu. */
    gtk_gesture_set_state(GTK_GESTURE(gesture), GTK_EVENT_SEQUENCE_CLAIMED);
}

static gboolean on_key_pressed(
    GtkEventControllerKey *controller,
    guint keyval,
    guint keycode,
    GdkModifierType state,
    gpointer user_data
) {
    (void)controller;
    (void)keycode;
    ZenWindow *w = user_data;
    GdkModifierType mods = state & gtk_accelerator_get_default_mod_mask();

    if (keyval == GDK_KEY_Menu || (keyval == GDK_KEY_F10 && (mods & GDK_SHIFT_MASK))) {
        return TRUE;
    }

    if (keyval == GDK_KEY_Escape && mods == 0) {
        GtkTextBuffer *buf = gtk_text_view_get_buffer(w->view);
        if (gtk_text_buffer_get_has_selection(buf)) {
            GtkTextIter insert;
            gtk_text_buffer_get_iter_at_mark(buf, &insert, gtk_text_buffer_get_insert(buf));
            gtk_text_buffer_place_cursor(buf, &insert);
            return TRUE;
        }
        return FALSE;
    }

    if ((mods & GDK_CONTROL_MASK) && !(mods & GDK_ALT_MASK)) {
        if (keyval == GDK_KEY_q || keyval == GDK_KEY_Q || keyval == GDK_KEY_w || keyval == GDK_KEY_W) {
            gtk_window_close(w->window);
            return TRUE;
        }

        if (keyval == GDK_KEY_s || keyval == GDK_KEY_S) {
            if (w->autosave_id != 0) {
                g_source_remove(w->autosave_id);
                w->autosave_id = 0;
            }
            if (!w->target_path) {
                show_pill(w, "No file path", FALSE, 1600);
                return TRUE;
            }
            char *err = NULL;
            if (save_window(w, &err)) {
                show_pill(w, "Saved", FALSE, 1400);
            } else {
                char *msg = g_strdup_printf("Save failed: %s", err ? err : "Unknown error");
                show_pill(w, msg, TRUE, FORCE_CLOSE_WINDOW_MS);
                g_free(msg);
                g_free(err);
            }
            return TRUE;
        }

        char label[32];
        if (keyval == GDK_KEY_plus || keyval == GDK_KEY_equal || keyval == GDK_KEY_KP_Add) {
            if (w->font_px < MAX_FONT_PX) {
                w->font_px += 2;
                apply_window_font(w);
            }
            snprintf(label, sizeof(label), "%dpx", w->font_px);
            show_pill(w, label, FALSE, 1200);
            return TRUE;
        }
        if (keyval == GDK_KEY_minus || keyval == GDK_KEY_KP_Subtract) {
            if (w->font_px > MIN_FONT_PX) {
                w->font_px -= 2;
                apply_window_font(w);
            }
            snprintf(label, sizeof(label), "%dpx", w->font_px);
            show_pill(w, label, FALSE, 1200);
            return TRUE;
        }
        if (keyval == GDK_KEY_0 || keyval == GDK_KEY_KP_0) {
            w->font_px = DEFAULT_FONT_PX;
            apply_window_font(w);
            snprintf(label, sizeof(label), "%dpx", w->font_px);
            show_pill(w, label, FALSE, 1200);
            return TRUE;
        }
    }

    return FALSE;
}

static gboolean on_close_request(GtkWindow *window, gpointer user_data) {
    (void)window;
    ZenWindow *w = user_data;

    if (w->autosave_id != 0) {
        g_source_remove(w->autosave_id);
        w->autosave_id = 0;
    }

    if (!w->dirty || !w->target_path) {
        return FALSE;
    }

    if (w->force_close_armed) {
        return FALSE;
    }

    char *err = NULL;
    if (save_window(w, &err)) {
        return FALSE;
    }

    w->force_close_armed = TRUE;
    if (w->force_close_id != 0) {
        g_source_remove(w->force_close_id);
    }
    if (w->reveal_id != 0) {
        g_source_remove(w->reveal_id);
    }
    w->force_close_id = g_timeout_add(FORCE_CLOSE_WINDOW_MS, force_close_expire_cb, w);

    char *msg = g_strdup_printf(
        "Save failed: %s. Close again to discard.",
        err ? err : "Unknown error"
    );
    show_pill(w, msg, TRUE, FORCE_CLOSE_WINDOW_MS);
    g_free(msg);
    g_free(err);
    return TRUE;
}

static void on_window_destroy(GtkWidget *widget, gpointer user_data) {
    (void)widget;
    ZenWindow *w = user_data;

    if (w->autosave_id != 0) {
        g_source_remove(w->autosave_id);
    }
    if (w->pill_hide_id != 0) {
        g_source_remove(w->pill_hide_id);
    }
    if (w->force_close_id != 0) {
        g_source_remove(w->force_close_id);
    }
    if (w->reveal_id != 0) {
        g_source_remove(w->reveal_id);
    }
    if (w->font_css) {
        gtk_style_context_remove_provider_for_display(
            gdk_display_get_default(),
            GTK_STYLE_PROVIDER(w->font_css)
        );
        g_object_unref(w->font_css);
    }

    w->app->windows = g_list_remove(w->app->windows, w);
    g_free(w->target_path);
    g_free(w);
}

/* ---------- Window creation & routing ---------- */

static ZenWindow *find_existing_window(ZenApp *app, gboolean scratchpad, const char *path) {
    for (GList *l = app->windows; l != NULL; l = l->next) {
        ZenWindow *w = l->data;
        if (scratchpad && w->is_scratchpad) {
            return w;
        }
        if (!scratchpad && path && w->target_path && strcmp(w->target_path, path) == 0) {
            return w;
        }
    }
    return NULL;
}

static ZenWindow *create_editor_window(
    ZenApp *app,
    const char *target_path,
    gboolean is_scratchpad,
    const char *initial_text,
    gboolean start_dirty
) {
    ZenWindow *w = g_new0(ZenWindow, 1);
    w->app = app;
    w->id = ++app->next_win_id;
    w->target_path = g_strdup(target_path);
    w->is_scratchpad = is_scratchpad;
    w->dirty = start_dirty;
    w->font_px = DEFAULT_FONT_PX;
    w->caret_alpha = 1.0;

    GtkWidget *win = gtk_application_window_new(app->gtk_app);
    w->window = GTK_WINDOW(win);
    gtk_window_set_title(w->window, "zent");
    gtk_window_set_default_size(w->window, 960, 680);
    gtk_window_set_decorated(w->window, FALSE);

    GtkWidget *overlay = gtk_overlay_new();
    w->overlay = overlay;
    gtk_widget_add_css_class(overlay, "zen-canvas");
    gtk_widget_add_css_class(overlay, "zen-entering");

    GtkWidget *scrolled = gtk_scrolled_window_new();
    w->scrolled = scrolled;
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scrolled), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_overlay_scrolling(GTK_SCROLLED_WINDOW(scrolled), TRUE);

    GtkWidget *view = gtk_text_view_new();
    w->view = GTK_TEXT_VIEW(view);
    char view_name[32];
    snprintf(view_name, sizeof(view_name), "zent-view-%u", w->id);
    gtk_widget_set_name(view, view_name);
    gtk_text_view_set_wrap_mode(w->view, GTK_WRAP_WORD_CHAR);
    gtk_text_view_set_accepts_tab(w->view, TRUE);
    gtk_text_view_set_extra_menu(w->view, NULL);
    gtk_text_view_set_left_margin(w->view, SIDE_MARGIN);
    gtk_text_view_set_right_margin(w->view, SIDE_MARGIN);
    gtk_text_view_set_top_margin(w->view, TOP_MARGIN);
    gtk_text_view_set_bottom_margin(w->view, BOTTOM_MARGIN);

    GtkTextBuffer *buf = gtk_text_view_get_buffer(w->view);
    gtk_text_buffer_set_enable_undo(buf, FALSE);
    if (initial_text && *initial_text) {
        gtk_text_buffer_set_text(buf, initial_text, -1);
    }
    GtkTextIter end;
    gtk_text_buffer_get_end_iter(buf, &end);
    gtk_text_buffer_place_cursor(buf, &end);
    /* Enable undo after initial load so Ctrl+Z never wipes the opened file. */
    gtk_text_buffer_set_enable_undo(buf, TRUE);

    g_signal_connect(buf, "changed", G_CALLBACK(on_buffer_changed), w);
    g_signal_connect(buf, "notify::cursor-position", G_CALLBACK(on_cursor_activity), w);

    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scrolled), view);
    gtk_overlay_set_child(GTK_OVERLAY(overlay), scrolled);

    GtkAdjustment *vadj = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(scrolled));
    GtkAdjustment *hadj = gtk_scrolled_window_get_hadjustment(GTK_SCROLLED_WINDOW(scrolled));
    if (vadj) g_signal_connect(vadj, "value-changed", G_CALLBACK(on_scroll_changed), w);
    if (hadj) g_signal_connect(hadj, "value-changed", G_CALLBACK(on_scroll_changed), w);

    GtkWidget *caret_layer = gtk_drawing_area_new();
    w->caret_layer = caret_layer;
    gtk_widget_set_can_target(caret_layer, FALSE);
    gtk_widget_set_focusable(caret_layer, FALSE);
    gtk_widget_set_halign(caret_layer, GTK_ALIGN_FILL);
    gtk_widget_set_valign(caret_layer, GTK_ALIGN_FILL);
    gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(caret_layer), draw_caret, w, NULL);
    gtk_overlay_add_overlay(GTK_OVERLAY(overlay), caret_layer);

    GtkWidget *pill = gtk_label_new("");
    w->pill = pill;
    gtk_widget_add_css_class(pill, "zen-pill");
    gtk_widget_set_can_target(pill, FALSE);
    gtk_widget_set_focusable(pill, FALSE);
    gtk_widget_set_halign(pill, GTK_ALIGN_END);
    gtk_widget_set_valign(pill, GTK_ALIGN_END);
    gtk_widget_set_margin_end(pill, 20);
    gtk_widget_set_margin_bottom(pill, 20);
    gtk_overlay_add_overlay(GTK_OVERLAY(overlay), pill);

    gtk_window_set_child(w->window, overlay);

    w->font_css = gtk_css_provider_new();
    gtk_style_context_add_provider_for_display(
        gdk_display_get_default(),
        GTK_STYLE_PROVIDER(w->font_css),
        GTK_STYLE_PROVIDER_PRIORITY_APPLICATION + 1
    );
    apply_window_font(w);

    GtkGesture *rclick = gtk_gesture_click_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(rclick), GDK_BUTTON_SECONDARY);
    gtk_event_controller_set_propagation_phase(GTK_EVENT_CONTROLLER(rclick), GTK_PHASE_CAPTURE);
    g_signal_connect(rclick, "pressed", G_CALLBACK(on_secondary_click), w);
    gtk_widget_add_controller(view, GTK_EVENT_CONTROLLER(rclick));

    GtkEventController *keys = gtk_event_controller_key_new();
    gtk_event_controller_set_propagation_phase(keys, GTK_PHASE_CAPTURE);
    g_signal_connect(keys, "key-pressed", G_CALLBACK(on_key_pressed), w);
    gtk_widget_add_controller(win, keys);

    g_signal_connect(win, "close-request", G_CALLBACK(on_close_request), w);
    g_signal_connect(win, "destroy", G_CALLBACK(on_window_destroy), w);
    g_signal_connect(win, "notify::is-active", G_CALLBACK(on_window_active_changed), w);

    gtk_widget_add_tick_callback(caret_layer, on_caret_tick, w, NULL);

    app->windows = g_list_append(app->windows, w);

    gtk_window_present(w->window);
    gtk_widget_grab_focus(view);
    w->reveal_id = g_idle_add(finish_canvas_reveal, w);

    if (start_dirty && w->target_path) {
        schedule_autosave(w);
    }

    return w;
}

/* ---------- GtkApplication callbacks ---------- */

static void on_startup(GApplication *gapp, gpointer user_data) {
    (void)gapp;
    ZenApp *app = user_data;

    app->theme_css = gtk_css_provider_new();
    gtk_style_context_add_provider_for_display(
        gdk_display_get_default(),
        GTK_STYLE_PROVIDER(app->theme_css),
        GTK_STYLE_PROVIDER_PRIORITY_APPLICATION
    );
    apply_theme_css(app);

    GtkSettings *settings = gtk_settings_get_default();
    if (g_object_class_find_property(G_OBJECT_GET_CLASS(settings), "gtk-interface-color-scheme") != NULL) {
        g_signal_connect(settings, "notify::gtk-interface-color-scheme", G_CALLBACK(on_settings_changed), app);
    }
    g_signal_connect(settings, "notify::gtk-application-prefer-dark-theme", G_CALLBACK(on_settings_changed), app);
    g_signal_connect(settings, "notify::gtk-enable-animations", G_CALLBACK(on_settings_changed), app);
}

static void on_activate(GApplication *gapp, gpointer user_data) {
    (void)gapp;
    ZenApp *app = user_data;

    if (app->has_stdin) {
        create_editor_window(
            app,
            app->stdin_target_path,
            FALSE,
            app->stdin_text ? app->stdin_text : "",
            app->stdin_target_path != NULL
        );
        return;
    }

    ZenWindow *existing = find_existing_window(app, TRUE, NULL);
    if (existing) {
        gtk_window_present(existing->window);
        return;
    }

    char *scratch_path = get_scratchpad_path();
    char *text = NULL;
    char *err = NULL;
    if (!load_utf8_file(scratch_path, TRUE, &text, &err)) {
        fprintf(stderr, "zent: %s\n", err);
        g_free(err);
        g_free(scratch_path);
        return;
    }

    create_editor_window(app, scratch_path, TRUE, text, FALSE);
    g_free(text);
    g_free(scratch_path);
}

static int on_command_line(GApplication *gapp, GApplicationCommandLine *cmdline, gpointer user_data) {
    (void)gapp;
    ZenApp *app = user_data;

    int argc = 0;
    char **argv = g_application_command_line_get_arguments(cmdline, &argc);

    if (argc > 2) {
        g_application_command_line_printerr(cmdline, "Usage: zent [FILE]\n");
        g_strfreev(argv);
        return 1;
    }

    if (argc == 2 && (strcmp(argv[1], "-h") == 0 || strcmp(argv[1], "--help") == 0)) {
        g_application_command_line_print(
            cmdline,
            "Usage: zent [FILE]\n\n"
            "Distraction-free Wayland text editor.\n"
            "  zent            Open persistent scratchpad\n"
            "  zent FILE       Open or create UTF-8 file\n"
            "  cmd | zent      Open piped UTF-8 text\n"
        );
        g_strfreev(argv);
        return 0;
    }

    if (argc == 1) {
        ZenWindow *existing = find_existing_window(app, TRUE, NULL);
        if (existing) {
            gtk_window_present(existing->window);
            g_strfreev(argv);
            return 0;
        }

        char *scratch_path = get_scratchpad_path();
        char *text = NULL;
        char *err = NULL;
        if (!load_utf8_file(scratch_path, TRUE, &text, &err)) {
            g_application_command_line_printerr(cmdline, "zent: %s\n", err);
            g_free(err);
            g_free(scratch_path);
            g_strfreev(argv);
            return 1;
        }

        create_editor_window(app, scratch_path, TRUE, text, FALSE);
        g_free(text);
        g_free(scratch_path);
        g_strfreev(argv);
        return 0;
    }

    const char *cwd = g_application_command_line_get_cwd(cmdline);
    char *target_path = resolve_target_path(argv[1], cwd ? cwd : ".");

    ZenWindow *existing = find_existing_window(app, FALSE, target_path);
    if (existing) {
        gtk_window_present(existing->window);
        g_free(target_path);
        g_strfreev(argv);
        return 0;
    }

    char *text = NULL;
    char *err = NULL;
    if (!load_utf8_file(target_path, TRUE, &text, &err)) {
        g_application_command_line_printerr(cmdline, "zent: %s\n", err);
        g_free(err);
        g_free(target_path);
        g_strfreev(argv);
        return 1;
    }

    create_editor_window(app, target_path, FALSE, text, FALSE);
    g_free(text);
    g_free(target_path);
    g_strfreev(argv);
    return 0;
}

int main(int argc, char **argv) {
    /* Handle --help locally before connecting to display or D-Bus. */
    if (argc == 2 && (strcmp(argv[1], "-h") == 0 || strcmp(argv[1], "--help") == 0)) {
        printf(
            "Usage: zent [FILE]\n\n"
            "Distraction-free Wayland text editor.\n"
            "  zent            Open persistent scratchpad\n"
            "  zent FILE       Open or create UTF-8 file\n"
            "  cmd | zent      Open piped UTF-8 text\n"
        );
        return 0;
    }
    if (argc > 2) {
        fprintf(stderr, "Usage: zent [FILE]\n");
        return 1;
    }

    ZenApp app = {0};

    /* Detect real piped/redirected stdin while treating /dev/null (launchers/keybinds) as normal launch. */
    struct stat stdin_st;
    gboolean piped_stdin = (fstat(STDIN_FILENO, &stdin_st) == 0)
        && (S_ISFIFO(stdin_st.st_mode) || S_ISREG(stdin_st.st_mode));

    /* Piped stdin runs as a local non-unique instance to avoid D-Bus payload limits. */
    if (piped_stdin) {
        char *buf = NULL;
        gsize len = 0;
        char *err = NULL;
        if (!read_all_fd(STDIN_FILENO, &buf, &len, &err)) {
            fprintf(stderr, "zent: Cannot read stdin: %s\n", err);
            g_free(err);
            return 1;
        }
        if (!validate_utf8_no_nul(buf, len)) {
            fprintf(stderr, "zent: Stdin is not valid UTF-8 text\n");
            g_free(buf);
            return 1;
        }

        app.has_stdin = TRUE;
        app.stdin_text = buf;
        if (argc == 2) {
            char *cwd = g_get_current_dir();
            app.stdin_target_path = resolve_target_path(argv[1], cwd);
            g_free(cwd);
        }

        app.gtk_app = gtk_application_new(APP_ID, G_APPLICATION_NON_UNIQUE);
        g_signal_connect(app.gtk_app, "startup", G_CALLBACK(on_startup), &app);
        g_signal_connect(app.gtk_app, "activate", G_CALLBACK(on_activate), &app);

        char *empty_argv[] = { argv[0], NULL };
        int status = g_application_run(G_APPLICATION(app.gtk_app), 1, empty_argv);

        if (app.theme_css) {
            g_object_unref(app.theme_css);
        }
        g_object_unref(app.gtk_app);
        g_free(app.stdin_text);
        g_free(app.stdin_target_path);
        return status;
    }

    app.gtk_app = gtk_application_new(APP_ID, G_APPLICATION_HANDLES_COMMAND_LINE);
    g_signal_connect(app.gtk_app, "startup", G_CALLBACK(on_startup), &app);
    g_signal_connect(app.gtk_app, "activate", G_CALLBACK(on_activate), &app);
    g_signal_connect(app.gtk_app, "command-line", G_CALLBACK(on_command_line), &app);

    int status = g_application_run(G_APPLICATION(app.gtk_app), argc, argv);

    if (app.theme_css) {
        g_object_unref(app.theme_css);
    }
    g_object_unref(app.gtk_app);
    return status;
}

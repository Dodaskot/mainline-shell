/* SPDX-License-Identifier: MIT
 * Touch keyboard for a focused application in the dedicated Wayland session.
 */
#define _GNU_SOURCE
#include <fontconfig/fontconfig.h>
#include <gdk/gdkwayland.h>
#include <gtk/gtk.h>
#include <gtk-layer-shell.h>
#include <glib-unix.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include <wayland-client.h>
#include <xkbcommon/xkbcommon.h>
#include <xkbcommon/xkbcommon-keysyms.h>
#include "keyboard_rows.h"
#include "virtual-keyboard-client.h"

typedef struct {
    struct wl_display *display;
    struct zwp_virtual_keyboard_manager_v1 *manager;
    struct zwp_virtual_keyboard_v1 *input;
    struct xkb_keymap *keymap;
    GtkWidget *rows;
    const char *layout_file;
    GtkCssProvider *style;
    guint repeat;
    gboolean shift, symbols, ukrainian, direct, luma, repeating, erased;
} Keyboard;

static void global(void *data, struct wl_registry *registry, uint32_t name,
                   const char *interface, uint32_t version) {
    (void)version;
    Keyboard *keyboard = data;
    if (!strcmp(interface, zwp_virtual_keyboard_manager_v1_interface.name))
        keyboard->manager = wl_registry_bind(registry, name, &zwp_virtual_keyboard_manager_v1_interface, 1);
}
static void removed(void *data, struct wl_registry *registry, uint32_t name) {
    (void)data; (void)registry; (void)name;
}
static const struct wl_registry_listener registry_listener = {.global = global, .global_remove = removed};

static gboolean configure_input(Keyboard *keyboard, GdkDisplay *display) {
    keyboard->display = gdk_wayland_display_get_wl_display(display);
    struct wl_registry *registry = wl_display_get_registry(keyboard->display);
    wl_registry_add_listener(registry, &registry_listener, keyboard);
    int status = wl_display_roundtrip(keyboard->display);
    wl_registry_destroy(registry);
    GdkSeat *seat = gdk_display_get_default_seat(display);
    if (status < 0 || !keyboard->manager || !seat) return FALSE;
    keyboard->input = zwp_virtual_keyboard_manager_v1_create_virtual_keyboard(
        keyboard->manager, gdk_wayland_seat_get_wl_seat(seat));
    struct xkb_context *context = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
    if (!context) return FALSE;
    const struct xkb_rule_names rules = {.rules="evdev", .model="pc105", .layout="us,ua", .options=""};
    keyboard->keymap = xkb_keymap_new_from_names(context, &rules, XKB_KEYMAP_COMPILE_NO_FLAGS);
    xkb_context_unref(context);
    if (!keyboard->keymap) return FALSE;
    char *text = xkb_keymap_get_as_string(keyboard->keymap, XKB_KEYMAP_FORMAT_TEXT_V1);
    if (!text) return FALSE;
    size_t size = strlen(text) + 1;
    int fd = memfd_create("mainline-keymap", MFD_CLOEXEC);
    gboolean ready = fd >= 0 && write(fd, text, size) == (ssize_t)size;
    free(text);
    if (ready) {
        zwp_virtual_keyboard_v1_keymap(keyboard->input, WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1, fd, size);
        ready = wl_display_roundtrip(keyboard->display) >= 0;
    }
    if (fd >= 0) close(fd);
    return ready;
}

static void send_symbol(Keyboard *keyboard, xkb_keysym_t target) {
    struct xkb_keymap *map = keyboard->keymap;
    for (xkb_keycode_t code=xkb_keymap_min_keycode(map); code<=xkb_keymap_max_keycode(map); code++) {
        for (xkb_layout_index_t group=0; group<xkb_keymap_num_layouts_for_key(map,code); group++) {
            for (xkb_level_index_t level=0; level<xkb_keymap_num_levels_for_key(map,code,group); level++) {
                const xkb_keysym_t *syms;
                if (xkb_keymap_key_get_syms_by_level(map,code,group,level,&syms)!=1 || syms[0]!=target) continue;
                xkb_mod_mask_t modifiers = 0;
                if (level && !xkb_keymap_key_get_mods_for_level(map,code,group,level,&modifiers,1)) continue;
                uint32_t now = (uint32_t)(g_get_monotonic_time()/1000);
                zwp_virtual_keyboard_v1_modifiers(keyboard->input,modifiers,0,0,group);
                zwp_virtual_keyboard_v1_key(keyboard->input,now,code-8,WL_KEYBOARD_KEY_STATE_PRESSED);
                zwp_virtual_keyboard_v1_key(keyboard->input,now,code-8,WL_KEYBOARD_KEY_STATE_RELEASED);
                zwp_virtual_keyboard_v1_modifiers(keyboard->input,0,0,0,0);
                wl_display_flush(keyboard->display);
                return;
            }
        }
    }
}

static const char *mobile_layout_file(void) {
    const char *path = g_getenv("MAINLINE_SHELL_OSK_LAYOUT_FILE");
    if (g_strcmp0(g_getenv("MAINLINE_SHELL_SESSION_PROFILE"), "mobile") ||
        g_strcmp0(g_getenv("MAINLINE_SHELL_DIRECT"), "1") ||
        !path || !g_path_is_absolute(path)) return NULL;
    return path;
}

static void save_layout(const Keyboard *keyboard) {
    if (!keyboard->layout_file) return;
    const char *layout = keyboard->ukrainian ? "uk" : "en";
    g_autoptr(GError) error = NULL;
    if (!g_file_set_contents_full(keyboard->layout_file, layout, 2,
                                 G_FILE_SET_CONTENTS_CONSISTENT, 0600, &error))
        g_warning("Could not save the mobile keyboard layout: %s", error->message);
}

/* The Recovery's keyboard, as the phone shell draws it on its own pages (mobile_draw_keyboard): five rows of one
   height; Shift, the last letters and a wide Delete share the fourth; the layout, the symbols, a wide Space, the
   full stop and Enter the fifth, in the Recovery's shares of the row. A held Delete repeats. */
enum { KEY_SHARE = 664, REPEAT_DELAY_MS = 450, REPEAT_MS = 70 };

static void build_rows(Keyboard *keyboard);
static void press(GtkButton *button, gpointer data) {
    Keyboard *keyboard = data;
    const char *role = g_object_get_data(G_OBJECT(button), "role");
    const char *label = gtk_button_get_label(button);
    if (!g_strcmp0(role, "shift")) keyboard->shift = !keyboard->shift;
    else if (!g_strcmp0(role, "symbols")) keyboard->symbols = !keyboard->symbols;
    else if (!g_strcmp0(role, "layout")) {
        keyboard->ukrainian = !keyboard->ukrainian;
        keyboard->symbols = FALSE;
        save_layout(keyboard);
    } else {
        xkb_keysym_t sym = !g_strcmp0(role, "space") ? XKB_KEY_space :
                           !g_strcmp0(role, "enter") ? XKB_KEY_Return :
                           !g_strcmp0(role, "erase") ? XKB_KEY_BackSpace : xkb_utf32_to_keysym(g_utf8_get_char(label));
        send_symbol(keyboard,sym);
        return;
    }
    build_rows(keyboard);
}
static gboolean erase_again(gpointer data) {
    Keyboard *keyboard = data;
    send_symbol(keyboard, XKB_KEY_BackSpace);
    keyboard->erased = TRUE;
    if (!keyboard->repeating) {
        keyboard->repeating = TRUE;
        keyboard->repeat = g_timeout_add(REPEAT_MS, erase_again, keyboard);
        return G_SOURCE_REMOVE;
    }
    return G_SOURCE_CONTINUE;
}
static void erase_down(GtkButton *button, gpointer data) {
    (void)button;
    Keyboard *keyboard = data;
    if (keyboard->repeat) g_source_remove(keyboard->repeat);
    keyboard->repeating = keyboard->erased = FALSE;
    keyboard->repeat = g_timeout_add(REPEAT_DELAY_MS, erase_again, keyboard);
}
static void erase_up(GtkButton *button, gpointer data) {
    (void)button;
    Keyboard *keyboard = data;
    if (keyboard->repeat) g_source_remove(keyboard->repeat);
    keyboard->repeat = 0;
}
/* A Delete that repeated has done its work: the lift after it erases nothing more. */
static void erase_clicked(GtkButton *button, gpointer data) {
    Keyboard *keyboard = data;
    if (keyboard->erased) { keyboard->erased = FALSE; return; }
    press(button, data);
}
static int output_width(void) {
    GdkDisplay *display = gdk_display_get_default();
    GdkMonitor *monitor = gdk_display_get_primary_monitor(display);
    if (!monitor) monitor = gdk_display_get_monitor(display,0);
    GdkRectangle geometry = {0,0,360,720};
    if (monitor) gdk_monitor_get_geometry(monitor,&geometry);
    return geometry.width;
}
static GtkWidget *add_row(GtkWidget *rows, gboolean equal) {
    GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL,0);
    gtk_box_set_homogeneous(GTK_BOX(row),equal);
    gtk_box_pack_start(GTK_BOX(rows),row,TRUE,TRUE,0);
    return row;
}
/* WIDTH is the key's share of the row in pixels; none lets it take what the others leave. */
static GtkWidget *add_key(GtkWidget *row, int width, const char *label, const char *role, Keyboard *keyboard) {
    GtkWidget *button = gtk_button_new_with_label(label);
    /* a word that does not fit a narrow key is cut, never the row */
    gtk_label_set_ellipsize(GTK_LABEL(gtk_bin_get_child(GTK_BIN(button))), PANGO_ELLIPSIZE_END);
    gtk_widget_set_can_focus(button,FALSE);
    if (role) {
        g_object_set_data(G_OBJECT(button), "role", (gpointer)role);
        gtk_style_context_add_class(gtk_widget_get_style_context(button), role);
    }
    if (width > 0) gtk_widget_set_size_request(button, width, -1);
    gtk_box_pack_start(GTK_BOX(row),button,width <= 0,TRUE,0);
    if (!g_strcmp0(role, "erase")) {
        g_signal_connect(button,"pressed",G_CALLBACK(erase_down),keyboard);
        g_signal_connect(button,"released",G_CALLBACK(erase_up),keyboard);
        g_signal_connect(button,"clicked",G_CALLBACK(erase_clicked),keyboard);
    } else g_signal_connect(button,"clicked",G_CALLBACK(press),keyboard);
    return button;
}
static void add_letters(GtkWidget *row, const char *letters, Keyboard *keyboard) {
    for (const char *cp=letters; *cp; cp=g_utf8_next_char(cp)) {
        gunichar symbol = g_utf8_get_char(cp);
        char label[8] = {0};
        g_unichar_to_utf8(keyboard->shift && !keyboard->symbols ? g_unichar_toupper(symbol) : symbol,label);
        add_key(row, 0, label, NULL, keyboard);
    }
}
static void build_rows(Keyboard *keyboard) {
    if (keyboard->repeat) { g_source_remove(keyboard->repeat); keyboard->repeat = 0; }
    GList *children = gtk_container_get_children(GTK_CONTAINER(keyboard->rows));
    for (GList *item=children; item; item=item->next) gtk_widget_destroy(item->data);
    g_list_free(children);
    const char *rows[4];
    keyboard_layout_rows(rows,keyboard->symbols,keyboard->ukrainian,true);
    for (unsigned int i=0; i<3; i++) add_letters(add_row(keyboard->rows, TRUE), rows[i], keyboard);
    /* the Recovery's row is 664 points; each key's margins are part of its share */
    int inner = output_width() - 10;
    /* Shift, the last letters, Delete: 74, 474 and 102 points */
    GtkWidget *row = add_row(keyboard->rows, FALSE);
    GtkWidget *shift = add_key(row, inner * 77 / KEY_SHARE, keyboard->shift ? "ABC" : "Shift", "shift", keyboard);
    if (keyboard->shift) gtk_style_context_add_class(gtk_widget_get_style_context(shift), "lit");
    GtkWidget *letters = gtk_box_new(GTK_ORIENTATION_HORIZONTAL,0);
    gtk_box_set_homogeneous(GTK_BOX(letters),TRUE);
    gtk_box_pack_start(GTK_BOX(row),letters,TRUE,TRUE,0);
    add_letters(letters, rows[3], keyboard);
    add_key(row, inner * 105 / KEY_SHARE, "⌫", "erase", keyboard);
    /* the layout, the symbols, Space, the full stop, Enter: 88, 80, 292, 72 and 108 points */
    row = add_row(keyboard->rows, FALSE);
    gtk_widget_set_name(row, "mainline-keyboard-actions");
    add_key(row, inner * 91 / KEY_SHARE, keyboard->ukrainian ? "UK" : "EN", "layout", keyboard);
    add_key(row, inner * 83 / KEY_SHARE, keyboard->symbols ? "abc" : "#+=", "symbols", keyboard);
    add_key(row, 0, "Space", "space", keyboard);
    add_key(row, inner * 78 / KEY_SHARE, ".", NULL, keyboard);
    add_key(row, inner * 111 / KEY_SHARE, "Enter", "enter", keyboard);
    gtk_widget_show_all(keyboard->rows);
}

/* The shell's light theme, as its settings name it; every other public theme is dark. */
static gboolean shell_theme_light(void) {
    const char *config = g_getenv("XDG_CONFIG_HOME");
    g_autofree char *path = config && g_path_is_absolute(config) ?
        g_build_filename(config, "mainline-shell", "settings.json", NULL) :
        g_build_filename(g_get_home_dir(), ".config", "mainline-shell", "settings.json", NULL);
    g_autofree char *text = NULL;
    if (!g_file_get_contents(path, &text, NULL, NULL)) return FALSE;
    const char *key = strstr(text, "\"theme\"");
    if (!key) return FALSE;
    key += strlen("\"theme\"");
    while (*key == ' ' || *key == ':') key++;
    return g_str_has_prefix(key, "\"daylight\"");
}

/* The keys in the shell's material: light tiles with a white rim on Daylight's ground, dark glass otherwise. A
   key is as tall as on the shell's own pages where the output allows; on a short (turned) output the five rows
   keep to under half of its height. */
static void apply_style(Keyboard *keyboard) {
    GdkDisplay *display = gdk_display_get_default();
    GdkMonitor *monitor = gdk_display_get_primary_monitor(display);
    if (!monitor) monitor = gdk_display_get_monitor(display,0);
    GdkRectangle geometry = {0,0,360,720};
    if (monitor) gdk_monitor_get_geometry(monitor,&geometry);
    int key = keyboard->direct ? CLAMP(geometry.height * 9 / 100 - 6, 26, 58) : 0;
    gboolean light = shell_theme_light();
    int font = key >= 44 && geometry.width >= 600 ? 19 : key >= 40 && geometry.width >= 480 ? 16 : 14;
    g_autofree char *size = key ? g_strdup_printf("#mainline-keyboard button { min-height: %dpx; font-size: %dpx; } ", key, font) :
                                  g_strdup("");
    g_autofree char *css = g_strconcat(
        "#mainline-keyboard { background: ", light ? "linear-gradient(to bottom, #e9eef9, #dfe7f6)" :
                                                     "linear-gradient(to bottom, #171b26, #10131b)", "; } "
        "#mainline-keyboard button { padding: 1px; min-width: 0; min-height: 0; margin: 3px; border-radius: 13px; "
        "  background-image: none; text-shadow: none; -gtk-icon-shadow: none; outline: none; "
        "  font-weight: 600; ",
        light ? "background-color: rgba(247, 249, 255, 0.94); color: #182235; "
                "border: 1px solid rgba(255, 255, 255, 0.98); box-shadow: 0 1px 4px rgba(74, 65, 228, 0.18); } "
                "#mainline-keyboard button:active { background-color: #ffffff; box-shadow: 0 0 11px rgba(74, 65, 228, 0.38); } "
                "#mainline-keyboard button.lit { background-color: rgba(214, 205, 255, 0.98); } "
              : "background-color: rgba(34, 40, 57, 0.94); color: #f0f3f8; "
                "border: 1px solid rgba(255, 255, 255, 0.16); box-shadow: 0 1px 4px rgba(0, 0, 0, 0.36); } "
                "#mainline-keyboard button:active { background-color: rgba(70, 78, 108, 0.98); box-shadow: 0 0 11px rgba(150, 140, 255, 0.50); } "
                "#mainline-keyboard button.lit { background-color: rgba(84, 74, 150, 0.98); } ",
        keyboard->luma ? "#mainline-keyboard button { font-family: \"Mainline Luma\", \"Adwaita Sans\", sans-serif; } " : "",
        size, NULL);
    if (!keyboard->style) {
        keyboard->style = gtk_css_provider_new();
        gtk_style_context_add_provider_for_screen(gdk_screen_get_default(), GTK_STYLE_PROVIDER(keyboard->style),
                                                  GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    }
    gtk_css_provider_load_from_data(keyboard->style, css, -1, NULL);
}
static gboolean style_changed(gpointer data) {
    apply_style(data);
    return G_SOURCE_CONTINUE;
}
static void monitors_changed(GdkScreen *screen, gpointer data) {
    (void)screen;
    apply_style(data);
    build_rows(data);   /* the wide keys keep their share of the new width */
}

/* Mainline Luma for the key labels, registered for this process only from materials/ beside
   the keyboard (or MAINLINE_MATERIAL_ASSETS; "off" keeps the system face). */
static bool keyboard_luma(void) {
    const char *forced = g_getenv("MAINLINE_MATERIAL_ASSETS");
    g_autofree char *self = g_file_read_link("/proc/self/exe", NULL);
    g_autofree char *folder = self ? g_path_get_dirname(self) : NULL;
    g_autofree char *beside = folder ? g_build_filename(folder, "materials", NULL) : NULL;
    const char *library = g_getenv("MAINLINE_SHELL_LIBDIR");
    g_autofree char *installed = library && library[0] == '/' ? g_build_filename(library, "materials", NULL) : NULL;
    const char *root = forced && *forced ? (forced[0] == '/' ? forced : NULL) :
        installed && g_file_test(installed, G_FILE_TEST_IS_DIR) ? installed : beside;
    bool added = false;
    for (int i = 0; root && i < 2; i++) {
        g_autofree char *path = g_build_filename(root, "fonts",
            i ? "MainlineLuma-Semibold.ttf" : "MainlineLuma-Regular.ttf", NULL);
        if (g_file_test(path, G_FILE_TEST_IS_REGULAR) && FcConfigAppFontAddFile(NULL, (const FcChar8 *)path)) added = true;
    }
    return added;
}

int main(int argc, char **argv) {
    const bool luma = keyboard_luma();  /* before GTK creates its font map */
    gdk_set_allowed_backends("wayland");
    if (!gtk_init_check(&argc,&argv) || !gtk_layer_is_supported()) return 1;
    GdkDisplay *display = gdk_display_get_default();
    Keyboard keyboard = {.layout_file = mobile_layout_file()};
    g_autofree char *layout = NULL;
    gsize length = 0;
    if (keyboard.layout_file && g_file_get_contents(keyboard.layout_file, &layout, &length, NULL))
        keyboard.ukrainian = length == 2 && !memcmp(layout, "uk", 2);
    if (!configure_input(&keyboard,display)) {
        fputs("Mainline Shell keyboard requires the Wayland virtual-keyboard protocol and an XKB keymap.\n",stderr);
        return 1;
    }
    GtkWidget *window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_widget_set_name(window,"mainline-keyboard");
    gtk_layer_init_for_window(GTK_WINDOW(window));
    gtk_layer_set_namespace(GTK_WINDOW(window),"mainline-keyboard");
    gtk_layer_set_layer(GTK_WINDOW(window),GTK_LAYER_SHELL_LAYER_TOP);
    gtk_layer_set_keyboard_mode(GTK_WINDOW(window),GTK_LAYER_SHELL_KEYBOARD_MODE_NONE);
    gtk_layer_set_anchor(GTK_WINDOW(window),GTK_LAYER_SHELL_EDGE_BOTTOM,TRUE);
    gtk_layer_set_anchor(GTK_WINDOW(window),GTK_LAYER_SHELL_EDGE_LEFT,TRUE);
    gtk_layer_set_anchor(GTK_WINDOW(window),GTK_LAYER_SHELL_EDGE_RIGHT,TRUE);
    keyboard.direct = g_strcmp0(g_getenv("MAINLINE_SHELL_DIRECT"), "1") == 0;
    keyboard.luma = luma;
    if (!keyboard.direct) gtk_layer_set_margin(GTK_WINDOW(window), GTK_LAYER_SHELL_EDGE_BOTTOM, 24);
    gtk_layer_auto_exclusive_zone_enable(GTK_WINDOW(window));
    keyboard.rows = gtk_box_new(GTK_ORIENTATION_VERTICAL,0);
    gtk_container_set_border_width(GTK_CONTAINER(keyboard.rows),5);
    if (!keyboard.direct) {
        GdkMonitor *monitor = gdk_display_get_primary_monitor(display);
        if (!monitor) monitor = gdk_display_get_monitor(display,0);
        GdkRectangle geometry = {0,0,360,720};
        if (monitor) gdk_monitor_get_geometry(monitor,&geometry);
        gtk_widget_set_size_request(keyboard.rows,-1,CLAMP(geometry.height/4,120,240));
    }
    gtk_container_add(GTK_CONTAINER(window),keyboard.rows);
    apply_style(&keyboard);
    /* the shell tells of a changed theme (SIGUSR1); a rotated output changes the room for the keys */
    g_unix_signal_add(SIGUSR1, style_changed, &keyboard);
    g_signal_connect(gtk_widget_get_screen(window), "size-changed", G_CALLBACK(monitors_changed), &keyboard);
    g_signal_connect(gtk_widget_get_screen(window), "monitors-changed", G_CALLBACK(monitors_changed), &keyboard);
    build_rows(&keyboard);
    g_signal_connect(window,"destroy",G_CALLBACK(gtk_main_quit),NULL);
    gtk_widget_show_all(window);
    gtk_main();
    zwp_virtual_keyboard_v1_destroy(keyboard.input);
    zwp_virtual_keyboard_manager_v1_destroy(keyboard.manager);
    xkb_keymap_unref(keyboard.keymap);
    return 0;
}

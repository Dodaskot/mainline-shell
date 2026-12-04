/* SPDX-License-Identifier: MIT
 * Gtklock v4/v5 module. Keys edit the authenticated locker's own GtkEntry.
 */
#include <gtk/gtk.h>
#include "keyboard_rows.h"
#include "lock_labels.h"

G_MODULE_EXPORT guint module_major_version = GTKLOCK_ABI_MAJOR;
G_MODULE_EXPORT guint module_minor_version = 0;

typedef struct {
    GtkEditable *entry;
    GtkWidget *rows;
    const struct LockLabels *labels;
    gboolean shift, symbols, ukrainian;
    /* The phone's Recovery-style digit pad and the controls it trades places with. */
    GtkWidget *pad, *pad_side, *toggle, *unlock;
    gpointer cover;
} LockKeyboard;

static const struct LockLabels *current_labels(void) {
    guint64 index;
    const char *selected = g_getenv("MAINLINE_SHELL_LOCK_LANGUAGE");
    if (selected && g_ascii_string_to_unsigned(selected, 10, 0, G_N_ELEMENTS(lock_labels)-1, &index, NULL))
        return &lock_labels[index];
    for (const gchar *const *name = g_get_language_names(); *name; name++) {
        if (!strcmp(*name, "C") || !strcmp(*name, "POSIX")) break;
        for (size_t i = 0; i < G_N_ELEMENTS(lock_labels); i++)
            if (!strcmp(*name, lock_labels[i].code)) return &lock_labels[i];
    }
    return &lock_labels[0];
}

static GtkWidget *named_child(GtkWidget *widget, const char *name) {
    if (g_strcmp0(gtk_widget_get_name(widget), name) == 0) return widget;
    if (!GTK_IS_CONTAINER(widget)) return NULL;
    GList *children = gtk_container_get_children(GTK_CONTAINER(widget));
    GtkWidget *found = NULL;
    for (GList *item = children; item && !found; item = item->next)
        found = named_child(GTK_WIDGET(item->data), name);
    g_list_free(children);
    return found;
}

#include "lock_cover.h"

static void build_rows(LockKeyboard *keyboard);

static void press_key(GtkButton *button, gpointer data) {
    LockKeyboard *keyboard = data;
    const char *key = gtk_button_get_label(button);
    if (!gtk_editable_get_editable(keyboard->entry)) return;
    if (!strcmp(key, "↵")) {
        g_signal_emit_by_name(keyboard->entry, "activate");
        return;
    }
    if (!strcmp(key, "⇧") || !strcmp(key, "⇪")) keyboard->shift = !keyboard->shift;
    else if (!strcmp(key, "#+=") || !strcmp(key, "abc")) keyboard->symbols = !keyboard->symbols;
    else if (!strcmp(key, "УКР") || !strcmp(key, "EN")) {
        keyboard->ukrainian = !keyboard->ukrainian;
        keyboard->symbols = FALSE;
    } else {
        gint start, end;
        gboolean selected = gtk_editable_get_selection_bounds(keyboard->entry, &start, &end);
        if (selected) gtk_editable_delete_text(keyboard->entry, start, end);
        gint pos = gtk_editable_get_position(keyboard->entry);
        if (!strcmp(key, "⌫")) {
            if (!selected && pos > 0) gtk_editable_delete_text(keyboard->entry, pos - 1, pos);
        } else {
            gtk_editable_insert_text(keyboard->entry, !strcmp(key, keyboard->labels->space) ? " " : key, -1, &pos);
            gtk_editable_set_position(keyboard->entry, pos);
        }
        gtk_entry_grab_focus_without_selecting(GTK_ENTRY(keyboard->entry));
        return;
    }
    build_rows(keyboard);
}

static GtkWidget *add_row(GtkWidget *rows) {
    GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 2);
    gtk_box_set_homogeneous(GTK_BOX(row), TRUE);
    gtk_box_pack_start(GTK_BOX(rows), row, FALSE, FALSE, 0);
    return row;
}

static GtkWidget *add_key(GtkWidget *row, const char *key, LockKeyboard *keyboard) {
    GtkWidget *button = gtk_button_new_with_label(key);
    if (!strcmp(key, "⇧") || !strcmp(key, "⇪"))
        atk_object_set_name(gtk_widget_get_accessible(button), keyboard->labels->shift);
    else if (!strcmp(key, "⌫"))
        atk_object_set_name(gtk_widget_get_accessible(button), keyboard->labels->backspace);
    else if (!strcmp(key, "↵"))
        atk_object_set_name(gtk_widget_get_accessible(button), keyboard->labels->unlock);
    else if (!strcmp(key, "УКР") || !strcmp(key, "EN"))
        atk_object_set_name(gtk_widget_get_accessible(button), keyboard->ukrainian ? "English" : "Українська");
    gtk_widget_set_can_focus(button, FALSE);
    gtk_box_pack_start(GTK_BOX(row), button, TRUE, TRUE, 0);
    g_signal_connect(button, "clicked", G_CALLBACK(press_key), keyboard);
    return button;
}

static void build_rows(LockKeyboard *keyboard) {
    GList *children = gtk_container_get_children(GTK_CONTAINER(keyboard->rows));
    for (GList *item = children; item; item = item->next) gtk_widget_destroy(item->data);
    g_list_free(children);
    const char *rows[4];
    keyboard_layout_rows(rows, keyboard->symbols, keyboard->ukrainian, true);
    for (size_t i = 0; i < G_N_ELEMENTS(rows); i++) {
        GtkWidget *row = add_row(keyboard->rows);
        for (const char *cp = rows[i]; *cp; cp = g_utf8_next_char(cp)) {
            gunichar value = g_utf8_get_char(cp);
            if (keyboard->shift) value = g_unichar_toupper(value);
            char label[8] = {0};
            g_unichar_to_utf8(value, label);
            add_key(row, label, keyboard);
        }
    }
    GtkWidget *actions = add_row(keyboard->rows);
    gtk_widget_set_name(actions, "lock-key-actions");
    gboolean mobile = direct_mobile_lock();
    if (mobile) gtk_box_set_homogeneous(GTK_BOX(actions), FALSE);
    add_key(actions, keyboard->shift ? "⇪" : "⇧", keyboard);
    add_key(actions, keyboard->ukrainian ? "УКР" : "EN", keyboard);
    add_key(actions, keyboard->symbols ? "abc" : "#+=", keyboard);
    GtkWidget *space = add_key(actions, keyboard->labels->space, keyboard);
    add_key(actions, "⌫", keyboard);
    if (mobile) {
        GtkWidget *enter = add_key(actions, "↵", keyboard);
        gtk_widget_set_size_request(space, 48, -1);
        gtk_widget_set_size_request(enter, 48, -1);
    }
    gtk_widget_show_all(keyboard->rows);
}

static void toggle_keys(GtkToggleButton *toggle, gpointer data) {
    gtk_revealer_set_reveal_child(GTK_REVEALER(data), gtk_toggle_button_get_active(toggle));
}

/* Each output has its own GtkWindow. Respond to configure/rotation without
 * forcing a minimum size on the session-lock surface. */
static gboolean apply_layout(gpointer data) {
    GtkWidget *box = data;
    GtkWidget *window = gtk_widget_get_toplevel(box);
    /* Measure the content, not the toplevel: a decorated test window adds its shadow margins. */
    GtkWidget *content = GTK_IS_BIN(window) && gtk_bin_get_child(GTK_BIN(window)) ? gtk_bin_get_child(GTK_BIN(window)) : window;
    int width = gtk_widget_get_allocated_width(content), height = gtk_widget_get_allocated_height(content);
    gboolean card = desktop_lock();
    gboolean mobile = direct_mobile_lock();
    gboolean compact = !card && !mobile && height <= 600 && width > height;
    gboolean desktop = g_strcmp0(g_getenv("MAINLINE_SHELL_DESKTOP"), "1") == 0;
    /* A turned phone puts the digit pad beside the form instead of shrinking either. */
    gboolean landscape = mobile && width > height && width >= 560;
    int ideal_width = mobile ? (landscape ? 760 : 460) : card ? 420 : desktop ? 540 : 820;
    int margin = MAX(12, (width - ideal_width) / 2);
    g_object_set_data(G_OBJECT(box), "layout-pending", NULL);
    if (gtk_widget_get_margin_start(box) != margin) {
        gtk_widget_set_margin_start(box, margin);
        gtk_widget_set_margin_end(box, margin);
    }
    if (mobile) {
        GtkStyleContext *window_style = gtk_widget_get_style_context(window);
        gboolean short_landscape = height < 400 && width > height;
        if (short_landscape) gtk_style_context_add_class(window_style, "mobile-lock-compact");
        else gtk_style_context_remove_class(window_style, "mobile-lock-compact");
        /* A short landscape screen keeps its rows for the form; Cancel and Escape still go back. */
        GtkWidget *header = named_child(window, "mobile-lock-header");
        if (header && gtk_widget_get_visible(header) == short_landscape)
            gtk_widget_set_visible(header, !short_landscape);
        if (height < 700) gtk_style_context_add_class(window_style, "mobile-lock-short");
        else gtk_style_context_remove_class(window_style, "mobile-lock-short");
        GtkWidget *entry = named_child(box, "input-field");
        GtkWidget *grid = entry ? gtk_widget_get_parent(entry) : NULL;
        GtkWidget *pad = grid ? named_child(grid, "lock-pin-pad") : NULL;
        int column = -1;
        if (pad) gtk_container_child_get(GTK_CONTAINER(grid), pad, "left-attach", &column, NULL);
        /* Reattach only on a change: a child property set queues another allocation. */
        if (pad && column != (landscape ? 2 : 0)) {
            gtk_container_child_set(GTK_CONTAINER(grid), pad, "left-attach", landscape ? 2 : 0,
                                    "top-attach", landscape ? -2 : 5, "width", landscape ? 1 : 2,
                                    "height", landscape ? 9 : 1, NULL);
            gtk_grid_set_column_spacing(GTK_GRID(grid), landscape ? 36 : 8);
            gtk_widget_set_valign(pad, landscape ? GTK_ALIGN_CENTER : GTK_ALIGN_START);
        }
    }
    GtkStyleContext *style = gtk_widget_get_style_context(box);
    if (gtk_style_context_has_class(style, "compact-lock") == compact) return G_SOURCE_REMOVE;
    if (compact) gtk_style_context_add_class(style, "compact-lock");
    else gtk_style_context_remove_class(style, "compact-lock");
    gtk_orientable_set_orientation(GTK_ORIENTABLE(box), compact ? GTK_ORIENTATION_HORIZONTAL : GTK_ORIENTATION_VERTICAL);
    gtk_widget_set_margin_top(box, compact ? 4 : 12);
    gtk_widget_set_margin_bottom(box, compact ? 4 : 12);
    GtkWidget *date = named_child(box, "date-label");
    if (GTK_IS_LABEL(date)) {
        gtk_label_set_max_width_chars(GTK_LABEL(date), compact ? 17 : -1);
        gtk_label_set_line_wrap(GTK_LABEL(date), compact);
        gtk_label_set_lines(GTK_LABEL(date), compact ? 2 : -1);
        gtk_label_set_justify(GTK_LABEL(date), GTK_JUSTIFY_CENTER);
        gtk_label_set_ellipsize(GTK_LABEL(date), compact ? PANGO_ELLIPSIZE_END : PANGO_ELLIPSIZE_NONE);
    }
    return G_SOURCE_REMOVE;
}

static void adjust_layout(GtkWidget *window, GtkAllocation *size, gpointer data) {
    (void)window;
    (void)size;
    GtkWidget *box = data;
    if (!g_object_get_data(G_OBJECT(box), "layout-pending")) {
        g_object_set_data(G_OBJECT(box), "layout-pending", GINT_TO_POINTER(1));
        g_idle_add_full(G_PRIORITY_HIGH_IDLE, apply_layout, g_object_ref(box), g_object_unref);
    }
}

static void show_message(GtkLabel *label, GParamSpec *property, gpointer data) {
    (void)property;
    const char *translated_failure = data;
    const char *text = gtk_label_get_text(label);
    if (translated_failure && strcmp(text, translated_failure) &&
        (!strcmp(text, "Login failed") || !strcmp(text, g_dgettext("gtklock", "Login failed"))))
        gtk_label_set_text(label, translated_failure);
    gtk_widget_set_visible(GTK_WIDGET(label), *gtk_label_get_text(label) != '\0');
}

static void style_desktop_lock_form(GtkWidget *grid, GtkWidget *entry, GtkWidget *label,
                                    GtkWidget *keyboard_toggle, const struct LockLabels *labels) {
    gtk_style_context_add_class(gtk_widget_get_style_context(grid), "desktop-lock-card");
    gtk_grid_set_column_homogeneous(GTK_GRID(grid), TRUE);
    gtk_grid_set_column_spacing(GTK_GRID(grid), 10);
    gtk_grid_set_row_spacing(GTK_GRID(grid), 10);
    for (int row = 0; row <= 4; row++) {
        GtkWidget *child = gtk_grid_get_child_at(GTK_GRID(grid), 0, row);
        if (child) gtk_container_child_set(GTK_CONTAINER(grid), child, "width", 2, NULL);
    }

    GtkWidget *account = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 9);
    gtk_widget_set_name(account, "desktop-lock-account");
    gtk_widget_set_halign(account, GTK_ALIGN_CENTER);
    GtkWidget *avatar = gtk_image_new_from_icon_name("avatar-default-symbolic", GTK_ICON_SIZE_BUTTON);
    gtk_image_set_pixel_size(GTK_IMAGE(avatar), 22);
    gtk_box_pack_start(GTK_BOX(account), avatar, FALSE, FALSE, 0);
    GtkWidget *name = gtk_label_new(g_get_user_name());
    gtk_label_set_max_width_chars(GTK_LABEL(name), 24);
    gtk_label_set_ellipsize(GTK_LABEL(name), PANGO_ELLIPSIZE_END);
    gtk_box_pack_start(GTK_BOX(account), name, FALSE, FALSE, 0);
    gtk_grid_attach(GTK_GRID(grid), account, 0, -1, 2, 1);

    if (GTK_IS_LABEL(label)) gtk_label_set_text(GTK_LABEL(label), labels->enter_password);
    gtk_entry_set_placeholder_text(GTK_ENTRY(entry), labels->password);
    gtk_entry_set_icon_from_icon_name(GTK_ENTRY(entry), GTK_ENTRY_ICON_PRIMARY, "changes-prevent-symbolic");
    gtk_entry_set_icon_activatable(GTK_ENTRY(entry), GTK_ENTRY_ICON_PRIMARY, FALSE);
    gtk_entry_set_icon_sensitive(GTK_ENTRY(entry), GTK_ENTRY_ICON_PRIMARY, FALSE);
    GtkWidget *keyboard = gtk_image_new_from_icon_name("input-keyboard-symbolic", GTK_ICON_SIZE_BUTTON);
    gtk_image_set_pixel_size(GTK_IMAGE(keyboard), 20);
    gtk_button_set_image(GTK_BUTTON(keyboard_toggle), keyboard);
    gtk_button_set_always_show_image(GTK_BUTTON(keyboard_toggle), TRUE);
}

static gboolean draw_mobile_lock_keys(GtkWidget *widget, cairo_t *cr, gpointer data) {
    (void)data;
    GdkRGBA color;
    gtk_style_context_get_color(gtk_widget_get_style_context(widget), gtk_widget_get_state_flags(widget), &color);
    gdk_cairo_set_source_rgba(cr, &color);
    cairo_save(cr);
    cairo_translate(cr, (gtk_widget_get_allocated_width(widget) - 24) / 2.,
                    (gtk_widget_get_allocated_height(widget) - 24) / 2.);
    cairo_set_line_width(cr, 1.6);
    cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
    cairo_rectangle(cr, 2, 5, 20, 14);
    for (int column = 0; column < 4; column++) {
        double x = 6 + column * 4;
        cairo_move_to(cr, x, 9);
        cairo_line_to(cr, x + .2, 9);
        cairo_move_to(cr, x, 12);
        cairo_line_to(cr, x + .2, 12);
    }
    cairo_move_to(cr, 8, 15.5);
    cairo_line_to(cr, 16, 15.5);
    cairo_stroke(cr);
    cairo_restore(cr);
    return FALSE;
}

static void style_mobile_lock_form(GtkWidget *grid, GtkWidget *entry, GtkWidget *label, GtkWidget *unlock,
                                   GtkWidget *keyboard_toggle, const struct LockLabels *labels) {
    gtk_grid_set_column_spacing(GTK_GRID(grid), 8);
    gtk_grid_set_row_spacing(GTK_GRID(grid), 10);
    for (int row = 0; row <= 4; row++) {
        GtkWidget *child = gtk_grid_get_child_at(GTK_GRID(grid), 0, row);
        if (child) gtk_container_child_set(GTK_CONTAINER(grid), child, "width", 2, NULL);
    }
    /* Recovery's heading: what to do, then whose session it is, in place of a field label. */
    GtkWidget *title = gtk_label_new(labels->enter_password);
    gtk_widget_set_name(title, "mobile-lock-title");
    /* One line: a wrapping title would ask for its narrowest, tallest size on a turned phone. */
    gtk_label_set_ellipsize(GTK_LABEL(title), PANGO_ELLIPSIZE_END);
    gtk_grid_attach(GTK_GRID(grid), title, 0, -2, 2, 1);
    GtkWidget *account = gtk_label_new(g_get_user_name());
    gtk_widget_set_name(account, "mobile-lock-account");
    gtk_label_set_ellipsize(GTK_LABEL(account), PANGO_ELLIPSIZE_END);
    gtk_grid_attach(GTK_GRID(grid), account, 0, -1, 2, 1);
    if (GTK_IS_LABEL(label)) {
        gtk_widget_set_no_show_all(label, TRUE);
        gtk_widget_hide(label);
    }
    atk_object_set_name(gtk_widget_get_accessible(entry), labels->password);
    gtk_entry_set_width_chars(GTK_ENTRY(entry), 10);
    gtk_entry_set_alignment(GTK_ENTRY(entry), .5);
    gtk_entry_set_placeholder_text(GTK_ENTRY(entry), labels->password);
    gtk_container_child_set(GTK_CONTAINER(grid), unlock, "top-attach", 6, NULL);
    gtk_container_child_set(GTK_CONTAINER(grid), keyboard_toggle, "top-attach", 6, "left-attach", 0, NULL);
    gtk_widget_set_hexpand(unlock, TRUE);
    gtk_widget_set_focus_on_click(keyboard_toggle, FALSE);
}

/* Recovery's password page on the phone (ui/recovery_ui.c render_lock_prompt): round digit
 * keys first, the full keyboard one tap away, Cancel turning into Delete once something is typed. */
static void update_pin_side(GtkEditable *editable, gpointer data) {
    LockKeyboard *keyboard = data;
    gboolean typed = *gtk_entry_get_text(GTK_ENTRY(editable)) != '\0';
    if (keyboard->unlock) {
        GtkStyleContext *style = gtk_widget_get_style_context(keyboard->unlock);
        if (typed) gtk_style_context_add_class(style, "ready");
        else gtk_style_context_remove_class(style, "ready");
    }
    if (!keyboard->pad_side) return;
    gtk_button_set_label(GTK_BUTTON(keyboard->pad_side), typed ? "⌫" : keyboard->labels->cancel);
    atk_object_set_name(gtk_widget_get_accessible(keyboard->pad_side),
                        typed ? keyboard->labels->backspace : keyboard->labels->cancel);
    GtkStyleContext *style = gtk_widget_get_style_context(keyboard->pad_side);
    if (typed) gtk_style_context_add_class(style, "erase");
    else gtk_style_context_remove_class(style, "erase");
}

static void press_pin_side(GtkButton *button, gpointer data) {
    (void)button;
    LockKeyboard *keyboard = data;
    if (!gtk_editable_get_editable(keyboard->entry)) return;
    gint start, end;
    if (gtk_editable_get_selection_bounds(keyboard->entry, &start, &end)) {
        gtk_editable_delete_text(keyboard->entry, start, end);
    } else if (*gtk_entry_get_text(GTK_ENTRY(keyboard->entry))) {
        gint pos = gtk_editable_get_position(keyboard->entry);
        if (pos > 0) gtk_editable_delete_text(keyboard->entry, pos - 1, pos);
    } else if (keyboard->cover) {
        close_lock_entry(keyboard->cover);
        return;
    }
    gtk_entry_grab_focus_without_selecting(GTK_ENTRY(keyboard->entry));
}

static void show_full_keyboard(GtkButton *button, gpointer data) {
    (void)button;
    LockKeyboard *keyboard = data;
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(keyboard->toggle), TRUE);
    gtk_entry_grab_focus_without_selecting(GTK_ENTRY(keyboard->entry));
}

static void trade_pad_for_keyboard(GtkToggleButton *toggle, gpointer data) {
    LockKeyboard *keyboard = data;
    gboolean keys = gtk_toggle_button_get_active(toggle);
    gtk_widget_set_visible(keyboard->pad, !keys);
    gtk_widget_set_visible(GTK_WIDGET(toggle), keys);
    gtk_button_set_label(GTK_BUTTON(toggle), keys ? "123" : keyboard->labels->keyboard);
    GtkWidget *grid = gtk_widget_get_parent(keyboard->unlock);
    gtk_container_child_set(GTK_CONTAINER(grid), keyboard->unlock, "left-attach", keys ? 1 : 0,
                            "width", keys ? 1 : 2, NULL);
}

static GtkWidget *pin_key(GtkWidget *pad, const char *label, int column, int row) {
    GtkWidget *key = gtk_button_new_with_label(label);
    gtk_style_context_add_class(gtk_widget_get_style_context(key), "pin-key");
    gtk_widget_set_halign(key, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(key, GTK_ALIGN_CENTER);
    gtk_widget_set_focus_on_click(key, FALSE);
    gtk_grid_attach(GTK_GRID(pad), key, column, row, 1, 1);
    return key;
}

static void add_pin_pad(GtkWidget *grid, LockKeyboard *keyboard) {
    GtkWidget *pad = gtk_grid_new();
    keyboard->pad = pad;
    gtk_widget_set_name(pad, "lock-pin-pad");
    gtk_widget_set_halign(pad, GTK_ALIGN_CENTER);
    gtk_grid_set_column_homogeneous(GTK_GRID(pad), TRUE);
    gtk_grid_set_row_homogeneous(GTK_GRID(pad), TRUE);
    for (int digit = 1; digit <= 10; digit++) {
        char label[3];
        g_snprintf(label, sizeof(label), "%d", digit % 10);
        GtkWidget *key = pin_key(pad, label, digit == 10 ? 1 : (digit - 1) % 3, (digit - 1) / 3);
        if (digit == 10) gtk_widget_set_name(key, "lock-pin-0");
        g_signal_connect(key, "clicked", G_CALLBACK(press_key), keyboard);
    }
    GtkWidget *letters = gtk_button_new();
    gtk_widget_set_name(letters, "lock-pin-keyboard");
    gtk_style_context_add_class(gtk_widget_get_style_context(letters), "pin-side");
    atk_object_set_name(gtk_widget_get_accessible(letters), keyboard->labels->keyboard);
    GtkWidget *letters_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_widget_set_valign(letters_box, GTK_ALIGN_CENTER);
    GtkWidget *icon = gtk_drawing_area_new();
    gtk_widget_set_name(icon, "mobile-lock-keyboard-icon");
    gtk_widget_set_size_request(icon, 24, 24);
    g_signal_connect(icon, "draw", G_CALLBACK(draw_mobile_lock_keys), NULL);
    gtk_box_pack_start(GTK_BOX(letters_box), icon, FALSE, FALSE, 0);
    GtkWidget *caption = gtk_label_new(keyboard->labels->keyboard);
    gtk_label_set_ellipsize(GTK_LABEL(caption), PANGO_ELLIPSIZE_END);
    gtk_box_pack_start(GTK_BOX(letters_box), caption, FALSE, FALSE, 0);
    gtk_container_add(GTK_CONTAINER(letters), letters_box);
    gtk_widget_set_focus_on_click(letters, FALSE);
    gtk_grid_attach(GTK_GRID(pad), letters, 0, 3, 1, 1);
    g_signal_connect(letters, "clicked", G_CALLBACK(show_full_keyboard), keyboard);
    keyboard->pad_side = gtk_button_new_with_label(keyboard->labels->cancel);
    gtk_widget_set_name(keyboard->pad_side, "lock-pin-side");
    gtk_style_context_add_class(gtk_widget_get_style_context(keyboard->pad_side), "pin-side");
    gtk_widget_set_focus_on_click(keyboard->pad_side, FALSE);
    gtk_grid_attach(GTK_GRID(pad), keyboard->pad_side, 2, 3, 1, 1);
    g_signal_connect(keyboard->pad_side, "clicked", G_CALLBACK(press_pin_side), keyboard);
    gtk_grid_attach(GTK_GRID(grid), pad, 0, 5, 2, 1);
    gtk_widget_show_all(pad);
    update_pin_side(keyboard->entry, keyboard);
}

/* The module interface passes two opaque handles. Use public GTK widgets
 * from our supplied layout to avoid coupling to gtklock's private structs. */
G_MODULE_EXPORT void on_window_create(gpointer locker, gpointer window_context) {
    (void)locker;
    (void)window_context;
    GList *windows = gtk_window_list_toplevels();
    for (GList *item = windows; item; item = item->next) {
        GtkWidget *entry = named_child(item->data, "input-field");
        if (!GTK_IS_ENTRY(entry) || g_object_get_data(G_OBJECT(entry), "mainline-keys")) continue;
        GtkWidget *grid = gtk_widget_get_parent(entry);
        if (!GTK_IS_GRID(grid)) continue;
        LockKeyboard *keyboard = g_new0(LockKeyboard, 1);
        keyboard->entry = GTK_EDITABLE(entry);
        keyboard->labels = current_labels();
        GtkWidget *label = named_child(grid, "input-label");
        GtkWidget *unlock = named_child(grid, "unlock-button");
        if (GTK_IS_LABEL(label)) gtk_label_set_text(GTK_LABEL(label), keyboard->labels->password);
        if (GTK_IS_BUTTON(unlock)) gtk_button_set_label(GTK_BUTTON(unlock), keyboard->labels->unlock);
        /* gtklock updates these labels in place for errors and Caps Lock. */
        for (int row = 3; row <= 4; row++) {
            GtkWidget *message = gtk_grid_get_child_at(GTK_GRID(grid), 0, row);
            if (!GTK_IS_LABEL(message)) continue;
            const char *id = gtk_buildable_get_name(GTK_BUILDABLE(message));
            gpointer failure = g_strcmp0(id, "error-label") == 0 ? (gpointer)keyboard->labels->login_failed : NULL;
            gtk_widget_set_no_show_all(message, TRUE);
            show_message(GTK_LABEL(message), NULL, failure);
            g_signal_connect(message, "notify::label", G_CALLBACK(show_message), failure);
        }
        GtkWidget *box = named_child(item->data, "lock-content");
        if (GTK_IS_BOX(box)) g_signal_connect_object(item->data, "size-allocate", G_CALLBACK(adjust_layout), box, 0);
        g_object_set_data_full(G_OBJECT(entry), "mainline-keys", keyboard, g_free);
        GtkWidget *toggle = gtk_toggle_button_new_with_label(keyboard->labels->keyboard);
        gtk_widget_set_name(toggle, "keyboard-toggle");
        gboolean card = desktop_lock();
        gboolean mobile = direct_mobile_lock();
        gboolean buttons_share_row = card || mobile;
        gtk_widget_set_can_focus(toggle, buttons_share_row);
        gtk_grid_attach(GTK_GRID(grid), toggle, buttons_share_row ? 1 : 0,
                        buttons_share_row ? 5 : 6, 1, 1);
        GtkWidget *revealer = gtk_revealer_new();
        if (mobile) gtk_widget_set_name(revealer, "mobile-lock-keyboard");
        gtk_revealer_set_transition_type(GTK_REVEALER(revealer), GTK_REVEALER_TRANSITION_TYPE_NONE);
        gtk_grid_attach(GTK_GRID(grid), revealer, 0, buttons_share_row ? 6 : 7,
                        buttons_share_row ? 2 : 1, 1);
        keyboard->rows = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
        gtk_widget_set_name(keyboard->rows, "lock-keys");
        gtk_container_add(GTK_CONTAINER(revealer), keyboard->rows);
        build_rows(keyboard);
        g_signal_connect(toggle, "toggled", G_CALLBACK(toggle_keys), revealer);
        if (card) style_desktop_lock_form(grid, entry, label, toggle, keyboard->labels);
        if (GTK_IS_BUTTON(unlock)) {
            keyboard->unlock = unlock;
            g_signal_connect(entry, "changed", G_CALLBACK(update_pin_side), keyboard);
        }
        keyboard->cover = add_lock_cover(item->data, entry, grid, toggle, revealer, keyboard->labels);
        if (mobile && GTK_IS_BUTTON(unlock) && keyboard->cover) {
            style_mobile_lock_form(grid, entry, label, unlock, toggle, keyboard->labels);
            keyboard->toggle = toggle;
            add_pin_pad(grid, keyboard);
            gtk_widget_set_no_show_all(toggle, TRUE);
            gtk_widget_hide(toggle);
            g_signal_connect(toggle, "toggled", G_CALLBACK(trade_pad_for_keyboard), keyboard);
            trade_pad_for_keyboard(GTK_TOGGLE_BUTTON(toggle), keyboard);
        }
        update_pin_side(GTK_EDITABLE(entry), keyboard);
    }
    g_list_free(windows);
}

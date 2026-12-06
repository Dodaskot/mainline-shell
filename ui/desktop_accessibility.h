/* SPDX-License-Identifier: MIT
 * Native ATK widgets for the shell's canvas. The standard AT-SPI bridge owns
 * the D-Bus protocol, cache and registry connection.
 */
#include <atk/atk.h>
#include <atk-bridge.h>

typedef struct {
    AtkObject parent;
    GPtrArray *children;
    int index, action, value, caret;
    bool enabled, focused, checked, selected;
    gchar *identity;
    ShellWlSurface *surface;   /* a made surface's frame or control; NULL: the page */
} MainlineAccessible;
typedef AtkObjectClass MainlineAccessibleClass;
typedef MainlineAccessible MainlineButton;
typedef MainlineAccessibleClass MainlineButtonClass;
typedef MainlineButton MainlineEntry;
typedef MainlineButtonClass MainlineEntryClass;
typedef MainlineAccessible MainlineSlider;
typedef MainlineAccessibleClass MainlineSliderClass;

static App *accessible_app;
static AtkObject *accessible_root, *accessible_page;
static bool accessible_running;
static void component_interface(AtkComponentIface *iface);
static void action_interface(AtkActionIface *iface);
static void text_interface(AtkTextIface *iface);
static void editable_interface(AtkEditableTextIface *iface);
static void value_interface(AtkValueIface *iface);

G_DEFINE_TYPE_WITH_CODE(MainlineAccessible, mainline_accessible, ATK_TYPE_OBJECT,
    G_IMPLEMENT_INTERFACE(ATK_TYPE_COMPONENT, component_interface))
G_DEFINE_TYPE_WITH_CODE(MainlineButton, mainline_button, mainline_accessible_get_type(),
    G_IMPLEMENT_INTERFACE(ATK_TYPE_ACTION, action_interface))
G_DEFINE_TYPE_WITH_CODE(MainlineEntry, mainline_entry, mainline_button_get_type(),
    G_IMPLEMENT_INTERFACE(ATK_TYPE_TEXT, text_interface)
    G_IMPLEMENT_INTERFACE(ATK_TYPE_EDITABLE_TEXT, editable_interface))
G_DEFINE_TYPE_WITH_CODE(MainlineSlider, mainline_slider, mainline_accessible_get_type(),
    G_IMPLEMENT_INTERFACE(ATK_TYPE_VALUE, value_interface))

static const char *accessible_file_prompt(const App *a)
{
    if (a->screen != FILE_PROMPT) return NULL;
    switch (a->fs_prompt_kind) {
    case A_FS_SAVE_AS: return "Save as";
    case D_FILE_PATH: return "Folder path";
    case J_FS_QUERY: return "Search and filters";
    case J_FS_MKDIR: return "New folder";
    case J_FS_WRITE: return "New text file";
    case J_FS_RENAME: return desktop_file_fixed_dialog(a) ? "Rename" : NULL;
    case J_THEME_NAME: return "Theme name";
    default: return desktop_leaf_dialog(a) ? desktop_leaf_dialog_title(a) : NULL;
    }
}

static bool accessible_protected(const App *a)
{
    return a->locked || a->screen == LOCKSCREEN || (a->bt.pairing_kind&&!mobile_bt_pairing_fixed(a)&&!(shell_wl_mode&&!strcmp(shell_wl_mode->option,"--chrome"))) ||
        (a->screen == FILE_PROMPT && !accessible_file_prompt(a) &&
         !(mobile_wifi_prompt(a)&&mobile_text_dialog_input(a)));
}

static const DesktopNotice *accessible_notice_row(const App *a, int action)
{
    if (!(a->qs.visible && desktop_panel_notices) && (a->screen != HOME || desktop_state.view != 4))
        return NULL;
    if (action < NOTICE_ROW || action >= NOTICE_ROW + notices.count)
        return NULL;
    return &notices.rows[action - NOTICE_ROW];
}

static void accessible_notice_description(AtkObject *object, const DesktopNotice *row)
{
    char details[sizeof(row->app) + sizeof(row->summary) + sizeof(row->body) + sizeof(row->time)];
    g_snprintf(details, sizeof(details), "%s\n%s\n%s\n%s", row->app, row->time, row->summary, row->body);
    if (g_strcmp0(atk_object_get_description(object), details)) atk_object_set_description(object, details);
}

static const Theme *accessible_theme(const App *a, int action)
{
    if (a->screen != THEME || action < A_THEME_ITEM) return NULL;
    unsigned index = (unsigned)(action - A_THEME_ITEM);
    if (index < THEME_COUNT) return &themes[index];
    index -= THEME_COUNT;
    return index < theme_file_count && theme_file_ui(&theme_files[index]) ? &theme_files[index].theme : NULL;
}

static const char *accessible_label(App *a, int i)
{
    if (a->accessible_labels[i][0]) return a->accessible_labels[i];
    int id = a->buttons[i].action;
    switch (id) {
    case A_BT_TOGGLE: return tr("Bluetooth");
    case A_WEB_MENU: return tr("Browser menu");
    case A_WEB_HISTORY: return tr("Back");
    case A_WEB_PAGE_BACK: return tr("Back");
    case A_QS_BRIGHTNESS: return tr("Brightness");
    case A_QS_VOLUME: return tr(sound_volume_label());
    case A_TE_NAME: return tr("Name");
    case A_BACK: case A_NAV_BACK: return tr("Back");
    case A_NAV_HOME: return tr("Home");
    case A_NAV_TERMINAL: return tr("Running applications");
    case A_FS_CARET:
        return tr(a->screen != FILE_PROMPT ? "Text" : a->fs_prompt_kind == J_FS_MKDIR ? "Folder name" :
                  a->fs_prompt_kind == J_FS_QUERY ? "Search in folder" : "Folder path");
    case A_KB_BACKSPACE: return tr("Backspace");
    case A_KB_SPACE: return tr("Space");
    case A_KB_ENTER: return tr("Enter");
    }
    const Theme *theme = accessible_theme(a, id);
    if (theme) return theme->name;
    const DesktopNotice *row = accessible_notice_row(a, id);
    if (row) return row->summary[0] ? row->summary : row->app;
    if (a->screen == WIFI && id >= A_WIFI_NET && id < A_WIFI_NET + (int)a->wifi_count)
        return a->wifi_nets[id - A_WIFI_NET].ssid;
    if (a->screen == BT_PAGE && id >= A_BT_DEVICE && id < A_BT_DEVICE + (int)a->bt.count)
        return a->bt.devices[id - A_BT_DEVICE].name;
    if (a->screen == WEB_BROWSER && id >= A_WEB_FILE && id < A_WEB_FILE + a->web_file_count) return a->web_files[id-A_WEB_FILE].name;
    if (a->screen == FILE_VOLUMES && id >= A_FS_VOLUME_ITEM && id < A_FS_VOLUME_ITEM + a->volume_count) {
        FileVolume *v = &a->volumes[id - A_FS_VOLUME_ITEM];
        return v->label[0] ? v->label : v->id;
    }
    if (id >= A_FS_ENTRY && id < A_FS_ENTRY + a->file_count) return a->files[id-A_FS_ENTRY].name;
    return NULL;
}

static const char *accessible_identity(const App *a, int id, char *key, size_t size)
{
    if(mobile_bt_pairing_fixed(a)&&(id==A_BT_PAIR_YES||id==A_BT_PAIR_NO))
        return desktop_radios.pair_token;
    const DesktopNotice *notice = accessible_notice_row(a, id);
    bool notice_page=(a->screen==HOME&&desktop_state.view==4)||
                     (mobile_panel_fixed(a)&&desktop_panel_notices);
    if (!notice && notice_page &&
        (id == NOTICE_REMOVE || (id >= NOTICE_INVOKE && id < NOTICE_INVOKE + NOTICE_ACTION_COUNT)))
        notice = notice_detail();
    if (notice) {
        g_snprintf(key, size, "%u/%u", notice->id, notice->revision);
        return key;
    }
    if(desktop_mobile_session&&a->screen==FILE_VOLUMES&&id>=A_FS_VOLUME_ITEM&&id<A_FS_VOLUME_ITEM+a->volume_count){
        const FileVolume *volume=&a->volumes[id-A_FS_VOLUME_ITEM];
        g_snprintf(key,size,"%s/%s",volume->id,volume->token);
        return key;
    }
    if (a->screen == FILE_BROWSER) {
        if (id >= A_FS_ENTRY && id < A_FS_ENTRY + a->file_count)
            return a->files[id - A_FS_ENTRY].token;
        if (id >= D_FILE_PREVIEW_ROW && id < D_FILE_PREVIEW_ROW + a->file_count)
            return a->files[id - D_FILE_PREVIEW_ROW].token;
        if (id == D_FILE_PREVIEW_OPEN)
            return desktop_file_preview.selected.token;
        if (id >= D_FILE_CONTEXT && id < D_FILE_CONTEXT + a->file_count)
            return a->files[id - D_FILE_CONTEXT].token;
        if (desktop_files.menu == FILE_MENU_ENTRY &&
            (id == D_FILE_OPEN || id == D_FILE_SELECT || id == D_FILE_COPY ||
             id == D_FILE_MOVE || id == D_FILE_PROPERTIES))
            return desktop_files.entry.token;
    }
    if ((id >= D_ACTIVATE && id < D_ACTIVATE + WINDOW_ACTION_CAPACITY) ||
        (id >= D_CLOSE && id < D_CLOSE + WINDOW_ACTION_CAPACITY)) {
        g_snprintf(key, size, "%u", desktop_state.task_ids[id >= D_CLOSE ? id - D_CLOSE : id - D_ACTIVATE]);
        return key;
    }
    if (a->screen == WIFI && id >= A_WIFI_NET && id < A_WIFI_NET + (int)a->wifi_count)
        return a->wifi_nets[id - A_WIFI_NET].target;
    if (a->screen == BT_PAGE) {
        int selected = -1;
        if (id >= A_BT_DEVICE && id < A_BT_DEVICE + (int)a->bt.count)
            selected = id - A_BT_DEVICE;
        else if (id >= A_BT_DISCONNECT && id < A_BT_DISCONNECT + (int)a->bt.count)
            selected = id - A_BT_DISCONNECT;
        else if (a->mu.device_sheet && (id == A_BT_CONNECT || id == A_BT_FORGET))
            selected = a->mu.device_index;
        if (selected >= 0 && selected < (int)a->bt.count) {
            g_snprintf(key, size, "%s/%s", desktop_radios.bt_adapter, a->bt.devices[selected].address);
            return key;
        }
    }
    if (id >= D_APP && id < D_APP + APP_VISIBLE) {
        const DesktopApp *entry = desktop_state.visible_apps[id-D_APP];
        return entry ? entry->id : "";
    }
    return "";
}

static gboolean accessible_current(MainlineAccessible *node)
{
    App *a = accessible_app;
    int i = node->index;
    if (node->surface) {
        const ShellWlSurface *s = node->surface;
        return a && atk_object_get_parent(ATK_OBJECT(node)) && i >= 0 && i < s->button_count &&
               s->buttons[i].action == node->action && !g_strcmp0(s->labels[i], atk_object_get_name(ATK_OBJECT(node)));
    }
    if (!a || accessible_protected(a) || !atk_object_get_parent(ATK_OBJECT(node)) ||
        i < 0 || i >= a->button_count || a->buttons[i].action != node->action) return FALSE;
    char key[160];
    const char *label = accessible_label(a, i);
    return label && !g_strcmp0(label, atk_object_get_name(ATK_OBJECT(node))) &&
           !g_strcmp0(node->identity, accessible_identity(a, node->action, key, sizeof(key)));
}

static int accessible_count(AtkObject *object) { return (int)((MainlineAccessible *)object)->children->len; }

static AtkObject *accessible_child(AtkObject *object, int index)
{
    GPtrArray *children = ((MainlineAccessible *)object)->children;
    return index >= 0 && (unsigned)index < children->len ? g_object_ref(children->pdata[index]) : NULL;
}

static int accessible_index(AtkObject *object)
{
    AtkObject *parent = atk_object_get_parent(object);
    if (!parent || !G_TYPE_CHECK_INSTANCE_TYPE(parent, mainline_accessible_get_type())) return -1;
    GPtrArray *children = ((MainlineAccessible *)parent)->children;
    for (unsigned i = 0; i < children->len; i++) if (children->pdata[i] == object) return (int)i;
    return -1;
}

static AtkStateSet *accessible_states(AtkObject *object)
{
    MainlineAccessible *node = (MainlineAccessible *)object;
    AtkStateSet *states = atk_state_set_new();
    if (object != accessible_root && !atk_object_get_parent(object)) {
        atk_state_set_add_state(states, ATK_STATE_DEFUNCT);
        return states;
    }
    atk_state_set_add_state(states, ATK_STATE_VISIBLE);
    atk_state_set_add_state(states, ATK_STATE_SHOWING);
    AtkRole role = atk_object_get_role(object);
    if (role == ATK_ROLE_RADIO_BUTTON || role == ATK_ROLE_TOGGLE_BUTTON) {
        atk_state_set_add_state(states, ATK_STATE_CHECKABLE);
        if (node->checked) atk_state_set_add_state(states, ATK_STATE_CHECKED);
    }
    if (node->enabled) {
        atk_state_set_add_state(states, ATK_STATE_ENABLED);
        atk_state_set_add_state(states, ATK_STATE_SENSITIVE);
    }
    if (node->index >= 0) atk_state_set_add_state(states, ATK_STATE_FOCUSABLE);
    if (node->selected) atk_state_set_add_state(states, ATK_STATE_SELECTED);
    if (node->focused) atk_state_set_add_state(states, ATK_STATE_FOCUSED);
    if (atk_object_get_role(object) == ATK_ROLE_ENTRY) {
        bool viewer=node->action==A_FS_CARET&&accessible_app&&accessible_app->screen==FILE_TEXT;
        if(!viewer)atk_state_set_add_state(states, ATK_STATE_EDITABLE);
        atk_state_set_add_state(states, node->action==A_FS_CARET&&accessible_app&&
                                 (accessible_app->screen==FILE_EDIT||viewer) ?
                                 ATK_STATE_MULTI_LINE : ATK_STATE_SINGLE_LINE);
    }
    return states;
}

static void accessible_finalize(GObject *object)
{
    MainlineAccessible *node = (MainlineAccessible *)object;
    g_clear_pointer(&node->children, g_ptr_array_unref);
    g_free(node->identity);
    G_OBJECT_CLASS(mainline_accessible_parent_class)->finalize(object);
}

static void mainline_accessible_init(MainlineAccessible *node)
{
    node->children = g_ptr_array_new_with_free_func(g_object_unref);
    node->index = -1;
    node->enabled = true;
}

static void mainline_accessible_class_init(MainlineAccessibleClass *klass)
{
    G_OBJECT_CLASS(klass)->finalize = accessible_finalize;
    klass->get_n_children = accessible_count;
    klass->ref_child = accessible_child;
    klass->get_index_in_parent = accessible_index;
    klass->ref_state_set = accessible_states;
}

static void mainline_button_init(MainlineButton *node) { (void)node; }
static void mainline_button_class_init(MainlineButtonClass *klass) { (void)klass; }
static void mainline_entry_init(MainlineEntry *node) { (void)node; }
static void mainline_entry_class_init(MainlineEntryClass *klass) { (void)klass; }
static void mainline_slider_init(MainlineSlider *node) { (void)node; }
static void mainline_slider_class_init(MainlineSliderClass *klass) { (void)klass; }

static gboolean accessible_focus(AtkComponent *component)
{
    MainlineAccessible *node = (MainlineAccessible *)component;
    if (node->surface) {
        if (!accessible_current(node) || !node->surface->buttons[node->index].enabled) return FALSE;
        node->surface->focus = node->index;
        node->surface->dirty = true;
        return TRUE;
    }
    if (!accessible_current(node) || !accessible_app->buttons[node->index].enabled) return FALSE;
    accessible_app->focus = node->index;
    accessible_app->dirty = true;
    return TRUE;
}

static void accessible_extents(AtkComponent *component, gint *x, gint *y, gint *width, gint *height, AtkCoordType coord)
{
    MainlineAccessible *node = (MainlineAccessible *)component;
    bool control = node->index >= 0;
    Rect box = {0};
    if (node->surface) {
        /* a made surface: its frame is the surface, a control its rectangle in the surface's own layout */
        const ShellWlSurface *s = node->surface;
        if (!control) box = (Rect){0, 0, s->width, s->height};
        else if (!accessible_current(node) || !shell_wl_surface_control(s, node->index, &box)) box = (Rect){0};
        if (x) *x = box.x;
        if (y) *y = box.y;
        if (width) *width = box.w;
        if (height) *height = box.h;
        if (coord == ATK_XY_SCREEN && !s->layer_surface) {
            if (x) *x = G_MININT;
            if (y) *y = G_MININT;
        }
        return;
    }
    if (!control || accessible_current(node)) {
        Rect r = control ? accessible_app->buttons[node->index].r : (Rect){0, 0, CW, CH};
        if (shell_wl.page.layout.count) {
            if (!control) box = (Rect){0, 0, shell_wl.page.width, shell_wl.page.height};
            else if (!layout_control(&shell_wl.page.layout, r, &box)) box = (Rect){0};
        } else {
            int w = shell_wl.vw, h = shell_wl.vh;
            box = (Rect){shell_wl.vx + r.x * w / CW, shell_wl.vy + r.y * h / CH, r.w * w / CW, r.h * h / CH};
        }
    }
    if (x) *x = box.x;
    if (y) *y = box.y;
    if (width) *width = box.w;
    if (height) *height = box.h;
    if (coord == ATK_XY_SCREEN && !shell_wl.page.layer_surface) {
        /* xdg-shell does not disclose global coordinates. */
        if (x) *x = G_MININT;
        if (y) *y = G_MININT;
    }
}

static void component_interface(AtkComponentIface *iface)
{
    iface->grab_focus = accessible_focus;
    iface->get_extents = accessible_extents;
}

static gint accessible_actions(AtkAction *action)
{
    MainlineAccessible *node = (MainlineAccessible *)action;
    if (node->surface) return accessible_current(node) && !node->surface->buttons[node->index].hold_ms ? 1 : 0;
    return accessible_current(node) && !accessible_app->buttons[node->index].hold_ms ? 1 : 0;
}

static const gchar *accessible_action_name(AtkAction *action, gint index)
{
    return index == 0 && accessible_actions(action) ? "activate" : NULL;
}

static gboolean accessible_activate(AtkAction *action, gint index)
{
    MainlineAccessible *node = (MainlineAccessible *)action;
    if (node->surface) {
        if (index != 0 || !accessible_actions(action) || !node->surface->buttons[node->index].enabled) return FALSE;
        node->surface->focus = node->index;
        shell_wl_surface_activate(node->surface, accessible_app, node->index);
        return TRUE;
    }
    if (index != 0 || !accessible_actions(action) || !accessible_app->buttons[node->index].enabled) return FALSE;
    accessible_app->focus = node->index;
    tap_action(accessible_app, node->action);
    accessible_app->dirty = true;
    return TRUE;
}

static void action_interface(AtkActionIface *iface)
{
    iface->do_action = accessible_activate;
    iface->get_n_actions = accessible_actions;
    iface->get_name = accessible_action_name;
    iface->get_localized_name = accessible_action_name;
}

static int slider_minimum(const MainlineSlider *node)
{
    if (mobile_glass_slider(node->action)) return glass_ranges[node->action - D_GLASS_SLIDER].low;
    return node->action == A_QS_BRIGHTNESS ? 1 : 0;
}
static int slider_maximum(const MainlineSlider *node)
{
    if (mobile_theme_slider_action(node->action)) return mobile_theme_slider_max(node->action);
    return mobile_glass_slider(node->action) ? glass_ranges[node->action - D_GLASS_SLIDER].high : 100;
}
static void slider_number(GValue *value, gdouble number)
{
    g_value_init(value, G_TYPE_DOUBLE);
    g_value_set_double(value, number);
}
static void slider_current(AtkValue *object, GValue *value) { slider_number(value, ((MainlineSlider *)object)->value); }
static void slider_min(AtkValue *object, GValue *value) { slider_number(value, slider_minimum((MainlineSlider *)object)); }
static void slider_max(AtkValue *object, GValue *value) { slider_number(value, slider_maximum((MainlineSlider *)object)); }
static gdouble slider_increment(AtkValue *object)
{
    int action = ((MainlineSlider *)object)->action;
    if (mobile_theme_slider_action(action)) return 1;
    return mobile_glass_slider(action) ? glass_ranges[action - D_GLASS_SLIDER].step : 5;
}
static void slider_step(AtkValue *object, GValue *value) { slider_number(value, slider_increment(object)); }

static gboolean slider_request(MainlineSlider *node, gdouble next)
{
    if (!isfinite(next) || !accessible_current(node)) return FALSE;
    if (node->surface) {
        ShellWlSurface *s=node->surface;
        return s->buttons[node->index].enabled && s->spec.ops->set_level &&
               s->spec.ops->set_level(s,node->action,(int)lround(CLAMP(next,0,100)));
    }
    if (!accessible_app->buttons[node->index].enabled) return FALSE;
    int level = (int)lround(CLAMP(next, slider_minimum(node), slider_maximum(node)));
    if (mobile_glass_slider(node->action)) return mobile_glass_set(accessible_app, node->action - D_GLASS_SLIDER, level);
    if (mobile_theme_slider_action(node->action)) return mobile_theme_slider_set(accessible_app, node->action, level);
    return desktop_panel_adjust(accessible_app, node->action, level);
}

static gboolean slider_legacy_set(AtkValue *object, const GValue *value)
{
    return G_VALUE_HOLDS_DOUBLE(value) && slider_request((MainlineSlider *)object, g_value_get_double(value));
}

static void slider_set(AtkValue *object, gdouble next) { (void)slider_request((MainlineSlider *)object, next); }

static void slider_read(AtkValue *object, gdouble *out, gchar **text)
{
    MainlineSlider *node = (MainlineSlider *)object;
    *out = node->value;
    bool angle = mobile_glass_slider(node->action) && node->action < D_GLASS_SLIDER + GLASS_POWER;
    bool integer = mobile_theme_slider_action(node->action) && node->action >= D_THEME_SLIDER + 4;
    const char *format = angle ? "%d°" : integer ? "%d" : "%d%%";
    if (text) *text = node->enabled ? g_strdup_printf(format, node->value) : g_strdup(tr("Unavailable"));
}

static AtkRange *slider_range(AtkValue *object)
{
    return atk_range_new(slider_minimum((MainlineSlider *)object), slider_maximum((MainlineSlider *)object), NULL);
}

static void value_interface(AtkValueIface *iface)
{
    iface->get_current_value = slider_current;
    iface->get_minimum_value = slider_min;
    iface->get_maximum_value = slider_max;
    iface->get_minimum_increment = slider_step;
    iface->set_current_value = slider_legacy_set;
    iface->get_value_and_text = slider_read;
    iface->get_range = slider_range;
    iface->get_increment = slider_increment;
    iface->set_value = slider_set;
}

static char *accessible_query(App *a,int action,size_t *capacity)
{
    if (action == D_SEARCH && desktop_apps_visible(a)) {
        *capacity=sizeof(desktop_state.query);
        return desktop_state.query;
    }
    if (action == D_SETTINGS_SEARCH && desktop_settings_visible(a)) {
        *capacity=sizeof(desktop_settings.query);
        return desktop_settings.query;
    }
    if(action==A_TE_NAME&&a->screen==FILE_PROMPT&&a->fs_prompt_kind==J_THEME_NAME){
        *capacity=sizeof(a->editor.name);
        return a->fs_prompt;
    }
    if (text_document_fixed(a)&&a->screen!=FILE_DISCARD) {
        if(action==A_FS_CARET&&(a->screen==FILE_EDIT||desktop_text_fixed(a))){
            *capacity=sizeof(a->fs_text);
            return a->fs_text;
        }
        if(action==D_TEXT_FIND&&mobile_text.finding){
            *capacity=sizeof(mobile_text.query);
            return mobile_text.query;
        }
    }
    if(action==A_WEB_ADDRESS&&mobile_browser_fixed(a)&&a->web_mode==1){
        *capacity=sizeof(a->web_entry);
        return a->web_entry;
    }
    if (action == A_FS_CARET && accessible_file_prompt(a)) {
        *capacity=a->fs_prompt_kind==J_FS_QUERY?sizeof(a->fs_query):sizeof(a->fs_prompt);
        return a->fs_prompt;
    }
    return NULL;
}

static const char *entry_contents(gpointer object)
{
    MainlineAccessible *node = object;
    size_t capacity;
    if(node->surface){
        if(!accessible_current(node)||!node->surface->spec.ops->accessible_text)return "";
        const char *value=node->surface->spec.ops->accessible_text(node->surface,node->action);
        return value?value:"";
    }
    const char *query=accessible_current(node)?accessible_query(accessible_app,node->action,&capacity):NULL;
    return query?query:"";
}

static gchar *entry_range(AtkText *object, gint start, gint end)
{
    const char *s = entry_contents(object);
    gint count = (gint)g_utf8_strlen(s, -1);
    start = CLAMP(start, 0, count);
    end = end < 0 ? count : CLAMP(end, start, count);
    return g_utf8_substring(s, start, end);
}
static gint entry_length(AtkText *object) { return (gint)g_utf8_strlen(entry_contents(object), -1); }
static gunichar entry_character(AtkText *object, gint offset)
{
    return offset >= 0 && offset < entry_length(object) ?
        g_utf8_get_char(g_utf8_offset_to_pointer(entry_contents(object), offset)) : 0;
}
static App *entry_document(AtkText *object)
{
    MainlineAccessible *node=(MainlineAccessible *)object;
    if(accessible_current(node)&&node->action==A_FS_CARET&&
       text_document_fixed(accessible_app)&&accessible_app->screen==FILE_EDIT)return accessible_app;
    return NULL;
}

static gint entry_get_caret(AtkText *object)
{
    MainlineAccessible *node=(MainlineAccessible *)object;
    if(node->action==D_TEXT_FIND&&accessible_current(node)&&mobile_text.finding)
        return (gint)g_utf8_pointer_to_offset(mobile_text.query,mobile_text.query+mobile_text_query_caret());
    if(node->action==A_FS_CARET&&accessible_current(node)&&
       (desktop_file_fixed_dialog(accessible_app)||mobile_text_dialog_input(accessible_app))){
        const char *value=entry_contents(object);
        size_t cursor=MIN(strlen(value),accessible_app->prompt_cursor);
        return (gint)g_utf8_pointer_to_offset(value,value+cursor);
    }
    App *a=entry_document(object);
    return a?(gint)g_utf8_pointer_to_offset(a->fs_text,a->fs_text+MIN(a->fs_cursor,a->fs_length)):entry_length(object);
}

static gboolean entry_set_caret(AtkText *object,gint offset)
{
    MainlineAccessible *node=(MainlineAccessible *)object;
    if(offset<0||offset>entry_length(object))return FALSE;
    if(node->action==D_TEXT_FIND&&accessible_current(node)&&mobile_text.finding){
        const char *query=mobile_text.query;
        mobile_text_query_set_caret(accessible_app,(size_t)(g_utf8_offset_to_pointer(query,offset)-query));
        return TRUE;
    }
    if(node->action==A_FS_CARET&&accessible_current(node)&&
       (mobile_text_dialog_input(accessible_app)||desktop_file_fixed_dialog(accessible_app))){
        const char *path=accessible_app->fs_prompt;
        accessible_app->prompt_cursor=(size_t)(g_utf8_offset_to_pointer(path,offset)-path);
        accessible_app->dirty=true;
        return TRUE;
    }
    App *a=entry_document(object);
    if(!a)return FALSE;
    const char *position=g_utf8_offset_to_pointer(a->fs_text,offset);
    a->fs_cursor=(size_t)(position-a->fs_text);
    mobile_text.find_focus=false;
    mobile_text_stop_selection();
    a->fs_caret_follow=a->dirty=true;
    return TRUE;
}

static gint entry_selection_count(AtkText *object)
{
    App *a=entry_document(object);
    size_t start,end;
    if(!a)return 0;
    mobile_text_range(a,&start,&end);
    return start!=end;
}

static gchar *entry_selection(AtkText *object,gint number,gint *start,gint *end)
{
    App *a=entry_document(object);
    size_t first,last;
    if(!a||number||!entry_selection_count(object))return NULL;
    mobile_text_range(a,&first,&last);
    *start=(gint)g_utf8_pointer_to_offset(a->fs_text,a->fs_text+first);
    *end=(gint)g_utf8_pointer_to_offset(a->fs_text,a->fs_text+last);
    return g_strndup(a->fs_text+first,last-first);
}

static gboolean entry_add_selection(AtkText *object,gint start,gint end)
{
    App *a=entry_document(object);
    if(!a||start<0||start>=end||!entry_set_caret(object,end))return FALSE;
    mobile_text.anchor=(size_t)(g_utf8_offset_to_pointer(a->fs_text,start)-a->fs_text);
    mobile_text.select=true;
    return TRUE;
}

static gboolean entry_set_selection(AtkText *object,gint number,gint start,gint end)
{
    return !number&&entry_add_selection(object,start,end);
}

static gboolean entry_remove_selection(AtkText *object,gint number)
{
    return !number&&entry_selection_count(object)&&entry_set_caret(object,entry_get_caret(object));
}

static void text_interface(AtkTextIface *iface)
{
    iface->get_text = entry_range;
    iface->get_character_count = entry_length;
    iface->get_character_at_offset = entry_character;
    iface->get_caret_offset = entry_get_caret;
    iface->set_caret_offset = entry_set_caret;
    iface->get_n_selections = entry_selection_count;
    iface->get_selection = entry_selection;
    iface->add_selection = entry_add_selection;
    iface->set_selection = entry_set_selection;
    iface->remove_selection = entry_remove_selection;
}
static void entry_replace(AtkEditableText *object, const gchar *value)
{
    MainlineAccessible *node = (MainlineAccessible *)object;
    if (!value || !accessible_current(node)) return;
    if(node->surface){
        if(node->surface->spec.ops->set_text)node->surface->spec.ops->set_text(node->surface,node->action,value);
        return;
    }
    size_t capacity;
    char *query=accessible_query(accessible_app,node->action,&capacity);
    if(!query)return;
    /* The PC viewer publishes its text read-only; Edit text makes it editable. */
    if(node->action==A_FS_CARET&&accessible_app->screen==FILE_TEXT)return;
    size_t len = strnlen(value, capacity);
    if (len >= capacity || !g_utf8_validate(value, (gssize)len, NULL)) return;
    bool document=entry_document(ATK_TEXT(object))!=NULL;
    for (const char *p = value; *p; p = g_utf8_next_char(p)) {
        if(g_unichar_iscntrl(g_utf8_get_char(p))&&!(document&&(*p=='\t'||*p=='\n')))return;
    }
    if (!strcmp(query, value)) return;
    memcpy(query, value, len + 1);
    if (node->action == D_SETTINGS_SEARCH) desktop_settings_changed(accessible_app);
    else if (node->action == D_SEARCH) desktop_request_catalog(accessible_app, 120);
    else if (node->action == A_WEB_ADDRESS){
        desktop_browser_caret=desktop_browser_anchor=len;
        accessible_app->web_caret_at=accessible_app->now;
        accessible_app->dirty=true;
    }
    else if(document){
        accessible_app->fs_cursor=accessible_app->fs_length=len;
        accessible_app->fs_dirty=accessible_app->fs_caret_follow=accessible_app->dirty=true;
        mobile_text_stop_selection();
    }else if(node->action==D_TEXT_FIND){
        mobile_text.not_found=false;
        mobile_text_query_set_caret(accessible_app,len);
    }else {
        accessible_app->prompt_cursor = len;
        accessible_app->prompt_caret_follow = true;
        accessible_app->dirty = true;
    }
}
static void editable_interface(AtkEditableTextIface *iface) { iface->set_text_contents = entry_replace; }

static AtkObject *bridge_root(void) { return accessible_root; }
static const gchar *bridge_toolkit(void) { return "Mainline Shell"; }
static const gchar *bridge_version(void) { return "1"; }

static AtkObject *accessible_object(GType type, AtkRole role, const char *label)
{
    AtkObject *object = g_object_new(type, NULL);
    atk_object_initialize(object, NULL);
    atk_object_set_role(object, role);
    atk_object_set_name(object, label);
    return object;
}

static void accessible_add(AtkObject *parent, AtkObject *child)
{
    GPtrArray *children = ((MainlineAccessible *)parent)->children;
    g_ptr_array_add(children, child);
    atk_object_set_parent(child, parent);
    g_signal_emit_by_name(parent, "children-changed::add", (guint)(children->len-1), child);
}

static void accessible_trim(AtkObject *parent, unsigned len)
{
    GPtrArray *children = ((MainlineAccessible *)parent)->children;
    while (children->len > len) {
        unsigned i = children->len-1;
        AtkObject *child = children->pdata[i];
        g_signal_emit_by_name(parent, "children-changed::remove", i, child);
        atk_object_set_parent(child, NULL);
        ((MainlineAccessible *)child)->surface = NULL;
        atk_object_notify_state_change(child, ATK_STATE_DEFUNCT, TRUE);
        g_ptr_array_remove_index(children, i);
    }
}

static int accessible_toggle(const App *a, int action)
{
    switch (action) {
    case A_GLASS_MIRROR: return glass_mirror_wanted;
    case A_GLASS_REFRACTION: return glass_refraction_wanted;
    case A_GLASS_MOTION: return a->glass_motion&&(!desktop_glass_fixed(a)||desktop_motion_present());
    case A_GLASS_GPU: return gg.ready;
    case A_QS_WIFI: return a->wifi_on;
    case A_QS_BT: return a->bt.powered;
    case D_ROTATION: return desktop_rotation_enabled();
    case D_SETTINGS_MUTE: return desktop_sound_muted();
    case NOTICE_DND: return notices.dnd;
    default: return -1;
    }
}

static void accessible_sync(App *a)
{
    if (!accessible_running || !accessible_page) return;
    bool protected = accessible_protected(a);
    const char *prompt = accessible_file_prompt(a);
    const char *mkdir_error = !protected && !a->qs.visible ? desktop_file_mkdir_error(a) : NULL;
    const char *page = protected ? "Protected input" : a->qs.visible ? desktop_tab_label(TAB_TOOLS) :
        mobile_bt_pairing_fixed(a) ? mobile_bt_pairing_title(a) :
        prompt ? prompt : mobile_wifi_prompt(a)&&mobile_text_dialog_input(a) ? "Join a network" :
        desktop_file_fixed_dialog(a)&&desktop_file_rename_review(a) ? "Rename" :
        desktop_leaf_dialog(a) ? desktop_leaf_dialog_title(a) :
        desktop_leaf_column(a) ? (a->screen==FILE_INFO ? "Properties" : a->screen==FILE_VOLUME ? "Volume" : "Storage volumes") :
        a->screen == HOME ? (desktop_state.view == 1 ? "Applications" : desktop_state.view == 2 ?
                            (desktop_mobile_session ? "Windows" : "Running applications") :
                            desktop_state.view == 4 ? (notice_detail() ? "Notification" : "Notifications") : "Home") :
        a->screen == DISPLAY_SETTINGS ? (desktop_settings_window_fixed(a) ? "Displays" : "Display settings") : a->screen == SYSTEM ? "System information" : a->screen == POWER_CONFIRM ? "Power action" :
        a->screen == POWER || a->screen == POWER_MENU ? "Power" :
        a->screen == TOOLS ? (desktop_settings.group>=0&&!desktop_settings.query[0]?settings_groups[desktop_settings.group].label:"Settings") :
        a->screen == LANGUAGE ? "Language" :
        a->screen == GLASS_SETTINGS ? (desktop_settings_window_fixed(a) ? "Light and glass" : "Glass") : a->screen == THEME ? "Theme" : a->screen == ANIMATIONS ? "Animations" :
        a->screen == THEME_EDITOR ? te_label("Theme editor","Редактор теми","Themeneditor") :
        a->screen == WIFI ? "Wi-Fi" : a->screen == BT_PAGE ? "Bluetooth" :
        mobile_link_info_fixed(a) ? "Properties" :
        a->screen==RESULT&&mobile_text_dialog_fixed(a) ? "Not completed" :
        a->screen==FILE_CONFIRM&&mobile_text_dialog_fixed(a) ? (a->fs_pending.save_as ? "Save as" : "Write text") :
        text_document_fixed(a) ? (a->screen==FILE_EDIT ? "Edit text" : a->screen==FILE_DISCARD ? "Discard edits?" : "Text file") :
        a->screen == FILE_VOLUMES ? "Storage volumes" : a->screen == FILE_BROWSER ? "Files" : a->screen == TERMINAL ? "Terminal" :
        a->screen == PLAYER ? "Media player" : a->screen == WEB_BROWSER ? (a->web_page == 1 ? "Downloads" :
            mobile_browser_leaf_fixed(a) && a->web_page == 2 ? "Browser settings" : "Web browser") : "Mainline Shell";
    if (g_strcmp0(atk_object_get_name(accessible_page), tr(page))) {
        accessible_trim(accessible_page, 0);
        atk_object_set_name(accessible_page, tr(page));
    }
    if (!protected && !a->qs.visible && a->screen == POWER_CONFIRM &&
        (a->power_intent == D_LOGOUT||desktop_power_fixed(a)||mobile_system_fixed(a))) {
        char details[512];
        snprintf(details, sizeof(details), "%s\n%s", tr(desktop_power_question(a->power_intent)),
                 tr(desktop_power_warning));
        if (g_strcmp0(atk_object_get_description(accessible_page), details))
            atk_object_set_description(accessible_page, details);
    } else if (!protected && mobile_bt_pairing_fixed(a)) {
        char details[512],code[sizeof(a->bt.pairing_passkey)+2]="";
        if(a->bt.pairing_kind!=3)mobile_bt_pairing_code(a,code,sizeof(code));
        bool waiting=mobile_bt_keyboard(a)||desktop_bt_pair_pending(a);
        snprintf(details,sizeof(details),"%s\n%s%s%s%s%s",a->bt.pairing_name,tr(mobile_bt_pairing_instruction(a)),
                 code[0]?"\n":"",code,waiting?"\n":"",waiting?tr("Waiting..."):"");
        if(g_strcmp0(atk_object_get_description(accessible_page),details))
            atk_object_set_description(accessible_page,details);
    } else if (!protected && desktop_windows_visible(a) && mobile_home_fixed(a)) {
        char details[192];
        mobile_overview_summary(details,sizeof(details));
        if(g_strcmp0(atk_object_get_description(accessible_page),details))
            atk_object_set_description(accessible_page,details);
    } else if (!protected && mobile_link_info_fixed(a)) {
        char details[3*PATH_LEN+sizeof(a->fs_selected.name)+192];
        snprintf(details,sizeof(details),"%s\n%s: %s\n%s: %s\n%s: %s",a->fs_selected.name,
                 tr("PATH"),a->fs_selected.path,tr("LINK TEXT"),mobile_link_info_raw_target(a),
                 tr("RESOLVED INSIDE THIS VOLUME"),mobile_link_info_resolved_target(a));
        if(g_strcmp0(atk_object_get_description(accessible_page),details))
            atk_object_set_description(accessible_page,details);
    } else if (!protected && mobile_wifi_prompt(a)&&mobile_text_dialog_input(a)) {
        const char *description=mobile_wifi_join_problem(a);
        if(!description&&a->fs_prompt_kind==J_WIFI_PASS&&!a->wifi_edit_fixed)
            description="Leave the password empty for an open network.";
        const char *label=description?tr(description):"";
        if(g_strcmp0(atk_object_get_description(accessible_page),label))
            atk_object_set_description(accessible_page,label);
    } else if (!protected && a->screen==RESULT&&mobile_text_dialog_fixed(a)) {
        char details[sizeof(a->message)+sizeof(a->status)+8];
        snprintf(details,sizeof(details),"%s · %s",a->status,a->message);
        if(g_strcmp0(atk_object_get_description(accessible_page),details))atk_object_set_description(accessible_page,details);
    } else if (!protected && a->screen==FILE_CONFIRM&&mobile_text_dialog_fixed(a)) {
        char details[PATH_LEN+136];
        snprintf(details,sizeof(details),"%s · %s",a->fs_pending.volume,a->fs_pending.path);
        if(g_strcmp0(atk_object_get_description(accessible_page),details))atk_object_set_description(accessible_page,details);
    } else if (!protected && !a->qs.visible && a->screen == SYSTEM) {
        char details[2048] = "";
        for (unsigned n = 0; n < a->sys_row_count; n++) {
            const SysRow *row = &a->sys_rows[n];
            if (n) append(details, sizeof(details), "\n");
            append(details, sizeof(details), tr(row->label));
            append(details, sizeof(details), "  ");
            append(details, sizeof(details), row->value);
        }
        if (g_strcmp0(atk_object_get_description(accessible_page), details))
            atk_object_set_description(accessible_page, details);
    } else if (!protected && ((!a->qs.visible && a->screen == HOME && desktop_state.view == 4)||
               (mobile_panel_fixed(a)&&desktop_panel_notices))) {
        if(notice_detail())accessible_notice_description(accessible_page,notice_detail());
        else{
            const char *description=!notices.ready?tr("Notification history requires the dedicated session service"):
                                    !notices.total?tr("No notifications"):"";
            if(g_strcmp0(atk_object_get_description(accessible_page),description))
                atk_object_set_description(accessible_page,description);
        }
    } else if (!protected && !a->qs.visible && a->screen == DISPLAY_SETTINGS) {
        if (g_strcmp0(atk_object_get_description(accessible_page), desktop_display.description))
            atk_object_set_description(accessible_page, desktop_display.description);
    } else if (!protected && !a->qs.visible && a->screen==THEME_EDITOR) {
        if (g_strcmp0(atk_object_get_description(accessible_page),a->editor_warning))
            atk_object_set_description(accessible_page,a->editor_warning);
    } else if (!protected && (desktop_theme_fixed(a)||(mobile_theme_fixed(a)&&a->screen==THEME))) {
        char current[160];
        snprintf(current,sizeof(current),tr("Current theme: %s"),ui_theme->name);
        if (g_strcmp0(atk_object_get_description(accessible_page), current))
            atk_object_set_description(accessible_page, current);
    } else if (!protected && desktop_file_fixed_dialog(a) && desktop_file_rename_review(a)) {
        const FileRequest *q=&a->fs_pending;
        char status[64],details[2*PATH_LEN+512];
        snprintf(status,sizeof(status),tr("Path %u / %u"),a->fs_confirm_page+1,desktop_file_review_pages(q));
        snprintf(details,sizeof(details),"%s\n%s: %s\n%s: %s\n%s: %s\n%s",status,tr("VOLUME"),q->volume,
                 tr("PATH"),q->path,tr("DESTINATION"),q->destination,
                 tr("The destination must be a new name. Existing files will not be replaced."));
        if (g_strcmp0(atk_object_get_description(accessible_page),details))
            atk_object_set_description(accessible_page,details);
    } else if (!protected && desktop_leaf_dialog(a)) {
        char details[2*PATH_LEN+768];
        desktop_leaf_dialog_description(a,details,sizeof(details));
        if (g_strcmp0(atk_object_get_description(accessible_page),details))
            atk_object_set_description(accessible_page,details);
    } else if (!protected && desktop_file_fixed_dialog(a) && desktop_file_target_prompt(a)) {
        char details[PATH_LEN+384];
        snprintf(details,sizeof(details),"%s\n%s\n%s\n%s",desktop_file_dialog_target_context_title(a),
                 desktop_file_dialog_target_context_path(a),tr("Enter a path relative to the volume root."),
                 desktop_file_dialog_target_note(a));
        if (g_strcmp0(atk_object_get_description(accessible_page),details))
            atk_object_set_description(accessible_page,details);
    } else if (!protected && mobile_file_volumes_fixed(a)) {
        const char *status=mobile_file_volumes_status(a);
        const char *description=status?status:"";
        if (g_strcmp0(atk_object_get_description(accessible_page),description))
            atk_object_set_description(accessible_page,description);
    } else if (!protected && !a->qs.visible && a->screen == FILE_BROWSER) {
        const FileVolume *volume = current_volume(a);
        const bool home = volume && !strcmp(volume->id, "home");
        char path[PATH_LEN + 2];
        g_snprintf(path, sizeof(path), "%s%s", home ? "~" : "",
                   home && !strcmp(a->fs_path, "/") ? "" : a->fs_path);
        const char *description = desktop_files.menu == FILE_MENU_SORT ? tr(desktop_file_sort_label) : path;
        if (g_strcmp0(atk_object_get_description(accessible_page), description))
            atk_object_set_description(accessible_page, description);
    } else if (mkdir_error) {
        if (g_strcmp0(atk_object_get_description(accessible_page), mkdir_error))
            atk_object_set_description(accessible_page, mkdir_error);
    } else if (atk_object_get_description(accessible_page) && *atk_object_get_description(accessible_page)) {
        atk_object_set_description(accessible_page, "");
    }
    unsigned seen = 0;
    GPtrArray *children = ((MainlineAccessible *)accessible_page)->children;
    for (int i = 0; !protected && i < a->button_count; i++) {
        int action=a->buttons[i].action;
        /* Publish the form actions while keeping password key focus private. */
        if(a->fs_prompt_kind==J_WIFI_PASS&&a->screen==FILE_PROMPT&&
           (action>=A_KB_KEY&&action<A_KB_KEY+a->keyboard_count))continue;
        const char *label = accessible_label(a, i);
        if (!label || !*label) continue;
        Button *button = &a->buttons[i];
        bool effect = button->action >= A_EFFECTS && button->action < A_EFFECTS + FX_COUNT;
        bool lens = button->action >= D_APP_LENS && button->action < D_APP_LENS + APP_LENS_COUNT;
        bool animation = button->action >= A_ANIMATION_ITEM && button->action < A_ANIMATION_ITEM + ANIMATION_COUNT;
        bool language = button->action >= A_LANGUAGE_ITEM && button->action < A_LANGUAGE_ITEM + LANGUAGE_COUNT;
        const Theme *theme = accessible_theme(a, button->action);
        bool glass_slider = mobile_glass_slider(button->action);
        bool theme_slider = mobile_theme_slider_action(button->action);
        bool slider = glass_slider || theme_slider || button->action == A_QS_BRIGHTNESS || button->action == A_QS_VOLUME;
        int toggle = accessible_toggle(a, button->action);
        size_t capacity;
        const char *query=accessible_query(a,button->action,&capacity);
        bool entry=query!=NULL;
        MainlineAccessible *node = seen < children->len ? children->pdata[seen] : NULL;
        char key[160];
        const char *identity = accessible_identity(a, button->action, key, sizeof(key));
        bool address_role_changed=node&&button->action==A_WEB_ADDRESS&&mobile_browser_fixed(a)&&
            entry!=(atk_object_get_role(ATK_OBJECT(node))==ATK_ROLE_ENTRY);
        if (!node || address_role_changed || node->action != button->action || g_strcmp0(node->identity, identity) ||
            g_strcmp0(atk_object_get_name(ATK_OBJECT(node)), label)) {
            accessible_trim(accessible_page, seen);
            AtkRole role = entry ? ATK_ROLE_ENTRY : slider ? ATK_ROLE_SLIDER :
                (effect || lens || theme || animation || language) ? ATK_ROLE_RADIO_BUTTON :
                toggle >= 0 ? ATK_ROLE_TOGGLE_BUTTON : ATK_ROLE_PUSH_BUTTON;
            GType type = entry ? mainline_entry_get_type() : slider ? mainline_slider_get_type() : mainline_button_get_type();
            node = (MainlineAccessible *)accessible_object(type, role, label);
            node->index = i;
            node->action = button->action;
            node->identity = g_strdup(identity);
            node->enabled = button->enabled;
            const DesktopNotice *row = accessible_notice_row(a, button->action);
            if (row) accessible_notice_description(ATK_OBJECT(node), row);
            accessible_add(accessible_page, ATK_OBJECT(node));
        }
        seen++;
        node->index = i;
        if(mobile_file_volumes_fixed(a)&&button->action>=A_FS_VOLUME_ITEM&&button->action<A_FS_VOLUME_ITEM+a->volume_count){
            const FileVolume *volume=&a->volumes[button->action-A_FS_VOLUME_ITEM];
            char size[64],detail[256];
            human_bytes(volume->bytes,size,sizeof(size));
            snprintf(detail,sizeof(detail),"%s · %s · %s · %s",tr(volume_type_label(volume)),
                     volume->fs_type[0]?volume->fs_type:tr("raw"),volume->bytes?size:tr("size unknown"),
                     mobile_file_volume_status(volume));
            if(g_strcmp0(atk_object_get_description(ATK_OBJECT(node)),detail))
                atk_object_set_description(ATK_OBJECT(node),detail);
        }
        if (slider) {
            int current = glass_slider ? glass_setting(button->action - D_GLASS_SLIDER) :
                          theme_slider ? mobile_theme_slider_value(a, button->action) : desktop_panel_level(a, button->action);
            int level = CLAMP(current, slider_minimum(node), slider_maximum(node));
            if (node->value != level) {
                node->value = level;
                g_signal_emit_by_name(node, "value-changed", (gdouble)level, NULL);
            }
        }
        bool checked = (effect && button->action == A_EFFECTS + (int)ui_effects) || (theme && desktop_theme_selected(a,theme)) ||
            (lens && button->action == D_APP_LENS + mainline_app_lens_shape) ||
            (animation && button->action == A_ANIMATION_ITEM + (int)a->animation) ||
            (language && button->action == A_LANGUAGE_ITEM + (int)ui_language) ||
            (toggle > 0 && button->enabled);
        if (node->checked != checked) {
            node->checked = checked;
            atk_object_notify_state_change(ATK_OBJECT(node), ATK_STATE_CHECKED, checked);
        }
        if (node->enabled != button->enabled) {
            node->enabled = button->enabled;
            atk_object_notify_state_change(ATK_OBJECT(node), ATK_STATE_ENABLED, node->enabled);
            atk_object_notify_state_change(ATK_OBJECT(node), ATK_STATE_SENSITIVE, node->enabled);
        }
        bool focused = a->focus == i;
        if (focused != node->focused) {
            node->focused = focused;
            atk_object_notify_state_change(ATK_OBJECT(node), ATK_STATE_FOCUSED, focused);
        }
        if (entry && g_strcmp0(atk_object_get_description(ATK_OBJECT(node)), query)) {
            const char *old = atk_object_get_description(ATK_OBJECT(node));
            int removed = old ? (int)g_utf8_strlen(old, -1) : 0;
            if (removed) g_signal_emit_by_name(node, "text-changed::delete", 0, removed);
            atk_object_set_description(ATK_OBJECT(node), query);
            int added = entry_length(ATK_TEXT(node));
            if (added) g_signal_emit_by_name(node, "text-changed::insert", 0, added);
        }
        if (entry) {
            int caret = entry_get_caret(ATK_TEXT(node));
            if (node->caret != caret) {
                node->caret = caret;
                g_signal_emit_by_name(node, "text-caret-moved", caret);
            }
        }
    }
    accessible_trim(accessible_page, seen);
}

/* NAME: the application's name in AT-SPI; PAGE: the renderer has a page (its frame is "Home" at first). */
static void accessible_start_named(App *a, const char *name, bool page)
{
    if (!getenv("DBUS_SESSION_BUS_ADDRESS") || !g_strcmp0(getenv("NO_AT_BRIDGE"), "1")) return;
    accessible_app = a;
    accessible_root = accessible_object(mainline_accessible_get_type(), ATK_ROLE_APPLICATION, name);
    if (page) {
        accessible_page = accessible_object(mainline_accessible_get_type(), ATK_ROLE_FRAME, "Home");
        accessible_add(accessible_root, accessible_page);
    }
    AtkUtilClass *util = g_type_class_ref(ATK_TYPE_UTIL);
    util->get_root = bridge_root;
    util->get_toolkit_name = bridge_toolkit;
    util->get_toolkit_version = bridge_version;
    g_type_class_unref(util);
    accessible_running = atk_bridge_adaptor_init(NULL, NULL) == 0;
    for (int n = 0; n < MS_WL_SURFACES; n++) if (shell_wl.surfaces[n]) accessible_surface_added(shell_wl.surfaces[n]);
}
static void accessible_start(App *a) { accessible_start_named(a, "Mainline Shell", true); }

/* Each made surface is one FRAME (or WINDOW) under the application, named by its title. */
static void accessible_surface_added(ShellWlSurface *s)
{
    if (!accessible_running || !accessible_root || s->accessible) return;
    AtkObject *frame = accessible_object(mainline_accessible_get_type(),
                                         s->spec.accessible_window ? ATK_ROLE_WINDOW : ATK_ROLE_FRAME, s->title);
    ((MainlineAccessible *)frame)->surface = s;
    s->accessible = frame;
    accessible_add(accessible_root, frame);
}

static void accessible_surface_removed(ShellWlSurface *s)
{
    AtkObject *frame = s->accessible;
    s->accessible = NULL;
    if (!frame || !accessible_root) return;
    accessible_trim(frame, 0);
    GPtrArray *children = ((MainlineAccessible *)accessible_root)->children;
    for (unsigned i = 0; i < children->len; i++) {
        if (children->pdata[i] != frame) continue;
        ((MainlineAccessible *)frame)->surface = NULL;
        g_signal_emit_by_name(accessible_root, "children-changed::remove", i, frame);
        atk_object_set_parent(frame, NULL);
        atk_object_notify_state_change(frame, ATK_STATE_DEFUNCT, TRUE);
        g_ptr_array_remove_index(children, i);
        return;
    }
}

static AtkRole accessible_surface_role(int role)
{
    switch (role) {
    case SHELL_WL_ROLE_MENU_ITEM: return ATK_ROLE_MENU_ITEM;
    case SHELL_WL_ROLE_TOGGLE: case SHELL_WL_ROLE_TOGGLE_ON: return ATK_ROLE_TOGGLE_BUTTON;
    case SHELL_WL_ROLE_LIST: return ATK_ROLE_LIST;
    case SHELL_WL_ROLE_LIST_ITEM: return ATK_ROLE_LIST_ITEM;
    case SHELL_WL_ROLE_SEARCH: return ATK_ROLE_ENTRY;
    case SHELL_WL_ROLE_SLIDER: return ATK_ROLE_SLIDER;
    case SHELL_WL_ROLE_LABEL: return ATK_ROLE_LABEL;
    default: return ATK_ROLE_PUSH_BUTTON;
    }
}

/* The controls of every made surface, as accessible_sync keeps the page's. */
static void accessible_sync_surfaces(void)
{
    if (!accessible_running) return;
    for (int n = 0; n < MS_WL_SURFACES; n++) {
        ShellWlSurface *s = shell_wl.surfaces[n];
        if (!s || !s->accessible) continue;
        AtkObject *frame = s->accessible;
        if (g_strcmp0(atk_object_get_name(frame), s->title)) atk_object_set_name(frame, s->title);
        GPtrArray *children = ((MainlineAccessible *)frame)->children;
        unsigned seen = 0;
        for (int i = 0; i < s->button_count; i++) {
            const char *label = s->labels[i];
            if (!*label) continue;
            int kind = s->spec.ops->accessible_role ? s->spec.ops->accessible_role(s, i) : SHELL_WL_ROLE_BUTTON;
            AtkRole role = accessible_surface_role(kind);
            MainlineAccessible *node = seen < children->len ? children->pdata[seen] : NULL;
            if (!node || node->action != s->buttons[i].action || atk_object_get_role(ATK_OBJECT(node)) != role ||
                g_strcmp0(atk_object_get_name(ATK_OBJECT(node)), label)) {
                accessible_trim(frame, seen);
                GType type=role==ATK_ROLE_ENTRY?mainline_entry_get_type():role==ATK_ROLE_SLIDER?mainline_slider_get_type():mainline_button_get_type();
                node = (MainlineAccessible *)accessible_object(type, role, label);
                node->surface = s;
                node->action = s->buttons[i].action;
                node->enabled = s->buttons[i].enabled;
                accessible_add(frame, ATK_OBJECT(node));
            }
            seen++;
            node->index = i;
            if(s->spec.ops->description){
                const char *detail=s->spec.ops->description(s,node->action);
                if(g_strcmp0(atk_object_get_description(ATK_OBJECT(node)),detail))
                    atk_object_set_description(ATK_OBJECT(node),detail?detail:"");
            }
            bool selected=s->spec.ops->selected&&s->spec.ops->selected(s,node->action);
            if(selected!=node->selected){node->selected=selected;atk_object_notify_state_change(ATK_OBJECT(node),ATK_STATE_SELECTED,selected);}
            if(role==ATK_ROLE_SLIDER&&s->spec.ops->get_level){
                int v=s->spec.ops->get_level(s,node->action);
                if(v!=node->value){node->value=v;g_object_notify(G_OBJECT(node),"accessible-value");}
            }
            bool checked = kind == SHELL_WL_ROLE_TOGGLE_ON;
            if (node->checked != checked) {
                node->checked = checked;
                atk_object_notify_state_change(ATK_OBJECT(node), ATK_STATE_CHECKED, checked);
            }
            if (node->enabled != s->buttons[i].enabled) {
                node->enabled = s->buttons[i].enabled;
                atk_object_notify_state_change(ATK_OBJECT(node), ATK_STATE_ENABLED, node->enabled);
                atk_object_notify_state_change(ATK_OBJECT(node), ATK_STATE_SENSITIVE, node->enabled);
            }
            bool focused = s->focus == i && s->keyboard_focused;
            if (focused != node->focused) {
                node->focused = focused;
                atk_object_notify_state_change(ATK_OBJECT(node), ATK_STATE_FOCUSED, focused);
            }
        }
        accessible_trim(frame, seen);
    }
}

static void accessible_stop(void)
{
    if (accessible_running) atk_bridge_adaptor_cleanup();
    for (int n = 0; n < MS_WL_SURFACES; n++) if (shell_wl.surfaces[n]) accessible_surface_removed(shell_wl.surfaces[n]);
    accessible_running = false;
    accessible_app = NULL;
    accessible_page = NULL;
    g_clear_object(&accessible_root);
}

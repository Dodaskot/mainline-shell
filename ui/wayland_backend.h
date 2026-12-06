/* SPDX-License-Identifier: MIT
 * Wayland output/input adapter for the existing recovery UI.
 * This translation unit is unprivileged; the compositor owns DRM and evdev.
 * wl_shm buffers remain immutable until wl_buffer.release.
 */
#ifndef MAINLINE_WAYLAND_BACKEND_H
#define MAINLINE_WAYLAND_BACKEND_H
#include <wayland-client.h>
#include <wayland-cursor.h>
#include <xkbcommon/xkbcommon.h>
#include <xkbcommon/xkbcommon-compose.h>
#include <locale.h>
#include "wayland_profile.h"
#include "wayland_layout.h"
#include "desktop_window_light.h"
#include "desktop_window_resize.h"
#include "fractional-scale-client-protocol.h"
#include "viewporter-client-protocol.h"
#include "xdg-shell-client-protocol.h"
#include "wlr-layer-shell-client-protocol.h"
#include "wlr-foreign-toplevel-client-protocol.h"
#include "mainline-overview-v1-client-protocol.h"
#include "ext-session-lock-v1-client-protocol.h"
#include "idle-inhibit-v1-client-protocol.h"
#include "desktop_protocol_client.h"

typedef struct {
    struct zwlr_foreign_toplevel_handle_v1 *handle;
    char title[256],app_id[192];
    bool active,minimized,fullscreen;uint32_t id;
    uint64_t activation_order;
} ShellWlWindow;
typedef struct {
    struct wl_output *handle;
    uint32_t name;
    int scale,transform,width,height;
    char connector[64];
    bool layer_rejected;
} ShellWlOutput;
typedef struct {
    struct wl_data_offer *proxy;
    unsigned preference;
    char mime[sizeof("text/plain;charset=utf-8")];
} ShellWlTextOffer;
typedef struct {
    uint32_t *pixels;
    ShellLayout layout;
    int width,height,raster_width,raster_height;
    unsigned int revision;
    bool mapped,stale;
} ShellReflowBackdrop;
#include "wayland_surface.h"
/* Protocols a mode (shell_modes, recovery_ui.c) binds besides the connection's own. */
#include "virtual-keyboard-client.h"
enum { SHELL_WL_BIND_DESKTOP=1, SHELL_WL_BIND_OVERVIEW=2, SHELL_WL_BIND_SESSION_LOCK=4, SHELL_WL_BIND_VIRTUAL_KEYBOARD=8 };
/* The connection, and the page's own state beside its surface (shell_wl.page). */
typedef struct ShellWayland {
    App *app;
    ShellWlSurface page;
    ShellWlSurface *surfaces[MS_WL_SURFACES];          /* made with shell_wl_surface_create() */
    ShellWlSurface *pointer_focus,*keyboard_focus;
    uint32_t *surface_canvas;                          /* the shared canvas made surfaces draw in */
    bool extra_surfaces;                               /* bind what made surfaces need (viewporter, fractional) */
    unsigned mode_globals;                             /* SHELL_WL_BIND_*: the protocols a mode asked for */
    struct ext_session_lock_manager_v1 *session_lock_manager;
    struct zwp_idle_inhibit_manager_v1 *idle_inhibit_manager;
    struct zwp_idle_inhibitor_v1 *media_inhibitor;
    uint32_t idle_inhibit_name;
    struct zwp_virtual_keyboard_manager_v1 *virtual_keyboard_manager;
    struct mainline_overview_v1 *overview;
    struct mainline_overview_view_v1 *mobile_previews;
    struct mainline_preview_privacy_v1 *preview_privacy;
    bool preview_hidden;
    ShellReflowBackdrop reflow_backdrop;
    struct wl_display *display;
    struct wl_registry *registry;
    struct wl_compositor *compositor;
    struct wl_shm *shm;
    struct xdg_wm_base *wm;
    struct wl_seat *seat;
    struct wl_pointer *pointer;
    struct wl_surface *cursor_surface;
    struct wl_cursor_theme *cursor_theme;
    int cursor_scale;
    uint32_t cursor_serial;
    bool native_cursor;
    enum xdg_toplevel_resize_edge cursor_edge, resize_press;
    bool resize_blocked;
    struct wl_keyboard *keyboard;
    struct wl_touch *touch;
    struct wl_data_device_manager *data_manager;
    struct wl_data_device *data_device;
    struct wl_data_source *copy_source;
    ShellWlTextOffer pending_offer, selection_offer;
    uint32_t data_manager_name, selection_action_serial;
    size_t copy_length;
    char *copy_text;  /* the selection we own, any length (terminal scrollback) */
    GPid copy_writer;
    guint copy_writer_watch;
    struct zwlr_layer_shell_v1 *layer_shell;
    struct zwlr_foreign_toplevel_manager_v1 *toplevel_manager;
    struct wp_fractional_scale_manager_v1 *fractional_manager;
    struct wp_viewporter *viewporter;
    /* The phone's bar under an external application: the layer surface is then only the strip at the bottom of
       the output, and shows that strip of the frame. geometry is the SHELL_GEOMETRY_* last committed, with the
       surface size and strip height it was committed for; strip_offset maps the strip's rows to the frame's. */
    struct wp_viewport *strip_viewport;
    int geometry,geometry_width,geometry_height,strip_height,strip_offset,touch_offset;
    Rect mobile_input_body;
    int mobile_input_edge;
    bool client_fullscreen;
    struct wl_callback *motion_probe;
    DesktopWindowLight window_light;
    uint64_t last_visible,frame_requested,probe_requested;
    int motion_transform;
    bool motion_visible;
    struct xkb_context *xkb;
    struct xkb_keymap *keymap;
    struct xkb_state *keys;
    struct xkb_compose_table *compose_table;
    struct xkb_compose_state *compose;
    ShellWlWindow windows[WINDOW_ACTION_CAPACITY];
    ShellWlOutput outputs[MS_WL_OUTPUTS];
    unsigned compositor_version,layer_version;
    uint32_t compositor_name,shm_name,wm_name,seat_name,next_window_id,mobile_output;
    uint64_t activation_order;
    int vx,vy,vw,vh,touch_id,touch_x,touch_y;
    int bounds_width,bounds_height;
    unsigned touch_count;bool touch_blocked;
    int repeat_rate,repeat_delay;
    uint32_t repeat_key;
    uint64_t repeat_at;
    uint32_t file_confirm_key;
    bool file_confirm_contact;
    double pointer_x,pointer_y,axis;
    bool closed,pointer_pressed,overlay;
    bool browser_mouse,browser_touch;
    bool browser_focus_sent;
    pid_t browser_focus_pid;
    bool square_frame;
    bool mobile,mobile_apps,mobile_activated,mobile_keyboard_target;
    int canvas_scale_rejected;
    char pid_path[PATH_LEN];
    int pid_fd;
} ShellWayland;
static ShellWayland shell_wl={.touch_id=-1,.pid_fd=-1};
/* A renderer mode without a page (the table in main, recovery_ui.c): --chrome OUTPUT, --lock, --banners.
   start makes the mode's surfaces once the connection is up (false ends the process); tick runs every loop turn;
   stop before the connection closes. accessible_name is the application's name in AT-SPI (%s: the argument). */
typedef struct {
    const char *option,*argument,*summary;
    bool (*start)(App *a,const char *argument);
    void (*tick)(App *a);
    void (*stop)(App *a);
    const char *accessible_name;
    unsigned globals;            /* SHELL_WL_BIND_* */
} ShellWlMode;
static const ShellWlMode *shell_wl_mode;
static const char *shell_wl_mode_argument;
enum { SHELL_GEOMETRY_PAGE, SHELL_GEOMETRY_STRIP, SHELL_GEOMETRY_TALL };
static bool shell_wl_output_logical(const ShellWayland *w,int *width,int *height);
static bool shell_wl_size(int width,int height);
static volatile sig_atomic_t shell_wl_toggle, shell_wl_home, shell_wl_apps, shell_wl_windows, shell_wl_panel, shell_wl_caption;
static void shell_wl_update_cursor(ShellWayland *w,bool force);

static const char shell_wl_copy_mime[] = "text/plain;charset=utf-8";

static void shell_wl_copy_reap(GPid pid,int status,gpointer data){
    (void)pid;(void)status;
    ShellWayland *w=data;
    w->copy_writer=0;
    w->copy_writer_watch=0;
}

static void shell_wl_copy_send(void *data,struct wl_data_source *source,const char *mime,int32_t fd){
    ShellWayland *w=data;
    if(source==w->copy_source&&!w->copy_writer&&
            (!strcmp(mime,shell_wl_copy_mime)||!strcmp(mime,"text/plain")||
             !strcmp(mime,"UTF8_STRING")||!strcmp(mime,"TEXT"))){
        /* An unfed pipe must never block the UI or keep the session alive. */
        pid_t child=fork();
        if(child==0){
            signal(SIGALRM,SIG_DFL);
            signal(SIGPIPE,SIG_DFL);
            alarm(5);
            if(dup2(fd,STDOUT_FILENO)<0)_exit(1);
            (void)close_range(3,~0u,0);
            size_t offset=0;
            while(offset<w->copy_length){
                ssize_t count=write(STDOUT_FILENO,w->copy_text+offset,w->copy_length-offset);
                if(count<0&&errno==EINTR)continue;
                if(count<=0)_exit(1);
                offset+=(size_t)count;
            }
            _exit(0);
        }
        if(child>0){
            w->copy_writer=child;
            w->copy_writer_watch=g_child_watch_add(child,shell_wl_copy_reap,w);
        }
    }
    close(fd);
}

static void shell_wl_copy_target(void *data,struct wl_data_source *source,const char *mime){
    (void)data;(void)source;(void)mime;
}

static void shell_wl_copy_cancel(void *data,struct wl_data_source *source){
    ShellWayland *w=data;
    if(w->copy_source==source)w->copy_source=NULL;
    wl_data_source_destroy(source);
}

static const struct wl_data_source_listener shell_wl_copy_listener={
    .target=shell_wl_copy_target,.send=shell_wl_copy_send,.cancelled=shell_wl_copy_cancel
};

static void shell_wl_clear_offer(ShellWlTextOffer *offer){
    if(offer->proxy)wl_data_offer_destroy(offer->proxy);
    *offer=(ShellWlTextOffer){0};
}

static void shell_wl_offer_mime(void *data,struct wl_data_offer *offer,const char *mime){
    ShellWayland *w=data;
    ShellWlTextOffer *pending=&w->pending_offer;
    if(pending->proxy!=offer)return;
    unsigned preference=!g_ascii_strcasecmp(mime,shell_wl_copy_mime)?3:
        !strcmp(mime,"UTF8_STRING")?2:!g_ascii_strcasecmp(mime,"text/plain")?1:0;
    if(preference<=pending->preference)return;
    pending->preference=preference;
    copy(pending->mime,sizeof(pending->mime),mime);
}

static const struct wl_data_offer_listener shell_wl_offer_listener={.offer=shell_wl_offer_mime};

static void shell_wl_offer(void *data,struct wl_data_device *device,struct wl_data_offer *offer){
    (void)device;
    ShellWayland *w=data;
    shell_wl_clear_offer(&w->pending_offer);
    w->pending_offer.proxy=offer;
    wl_data_offer_add_listener(offer,&shell_wl_offer_listener,w);
}

static void shell_wl_selection(void *data,struct wl_data_device *device,struct wl_data_offer *offer){
    (void)device;
    ShellWayland *w=data;
    clipboard_cancel_browser();
    shell_wl_clear_offer(&w->selection_offer);
    /* The core protocol introduces the selection offer and its MIME types
     * immediately before this event. Read it only on an explicit Paste. */
    if(offer&&offer==w->pending_offer.proxy){
        w->selection_offer=w->pending_offer;
        w->pending_offer=(ShellWlTextOffer){0};
    }
    for(int n=0;n<MS_WL_SURFACES;n++)
        if(w->surfaces[n]&&w->surfaces[n]->xdg_popup)w->surfaces[n]->dirty=true;
}

static void shell_wl_ignore_drag_enter(void *data,struct wl_data_device *device,uint32_t serial,
        struct wl_surface *surface,wl_fixed_t x,wl_fixed_t y,struct wl_data_offer *offer){
    (void)device;(void)serial;(void)surface;(void)x;(void)y;
    ShellWayland *w=data;
    if(offer&&offer==w->pending_offer.proxy)shell_wl_clear_offer(&w->pending_offer);
}

static void shell_wl_ignore_drag(void *data,struct wl_data_device *device){
    (void)data;(void)device;
}

static void shell_wl_ignore_motion(void *data,struct wl_data_device *device,uint32_t time,wl_fixed_t x,wl_fixed_t y){
    (void)data;(void)device;(void)time;(void)x;(void)y;
}

static const struct wl_data_device_listener shell_wl_data_device_listener={
    .data_offer=shell_wl_offer,.enter=shell_wl_ignore_drag_enter,.leave=shell_wl_ignore_drag,
    .motion=shell_wl_ignore_motion,.drop=shell_wl_ignore_drag,.selection=shell_wl_selection
};

static void shell_wl_bind_clipboard(ShellWayland *w){
    if(!w->data_manager||!w->seat||w->data_device)return;
    w->data_device=wl_data_device_manager_get_data_device(w->data_manager,w->seat);
    if(w->data_device)wl_data_device_add_listener(w->data_device,&shell_wl_data_device_listener,w);
}

static void shell_wl_clear_selection(ShellWayland *w){
    if(clipboard.receiving)clipboard_leave_editor();
    shell_wl_clear_offer(&w->selection_offer);
}

static void shell_wl_clipboard_close(ShellWayland *w){
    shell_wl_clear_selection(w);
    shell_wl_clear_offer(&w->pending_offer);
    if(w->copy_source)wl_data_source_destroy(w->copy_source);
    if(w->data_device)wl_data_device_release(w->data_device);
    if(w->copy_writer_watch)g_source_remove(w->copy_writer_watch);
    desktop_stop_child(w->copy_writer);
    w->copy_source=NULL;
    w->data_device=NULL;
    w->copy_writer_watch=0;
    w->copy_writer=0;
    w->selection_action_serial=0;
}

/* The renderer's own clipboard: one wl_data_device per process, no wl-copy or wl-paste.
 * Any page offers text with shell_wl_offer_text and reads the selection with
 * shell_wl_receive_text (a nonblocking pipe). The selection needs the serial of a real
 * key, button or touch press (selection_action_serial). */
static G_GNUC_UNUSED bool shell_wl_clipboard_ready(void){
    const ShellWayland *w=&shell_wl;
    return w->data_device&&w->data_manager;
}
static bool shell_wl_offer_text(App *a,const char *text,size_t length){
    ShellWayland *w=&shell_wl;
    if(!w->selection_action_serial||!w->data_device||!w->data_manager){toast(a,"Clipboard unavailable");return false;}
    char *own=g_try_malloc(length?length:1);
    if(!own){toast(a,"Clipboard unavailable");return false;}
    struct wl_data_source *source=wl_data_device_manager_create_data_source(w->data_manager);
    if(!source){g_free(own);toast(a,"Clipboard unavailable");return false;}
    wl_data_source_add_listener(source,&shell_wl_copy_listener,w);
    wl_data_source_offer(source,shell_wl_copy_mime);
    wl_data_source_offer(source,"text/plain");
    wl_data_source_offer(source,"UTF8_STRING");
    wl_data_source_offer(source,"TEXT");
    wl_data_device_set_selection(w->data_device,source,w->selection_action_serial);
    if(w->copy_source)wl_data_source_destroy(w->copy_source);
    w->copy_source=source;
    memcpy(own,text,length);
    g_free(w->copy_text);
    w->copy_text=own;
    w->copy_length=length;
    return true;
}

static bool shell_wl_copy_selection(App *a){
    size_t start,end;
    mobile_text_range(a,&start,&end);
    if(start==end){start=0;end=a->fs_length;}
    if(shell_wl_offer_text(a,a->fs_text+start,end-start))toast(a,"Text copied");
    return true;
}

static bool shell_wl_receive_text(int *fd){
    ShellWayland *w=&shell_wl;
    if(!w->data_device)return false;
    *fd=-1;
    const ShellWlTextOffer *offer=&w->selection_offer;
    if(!offer->proxy||!offer->preference)return true;
    int channel[2];
    if(pipe2(channel,O_CLOEXEC)<0)return true;
    if(fcntl(channel[0],F_SETFL,O_NONBLOCK)==0){
        wl_data_offer_receive(offer->proxy,offer->mime,channel[1]);
        *fd=channel[0];
    }else close(channel[0]);
    close(channel[1]);
    return true;
}


static bool shell_wl_is_ours(const ShellWlWindow *w){
    return !strcmp(w->app_id,"org.dodaskot.MainlineShell");
}
static bool shell_wl_visible_apps(void){
    for(int n=0;n<WINDOW_ACTION_CAPACITY;n++){
        const ShellWlWindow*w=&shell_wl.windows[n];
        if(w->handle&&!w->minimized&&!shell_wl_is_ours(w))return true;
    }
    return false;
}
static ShellWlWindow *shell_wl_window(int index){
    if(index<0)return NULL;
    for(int n=0;n<WINDOW_ACTION_CAPACITY;n++){
        ShellWlWindow*w=&shell_wl.windows[n];
        if(w->handle&&!shell_wl_is_ours(w)){if(index==0)return w;index--;}
    }
    return NULL;
}
static int wayland_window_count(void){
    int count=0;for(int n=0;n<WINDOW_ACTION_CAPACITY;n++)if(shell_wl.windows[n].handle&&!shell_wl_is_ours(&shell_wl.windows[n]))count++;
    return count;
}
static bool shell_wl_more_recent(const ShellWlWindow *window, const ShellWlWindow *other) {
    if (!other) return true;
    if (window->activation_order != other->activation_order)
        return window->activation_order > other->activation_order;
    return window->id > other->id;
}

static int wayland_recent_windows(int indices[], int limit) {
    if (!wayland_has_window_management()) return 0;
    const ShellWlWindow *previous = NULL;
    int count = 0;
    while (count < limit) {
        const ShellWlWindow *best = NULL;
        int index = 0, selected = 0;
        for (int n = 0; n < WINDOW_ACTION_CAPACITY; ++n) {
            const ShellWlWindow *window = &shell_wl.windows[n];
            if (!window->handle || shell_wl_is_ours(window)) continue;
            if ((!previous || shell_wl_more_recent(previous, window)) &&
                shell_wl_more_recent(window, best)) {
                best = window;
                selected = index;
            }
            ++index;
        }
        if (!best) break;
        indices[count++] = selected;
        previous = best;
    }
    return count;
}

static const char*wayland_window_title(int index){
    ShellWlWindow*w=shell_wl_window(index);return w?(w->title[0]?w->title:(w->app_id[0]?w->app_id:"Application")):"";
}
static const char*wayland_window_app_id(int index){
    ShellWlWindow*w=shell_wl_window(index);return w?w->app_id:"";
}
static uint32_t wayland_window_id(int index){ShellWlWindow*w=shell_wl_window(index);return w?w->id:0;}
static bool wayland_window_activate_id(uint32_t id){
    if(!id)return false;
    for(int n=0;n<wayland_window_count();n++)if(wayland_window_id(n)==id)return wayland_window_activate(n);
    return false;
}
static bool wayland_window_close_id(uint32_t id){
    if(!id)return false;
    for(int n=0;n<wayland_window_count();n++)if(wayland_window_id(n)==id)return wayland_window_close(n);
    return false;
}
static bool shell_wl_external_fullscreen(const ShellWayland *w){
    const ShellWlWindow *front=NULL;
    for(int n=0;n<WINDOW_ACTION_CAPACITY;n++){
        const ShellWlWindow *window=&w->windows[n];
        if(!window->handle||window->minimized||shell_wl_is_ours(window))continue;
        if(window->active)return window->fullscreen;
        if(!front||window->activation_order>front->activation_order)front=window;
    }
    return front&&front->fullscreen;
}
static bool wayland_has_window_management(void){return shell_wl.toplevel_manager!=NULL;}
/* How recently the window was in front (larger is later), and whether it is the active one. */
static int wayland_window_order_of(int index,bool *active){
    ShellWlWindow*w=shell_wl_window(index);
    if(active)*active=w&&w->active;
    return w?(int)MIN(w->activation_order,(uint64_t)INT_MAX):0;
}
/* An external application is in front: the shell keeps only its bar under it. Until its first window is there
   (an application just started, or one that never comes) the page that started it stays. */
static bool wayland_mobile_app_front(void){return shell_wl.mobile&&!shell_wl.overlay&&shell_wl_visible_apps();}
static bool shell_wl_mobile_control(const char *action){
    const char *path=getenv("MAINLINE_SHELL_MOBILE_CONTROL");
    struct sockaddr_un address={.sun_family=AF_UNIX};
    if(!path||path[0]!='/'||strlen(path)>=sizeof(address.sun_path))return false;
    copy(address.sun_path,sizeof(address.sun_path),path);
    int fd=socket(AF_UNIX,SOCK_DGRAM|SOCK_CLOEXEC|SOCK_NONBLOCK,0);
    if(fd<0)return false;
    bool sent=false;
    if(connect(fd,(struct sockaddr *)&address,sizeof(address))==0){
        size_t length=strlen(action);
        sent=send(fd,action,length,MSG_NOSIGNAL)==(ssize_t)length;
    }
    close(fd);
    return sent;
}
static void wayland_mobile_preferences_changed(void){
    (void)shell_wl_mobile_control("preferences-changed");
}
static void shell_wl_layer_keyboard(bool overlay){
    if(!shell_wl.page.layer_surface)return;
    unsigned mode=overlay?ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_EXCLUSIVE:
        (shell_wl.layer_version>=4?ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_ON_DEMAND:ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_NONE);
    zwlr_layer_surface_v1_set_keyboard_interactivity(shell_wl.page.layer_surface,mode);
}
static void shell_wl_set_overlay(bool overlay){
    ShellWayland*w=&shell_wl;
    if((!w->page.layer_surface&&!w->mobile)||w->overlay==overlay||w->layer_version<2)return;
    w->overlay=overlay;
    if(!w->page.layer_surface)return;
    if(w->mobile){
        /* A shell page fills the output and has its own keyboard. The surface changes
         * with its next frame when the external application takes input again. */
        if(overlay){(void)shell_wl_mobile_control("keyboard-hide");mobile_dock_alone=false;}
        else shell_wl_clear_selection(w);
        w->app->dirty=true;
        return;
    }
    zwlr_layer_surface_v1_set_layer(w->page.layer_surface,overlay?ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY:
                                   ZWLR_LAYER_SHELL_V1_LAYER_BACKGROUND);
    shell_wl_layer_keyboard(overlay);wl_surface_commit(w->page.surface);wl_display_flush(w->display);
}
static void wayland_home_hide(void){shell_wl_set_overlay(false);}
/* A dock key can raise the shell above an external application. */
static void wayland_mobile_raise(void){
    if(!shell_wl.mobile||shell_wl.overlay)return;
    shell_wl_set_overlay(true);
}
static bool wayland_mobile_keyboard_available(void){
    return shell_wl.mobile&&shell_wl_visible_apps();
}
static bool wayland_mobile_keyboard_toggle(void){
    if(!wayland_mobile_keyboard_available()||!shell_wl_mobile_control("keyboard-toggle"))return false;
    wayland_home_hide();
    return true;
}
static bool wayland_window_activate(int index){
    ShellWlWindow*w=shell_wl_window(index);if(!w||!shell_wl.seat)return false;
    wayland_home_hide();
    zwlr_foreign_toplevel_handle_v1_unset_minimized(w->handle);
    zwlr_foreign_toplevel_handle_v1_activate(w->handle,shell_wl.seat);
    wl_display_flush(shell_wl.display);return true;
}
static bool wayland_window_close(int index){
    ShellWlWindow*w=shell_wl_window(index);if(!w)return false;
    zwlr_foreign_toplevel_handle_v1_close(w->handle);wl_display_flush(shell_wl.display);return true;
}
static void shell_wl_windows_changed(bool layout){
    if(!shell_wl.app)return;
    shell_wl.app->dirty=true;
    if(layout){
        cancel_pointer(shell_wl.app);
        shell_wl.app->button_count=0;
        if(shell_wl.mobile&&desktop_windows_visible(shell_wl.app))shell_wl.app->focus=-1;
    }
}
static void shell_wl_window_title_event(void*data,struct zwlr_foreign_toplevel_handle_v1*handle,const char*title){
    (void)handle;ShellWlWindow*w=data;copy(w->title,sizeof(w->title),title);shell_wl_windows_changed(false);
}
static void shell_wl_window_app_event(void*data,struct zwlr_foreign_toplevel_handle_v1*handle,const char*app){
    (void)handle;ShellWlWindow*w=data;copy(w->app_id,sizeof(w->app_id),app);shell_wl_windows_changed(true);
}
static void shell_wl_window_output(void*data,struct zwlr_foreign_toplevel_handle_v1*handle,struct wl_output*output){
    (void)data;(void)handle;(void)output;
}
static void shell_wl_window_state(void*data,struct zwlr_foreign_toplevel_handle_v1*handle,struct wl_array*states){
    (void)handle;ShellWlWindow*w=data;bool was_active=w->active;uint32_t*state;
    w->active=false;w->minimized=false;w->fullscreen=false;
    wl_array_for_each(state,states){
        if(*state==ZWLR_FOREIGN_TOPLEVEL_HANDLE_V1_STATE_ACTIVATED)w->active=true;
        if(*state==ZWLR_FOREIGN_TOPLEVEL_HANDLE_V1_STATE_MINIMIZED)w->minimized=true;
        if(*state==ZWLR_FOREIGN_TOPLEVEL_HANDLE_V1_STATE_FULLSCREEN)w->fullscreen=true;
    }
    bool new_activation = w->active && !was_active && !shell_wl_is_ours(w);
    if (new_activation) {
        w->activation_order = ++shell_wl.activation_order;
        if (shell_wl.mobile) shell_wl.mobile_activated = true;
    }
    /* Home's Continue links can move when another client activates.
     * Discard a contact targeting the old link before drawing the new order. */
    App *a = shell_wl.app;
    shell_wl_windows_changed(new_activation && a && a->screen == HOME &&
                             desktop_state.view == 0 && !a->qs.visible);
}
static void shell_wl_window_done(void*data,struct zwlr_foreign_toplevel_handle_v1*handle){
    (void)data;(void)handle;
    /* Native XDG glass keeps its idle frame when an unchanged foreign
       toplevel finishes a batch. Title, app ID and state already invalidate. */
    if(!shell_wl.window_light.manager)shell_wl_windows_changed(false);
}
static void shell_wl_window_closed(void*data,struct zwlr_foreign_toplevel_handle_v1*handle){
    ShellWlWindow*w=data;zwlr_foreign_toplevel_handle_v1_destroy(handle);memset(w,0,sizeof(*w));shell_wl_windows_changed(true);
}
static void shell_wl_window_parent(void*data,struct zwlr_foreign_toplevel_handle_v1*handle,struct zwlr_foreign_toplevel_handle_v1*parent){
    (void)data;(void)handle;(void)parent;
}
static const struct zwlr_foreign_toplevel_handle_v1_listener shell_wl_window_listener={
    .title=shell_wl_window_title_event,.app_id=shell_wl_window_app_event,
    .output_enter=shell_wl_window_output,.output_leave=shell_wl_window_output,
    .state=shell_wl_window_state,.done=shell_wl_window_done,.closed=shell_wl_window_closed,.parent=shell_wl_window_parent
};
static void shell_wl_toplevel(void*data,struct zwlr_foreign_toplevel_manager_v1*manager,struct zwlr_foreign_toplevel_handle_v1*handle){
    (void)data;(void)manager;
    for(int n=0;n<WINDOW_ACTION_CAPACITY;n++)if(!shell_wl.windows[n].handle){
        ShellWlWindow*w=&shell_wl.windows[n];w->handle=handle;w->id=++shell_wl.next_window_id;if(!w->id)w->id=++shell_wl.next_window_id;zwlr_foreign_toplevel_handle_v1_add_listener(handle,&shell_wl_window_listener,w);
        shell_wl_windows_changed(true);return;
    }
    zwlr_foreign_toplevel_handle_v1_destroy(handle);
}
static void shell_wl_toplevel_finished(void*data,struct zwlr_foreign_toplevel_manager_v1*manager){
    (void)data;zwlr_foreign_toplevel_manager_v1_destroy(manager);shell_wl.toplevel_manager=NULL;shell_wl_windows_changed(true);
}
static const struct zwlr_foreign_toplevel_manager_v1_listener shell_wl_toplevel_listener={
    .toplevel=shell_wl_toplevel,.finished=shell_wl_toplevel_finished
};

/* Keep integer scale for cursor themes, mobile surfaces and compositors
 * without both fractional-scale and viewporter support. */
static void shell_wl_scale_update(void){
    ShellWayland*w=&shell_wl;int scale=1;
    if(w->compositor_version>=3)for(int n=0;n<MS_WL_OUTPUTS;n++){
        const ShellWlOutput *output=&w->outputs[n];
        if((((w->page.entered>>n)&1u)||(w->mobile_output&&output->name==w->mobile_output))&&output->scale>scale)
            scale=output->scale;
    }
    while(scale>1&&((int64_t)w->page.width*scale>8192||(int64_t)w->page.height*scale>8192||
          (uint64_t)w->page.width*w->page.height*(unsigned)scale*(unsigned)scale>16u*1024u*1024u))scale--;
    if(scale!=w->page.scale){
        w->page.scale=scale;
        if(w->app)w->app->dirty=true;
        shell_wl_update_cursor(w,true);
    }
}
enum { SHELL_SCALE_DENOMINATOR=120 };

static uint64_t shell_wl_scaled_extent(int size,uint32_t scale){
    return ((uint64_t)size*scale+SHELL_SCALE_DENOMINATOR/2)/SHELL_SCALE_DENOMINATOR;
}

static uint32_t shell_wl_raster_size(const ShellWayland *w,int *width,int *height){
    if(w->page.viewport&&w->page.preferred_scale){
        uint64_t fw=shell_wl_scaled_extent(w->page.width,w->page.preferred_scale);
        uint64_t fh=shell_wl_scaled_extent(w->page.height,w->page.preferred_scale);
        if(fw>0&&fh>0&&fw<=8192&&fh<=8192&&fw*fh<=16u*1024u*1024u){
            *width=(int)fw;*height=(int)fh;
            return w->page.preferred_scale;
        }
    }
    *width=w->page.width*w->page.scale;*height=w->page.height*w->page.scale;
    return (uint32_t)w->page.scale*SHELL_SCALE_DENOMINATOR;
}

static void shell_wl_refresh_strip_size(ShellWayland *w){
    int width,height;
    /* A dock configure contains the strip height, not the output's height. */
    if(w->mobile&&w->page.configured&&w->geometry!=SHELL_GEOMETRY_PAGE&&shell_wl_output_logical(w,&width,&height)&&
       (width!=w->page.width||height!=w->page.height)&&shell_wl_size(width,height))w->app->dirty=true;
}

static void shell_wl_preferred_scale(void *data,struct wp_fractional_scale_v1 *fractional,uint32_t scale){
    (void)fractional;
    ShellWayland *w=data;
    if(scale&&w->page.preferred_scale!=scale){
        w->page.preferred_scale=scale;
        w->canvas_scale_rejected=0;
        shell_wl_refresh_strip_size(w);
        w->app->dirty=true;
    }
}
static const struct wp_fractional_scale_v1_listener shell_wl_scale_listener={
    .preferred_scale=shell_wl_preferred_scale
};

static void shell_wl_enable_fractional(ShellWayland *w){
    if(!w->fractional_manager||!w->viewporter)return;
    w->page.viewport=wp_viewporter_get_viewport(w->viewporter,w->page.surface);
    if(!w->page.viewport)return;
    w->page.fractional_scale=wp_fractional_scale_manager_v1_get_fractional_scale(w->fractional_manager,w->page.surface);
    if(!w->page.fractional_scale){
        wp_viewport_destroy(w->page.viewport);w->page.viewport=NULL;
        return;
    }
    wp_fractional_scale_v1_add_listener(w->page.fractional_scale,&shell_wl_scale_listener,w);
}

static void shell_wl_destroy_page_viewport(ShellWayland *w){
    if(w->page.fractional_scale)wp_fractional_scale_v1_destroy(w->page.fractional_scale);
    if(w->page.viewport)wp_viewport_destroy(w->page.viewport);
    w->page.fractional_scale=NULL;
    w->page.viewport=NULL;
    w->page.preferred_scale=0;
}
static void shell_wl_output_geometry(void*data,struct wl_output*output,int32_t x,int32_t y,int32_t pw,int32_t ph,int32_t subpixel,const char*make,const char*model,int32_t transform){
    (void)output;(void)x;(void)y;(void)pw;(void)ph;(void)subpixel;(void)make;(void)model;
    ShellWlOutput *o=data;o->transform=transform;
}
static void shell_wl_output_mode(void*data,struct wl_output*output,uint32_t flags,int32_t width,int32_t height,int32_t refresh){
    (void)output;(void)refresh;
    if(flags&WL_OUTPUT_MODE_CURRENT){
        ShellWlOutput *entry=data;
        entry->width=width;entry->height=height;
    }
}
static void shell_wl_output_done(void*data,struct wl_output*output){
    (void)data;(void)output;
    shell_wl_scale_update();
    if(shell_wl.app->screen==SYSTEM)shell_wl.app->dirty=true;
    shell_wl_refresh_strip_size(&shell_wl);
}
static void shell_wl_output_scale(void*data,struct wl_output*output,int32_t scale){
    (void)output;ShellWlOutput*o=data;o->scale=scale<1?1:scale>8?8:scale;shell_wl_scale_update();
}
static void shell_wl_output_name(void *data,struct wl_output *output,const char *name){
    (void)output;ShellWlOutput *o=data;copy(o->connector,sizeof(o->connector),name);
}
static void shell_wl_output_description(void *data,struct wl_output *output,const char *description){
    (void)data;(void)output;(void)description;
}
static const struct wl_output_listener shell_wl_output_listener={
    .geometry=shell_wl_output_geometry,.mode=shell_wl_output_mode,.done=shell_wl_output_done,.scale=shell_wl_output_scale,
    .name=shell_wl_output_name,.description=shell_wl_output_description
};
static void shell_wl_release_output(struct wl_output *output){
    if(wl_output_get_version(output)>=WL_OUTPUT_RELEASE_SINCE_VERSION)wl_output_release(output);
    else wl_output_destroy(output);
}
static void shell_wl_surface_enter(void*data,struct wl_surface*surface,struct wl_output*output){
    (void)data;(void)surface;
    for(int n=0;n<MS_WL_OUTPUTS;n++)if(shell_wl.outputs[n].handle==output)shell_wl.page.entered|=1u<<n;
    shell_wl_scale_update();
    if(shell_wl.app->screen==SYSTEM)shell_wl.app->dirty=true;
}
static void shell_wl_surface_leave(void*data,struct wl_surface*surface,struct wl_output*output){
    (void)data;(void)surface;
    for(int n=0;n<MS_WL_OUTPUTS;n++)if(shell_wl.outputs[n].handle==output)shell_wl.page.entered&=~(1u<<n);
    shell_wl_scale_update();
    if(shell_wl.app->screen==SYSTEM)shell_wl.app->dirty=true;
}
static const struct wl_surface_listener shell_wl_surface_listener={.enter=shell_wl_surface_enter,.leave=shell_wl_surface_leave};

/* An external application remains visible under and around the dock. */
static bool shell_wl_frame_alpha(const ShellWayland *w){
    return w->mobile&&wayland_mobile_app_front();
}
static ShellWlBuffer*shell_wl_buffer(int width,int height){
    ShellWayland*w=&shell_wl;
    bool alpha=desktop_own_glass_frame||shell_wl_frame_alpha(w);
    return shell_wl_surface_buffer(&w->page,width,height,alpha);
}

static void shell_wl_motion_probe_done(void *data,struct wl_callback *callback,uint32_t time){
    (void)time;ShellWayland *w=data;wl_callback_destroy(callback);
    w->motion_probe=NULL;w->last_visible=milliseconds();
}
static const struct wl_callback_listener shell_wl_motion_listener={.done=shell_wl_motion_probe_done};

/* A panel-mounted sensor cannot uniquely orient a surface spanning outputs. */
static const ShellWlOutput *shell_wl_motion_output(const ShellWayland *w){
    const ShellWlOutput *panel=NULL;
    unsigned outputs=0;
    for(int i=0;i<MS_WL_OUTPUTS;i++){
        const ShellWlOutput *o=&w->outputs[i];
        if(o->name)outputs++;
        if(!((w->page.entered>>i)&1u))continue;
        if(panel||g_str_has_prefix(o->connector,"HDMI-")||g_str_has_prefix(o->connector,"DP-")||
           g_str_has_prefix(o->connector,"DVI-")||g_str_has_prefix(o->connector,"VGA-"))return NULL;
        panel=o;
    }
    /* With multiple advertised displays, only Sway's internal-panel connector
     * names associate this surface with the chassis. A single virtual output
     * also serves rootless Android and nested compositor sessions. */
    if(panel&&outputs>1&&!g_str_has_prefix(panel->connector,"eDP-")&&
       !g_str_has_prefix(panel->connector,"LVDS-")&&!g_str_has_prefix(panel->connector,"DSI-"))return NULL;
    return panel;
}
static void shell_wl_motion(App *a){
    ShellWayland *w=&shell_wl;
    const ShellWlOutput *panel=shell_wl_motion_output(w);
    bool lit=ui_effects==FX_MAX||(gg.ready&&gg_readable());
    /* under an external application only the bar shows: its light rests, and the sensor with it */
    bool want=panel&&w->page.configured&&a->glass_motion&&lit&&glass_theme_profile()!=0&&!a->locked&&!wayland_mobile_app_front();
    int transform=panel?panel->transform:WL_OUTPUT_TRANSFORM_NORMAL;
    if(want&&desktop_motion_present()){
        /* Sway withholds callbacks for a covered, locked or powered-off surface.
         * During a still pose one callback-only commit checks visibility without
         * rendering pixels. A pending callback also wakes us when visibility returns. */
        uint64_t now=milliseconds();
        if(!w->page.frame&&!w->motion_probe&&now-w->last_visible>=700){
            w->motion_probe=wl_surface_frame(w->page.surface);
            wl_callback_add_listener(w->motion_probe,&shell_wl_motion_listener,w);
            w->probe_requested=now;wl_surface_commit(w->page.surface);
        }
        bool frame_overdue=w->page.frame&&now-w->frame_requested>=450;
        bool probe_overdue=w->motion_probe&&now-w->probe_requested>=450;
        want=w->last_visible&&!frame_overdue&&!probe_overdue;
    }
    if(shell_profile.enabled&&(want!=w->motion_visible||transform!=w->motion_transform))
        fprintf(stderr,"shell-profile motion gate=%d transform=%d\n",want,transform);
    w->motion_visible=want;w->motion_transform=transform;
    desktop_motion_tick(a,want,transform);
}
/* The phone output's size in logical pixels, as its mode, scale and rotation give it. */
static bool shell_wl_output_logical(const ShellWayland *w,int *width,int *height){
    for(int n=0;n<MS_WL_OUTPUTS;n++){
        const ShellWlOutput *output=&w->outputs[n];
        if(!output->handle||!w->mobile_output||output->name!=w->mobile_output||output->width<=0||output->height<=0)continue;
        uint32_t scale=w->page.preferred_scale;
        if(!scale)scale=MAX(1,output->scale)*SHELL_SCALE_DENOMINATOR;
        bool turned=output->transform==WL_OUTPUT_TRANSFORM_90||output->transform==WL_OUTPUT_TRANSFORM_270||
                    output->transform==WL_OUTPUT_TRANSFORM_FLIPPED_90||output->transform==WL_OUTPUT_TRANSFORM_FLIPPED_270;
        *width=(int)((uint64_t)(turned?output->height:output->width)*SHELL_SCALE_DENOMINATOR/scale);
        *height=(int)((uint64_t)(turned?output->width:output->height)*SHELL_SCALE_DENOMINATOR/scale);
        return *width>0&&*height>0;
    }
    return false;
}
/* The strip the bar needs: from a little above it to the lower edge of the output. */
static int shell_wl_strip_height(const App *a){
    return mobile_home_height()-mobile_home_nav_top(a)+MOBILE_GRID_GAP_LP-4;
}
static int shell_wl_geometry_wanted(const ShellWayland *w){
    (void)w;
    if(!wayland_mobile_app_front())return SHELL_GEOMETRY_PAGE;
    return mobile_dock_popup_open()?SHELL_GEOMETRY_TALL:SHELL_GEOMETRY_STRIP;
}
/* The layer surface's place for the frame about to be attached; committed with it, so the picture and the place
   change together. The strip stays above the app without reducing its work area; it becomes full-height for
   pages and held-app cards. */
static void shell_wl_layer_geometry(ShellWayland *w){
    if(!w->mobile||!w->page.layer_surface||w->layer_version<2)return;
    int want=shell_wl_geometry_wanted(w),strip=shell_wl_strip_height(w->app);
    if(want==SHELL_GEOMETRY_STRIP&&!w->viewporter)want=SHELL_GEOMETRY_TALL;  /* nothing to cut the strip out with */
    if(want==w->geometry&&w->geometry_width==w->page.width&&w->geometry_height==w->page.height&&
       (want==SHELL_GEOMETRY_PAGE||strip==w->strip_height))return;
    const uint32_t bottom=ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM|ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT|ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT;
    if(want==SHELL_GEOMETRY_PAGE){
        zwlr_layer_surface_v1_set_layer(w->page.layer_surface,ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY);
        zwlr_layer_surface_v1_set_anchor(w->page.layer_surface,bottom|ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP);
        zwlr_layer_surface_v1_set_size(w->page.layer_surface,0,0);
        zwlr_layer_surface_v1_set_exclusive_zone(w->page.layer_surface,-1);
        shell_wl_layer_keyboard(true);
    }else{
        /* the cards stand above everything, the input keys included; the strip is one of the top layer */
        zwlr_layer_surface_v1_set_layer(w->page.layer_surface,want==SHELL_GEOMETRY_TALL?ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY:
                                                                                   ZWLR_LAYER_SHELL_V1_LAYER_TOP);
        zwlr_layer_surface_v1_set_anchor(w->page.layer_surface,bottom);
        zwlr_layer_surface_v1_set_size(w->page.layer_surface,0,(uint32_t)(want==SHELL_GEOMETRY_TALL?w->page.height:strip));
        zwlr_layer_surface_v1_set_exclusive_zone(w->page.layer_surface,-1);
        /* the application keeps the keyboard: a touch on the bar must not take it */
        zwlr_layer_surface_v1_set_keyboard_interactivity(w->page.layer_surface,ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_NONE);
    }
    if(want==SHELL_GEOMETRY_STRIP&&!w->page.viewport){
        if(!w->strip_viewport)w->strip_viewport=wp_viewporter_get_viewport(w->viewporter,w->page.surface);
        wp_viewport_set_source(w->strip_viewport,0,wl_fixed_from_int(w->page.height-strip),wl_fixed_from_int(w->page.width),wl_fixed_from_int(strip));
        wp_viewport_set_destination(w->strip_viewport,w->page.width,strip);
    }else if(w->strip_viewport){
        wp_viewport_set_source(w->strip_viewport,wl_fixed_from_int(-1),wl_fixed_from_int(-1),wl_fixed_from_int(-1),wl_fixed_from_int(-1));
        wp_viewport_set_destination(w->strip_viewport,-1,-1);
    }
    w->geometry=want;w->geometry_width=w->page.width;w->geometry_height=w->page.height;w->strip_height=strip;
    w->strip_offset=want==SHELL_GEOMETRY_STRIP?w->page.height-strip:0;
}

static void shell_wl_page_viewport(ShellWayland *w,const ShellWlBuffer *buffer,bool was_strip){
    if(!w->page.viewport)return;
    if(w->geometry==SHELL_GEOMETRY_STRIP){
        /* This viewport uses buffer pixels (buffer scale 1), including on
           fractional outputs. Keep the lower edge aligned with the frame. */
        wl_fixed_t top=wl_fixed_from_double((double)buffer->height*w->strip_offset/w->page.height);
        wp_viewport_set_source(w->page.viewport,0,top,wl_fixed_from_int(buffer->width),
                               wl_fixed_from_int(buffer->height)-top);
        wp_viewport_set_destination(w->page.viewport,w->page.width,w->strip_height);
    }else{
        if(was_strip)wp_viewport_set_source(w->page.viewport,wl_fixed_from_int(-1),wl_fixed_from_int(-1),
                                          wl_fixed_from_int(-1),wl_fixed_from_int(-1));
        wp_viewport_set_destination(w->page.viewport,w->page.width,w->page.height);
    }
}
static bool shell_wl_size(int width,int height){
    ShellWayland*w=&shell_wl;
    App *a=w->app;
    if(width<=0)width=w->page.width;
    if(height<=0)height=w->page.height;
    if(width<1||height<1||width>8192||height>8192||(uint64_t)width*height>16u*1024u*1024u)return false;
    bool resized=width!=w->page.width||height!=w->page.height;
    bool was_rename_review=desktop_file_rename_review(a);
    int previous_volume_columns=mobile_file_volumes_columns();
    bool overview=resized&&desktop_windows_visible(a)&&mobile_home_fixed(a);
    int overview_middle=overview?mobile_overview_middle_card(a):-1;
    bool catalog=resized&&desktop_apps_fixed(a);
    int previous_apps_columns=catalog?desktop_apps_columns():0;
    if(catalog)desktop_apps_remember_focus(a,a->focus);
    if(resized){w->page.layout.count=0;cancel_pointer(a);a->dirty=true;}
    w->page.width=width;w->page.height=height;
    desktop_files_wide=desktop_files_window()&&width>=(desktop_files_own_frame?640:800);
    desktop_files_preview_room=desktop_files_wide&&width>=940;
    desktop_file_output_width=width;desktop_file_output_height=height;
    if(overview&&mobile_home_fixed(a)){
        mobile_overview_keep_card(a,overview_middle);  /* the same card stays in the middle after a rotation */
        a->focus=-1;
    }
    if(catalog&&desktop_apps_columns()!=previous_apps_columns){
        int64_t first=(a->app_list_scroll/DESKTOP_APPS_STEP_LP)*previous_apps_columns;
        a->app_list_scroll=(first/desktop_apps_columns())*DESKTOP_APPS_STEP_LP;
    }
    if(was_rename_review!=desktop_file_rename_review(a))a->fs_confirm_page=0;
    if(resized&&NH>NATIVE_HEIGHT&&a->screen==FILE_BROWSER&&desktop_file_workspace(a)){
        if(desktop_files.menu==FILE_MENU_NONE&&a->focus>=0&&a->focus<a->button_count){
            int action=a->buttons[a->focus].action;
            desktop_files.refocus_action=action;
            int index=desktop_file_row_index(action,D_FILE_PREVIEW_ROW,a->file_count);
            if(index>=0){
                int stride=file_list_stride(a),visible=browser_viewport(a).h;
                int64_t row=(int64_t)(a->file_offset+index)/file_list_columns(a)*stride;
                a->browser_scroll=CLAMP(a->browser_scroll,row+stride-visible,row);
            }
            a->focus=-1;
        }
        browser_clamp(a);
        browser_maybe_load(a);
    }
    if(resized&&mobile_files_fixed(a)){
        browser_clamp(a);
        browser_maybe_load(a);
    }
    if(resized&&mobile_file_volumes_fixed(a)){
        int columns=mobile_file_volumes_columns();
        int64_t offset=a->volume_scroll;
        if(columns!=previous_volume_columns)
            offset=(offset/MOBILE_VOLUME_ROW_STEP)*previous_volume_columns/columns*MOBILE_VOLUME_ROW_STEP;
        volume_scroll_to(a,offset);
    }
    if(resized&&mobile_text_input(a))a->fs_caret_follow=true;
    if(resized&&a->screen==FILE_CONFIRM&&mobile_text_dialog_fixed(a))a->fs_confirm_page=0;
    if(resized)mobile_browser_reveal_download(a);
    if(resized&&mobile_panel_fixed(a)&&(a->qs.target>0||a->qs.dragging)){
        a->qs.slider=QS_SLIDER_NONE;
        qs_settle(a,(float)mobile_panel_height(a));
    }
    if((int64_t)width*CH<=(int64_t)height*CW){w->vw=width;w->vh=width*CH/CW;}
    else{w->vh=height;w->vw=height*CW/CH;}
    w->vx=(width-w->vw)/2;w->vy=(height-w->vh)/2;shell_wl_scale_update();
    return w->vw>0&&w->vh>0;
}
static bool shell_wl_browser_nav_contact(const ShellWayland *w,double x,double y){
    const App *a=w->app;
    if(!mobile_browser_fullscreen(a)||a->nav_mode!=NAV_GESTURES||!nav_open(a))return false;
    /* Use the same normalized edge coordinates for the whole gesture,
       including samples which cross from the edge into the web page. */
    if(a->gesture==GESTURE_BACK||a->gesture==GESTURE_BOTTOM)return true;
    if(x<0||x>=w->page.width||y<0||y>=w->page.height)return false;
    int px=(int)(x*CW/w->page.width),py=(int)(y*CH/w->page.height);
    Rect exit=mobile_browser_fullscreen_exit();
    if(x>=exit.x&&x<exit.x+exit.w&&y>=exit.y&&y<exit.y+exit.h)return false;
    return py>=NAV_BOTTOM||((px<=NAV_EDGE||px>=CW-NAV_EDGE)&&py>=170);
}
static bool shell_wl_position(double x,double y,int*px,int*py){
    ShellWayland*w=&shell_wl;
    App *a=w->app;
    if(w->mobile&&desktop_windows_visible(a)&&mobile_home_fixed(a)&&a->nav_mode==NAV_GESTURES){
        /* Reserve the physical edges independently of the centered card area.
           Measure inward movement in logical pixels through the entire drag. */
        const int edge=MOBILE_PAGE_MARGIN_LP;
        Rect view=desktop_windows_viewport(a);
        bool near_edge=x>=0&&x<w->page.width&&(x<edge||x>=w->page.width-edge);
        if(a->gesture==GESTURE_BACK||(!a->pointer_down&&near_edge&&y>=170&&y<view.y+view.h)){
            bool right=a->gesture==GESTURE_BACK?a->gesture_x0>CW/2:x>=w->page.width-edge;
            *px=(int)(right?x-w->page.width+CW:x);
            *py=(int)y;
            return true;
        }
    }
    /* The gesture begins at the physical output edge, including letterbox margins.
       Keep its coordinates continuous while it crosses reflowed content. */
    if(!desktop_files_window()&&w->page.width>0&&w->page.height>0&&x>=0&&x<w->page.width&&
       ((y>=w->page.height-12&&y<w->page.height)||w->app->gesture==GESTURE_BOTTOM||shell_wl_browser_nav_contact(w,x,y))){
        *px=(int)(x*CW/w->page.width);
        *py=(int)(fmax(0,fmin(w->page.height-1,y))*CH/w->page.height);
        return true;
    }
    if(w->page.layout.count){
        if(layout_position(&w->page.layout,x,y,px,py))return true;
        *px=(int)(fmax(0,fmin(w->page.width-1,x))*CW/w->page.width);
        *py=(int)(fmax(0,fmin(w->page.height-1,y))*CH/w->page.height);
        return x>=0&&x<w->page.width&&((y>=0&&y<12)||(y>=w->page.height-12&&y<w->page.height));
    }
    if(w->vw<=0||w->vh<=0)return false;
    bool inside=x>=w->vx&&y>=w->vy&&x<w->vx+w->vw&&y<w->vy+w->vh;
    int xx=(int)((x-w->vx)*CW/w->vw),yy=(int)((y-w->vy)*CH/w->vh);
    *px=xx<0?0:xx>=CW?CW-1:xx;*py=yy<0?0:yy>=CH?CH-1:yy;return inside;
}
static bool shell_wl_press_position(double x,double y,int*px,int*py){
    ShellWayland*w=&shell_wl;App*a=w->app;
    if(shell_wl_position(x,y,px,py))return true;
    /* A narrow phone can leave gutters outside the portrait canvas. Only a
       Back gesture can start there. Keep hover and secondary clicks inert. */
    return w->mobile&&w->vw>0&&w->vh>0&&!w->page.layout.count&&
           a->nav_mode==NAV_GESTURES&&nav_open(a)&&
           x>=0&&x<w->page.width&&(x<w->vx||x>=w->vx+w->vw)&&
           *py>=170&&*py<NAV_BOTTOM;
}
static Rect shell_wl_browser_viewport(const App *a){
    if(mobile_browser_fullscreen(a)||desktop_browser_fullscreen(a))
        return (Rect){0,0,desktop_file_output_width,desktop_file_output_height};
    return mobile_browser_fixed(a)?mobile_browser_page_viewport(a):desktop_browser_page_viewport();
}

/* The device pixels the page is drawn at for VIEW (surface coordinates), on the grid its frame is copied
   to (shell_wl_browser_frame): Chromium draws at the output's own density and the copy is 1:1. Larger than
   a frame slot, the page is drawn smaller and stretched, as before. */
static void shell_wl_browser_pixels(const App *a,Rect view,int *width,int *height){
    const ShellWayland *w=&shell_wl;
    *width=view.w;*height=view.h;
    if(w->page.width<=0||w->page.height<=0||view.w<=0||view.h<=0)return;
    ShellRasterGrid grid={.surface_width=w->page.width,.surface_height=w->page.height};
    shell_wl_raster_size(w,&grid.width,&grid.height);
    Rect box=layout_raster_box(&grid,view);
    if(box.w<view.w||box.h<view.h)return;
    double fit=MIN(1.,MIN((double)WEB_DESKTOP_SLOT_EDGE/MAX(box.w,box.h),
                         sqrt((double)web_slot_pixels(a)/((double)box.w*box.h))));
    *width=MAX(view.w,(int)(box.w*fit));*height=MAX(view.h,(int)(box.h*fit));
    if((size_t)*width**height>web_slot_pixels(a)){*width=view.w;*height=view.h;}
}

static bool shell_wl_browser_input_ready(const App *a,Rect box){
    if(mobile_browser_fullscreen(a))return mobile_browser_frame_ready(a,mobile_browser_page_viewport(a));
    if(desktop_browser_fullscreen(a))return desktop_browser_input_ready(a,desktop_browser_content_viewport(a));
    return mobile_browser_fixed(a)?!a->web_menu&&mobile_browser_frame_ready(a,box):desktop_browser_input_ready(a,box);
}

static void shell_wl_browser_coordinates(const App *a,Rect box,double x,double y,int *px,int *py){
    /* The page's own CSS pixels: the frame itself is in device pixels. */
    *px=(int)(CLAMP(x-box.x,0,box.w-1)*(double)a->web_css_width/box.w);
    *py=(int)(CLAMP(y-box.y,0,box.h-1)*(double)a->web_css_height/box.h);
}

static bool shell_wl_browser_point(App *a,Rect box,double x,double y,char action){
    if(!mobile_browser_fixed(a)&&!mobile_browser_fullscreen(a)&&!desktop_browser_fullscreen(a))
        return desktop_browser_point(a,box,x,y,action);
    if(!shell_wl_browser_input_ready(a,box))return false;
    int px,py;
    shell_wl_browser_coordinates(a,box,x,y,&px,&py);
    if((action=='m'||action=='M')&&px==a->web_x&&py==a->web_y)return true;
    char message[40];
    snprintf(message,sizeof(message),"%c%d %d",action,px,py);
    if(!web_send(a,message))return false;
    a->web_x=px;a->web_y=py;
    return true;
}

static bool shell_wl_browser_hit(const ShellWayland *w,Rect box,double x,double y){
    if(mobile_browser_fullscreen(w->app)){
        Rect exit=mobile_browser_fullscreen_exit();
        if(x>=exit.x&&x<exit.x+exit.w&&y>=exit.y&&y<exit.y+exit.h)return false;
        return x>=0&&x<box.w&&y>=0&&y<box.h&&!shell_wl_browser_nav_contact(w,x,y)&&
               shell_wl_browser_input_ready(w->app,box);
    }
    if(desktop_browser_fullscreen(w->app))
        return x>=0&&x<box.w&&y>=0&&y<box.h&&shell_wl_browser_input_ready(w->app,box);
    bool mobile=mobile_browser_fixed(w->app);
    if(!(mobile?mobile_browser_live_frame(w->app):desktop_browser_live_frame(w->app))||
       x<box.x||x>=box.x+box.w||y<box.y||y>=box.y+box.h)return false;
    if(mobile&&(w->app->web_mode==1||(mobile_browser_notice_active(w->app)&&y>=box.y+box.h-MOBILE_CONTROL_LP)))return false;
    int radius=mobile?0:MIN(aero_corner(DESKTOP_BROWSER_PAGE_RADIUS),MIN(box.w,box.h)/2);
    double edge_x=MIN(x-box.x,box.x+box.w-x),edge_y=MIN(y-box.y,box.y+box.h-y);
    double dx=MAX(0.,radius-edge_x),dy=MAX(0.,radius-edge_y);
    return dx*dx+dy*dy<=(double)radius*radius;
}

static void shell_wl_browser_release(App *a,Rect box,double x,double y,bool mouse){
    if(a->web_drag){
        if(!shell_wl_browser_input_ready(a,box))web_cancel_touch(a);
        else if(mouse){if(!shell_wl_browser_point(a,box,x,y,'e'))web_cancel_touch(a);}
        else web_send(a,"E");
    }
    a->web_drag=a->pointer_down=a->pointer_requires_release=false;
}

static void shell_wl_page_pointer(App *a,bool down,int x,int y,int64_t event_time){
    ScrollSamples *samples=&a->scroll_samples;
    bool continuing=a->pointer_down&&a->scroll_touch&&samples->count;
    uint64_t sample_time=a->now;
    if(event_time>=0)
        sample_time=continuing?scroll_event_time(samples,(uint32_t)event_time):(uint32_t)event_time;
    else if(continuing)
        sample_time=samples->samples[samples->count-1].time; /* wl_pointer.enter has no time */
    pointer_timed(a,down,x,y,a->now,sample_time);
}

static void shell_wl_pointer_location(double x,double y,int64_t event_time){
    ShellWayland*w=&shell_wl;App*a=w->app;w->pointer_x=x;w->pointer_y=y;a->now=milliseconds();
    shell_wl_update_cursor(w,false);
    bool inside=shell_wl_position(x,y,&a->mouse_x,&a->mouse_y);
    a->mouse_shown=inside;a->mouse_moved_at=a->now;a->last_activity=a->now;a->dirty=true;
    if(shell_terminal_pointer_motion(a,x,y))return;
    if(w->pointer_pressed)shell_wl_page_pointer(a,true,a->mouse_x,a->mouse_y,event_time);
    else if(!w->touch_count){
        Rect box=shell_wl_browser_viewport(a);
        if((w->browser_mouse&&a->web_drag)||shell_wl_browser_hit(w,box,x,y))
            shell_wl_browser_point(a,box,x,y,'m');
    }
}
static enum xdg_toplevel_resize_edge shell_wl_resize_at(const ShellWayland *w){
    if(!w->native_cursor||!w->page.configured||!w->page.pointer_inside||!w->seat||!w->page.xdg_toplevel||
       w->resize_blocked||w->pointer_pressed||w->touch_count)
        return XDG_TOPLEVEL_RESIZE_EDGE_NONE;
    return desktop_resize_hit(w->pointer_x,w->pointer_y,w->page.width,w->page.height);
}
static bool shell_wl_native_cursor(ShellWayland *w,enum xdg_toplevel_resize_edge edge,int scale){
    if(!w->pointer||!w->shm||!w->compositor)return false;
    struct wl_cursor_theme *theme=w->cursor_theme;
    if(w->cursor_scale!=scale){
        const char *name=getenv("XCURSOR_THEME");
        theme=wl_cursor_theme_load(name&&*name?name:NULL,24*scale,w->shm);
    }
    const struct DesktopResizeCursor shape=desktop_resize_cursor(edge);
    struct wl_cursor *cursor=theme?wl_cursor_theme_get_cursor(theme,shape.name):NULL;
    if(!cursor&&theme)cursor=wl_cursor_theme_get_cursor(theme,shape.fallback);
    if(!cursor&&theme&&edge)cursor=wl_cursor_theme_get_cursor(theme,"left_ptr");
    struct wl_cursor_image *image=cursor&&cursor->image_count?cursor->images[0]:NULL;
    struct wl_buffer *buffer=image?wl_cursor_image_get_buffer(image):NULL;
    if(buffer&&!w->cursor_surface)w->cursor_surface=wl_compositor_create_surface(w->compositor);
    if(!buffer||!w->cursor_surface){
        if(theme&&theme!=w->cursor_theme)wl_cursor_theme_destroy(theme);
        return false;
    }
    if(w->compositor_version>=3)wl_surface_set_buffer_scale(w->cursor_surface,scale);
    wl_surface_attach(w->cursor_surface,buffer,0,0);
    wl_surface_damage(w->cursor_surface,0,0,(image->width+scale-1)/scale,(image->height+scale-1)/scale);
    wl_surface_commit(w->cursor_surface);
    wl_pointer_set_cursor(w->pointer,w->cursor_serial,w->cursor_surface,image->hotspot_x/scale,image->hotspot_y/scale);
    if(w->cursor_theme&&theme!=w->cursor_theme)wl_cursor_theme_destroy(w->cursor_theme);
    w->cursor_theme=theme;w->cursor_scale=scale;
    return true;
}
static void shell_wl_update_cursor(ShellWayland *w,bool force){
    if(!w->native_cursor||!w->page.pointer_inside||!w->pointer)return;
    enum xdg_toplevel_resize_edge edge=w->resize_press&&!w->resize_blocked?w->resize_press:shell_wl_resize_at(w);
    if(!force&&edge==w->cursor_edge)return;
    w->cursor_edge=edge;
    desktop_native_cursor=shell_wl_native_cursor(w,edge,w->page.scale);
    if(!desktop_native_cursor)wl_pointer_set_cursor(w->pointer,w->cursor_serial,NULL,0,0);
}
static void shell_wl_pointer_enter(void*data,struct wl_pointer*p,uint32_t serial,struct wl_surface*surface,wl_fixed_t x,wl_fixed_t y){
    (void)data;ShellWayland *w=&shell_wl;
    /* Input goes to the surface the compositor names: a made surface handles its own, the page keeps its path. */
    ShellWlSurface *target=shell_wl_surface_of(surface);
    w->pointer_focus=target;
    if(shell_wl_surface_made(target)){
        w->cursor_serial=serial;
        /* Layer surfaces have no page cursor painted into their canvas. */
        (void)shell_wl_native_cursor(w,XDG_TOPLEVEL_RESIZE_EDGE_NONE,MAX(1,target->scale));
        shell_wl_surface_pointer(target,SHELL_WL_MOTION,wl_fixed_to_double(x),wl_fixed_to_double(y),0);
        return;
    }
    if(!target)return;
    w->page.pointer_inside=true;w->cursor_serial=serial;
    w->pointer_x=wl_fixed_to_double(x);w->pointer_y=wl_fixed_to_double(y)+w->strip_offset;
    if(w->native_cursor)shell_wl_update_cursor(w,true);
    else{desktop_native_cursor=false;wl_pointer_set_cursor(p,serial,NULL,0,0);}
    shell_wl_pointer_location(wl_fixed_to_double(x),wl_fixed_to_double(y)+w->strip_offset,-1);
}
/* A Files hold can start its job before Enter is released. Only the key or
   an input handoff may release that synthetic contact, even on a new page. */
static void shell_wl_cancel_file_confirm_contact(ShellWayland *w){
    if(!w->file_confirm_contact)return;
    App *a=w->app;
    if(a->pointer_down)cancel_pointer(a);
    a->pointer_requires_release=false;
    w->file_confirm_contact=false;
}
/* A touch that ends without its release (the pointer left the surface, the compositor cancelled the touch)
   settles a dragged shade where the finger left it; it stayed half open (2026-12-04, on the phone). */
static void shell_wl_settle_shade(App*a){
    if(a&&a->qs.visible&&a->qs.dragging){a->qs.velocity=0;a->pointer_down=false;qs_release(a);a->dirty=true;}
}
static void shell_wl_pointer_leave(void*data,struct wl_pointer*p,uint32_t serial,struct wl_surface*surface){
    (void)data;(void)p;(void)serial;(void)surface;ShellWayland*w=&shell_wl;
    ShellWlSurface *target=w->pointer_focus;
    w->pointer_focus=NULL;
    if(shell_wl_surface_made(target)){shell_wl_surface_pointer(target,SHELL_WL_LEAVE,target->pointer_x,target->pointer_y,0);return;}
    if(!target)return;
    w->page.pointer_inside=w->pointer_pressed=false;w->cursor_serial=0;
    w->browser_mouse=false;
    w->resize_press=XDG_TOPLEVEL_RESIZE_EDGE_NONE;
    App *a=w->app;
    a->mouse_down=false;a->mouse_shown=false;a->dirty=true;
    shell_wl_settle_shade(a);
    if(!w->file_confirm_contact){cancel_pointer(a);a->pointer_requires_release=false;}
}
static void shell_wl_pointer_motion(void*data,struct wl_pointer*p,uint32_t time,wl_fixed_t x,wl_fixed_t y){
    profile_input();
    (void)data;(void)p;
    if(shell_wl_surface_made(shell_wl.pointer_focus)){
        shell_wl_surface_pointer(shell_wl.pointer_focus,SHELL_WL_MOTION,wl_fixed_to_double(x),wl_fixed_to_double(y),0);return;
    }
    if(shell_wl.pointer_focus==&shell_wl.page)
        shell_wl_pointer_location(wl_fixed_to_double(x),wl_fixed_to_double(y)+shell_wl.strip_offset,time);
}
#include "field_menu.h"

static void shell_wl_pointer_button(void*data,struct wl_pointer*p,uint32_t serial,uint32_t time,uint32_t button,uint32_t state){
    profile_input();
    (void)data;(void)p;ShellWayland*w=&shell_wl;App*a=w->app;a->now=milliseconds();
    if(shell_wl_surface_made(w->pointer_focus)){
        ShellWlSurface *target=w->pointer_focus;
        if(state==WL_POINTER_BUTTON_STATE_PRESSED)desktop_focus_visible=false;
        w->selection_action_serial=serial;
        shell_wl_surface_pointer(target,state==WL_POINTER_BUTTON_STATE_PRESSED?SHELL_WL_PRESS:SHELL_WL_RELEASE,
                                 target->pointer_x,target->pointer_y,button);
        w->selection_action_serial=0;
        return;
    }
    if(w->pointer_focus!=&w->page)return;
    if(state==WL_POINTER_BUTTON_STATE_PRESSED){
        ShellWlSurface *menu=shell_wl_field_menu();
        if(menu&&!menu->closed){shell_wl_surface_destroy(menu);return;}
        if(desktop_file_fixed_menu(a)&&desktop_files.menu!=FILE_MENU_SORT&&w->page.layout.file_dialog&&w->page.layout.count){
            Rect box=w->page.layout.groups[w->page.layout.count-1].destination;
            if(!inside(box,(int)w->pointer_x,(int)w->pointer_y)){tap_action(a,D_FILE_MENU_CLOSE);return;}
        }
    }
    if(state==WL_POINTER_BUTTON_STATE_PRESSED)desktop_focus_visible=false;
    if(!w->resize_press&&!w->pointer_pressed&&!(button==BTN_LEFT&&state==WL_POINTER_BUTTON_STATE_PRESSED&&shell_wl_resize_at(w))){
        /* the Terminal's grid: selection, the program's mouse and its menu (copying needs this serial) */
        w->selection_action_serial=serial;
        bool used=shell_terminal_pointer_button(a,w->pointer_x,w->pointer_y,button,state==WL_POINTER_BUTTON_STATE_PRESSED);
        w->selection_action_serial=0;
        if(used)return;
    }
    if(button==BTN_LEFT){
        if(state==WL_POINTER_BUTTON_STATE_PRESSED){
            shell_wl_cancel_file_confirm_contact(w);
            enum xdg_toplevel_resize_edge edge=shell_wl_resize_at(w);
            if(edge){
                w->resize_press=edge;
                xdg_toplevel_resize(w->page.xdg_toplevel,w->seat,serial,edge);
                shell_wl_update_cursor(w,false);
                return;
            }
        }else if(w->resize_press){
            w->resize_press=XDG_TOPLEVEL_RESIZE_EDGE_NONE;
            shell_wl_update_cursor(w,false);
            return;
        }
        Rect box=shell_wl_browser_viewport(a);
        if(state==WL_POINTER_BUTTON_STATE_PRESSED&&!a->pointer_down&&!w->touch_count&&
           shell_wl_browser_hit(w,box,w->pointer_x,w->pointer_y)){
            w->browser_mouse=a->mouse_down=true;
            a->pointer_down=a->web_drag=shell_wl_browser_point(a,box,w->pointer_x,w->pointer_y,'b');
            if(a->web_drag&&a->web_mode==1){a->web_mode=0;a->dirty=true;}
            return;
        }
        if(state==WL_POINTER_BUTTON_STATE_RELEASED&&w->browser_mouse){
            w->browser_mouse=a->mouse_down=false;
            shell_wl_browser_release(a,box,w->pointer_x,w->pointer_y,true);
            return;
        }
    }
    int x,y;bool mapped=button==BTN_LEFT&&state==WL_POINTER_BUTTON_STATE_PRESSED
        ?shell_wl_press_position(w->pointer_x,w->pointer_y,&x,&y)
        :shell_wl_position(w->pointer_x,w->pointer_y,&x,&y);
    bool caption_menu=w->page.xdg_toplevel&&desktop_own_glass_frame&&w->seat&&
        w->pointer_y>=0&&w->pointer_y<DESKTOP_CAPTION_LP;
    if(button==BTN_LEFT){
        bool caption=mapped&&y<84&&x<CW-240;
        if(desktop_settings_window_fixed(a)){
            int controls=w->page.width-desktop_settings_width()+desktop_settings_caption_controls();
            caption=w->pointer_y>=0&&w->pointer_y<DESKTOP_CAPTION_LP&&w->pointer_x>=0&&w->pointer_x<controls;
        }
        if(desktop_home_fixed(a)||desktop_apps_fixed(a)){
            int controls=w->page.width-desktop_home_width()+desktop_home_caption_controls();
            caption=w->pointer_y>=0&&w->pointer_y<DESKTOP_CAPTION_LP&&w->pointer_x>=0&&w->pointer_x<controls;
        }
        if(desktop_media_fixed(a)){
            DesktopMedia media=desktop_media_layout(a);
            int controls=w->page.width-media.caption_width+desktop_media_caption_controls(media);
            caption=!a->mu.full&&!desktop_photo_expanded&&w->pointer_y>=0&&w->pointer_y<DESKTOP_CAPTION_LP&&
                w->pointer_x>=0&&w->pointer_x<controls;
        }
        if(desktop_browser_fixed(a)){
            int controls=desktop_browser_compact()?w->page.width-desktop_browser_width()+desktop_browser_caption_controls():
                DESKTOP_BROWSER_TITLE_END;
            caption=w->pointer_y>=0&&w->pointer_y<DESKTOP_CAPTION_LP&&w->pointer_x>=0&&w->pointer_x<controls;
        }
        if(shell_terminal_fixed(a)&&shell_terminal_window()){
            int controls=w->page.width-st_page_width()+st_caption_controls();
            caption=w->pointer_y>=0&&w->pointer_y<DESKTOP_CAPTION_LP&&w->pointer_x>=0&&w->pointer_x<controls;
        }
        if(desktop_leaf_window(a)){
            int controls=w->page.width-DESKTOP_CONTENT_MARGIN_LP-3*DESKTOP_CONTROL_LP-8;
            caption=w->pointer_y>=0&&w->pointer_y<DESKTOP_CAPTION_LP&&w->pointer_x>=0&&w->pointer_x<controls;
        }
        if(state==WL_POINTER_BUTTON_STATE_PRESSED&&caption&&desktop_window_page&&w->page.xdg_toplevel&&w->seat){
            xdg_toplevel_move(w->page.xdg_toplevel,w->seat,serial);return;
        }
        if(state==WL_POINTER_BUTTON_STATE_PRESSED&&mapped&&!a->pointer_down&&w->touch_count==0){
            w->pointer_pressed=true;a->mouse_down=true;shell_wl_page_pointer(a,true,x,y,time);
        }else if(state==WL_POINTER_BUTTON_STATE_RELEASED&&w->pointer_pressed){
            w->pointer_pressed=false;a->mouse_down=false;
            desktop_file_mouse_release=true;
            w->selection_action_serial=serial;
            shell_wl_page_pointer(a,false,x,y,time);
            w->selection_action_serial=0;
            desktop_file_mouse_release=false;
        }
    }else if(state==WL_POINTER_BUTTON_STATE_PRESSED){
        if(mapped&&(button==BTN_SIDE||button==BTN_BACK))tap_action(a,A_NAV_BACK);
        else if(button==BTN_RIGHT){
            int hit=mapped?button_at(a,x,y):-1;
            int id=hit>=0?a->buttons[hit].action:0;
            if(shell_wl_field_menu_open(a,id,serial,w->pointer_x,w->pointer_y,false))return;
            if(caption_menu&&id!=A_WEB_CLEAR){
                xdg_toplevel_show_window_menu(w->page.xdg_toplevel,w->seat,serial,(int)w->pointer_x,(int)w->pointer_y);
                return;
            }
            if(mapped&&a->screen==FILE_BROWSER&&!files_picking(a)&&!a->qs.visible&&desktop_files.menu==FILE_MENU_NONE){
                int row=desktop_file_row_index(id,A_FS_ENTRY,a->file_count);
                if(row<0)row=desktop_file_row_index(id,D_FILE_PREVIEW_ROW,a->file_count);
                if(row<0)row=desktop_file_row_index(id,D_FILE_CONTEXT,a->file_count);
                if(row>=0)tap_action(a,D_FILE_CONTEXT+row);
                else if(!desktop_mobile_session&&inside(browser_viewport(a),x,y))tap_action(a,D_FILE_OPTIONS);
                if(desktop_file_fixed_menu(a)){
                    desktop_files.menu_x=(int)w->pointer_x;
                    desktop_files.menu_y=(int)w->pointer_y;
                    desktop_files.menu_at_pointer=true;
                    if(row>=0)desktop_files.menu_return_action=D_FILE_PREVIEW_ROW+row;
                }
            }
        }
    }
}
static void shell_wl_pointer_axis(void*data,struct wl_pointer*p,uint32_t time,uint32_t axis,wl_fixed_t value){
    profile_input();
    (void)data;(void)p;(void)time;if(axis!=WL_POINTER_AXIS_VERTICAL_SCROLL)return;
    ShellWayland *w=&shell_wl;App *a=w->app;
    if(shell_wl_surface_made(w->pointer_focus)){
        shell_wl_surface_pointer(w->pointer_focus,SHELL_WL_AXIS,wl_fixed_to_double(value),0,0);return;
    }
    if(w->pointer_focus!=&w->page)return;
    if(shell_terminal_axis(a,w->pointer_x,w->pointer_y,wl_fixed_to_double(value)))return;
    Rect box=shell_wl_browser_viewport(a);
    if(shell_wl_browser_hit(w,box,w->pointer_x,w->pointer_y)){
        if(shell_wl_browser_input_ready(a,box)){
            int x,y;
            shell_wl_browser_coordinates(a,box,w->pointer_x,w->pointer_y,&x,&y);
            char command[56];
            snprintf(command,sizeof(command),"W%d %d %d",x,y,(int)lround(wl_fixed_to_double(value)));
            web_send(a,command);
        }
        return;
    }
    int x,y;
    if(shell_wl_position(w->pointer_x,w->pointer_y,&x,&y)&&mobile_pip_at(a,x,y))return;
    shell_wl.axis+=wl_fixed_to_double(value)/10.;
    int notches=(int)shell_wl.axis;
    if(notches){
        shell_wl.axis-=notches;
        if(!mobile_dock_wheel(shell_wl.app,notches)&&!mobile_panel_wheel(shell_wl.app,notches)&&
           !mobile_overview_wheel(shell_wl.app,notches))
            mouse_wheel(shell_wl.app,-notches);
    }
}
static const struct wl_pointer_listener shell_wl_pointer_listener={
    .enter=shell_wl_pointer_enter,.leave=shell_wl_pointer_leave,.motion=shell_wl_pointer_motion,
    .button=shell_wl_pointer_button,.axis=shell_wl_pointer_axis
};
/* Wayland only names the surface on down. Later events identify the contact by ID. */
static ShellWlSurface *shell_wl_touch_surface(int32_t id){
    gpointer key=GINT_TO_POINTER(id);
    if(g_slist_find(shell_wl.page.touch_ids,key))return &shell_wl.page;
    for(int n=0;n<MS_WL_SURFACES;n++){
        ShellWlSurface *s=shell_wl.surfaces[n];
        if(s&&g_slist_find(s->touch_ids,key))return s;
    }
    return NULL;
}

static void shell_wl_touch_down(void*data,struct wl_touch*t,uint32_t serial,uint32_t time,struct wl_surface*surface,int32_t id,wl_fixed_t x,wl_fixed_t y){
    profile_input();
    (void)data;(void)t;(void)serial;ShellWayland*w=&shell_wl;App*a=w->app;
    desktop_focus_visible=false;
    ShellWlSurface *target=shell_wl_surface_of(surface);
    if(!target||target->closed)return;
    target->touch_ids=g_slist_prepend(target->touch_ids,GINT_TO_POINTER(id));
    if(shell_wl_surface_made(target)){
        /* A second finger cancels this surface's gesture until both fingers lift. */
        if(target->touch_ids->next){
            if(target->touch_id!=-1){
                target->touch_id=-1;
                shell_wl_surface_pointer(target,SHELL_WL_CANCEL,0,0,0);
            }
            return;
        }
        target->touch_id=id;
        shell_wl_surface_pointer(target,SHELL_WL_PRESS,wl_fixed_to_double(x),wl_fixed_to_double(y),0);
        return;
    }
    shell_wl_cancel_file_confirm_contact(w);
    w->touch_count++;
    if(w->touch_count>1||a->mouse_down){
        w->touch_blocked=true;w->touch_id=-1;w->browser_touch=false;cancel_pointer(a);return;
    }
    Rect box=shell_wl_browser_viewport(a);
    /* the compositor keeps a contact's coordinates relative to the surface as it stood at the touch: so does the
       strip's offset, should the surface grow under the finger (an icon held for its windows) */
    w->touch_offset=w->strip_offset;
    double lx=wl_fixed_to_double(x),ly=wl_fixed_to_double(y)+w->touch_offset;
    if(shell_terminal_touch(a,0,id,lx,ly)){w->touch_id=id;a->touch_seen=true;a->mouse_shown=false;return;}
    if(shell_wl_browser_hit(w,box,lx,ly)){
        w->touch_id=id;w->browser_touch=true;a->touch_seen=true;a->mouse_shown=false;
        a->pointer_down=a->web_drag=shell_wl_browser_point(a,box,lx,ly,'D');
        return;
    }
    int px,py;if(!shell_wl_press_position(lx,ly,&px,&py))return;
    w->touch_id=id;w->touch_x=px;w->touch_y=py;a->now=milliseconds();a->touch_seen=true;a->mouse_shown=false;shell_wl_page_pointer(a,true,px,py,time);
}
static void shell_wl_touch_up(void*data,struct wl_touch*t,uint32_t serial,uint32_t time,int32_t id){
    profile_input();
    (void)data;(void)t;ShellWayland*w=&shell_wl;App*a=w->app;
    ShellWlSurface *target=shell_wl_touch_surface(id);
    if(!target)return;
    target->touch_ids=g_slist_remove(target->touch_ids,GINT_TO_POINTER(id));
    if(shell_wl_surface_made(target)){
        if(target->touch_id!=id||target->closed)return;
        target->touch_id=-1;
        w->selection_action_serial=serial;
        shell_wl_surface_pointer(target,SHELL_WL_RELEASE,target->pointer_x,target->pointer_y,0);
        w->selection_action_serial=0;
        return;
    }
    if(w->touch_count)w->touch_count--;
    if(shell_terminal_touch(a,2,id,0,0)){
        if(w->touch_id==id)w->touch_id=-1;
        if(!w->touch_count){w->touch_blocked=false;w->touch_id=-1;}
        return;
    }
    if(w->touch_id==id&&!w->touch_blocked){
        w->touch_id=-1;a->now=milliseconds();
        if(w->browser_touch){
            w->browser_touch=false;
            shell_wl_browser_release(a,shell_wl_browser_viewport(a),0,0,false);
            return;
        }
        w->selection_action_serial=serial;
        desktop_settings.touch_action=desktop_settings_fixed(a);
        shell_wl_page_pointer(a,false,w->touch_x,w->touch_y,time);
        desktop_settings.touch_action=false;
        w->selection_action_serial=0;
    }
    if(!w->touch_count){w->touch_blocked=false;w->touch_id=-1;a->pointer_requires_release=false;}
}
static void shell_wl_touch_motion(void*data,struct wl_touch*t,uint32_t time,int32_t id,wl_fixed_t x,wl_fixed_t y){
    profile_input();
    (void)data;(void)t;ShellWayland*w=&shell_wl;
    ShellWlSurface *target=shell_wl_touch_surface(id);
    if(!target||target->closed)return;
    if(shell_wl_surface_made(target)){
        if(target->touch_id==id)
            shell_wl_surface_pointer(target,SHELL_WL_MOTION,wl_fixed_to_double(x),wl_fixed_to_double(y),0);
        return;
    }
    if(w->touch_id!=id||w->touch_blocked)return;
    if(shell_terminal_touch(w->app,1,id,wl_fixed_to_double(x),wl_fixed_to_double(y)+w->touch_offset))return;
    if(w->browser_touch){
        if(w->app->web_drag)
            shell_wl_browser_point(w->app,shell_wl_browser_viewport(w->app),wl_fixed_to_double(x),wl_fixed_to_double(y),'M');
        return;
    }
    shell_wl_position(wl_fixed_to_double(x),wl_fixed_to_double(y)+w->touch_offset,&w->touch_x,&w->touch_y);
    w->app->now=milliseconds();shell_wl_page_pointer(w->app,true,w->touch_x,w->touch_y,time);
}
static void shell_wl_touch_frame(void*data,struct wl_touch*t){(void)data;(void)t;}
static void shell_wl_touch_cancel(void*data,struct wl_touch*t){
    (void)data;(void)t;
    for(int n=0;n<MS_WL_SURFACES;n++){
        ShellWlSurface *target=shell_wl.surfaces[n];
        if(!target||!target->touch_ids)continue;
        g_clear_pointer(&target->touch_ids,g_slist_free);
        if(target->touch_id!=-1){
            target->touch_id=-1;
            shell_wl_surface_pointer(target,SHELL_WL_CANCEL,0,0,0);
        }
    }
    if(!shell_wl.page.touch_ids)return;
    g_clear_pointer(&shell_wl.page.touch_ids,g_slist_free);
    shell_wl.touch_id=-1;shell_wl.touch_count=0;shell_wl.touch_blocked=false;
    shell_wl.browser_touch=false;
    shell_wl_settle_shade(shell_wl.app);
    cancel_pointer(shell_wl.app);shell_wl.app->pointer_requires_release=false;
}
static const struct wl_touch_listener shell_wl_touch_listener={
    .down=shell_wl_touch_down,.up=shell_wl_touch_up,.motion=shell_wl_touch_motion,.frame=shell_wl_touch_frame,.cancel=shell_wl_touch_cancel
};

#include "desktop_system.h"
#include "mobile_system.h"
#include "desktop_accessibility.h"

/* Wayland virtual keyboards can assign any XKB symbol to an arbitrary keycode.
 * Only translated command keys enter the shared UI's evdev command dispatcher. */
static uint32_t shell_wl_command_key(xkb_keysym_t symbol){
    static const struct { xkb_keysym_t symbol; uint32_t key; } commands[]={
        {XKB_KEY_Return,KEY_ENTER},{XKB_KEY_KP_Enter,KEY_KPENTER},{XKB_KEY_BackSpace,KEY_BACKSPACE},
        {XKB_KEY_Tab,KEY_TAB},{XKB_KEY_ISO_Left_Tab,KEY_TAB},{XKB_KEY_Escape,KEY_ESC},{XKB_KEY_space,KEY_SPACE},
        {XKB_KEY_Left,KEY_LEFT},{XKB_KEY_Right,KEY_RIGHT},{XKB_KEY_Up,KEY_UP},{XKB_KEY_Down,KEY_DOWN},
        {XKB_KEY_Home,KEY_HOME},{XKB_KEY_End,KEY_END},{XKB_KEY_Page_Up,KEY_PAGEUP},{XKB_KEY_Page_Down,KEY_PAGEDOWN},
        {XKB_KEY_Delete,KEY_DELETE},{XKB_KEY_Insert,KEY_INSERT},{XKB_KEY_F12,KEY_F12},
        {XKB_KEY_Shift_L,KEY_LEFTSHIFT},{XKB_KEY_Shift_R,KEY_RIGHTSHIFT},{XKB_KEY_Control_L,KEY_LEFTCTRL},
        {XKB_KEY_Control_R,KEY_RIGHTCTRL},{XKB_KEY_Alt_L,KEY_LEFTALT},{XKB_KEY_Alt_R,KEY_RIGHTALT},
        {XKB_KEY_Caps_Lock,KEY_CAPSLOCK},{XKB_KEY_c,KEY_C},{XKB_KEY_C,KEY_C},{XKB_KEY_v,KEY_V},{XKB_KEY_V,KEY_V},
        {XKB_KEY_f,KEY_F},{XKB_KEY_F,KEY_F},{XKB_KEY_l,KEY_L},{XKB_KEY_L,KEY_L},{XKB_KEY_x,KEY_X},{XKB_KEY_X,KEY_X},
        {XKB_KEY_XF86AudioRaiseVolume,KEY_VOLUMEUP},{XKB_KEY_XF86AudioLowerVolume,KEY_VOLUMEDOWN},
        {XKB_KEY_XF86AudioPlay,KEY_PLAYPAUSE},{XKB_KEY_XF86AudioNext,KEY_NEXTSONG},{XKB_KEY_XF86AudioPrev,KEY_PREVIOUSSONG}
    };
    for(size_t n=0;n<sizeof(commands)/sizeof(commands[0]);n++)
        if(commands[n].symbol==symbol)return commands[n].key;
    return KEY_RESERVED;
}

static uint32_t shell_wl_edit_shortcut(uint32_t key,uint32_t raw_key){
    struct xkb_keymap *keymap=shell_wl.keymap;
    if(!keymap||key!=KEY_RESERVED)return key;
    /* A Cyrillic group still uses its Latin group for editing shortcuts.
       Unmodified text always comes from the active group. */
    xkb_layout_index_t layouts=xkb_keymap_num_layouts_for_key(keymap,raw_key+8);
    for(xkb_layout_index_t group=0;group<layouts;group++){
        const xkb_keysym_t *symbols=NULL;
        if(xkb_keymap_key_get_syms_by_level(keymap,raw_key+8,group,0,&symbols)!=1)continue;
        switch(xkb_keysym_to_lower(symbols[0])){
        case XKB_KEY_c:return KEY_C;
        case XKB_KEY_f:return KEY_F;
        case XKB_KEY_l:return KEY_L;
        case XKB_KEY_v:return KEY_V;
        case XKB_KEY_x:return KEY_X;
        default:break;
        }
    }
    return key;
}

static void shell_wl_key_press(App *a, uint32_t key) {
    desktop_focus_visible = true;
    key_event(a, key, 1);
    if((key==KEY_ENTER||key==KEY_KPENTER)&&a->pointer_down&&a->pressed_action){
        shell_wl.page.optical_key=a->pressed_rect;
        shell_wl.page.optical_key_until=a->now+90u;
    }
    if (key == KEY_UP || key == KEY_DOWN) desktop_apps_remember_focus(a, a->focus);
}

static bool shell_wl_file_confirm_key(ShellWayland *w,uint32_t raw_key,uint32_t key,bool pressed){
    App *a=w->app;
    if(w->file_confirm_key&&raw_key==w->file_confirm_key){
        if(!pressed){
            if(w->file_confirm_contact&&a->screen==FILE_CONFIRM&&a->pressed_action==A_FS_CONFIRM){
                Rect r=a->pressed_rect;
                pointer(a,false,r.x+r.w/2,r.y+r.h/2,a->now);
            }
            shell_wl_cancel_file_confirm_contact(w);
            w->file_confirm_key=0;
        }
        return true;
    }
    if(!desktop_files_own_frame||desktop_mobile_session||a->screen!=FILE_CONFIRM||
       a->qs.visible||(key!=KEY_ENTER&&key!=KEY_KPENTER)||a->focus<0||a->focus>=a->button_count)
        return false;
    const Button *control=&a->buttons[a->focus];
    if(control->action!=A_FS_CONFIRM||!control->hold_ms)return false;
    if(!pressed||w->file_confirm_key)return true;
    w->file_confirm_key=raw_key;
    if(control->enabled&&!a->locked&&!a->job.pid&&
       !a->display_input_blocked&&!a->soft_blanked&&!a->display_power_down&&
       !(a->display_blank_known&&a->display_blanked)&&!w->pointer_pressed&&!w->touch_count&&
       !a->pointer_down&&!a->pointer_requires_release){
        Rect r=control->r;
        pointer(a,true,r.x+r.w/2,r.y+r.h/2,a->now);
        w->file_confirm_contact=a->pointer_down;
    }
    return true;
}

static void shell_wl_key_text(uint32_t raw_key,bool pressed){
    ShellWayland*w=&shell_wl;App*a=w->app;a->now=milliseconds();a->last_activity=a->now;
    xkb_keysym_t symbol=w->keys?xkb_state_key_get_one_sym(w->keys,raw_key+8):XKB_KEY_NoSymbol;
    uint32_t key=w->keys?shell_wl_command_key(symbol):raw_key;
    if(shell_wl_file_confirm_key(w,raw_key,key,pressed))return;
    if(shell_terminal_key(a,w->keys,w->compose,raw_key,pressed))return;
    if(((symbol==XKB_KEY_Menu&&!a->hw_mods)||(symbol==XKB_KEY_F10&&a->hw_mods==HW_SHIFT))&&
       a->focus>=0&&a->focus<a->button_count&&pressed){
        const Button *focused=&a->buttons[a->focus];
        Rect bounds;
        if(layout_control(&w->page.layout,focused->r,&bounds)&&
           shell_wl_field_menu_open(a,focused->action,w->selection_action_serial,bounds.x,bounds.y+bounds.h-1,true))
            return;
    }
    if(mobile_bt_pairing_fixed(a)&&(key==KEY_ESC||raw_key==KEY_BACK)){
        if(pressed)tap_action(a,A_BT_PAIR_NO);
        return;
    }
    if((mobile_browser_fullscreen(a)||desktop_browser_fullscreen(a))&&key==KEY_ESC){
        if(pressed)tap_action(a,A_BACK);
        return;
    }
    if(mobile_file_volumes_fixed(a)&&!(a->hw_mods&(HW_CTRL|HW_ALT))&&
       (key==KEY_PAGEUP||key==KEY_PAGEDOWN)){
        if(pressed){
            cancel_pointer(a);
            int page=MAX(MOBILE_VOLUME_ROW_STEP,mobile_file_volumes_view(a).h-MOBILE_VOLUME_ROW_STEP);
            volume_scroll_to(a,a->volume_scroll+(key==KEY_PAGEUP?-page:page));
        }
        return;
    }
    if((desktop_media_fixed(a)||mobile_photo_fixed(a)||(mobile_player_fixed(a)&&a->mu.full))&&!(a->hw_mods&(HW_CTRL|HW_ALT))){
        int command=0;
        if(a->screen==PHOTO_VIEW){
            if(key==KEY_LEFT)command=A_PH_PREV;
            else if(key==KEY_RIGHT)command=A_PH_NEXT;
            else if(key==KEY_ESC)command=A_PH_BACK;
            else if(symbol==XKB_KEY_F11)command=mobile_photo_fixed(a)?A_PH_TAP:A_PH_EXPAND;
        }else if(a->mu.full&&key==KEY_ESC)command=A_PL_EXIT_FULL;
        if(command){if(pressed)tap_action(a,command);return;}
    }
    bool editing=a->screen==TERMINAL||a->screen==FILE_EDIT||a->screen==FILE_PROMPT||
                 (a->screen==WEB_BROWSER&&a->web_mode)||(a->kb_drawn&&!desktop_apps_visible(a));
    if(desktop_files_window()&&a->screen==FILE_BROWSER&&!editing&&!a->qs.visible&&
       (!w->keys||xkb_state_mod_name_is_active(w->keys,XKB_MOD_NAME_LOGO,XKB_STATE_MODS_EFFECTIVE)<=0)){
        if((key==KEY_LEFT||key==KEY_RIGHT)&&a->hw_mods==HW_ALT){
            if(pressed)desktop_file_history_go(a,key==KEY_LEFT?-1:1);
            return;
        }
        if((symbol==XKB_KEY_Menu&&!a->hw_mods)||(symbol==XKB_KEY_F10&&a->hw_mods==HW_SHIFT)){
            if(pressed)desktop_file_keyboard_context(a);
            return;
        }
    }
    if(!editing&&!(a->hw_mods&(HW_CTRL|HW_ALT))&&desktop_file_preview_key(a,key,pressed))return;
    if(!(a->hw_mods&(HW_CTRL|HW_ALT))&&mobile_text_query_key(a,key,pressed))return;
    if(!(a->hw_mods&(HW_CTRL|HW_ALT))&&mobile_text_dialog_key(a,key,pressed))return;
    if(desktop_file_fixed_dialog(a)&&!(a->hw_mods&(HW_CTRL|HW_ALT))&&desktop_file_dialog_key(a,key,pressed))return;
    if(!a->web_mode&&desktop_browser_start_scrolls(a)&&!(a->hw_mods&(HW_CTRL|HW_ALT))){
        if(key==KEY_TAB){
            if(pressed)desktop_browser_step_focus(a,(a->hw_mods&HW_SHIFT)?-1:1);
            return;
        }
        if(key==KEY_PAGEUP||key==KEY_PAGEDOWN){
            if(pressed){
                cancel_pointer(a);
                int page=MAX(DESKTOP_BROWSER_SHORTCUT_HEIGHT,
                             desktop_browser_start_viewport().h-DESKTOP_CONTROL_LP);
                page_scroll_to(a,a->page_scroll+(key==KEY_PAGEUP?-page:page));
            }
            return;
        }
    }
    if(mobile_theme_fixed(a)&&a->screen==THEME_EDITOR&&!(a->hw_mods&(HW_CTRL|HW_ALT))&&
       a->focus>=0&&a->focus<a->button_count&&mobile_theme_slider_action(a->buttons[a->focus].action)&&
       (key==KEY_LEFT||key==KEY_RIGHT||key==KEY_UP||key==KEY_DOWN||key==KEY_HOME||key==KEY_END)){
        if(pressed){
            int id=a->buttons[a->focus].action;
            int step=key==KEY_LEFT||key==KEY_DOWN?-1:1;
            int level=key==KEY_HOME?0:key==KEY_END?mobile_theme_slider_max(id):mobile_theme_slider_value(a,id)+step;
            mobile_theme_slider_set(a,id,level);
        }
        return;
    }
    if(mobile_theme_fixed(a)&&!(a->hw_mods&(HW_CTRL|HW_ALT))&&
       (key==KEY_PAGEUP||key==KEY_PAGEDOWN)){
        if(pressed){
            cancel_pointer(a);
            int page=MAX(MOBILE_CONTROL_LP,page_viewport(a).h-MOBILE_CONTROL_LP);
            page_scroll_to(a,a->page_scroll+(key==KEY_PAGEUP?-page:page));
        }
        return;
    }
    if(mobile_browser_scrolls(a)&&!(a->hw_mods&(HW_CTRL|HW_ALT))&&(key==KEY_PAGEUP||key==KEY_PAGEDOWN)){
        if(pressed){
            cancel_pointer(a);
            int page=MAX(MOBILE_CONTROL_LP,mobile_browser_scroll_view(a).h-MOBILE_CONTROL_LP);
            page_scroll_to(a,a->page_scroll+(key==KEY_PAGEUP?-page:page));
        }
        return;
    }
    if(mobile_notices_history_fixed(a)&&!(a->hw_mods&(HW_CTRL|HW_ALT))&&
       (key==KEY_PAGEUP||key==KEY_PAGEDOWN)){
        if(pressed){
            cancel_pointer(a);
            int page=MAX(MOBILE_CONTROL_LP,home_viewport(a).h-MOBILE_CONTROL_LP);
            home_scroll_to(a,a->home_scroll+(key==KEY_PAGEUP?-page:page));
        }
        return;
    }
    if(mobile_link_info_fixed(a)&&!(a->hw_mods&(HW_CTRL|HW_ALT))&&
       (key==KEY_PAGEUP||key==KEY_PAGEDOWN||key==KEY_HOME||key==KEY_END)){
        if(pressed){
            cancel_pointer(a);
            int page=MAX(MOBILE_CONTROL_LP,page_viewport(a).h-MOBILE_CONTROL_LP);
            int64_t offset=a->page_scroll;
            if(key==KEY_HOME)offset=0;
            else if(key==KEY_END)offset=page_max_scroll(a);
            else offset+=key==KEY_PAGEUP?-page:page;
            page_scroll_to(a,offset);
        }
        return;
    }
    if(mobile_panel_fixed(a)&&!(a->hw_mods&(HW_CTRL|HW_ALT))&&
       (key==KEY_PAGEUP||key==KEY_PAGEDOWN)){
        if(pressed){
            cancel_pointer(a);
            a->focus=-1;
            mobile_panel_page(a,key==KEY_PAGEUP?-1:1);
        }
        return;
    }
    if(desktop_home_fixed(a)&&!(a->hw_mods&(HW_CTRL|HW_ALT))){
        if(key==KEY_TAB){
            if(pressed)desktop_home_step_focus(a,(a->hw_mods&HW_SHIFT)?-1:1);
            return;
        }
        if(key==KEY_PAGEUP||key==KEY_PAGEDOWN){
            if(pressed){
                cancel_pointer(a);
                int page=MAX(DESKTOP_HOME_CARD_HEIGHT_LP,desktop_home_viewport(a).h-DESKTOP_HOME_CARD_HEIGHT_LP);
                home_scroll_to(a,a->home_scroll+(key==KEY_PAGEUP?-page:page));
            }
            return;
        }
    }
    if(desktop_apps_fixed(a)&&!(a->hw_mods&(HW_CTRL|HW_ALT))&&
       (key==KEY_PAGEUP||key==KEY_PAGEDOWN||key==KEY_HOME||key==KEY_END)){
        if(pressed){
            cancel_pointer(a);
            int64_t offset=a->app_list_scroll;
            int page=MAX(DESKTOP_APPS_STEP_LP,desktop_apps_viewport(a).h-DESKTOP_GRID_GAP_LP);
            if(key==KEY_HOME)offset=0;
            else if(key==KEY_END)offset=home_max_scroll(a);
            else offset+=key==KEY_PAGEUP?-page:page;
            home_scroll_to(a,offset);
        }
        return;
    }
    if(((desktop_settings_window_fixed(a)&&a->screen!=TOOLS&&!desktop_settings_prompt_page(a))||mobile_settings_leaf_fixed(a)||
        ((desktop_settings_fixed(a)||mobile_settings_fixed(a))&&!desktop_settings.keyboard))&&
       !(a->hw_mods&(HW_CTRL|HW_ALT))){
        if(key==KEY_TAB){
            if(pressed)desktop_settings_step_focus(a,(a->hw_mods&HW_SHIFT)?-1:1);
            return;
        }
        if(key==KEY_PAGEUP||key==KEY_PAGEDOWN){
            if(pressed){
                cancel_pointer(a);
                int step=key==KEY_PAGEUP?-1:1;
                if((desktop_settings_window_fixed(a)&&a->screen!=TOOLS)||mobile_settings_leaf_fixed(a)){
                    int control=mobile_settings_leaf_fixed(a)?MOBILE_CONTROL_LP:DESKTOP_CONTROL_LP;
                    int page=MAX(control,page_viewport(a).h-control);
                    page_scroll_to(a,a->page_scroll+step*page);
                }else{
                    int page=MAX(DESKTOP_SETTINGS_TILE_HEIGHT_LP,
                                 tools_viewport(a).h-DESKTOP_SETTINGS_TILE_HEIGHT_LP);
                    tools_scroll_to(a,a->tools_scroll+step*page);
                }
            }
            return;
        }
    }
    bool text_controls=(text_document_fixed(a)&&(mobile_text.menu||key==KEY_TAB))||
                       (mobile_text_dialog_input(a)&&key==KEY_TAB);
    if(text_document_fixed(a)&&(key==KEY_ENTER||key==KEY_KPENTER)&&a->focus>=0&&a->focus<a->button_count){
        int focused=a->buttons[a->focus].action;
        text_controls=focused!=A_FS_CARET&&focused!=D_TEXT_FIND;
    }
    if((!editing||a->qs.visible||text_controls)&&!(a->hw_mods&(HW_CTRL|HW_ALT))){
        if(w->mobile&&mobile_dock_key_press(a,key,pressed))return;
        if(!a->qs.visible&&mobile_overview_key(a,key,pressed))return;
        if (!a->qs.visible && desktop_windows_visible(a) &&
            (key == KEY_PAGEUP || key == KEY_PAGEDOWN || key == KEY_HOME || key == KEY_END)) {
            if (pressed) {
                cancel_pointer(a);
                int64_t offset = a->home_scroll;
                if (key == KEY_HOME) offset = 0;
                else if (key == KEY_END) offset = home_max_scroll(a);
                else {
                    int row=WINDOW_ROW_STEP;
                    int page = MAX(row,desktop_windows_viewport(a).h-row);
                    offset += key == KEY_PAGEUP ? -page : page;
                }
                home_scroll_to(a, offset);
            }
            return;
        }
        if(key==KEY_TAB){
            if(pressed&&a->button_count){
                cancel_pointer(a);
                int step=(a->hw_mods&HW_SHIFT)?-1:1;
                int f=a->focus<0?(step<0?0:-1):a->focus;
                for(int n=0;n<a->button_count;n++){
                    f=(f+step+a->button_count)%a->button_count;
                    if(a->buttons[f].enabled){a->focus=f;a->dirty=true;break;}
                }
                desktop_apps_remember_focus(a, a->focus);
            }
            return;
        }
        if(a->qs.visible&&a->focus>=0&&a->focus<a->button_count){
            int target=a->buttons[a->focus].action;
            if((target==A_QS_BRIGHTNESS||target==A_QS_VOLUME)&&
               (key==KEY_LEFT||key==KEY_RIGHT||key==KEY_UP||key==KEY_DOWN||key==KEY_HOME||key==KEY_END)){
                if(pressed){
                    int step=key==KEY_LEFT||key==KEY_DOWN?-5:5;
                    int percent=key==KEY_HOME?0:key==KEY_END?100:desktop_panel_level(a,target)+step;
                    (void)desktop_panel_adjust(a,target,percent);
                }
                return;
            }
        }
        if(mobile_glass_fixed(a)&&a->focus>=0&&a->focus<a->button_count&&
           mobile_glass_slider(a->buttons[a->focus].action)){
            int field=a->buttons[a->focus].action-D_GLASS_SLIDER;
            if(key==KEY_LEFT||key==KEY_RIGHT||key==KEY_UP||key==KEY_DOWN||key==KEY_HOME||key==KEY_END){
                int step=key==KEY_LEFT||key==KEY_DOWN?-glass_ranges[field].step:glass_ranges[field].step;
                int level=key==KEY_HOME?glass_ranges[field].low:key==KEY_END?glass_ranges[field].high:glass_setting(field)+step;
                if(pressed)mobile_glass_set(a,field,level);
                return;
            }
            if(key==KEY_ENTER||key==KEY_KPENTER||key==KEY_SPACE)return;
        }
        if(a->focus>=0&&a->focus<a->button_count&&(key==KEY_ENTER||key==KEY_KPENTER||
           (key==KEY_SPACE&&!(desktop_settings_fixed(a)&&desktop_settings_input(a))))){
            Button *button=&a->buttons[a->focus];
            if(button->enabled){
                if (pressed) desktop_apps_remember_focus(a, a->focus);
                Rect r=button->r;
                pointer(a,pressed,r.x+r.w/2,r.y+r.h/2,a->now);
            }
            return;
        }
    }
    if(desktop_apps_visible(a)){
        if(key==KEY_BACKSPACE){if(pressed)action(a,A_KB_BACKSPACE);return;}
        if((key==KEY_ENTER||key==KEY_KPENTER)&&desktop_state.query[0]&&a->focus<0){
            if(pressed&&!desktop_apps_has_focus()&&!desktop_state.pid&&!desktop_state.catalog_pending){
                for(int i=0;i<a->button_count;++i){
                    int id=a->buttons[i].action;
                    if((id>=D_APP&&id<D_APP+APP_VISIBLE)||
                            (id>=D_BUILTIN&&id<D_BUILTIN+(int)HOME_PIN_COUNT)){
                        desktop_apps_remember_focus(a, i);
                        action(a,id);
                        break;
                    }
                }
            }
            return;
        }
    }
    if(!pressed){if(!hw_modifier(key))key_event(a,key,0);return;}
    if(hw_modifier(key)||key==KEY_CAPSLOCK)return;
    if(key==KEY_F12){tap_action(a,A_NAV_HOME);return;}
    if(!w->keys){shell_wl_key_press(a,key);return;}
    bool ctrl=xkb_state_mod_name_is_active(w->keys,XKB_MOD_NAME_CTRL,XKB_STATE_MODS_EFFECTIVE)>0;
    bool alt=xkb_state_mod_name_is_active(w->keys,XKB_MOD_NAME_ALT,XKB_STATE_MODS_EFFECTIVE)>0;
    bool logo=xkb_state_mod_name_is_active(w->keys,XKB_MOD_NAME_LOGO,XKB_STATE_MODS_EFFECTIVE)>0;
    if(ctrl&&!alt&&!logo)key=shell_wl_edit_shortcut(key,raw_key);
    if(ctrl&&!alt&&!logo&&(key==KEY_C||key==KEY_V)){
        int target=a->focus>=0&&a->focus<a->button_count?a->buttons[a->focus].action:0;
        enum ClipboardField field=CLIPBOARD_DOCUMENT;
        if(desktop_browser_editing(a))field=CLIPBOARD_ADDRESS;
        else if(target==A_FS_CARET&&a->screen==FILE_PROMPT&&desktop_file_fixed_dialog(a))
            field=CLIPBOARD_FILE_PATH;
        else if(text_document_fixed(a)&&mobile_text.find_focus)
            field=CLIPBOARD_DOCUMENT_SEARCH;
        else if(target==D_SETTINGS_SEARCH&&desktop_settings_fixed(a))
            field=CLIPBOARD_SETTINGS_SEARCH;
        else if(target==D_SEARCH&&desktop_apps_visible(a))
            field=CLIPBOARD_APP_SEARCH;
        if(field!=CLIPBOARD_DOCUMENT){clipboard_start_field(a,field,key==KEY_V);return;}
    }
    if(text_document_fixed(a)&&a->screen!=FILE_DISCARD){
        xkb_keysym_t shortcut=xkb_keysym_to_lower(symbol);
        if(!alt&&!logo&&desktop_text_key(a,key,(a->hw_mods&HW_SHIFT)!=0,ctrl))return;
        if(ctrl&&!alt&&!logo){
            if(shortcut==XKB_KEY_f||shortcut==XKB_KEY_Cyrillic_a){action(a,D_TEXT_FIND);return;}
            if((shortcut==XKB_KEY_v||shortcut==XKB_KEY_Cyrillic_em)&&mobile_text.find_focus)return;
            if((shortcut==XKB_KEY_a||shortcut==XKB_KEY_Cyrillic_ef)&&a->screen==FILE_EDIT&&!mobile_text.find_focus){
                tap_action(a,D_TEXT_SELECT_ALL);return;
            }
            if((shortcut==XKB_KEY_s||shortcut==XKB_KEY_Ukrainian_i)&&a->screen==FILE_EDIT&&
               (a->fs_dirty||a->fs_new_file)&&ui_free(a)){tap_action(a,A_FS_SAVE);return;}
            if(shortcut==XKB_KEY_Cyrillic_es||shortcut==XKB_KEY_Cyrillic_em){
                clipboard_start(a,shortcut==XKB_KEY_Cyrillic_em);return;
            }
        }
        if(key==KEY_ESC&&(mobile_text.menu||mobile_text.finding||mobile_text.keyboard)){tap_action(a,A_BACK);return;}
        if(!ctrl&&!alt&&(key==KEY_PAGEUP||key==KEY_PAGEDOWN)){
            tap_action(a,key==KEY_PAGEUP?A_FS_PAGE_UP:A_FS_PAGE_DOWN);return;
        }
        if(!ctrl&&!alt&&mobile_text_input(a)&&a->screen==FILE_EDIT&&!mobile_text.find_focus&&
           (key==KEY_LEFT||key==KEY_RIGHT||key==KEY_UP||key==KEY_DOWN)){
            if(a->hw_mods&HW_SHIFT){if(!mobile_text.select)mobile_text_selection_mode(a);}
            else mobile_text_stop_selection();
            int action=key==KEY_LEFT?A_FS_LEFT:key==KEY_RIGHT?A_FS_RIGHT:key==KEY_UP?A_FS_UP_LINE:A_FS_DOWN_LINE;
            tap_action(a,action);return;
        }
    }
    if(ctrl&&!alt&&(a->screen==FILE_EDIT||a->screen==FILE_TEXT)&&(key==KEY_C||key==KEY_V)){
        clipboard_start(a,key==KEY_V);return;
    }
    if(ctrl&&!alt&&!logo&&a->screen==FILE_BROWSER&&!files_picking(a)){
        if(key==KEY_L){tap_action(a,D_FILE_PATH);return;}
        if(key==KEY_F){tap_action(a,A_FS_QUERY);return;}
        if(key==KEY_C){tap_action(a,D_FILE_COPY);return;}
        if(key==KEY_X){tap_action(a,D_FILE_MOVE);return;}
        if(key==KEY_V){tap_action(a,D_FILE_PASTE);return;}
    }
    if(ctrl&&!alt&&!logo&&key==KEY_F&&desktop_settings_visible(a)){
        if(desktop_settings_fixed(a))desktop_settings_focus_search(a);
        else{desktop_settings.keyboard=true;a->dirty=true;}
        return;
    }
    if(!ctrl&&!alt&&desktop_settings_input(a)){
        if(key==KEY_BACKSPACE){tap_action(a,A_KB_BACKSPACE);return;}
        if((key==KEY_ENTER||key==KEY_KPENTER)&&desktop_settings.keyboard){
            tap_action(a,A_KB_ENTER);return;
        }
    }
    uint32_t cp=xkb_state_key_get_utf32(w->keys,raw_key+8);
    if(!ctrl&&!alt&&(desktop_browser_editing(a)||(mobile_browser_fixed(a)&&a->web_mode==1))&&desktop_browser_address_key(a,key,(a->hw_mods&HW_SHIFT)!=0))return;
    bool special=key==KEY_ENTER||key==KEY_KPENTER||key==KEY_BACKSPACE||key==KEY_TAB||key==KEY_ESC||
        key==KEY_LEFT||key==KEY_RIGHT||key==KEY_UP||key==KEY_DOWN||key==KEY_HOME||key==KEY_END||
        key==KEY_PAGEUP||key==KEY_PAGEDOWN||key==KEY_DELETE||key==KEY_INSERT;
    if(special){shell_wl_key_press(a,key);return;}
    char bytes[128]={0};int n=xkb_state_key_get_utf8(w->keys,raw_key+8,bytes,sizeof(bytes));
    if(w->compose&&!ctrl&&!alt){
        xkb_compose_state_feed(w->compose,symbol);
        enum xkb_compose_status status=xkb_compose_state_get_status(w->compose);
        if(status==XKB_COMPOSE_COMPOSING)return;
        if(status==XKB_COMPOSE_COMPOSED){
            n=xkb_compose_state_get_utf8(w->compose,bytes,sizeof(bytes));cp=xkb_keysym_to_utf32(xkb_compose_state_get_one_sym(w->compose));xkb_compose_state_reset(w->compose);
        }else if(status==XKB_COMPOSE_CANCELLED){xkb_compose_state_reset(w->compose);return;}
    }
    if(a->screen==TERMINAL&&terminal_input_ready(a)&&n>0&&n<(int)sizeof(bytes)){
        if(alt)terminal_queue(a,"\033",1);
        terminal_queue(a,bytes,(size_t)n);a->dirty=true;return;
    }
    if(!ctrl&&!alt&&desktop_apps_visible(a)&&n>0&&n<(int)sizeof(bytes)){
        const char *part=bytes;
        while(*part)desktop_search_append(a,utf8_next(&part));
        return;
    }
    if(!ctrl&&!alt&&desktop_settings_input(a)&&n>0&&n<(int)sizeof(bytes)){
        const char *part=bytes;
        while(*part)desktop_settings_append(a,utf8_next(&part));
        return;
    }
    if(!ctrl&&!alt&&cp>=32&&n>0&&n<(int)sizeof(bytes)&&(desktop_browser_editing(a)||(mobile_browser_fixed(a)&&a->web_mode==1))){
        desktop_browser_replace_address(a,bytes,(size_t)n);return;
    }
    if(!ctrl&&!alt&&(mobile_text_input(a)||mobile_text_dialog_input(a))&&n>0&&n<(int)sizeof(bytes)){
        const char *part=bytes;
        while(*part)hw_type_character(a,utf8_next(&part));
        return;
    }
    if(!ctrl&&!alt&&cp>=32&&(a->kb_drawn||desktop_file_prompt_window(a)||(desktop_settings_prompt_page(a)&&desktop_settings_window_fixed(a))||(desktop_file_fixed_dialog(a)&&a->screen==FILE_PROMPT)||
                             (a->screen==WEB_BROWSER&&a->web_mode))){
        hw_type_character(a,cp);a->dirty=true;return;
    }
    if(!ctrl&&!alt&&cp>=32&&a->screen==WEB_BROWSER&&web_page_shown(a)){
        char message[6]="T";message[1+utf8_encode(cp,message+1)]=0;web_send(a,message);return;
    }
    if(key&&(cp<32||ctrl||alt))shell_wl_key_press(a,key);
}
static void shell_wl_keymap(void*data,struct wl_keyboard*k,uint32_t format,int32_t fd,uint32_t size){
    (void)data;(void)k;ShellWayland*w=&shell_wl;
    if(format!=WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1||size<1||size>16u*1024u*1024u){close(fd);return;}
    char*map=mmap(NULL,size,PROT_READ,MAP_PRIVATE,fd,0);close(fd);if(map==MAP_FAILED)return;
    struct xkb_keymap*keymap=NULL;if(map[size-1]==0)keymap=xkb_keymap_new_from_string(w->xkb,map,XKB_KEYMAP_FORMAT_TEXT_V1,XKB_KEYMAP_COMPILE_NO_FLAGS);
    munmap(map,size);if(!keymap)return;
    struct xkb_state*state=xkb_state_new(keymap);if(!state){xkb_keymap_unref(keymap);return;}
    if(w->keys)xkb_state_unref(w->keys);
    if(w->keymap)xkb_keymap_unref(w->keymap);
    w->keymap=keymap;w->keys=state;w->repeat_at=0;if(w->compose)xkb_compose_state_reset(w->compose);
}
static void shell_wl_keyboard_enter(void*data,struct wl_keyboard*k,uint32_t serial,struct wl_surface*s,struct wl_array*keys){
    (void)data;(void)k;(void)serial;(void)keys;shell_wl.repeat_at=0;
    shell_wl.page.keyboard_focused=s==shell_wl.page.surface;
    ShellWlSurface *target=shell_wl_surface_of(s);
    shell_wl.keyboard_focus=target;
    if(shell_wl_surface_made(target)){target->keyboard_focused=true;target->dirty=true;}
}
static void shell_wl_keyboard_leave(void*data,struct wl_keyboard*k,uint32_t serial,struct wl_surface*s){
    (void)data;(void)k;(void)serial;(void)s;
    ShellWlSurface *target=shell_wl.keyboard_focus;
    shell_wl.keyboard_focus=NULL;
    if(shell_wl_surface_made(target)){target->keyboard_focused=false;target->dirty=true;}
    shell_wl.repeat_at=0;shell_wl.app->hw_mods=0;if(shell_wl.compose)xkb_compose_state_reset(shell_wl.compose);
    shell_wl_cancel_file_confirm_contact(&shell_wl);
    shell_wl.file_confirm_key=0;
    shell_wl.page.keyboard_focused=false;
    if(shell_wl.data_device)shell_wl_clear_selection(&shell_wl);
}
static bool shell_wl_browser_can_paste(const App *a){
    const ShellWayland *w=&shell_wl;
    return w->mobile&&w->page.keyboard_focused&&w->browser_focus_sent&&w->browser_focus_pid==a->web_pid&&
        a->web_fd>=0&&a->web_visible&&a->web_viewport_generation&&a->web_tab_request==a->web_tab_ack&&
        (mobile_browser_fixed(a)||mobile_browser_fullscreen(a))&&web_page_shown(a)&&!a->web_menu&&
        a->web_mode!=1&&!a->locked&&!a->soft_blanked&&!a->display_input_blocked&&!a->qs.visible;
}

/* Browser shortcuts run once per physical key press, before text input or repeat. */
static bool shell_wl_browser_shortcut(ShellWayland*w,uint32_t raw_key){
    App*a=w->app;
    if(!w->keys||a->screen!=WEB_BROWSER||a->web_page||a->web_menu||a->web_grid||
       a->qs.visible||a->locked||a->display_input_blocked||a->soft_blanked)return false;
    if(xkb_state_mod_name_is_active(w->keys,XKB_MOD_NAME_LOGO,XKB_STATE_MODS_EFFECTIVE)>0)return false;

    xkb_keysym_t sym=xkb_keysym_to_lower(xkb_state_key_get_one_sym(w->keys,raw_key+8));
    if(a->hw_mods==HW_CTRL&&shell_wl_edit_shortcut(shell_wl_command_key(sym),raw_key)==KEY_V&&shell_wl_browser_can_paste(a)){
        clipboard_start_browser(a);
        return true;
    }
    if(mobile_browser_fullscreen(a))return false;
    if(!a->hw_mods&&sym==XKB_KEY_F11&&desktop_browser_native()&&web_page_shown(a)){
        desktop_browser_toggle_fullscreen(a);
        return true;
    }
    int id=0;
    if((desktop_browser_native()||mobile_browser_fixed(a))&&(a->hw_mods==HW_CTRL||a->hw_mods==(HW_CTRL|HW_SHIFT))&&
       (sym==XKB_KEY_Tab||sym==XKB_KEY_ISO_Left_Tab)){
        web_tabs_init(a);
        int direction=a->hw_mods&HW_SHIFT?-1:1;
        id=A_WEB_TAB+(a->web_tab+a->web_tab_count+direction)%a->web_tab_count;
    }else if(a->hw_mods==HW_CTRL){
        if(sym==XKB_KEY_a&&(desktop_browser_editing(a)||(mobile_browser_fixed(a)&&a->web_mode==1))){
            a->last_activity=a->now=milliseconds();
            desktop_browser_select_address(a);
            return true;
        }
        if(sym==XKB_KEY_t)id=A_WEB_NEW_TAB;
        if(sym==XKB_KEY_w)id=A_WEB_TAB_CLOSE+a->web_tab;
        if(sym==XKB_KEY_r)id=A_WEB_RELOAD;
        if(sym==XKB_KEY_l&&(desktop_browser_native()||mobile_browser_fixed(a)))id=A_WEB_ADDRESS;
    }else if(a->hw_mods==HW_ALT){
        if(sym==XKB_KEY_Left&&a->web_can_back)id=A_WEB_HISTORY;
        if(sym==XKB_KEY_Right&&a->web_can_forward)id=A_WEB_FORWARD;
    }else if(!a->hw_mods&&sym==XKB_KEY_F5)id=A_WEB_RELOAD;
    if(!id||(id==A_WEB_RELOAD&&!web_page_shown(a)))return false;

    a->last_activity=a->now=milliseconds();
    int previous_tabs=a->web_tab_count;
    action(a,id);
    if(id==A_WEB_NEW_TAB&&a->web_tab_count>previous_tabs)action(a,A_WEB_ADDRESS);
    a->dirty=true;
    return true;
}
static void shell_wl_keyboard_key(void*data,struct wl_keyboard*k,uint32_t serial,uint32_t time,uint32_t key,uint32_t state){
    profile_input();
    (void)data;(void)k;(void)serial;(void)time;ShellWayland*w=&shell_wl;bool pressed=state==WL_KEYBOARD_KEY_STATE_PRESSED;
    App*a=w->app;
    ShellWlSurface *popup=shell_wl_field_menu();
    if(popup&&!popup->closed){
        w->repeat_at=0;w->selection_action_serial=pressed?serial:0;
        shell_wl_surface_key(popup,key,pressed);
        w->selection_action_serial=0;
        return;
    }
    if(shell_wl_surface_made(w->keyboard_focus)){
        w->selection_action_serial=pressed?serial:0;
        shell_wl_surface_key(w->keyboard_focus,key,pressed);
        w->selection_action_serial=0;
        return;
    }
    if(pressed)desktop_focus_visible=true;
    if(a->qs.visible&&(w->keys?xkb_state_key_get_one_sym(w->keys,key+8)==XKB_KEY_Escape:key==KEY_ESC)){
        w->repeat_at=0;
        if(pressed){a->last_activity=a->now=milliseconds();qs_close(a);}
        return;
    }
    if(pressed&&shell_wl_browser_shortcut(w,key)){w->repeat_at=0;return;}
    w->selection_action_serial=pressed?serial:0;
    shell_wl_key_text(key,pressed);
    w->selection_action_serial=0;
    if(pressed&&w->keymap&&w->repeat_rate>0&&xkb_keymap_key_repeats(w->keymap,key+8)){w->repeat_key=key;w->repeat_at=milliseconds()+(unsigned)w->repeat_delay;}
    else if(!pressed&&key==w->repeat_key)w->repeat_at=0;
}
static void shell_wl_keyboard_modifiers(void*data,struct wl_keyboard*k,uint32_t serial,uint32_t depressed,uint32_t latched,uint32_t locked,uint32_t group){
    (void)data;(void)k;(void)serial;ShellWayland*w=&shell_wl;if(!w->keys)return;
    xkb_state_update_mask(w->keys,depressed,latched,locked,0,0,group);
    w->app->hw_mods=(xkb_state_mod_name_is_active(w->keys,XKB_MOD_NAME_SHIFT,XKB_STATE_MODS_EFFECTIVE)>0?HW_SHIFT:0)|
        (xkb_state_mod_name_is_active(w->keys,XKB_MOD_NAME_CTRL,XKB_STATE_MODS_EFFECTIVE)>0?HW_CTRL:0)|
        (xkb_state_mod_name_is_active(w->keys,XKB_MOD_NAME_ALT,XKB_STATE_MODS_EFFECTIVE)>0?HW_ALT:0);
}
static void shell_wl_keyboard_repeat(void*data,struct wl_keyboard*k,int32_t rate,int32_t delay){
    (void)data;(void)k;shell_wl.repeat_rate=rate<0?0:rate>60?60:rate;shell_wl.repeat_delay=delay<0?0:delay>5000?5000:delay;if(!shell_wl.repeat_rate)shell_wl.repeat_at=0;
}
static const struct wl_keyboard_listener shell_wl_keyboard_listener={
    .keymap=shell_wl_keymap,.enter=shell_wl_keyboard_enter,.leave=shell_wl_keyboard_leave,
    .key=shell_wl_keyboard_key,.modifiers=shell_wl_keyboard_modifiers,.repeat_info=shell_wl_keyboard_repeat
};
static void shell_wl_seat_capabilities(void*data,struct wl_seat*seat,uint32_t caps){
    (void)data;ShellWayland*w=&shell_wl;
    const int home_target=(caps&WL_SEAT_CAPABILITY_TOUCH)?DESKTOP_TOUCH_TARGET_LP:DESKTOP_CONTROL_LP;
    if(home_touch_target_lp!=home_target&&desktop_own_glass_frame&&g_strcmp0(desktop_window_page,"home")==0){
        home_touch_target_lp=home_target;
        w->app->dirty=true;
    }
    if((caps&WL_SEAT_CAPABILITY_POINTER)&&!w->pointer){w->pointer=wl_seat_get_pointer(seat);wl_pointer_add_listener(w->pointer,&shell_wl_pointer_listener,w);}
    else if(!(caps&WL_SEAT_CAPABILITY_POINTER)&&w->pointer){
        if(w->pointer_focus)shell_wl_pointer_leave(w,w->pointer,0,w->pointer_focus->surface);
        wl_pointer_destroy(w->pointer);w->pointer=NULL;w->cursor_serial=0;
    }
    if((caps&WL_SEAT_CAPABILITY_KEYBOARD)&&!w->keyboard){w->keyboard=wl_seat_get_keyboard(seat);wl_keyboard_add_listener(w->keyboard,&shell_wl_keyboard_listener,w);}
    else if(!(caps&WL_SEAT_CAPABILITY_KEYBOARD)&&w->keyboard){
        shell_wl_keyboard_leave(w,w->keyboard,0,NULL);
        wl_keyboard_destroy(w->keyboard);w->keyboard=NULL;
    }
    if((caps&WL_SEAT_CAPABILITY_TOUCH)&&!w->touch){w->touch=wl_seat_get_touch(seat);wl_touch_add_listener(w->touch,&shell_wl_touch_listener,w);}
    else if(!(caps&WL_SEAT_CAPABILITY_TOUCH)&&w->touch){wl_touch_destroy(w->touch);w->touch=NULL;shell_wl_touch_cancel(NULL,NULL);}
}
static void shell_wl_seat_name(void*data,struct wl_seat*seat,const char*name){(void)data;(void)seat;(void)name;}
static const struct wl_seat_listener shell_wl_seat_listener={.capabilities=shell_wl_seat_capabilities,.name=shell_wl_seat_name};
static void shell_wl_wm_ping(void*data,struct xdg_wm_base*wm,uint32_t serial){(void)data;xdg_wm_base_pong(wm,serial);}
static const struct xdg_wm_base_listener shell_wl_wm_listener={.ping=shell_wl_wm_ping};
static void shell_wl_global(void*data,struct wl_registry*r,uint32_t name,const char*interface,uint32_t version){
    (void)data;ShellWayland*w=&shell_wl;
    if(!strcmp(interface,wl_compositor_interface.name)&&!w->compositor){w->compositor_name=name;w->compositor_version=version<4?version:4;w->compositor=wl_registry_bind(r,name,&wl_compositor_interface,w->compositor_version);}
    else if(shell_profile.enabled&&!strcmp(interface,wp_presentation_interface.name)&&!shell_profile.presentation){
        shell_profile.presentation=wl_registry_bind(r,name,&wp_presentation_interface,1);
        wp_presentation_add_listener(shell_profile.presentation,&profile_listener,NULL);
    }
    else if(w->window_light.eligible&&!w->window_light.manager&&!strcmp(interface,mainline_window_light_manager_v1_interface.name)){
        w->window_light.manager=wl_registry_bind(r,name,&mainline_window_light_manager_v1_interface,1);
    }
    else if(!strcmp(interface,wl_shm_interface.name)&&!w->shm){w->shm_name=name;w->shm=wl_registry_bind(r,name,&wl_shm_interface,1);}
    else if(!strcmp(interface,wl_output_interface.name)){
        for(int n=0;n<MS_WL_OUTPUTS;n++)if(!w->outputs[n].handle){
            ShellWlOutput*o=&w->outputs[n];o->name=name;o->scale=1;
            o->handle=wl_registry_bind(r,name,&wl_output_interface,version<4?version:4);
            wl_output_add_listener(o->handle,&shell_wl_output_listener,o);break;
        }
    }
    else if(!strcmp(interface,xdg_wm_base_interface.name)&&!w->wm){w->wm_name=name;w->wm=wl_registry_bind(r,name,&xdg_wm_base_interface,MIN(version,4));xdg_wm_base_add_listener(w->wm,&shell_wl_wm_listener,w);}
    else if((desktop_own_glass_frame||w->extra_surfaces)&&!w->fractional_manager&&!strcmp(interface,wp_fractional_scale_manager_v1_interface.name)){
        w->fractional_manager=wl_registry_bind(r,name,&wp_fractional_scale_manager_v1_interface,1);
    }else if((desktop_own_glass_frame||w->mobile||w->extra_surfaces)&&!w->viewporter&&!strcmp(interface,wp_viewporter_interface.name)){
        w->viewporter=wl_registry_bind(r,name,&wp_viewporter_interface,1);
    }
    else if(!strcmp(interface,wl_seat_interface.name)&&!w->seat){
        /* Version 4 avoids pointer frame events; keyboard repeat_info starts at v4. */
        w->seat_name=name;w->seat=wl_registry_bind(r,name,&wl_seat_interface,version<4?version:4);wl_seat_add_listener(w->seat,&shell_wl_seat_listener,w);
    }else if(version>=2&&!strcmp(interface,wl_data_device_manager_interface.name)&&!w->data_manager){
        w->data_manager_name=name;
        w->data_manager=wl_registry_bind(r,name,&wl_data_device_manager_interface,2);
    }else if(!strcmp(interface,zwlr_layer_shell_v1_interface.name)&&!w->layer_shell){
        w->layer_version=version<4?version:4;w->layer_shell=wl_registry_bind(r,name,&zwlr_layer_shell_v1_interface,w->layer_version);
    }else if(!strcmp(interface,zwlr_foreign_toplevel_manager_v1_interface.name)&&!w->toplevel_manager){
        w->toplevel_manager=wl_registry_bind(r,name,&zwlr_foreign_toplevel_manager_v1_interface,version<3?version:3);
        zwlr_foreign_toplevel_manager_v1_add_listener(w->toplevel_manager,&shell_wl_toplevel_listener,w);
    }
    else if((w->mode_globals&SHELL_WL_BIND_VIRTUAL_KEYBOARD)&&!w->virtual_keyboard_manager&&!strcmp(interface,zwp_virtual_keyboard_manager_v1_interface.name)){
        w->virtual_keyboard_manager=wl_registry_bind(r,name,&zwp_virtual_keyboard_manager_v1_interface,1);
    }
    else if(desktop_client_global(r,name,interface,version)){}
    else if(!w->idle_inhibit_manager&&!strcmp(interface,zwp_idle_inhibit_manager_v1_interface.name)){
        w->idle_inhibit_name=name;
        w->idle_inhibit_manager=wl_registry_bind(r,name,&zwp_idle_inhibit_manager_v1_interface,1);
    }
    else if((w->mode_globals&SHELL_WL_BIND_SESSION_LOCK)&&!w->session_lock_manager&&!strcmp(interface,ext_session_lock_manager_v1_interface.name)){
        w->session_lock_manager=wl_registry_bind(r,name,&ext_session_lock_manager_v1_interface,1);
    }else if(((w->mode_globals&SHELL_WL_BIND_OVERVIEW)||(w->mobile&&version>=2))&&
             !w->overview&&!strcmp(interface,mainline_overview_v1_interface.name)){
        /* the compositor admits only the shell's own executable (allow_global, compositor/mainline.c) */
        w->overview=wl_registry_bind(r,name,&mainline_overview_v1_interface,w->mobile?2:1);
    }else if(w->window_light.eligible&&!w->preview_privacy&&!strcmp(interface,mainline_preview_privacy_v1_interface.name)){
        w->preview_privacy=wl_registry_bind(r,name,&mainline_preview_privacy_v1_interface,1);
    }
    shell_wl_bind_clipboard(w);
}
static void shell_wl_media_inhibitor_clear(ShellWayland *w){
    if(!w->media_inhibitor)return;
    zwp_idle_inhibitor_v1_destroy(w->media_inhibitor);
    w->media_inhibitor=NULL;
}

static void shell_wl_update_media_inhibitor(ShellWayland *w){
    const App *a=w->app;
    /* frame_wanted comes from the actual Player or PiP drawing path. */
    bool player=a->mu.player_fd>=0&&a->mu.local.playing&&a->mu.video&&a->mu.frame_seq&&a->mu.frame_wanted;
    bool browser=a->web_fd>=0&&a->web_view_visible&&a->web_visible&&a->now<a->web_video_idle_until;
    if(!w->page.surface||!w->page.configured||a->locked||(!player&&!browser)){
        shell_wl_media_inhibitor_clear(w);
    }else if(!w->media_inhibitor&&w->idle_inhibit_manager){
        w->media_inhibitor=zwp_idle_inhibit_manager_v1_create_inhibitor(w->idle_inhibit_manager,w->page.surface);
    }
}

static void shell_wl_global_remove(void*data,struct wl_registry*r,uint32_t name){
    (void)data;(void)r;ShellWayland*w=&shell_wl;
    desktop_client_global_remove(name);
    if(name==w->seat_name&&w->seat){
        shell_wl_clipboard_close(w);
        if(w->pointer){wl_pointer_destroy(w->pointer);w->pointer=NULL;}
        if(w->keyboard){wl_keyboard_destroy(w->keyboard);w->keyboard=NULL;}
        if(w->touch){wl_touch_destroy(w->touch);w->touch=NULL;}
        wl_seat_destroy(w->seat);w->seat=NULL;w->seat_name=0;
        w->repeat_at=0;w->pointer_pressed=false;w->app->mouse_down=false;w->app->mouse_shown=false;w->app->hw_mods=0;
        shell_wl_touch_cancel(NULL,NULL);if(w->compose)xkb_compose_state_reset(w->compose);
    }
    if(name==w->data_manager_name&&w->data_manager){
        shell_wl_clipboard_close(w);
        wl_data_device_manager_destroy(w->data_manager);
        w->data_manager=NULL;w->data_manager_name=0;
    }
    if(name==w->idle_inhibit_name&&w->idle_inhibit_manager){
        shell_wl_media_inhibitor_clear(w);
        zwp_idle_inhibit_manager_v1_destroy(w->idle_inhibit_manager);
        w->idle_inhibit_manager=NULL;w->idle_inhibit_name=0;
    }
    for(int n=0;n<MS_WL_OUTPUTS;n++)if(w->outputs[n].handle&&w->outputs[n].name==name){shell_wl_release_output(w->outputs[n].handle);memset(&w->outputs[n],0,sizeof(w->outputs[n]));shell_wl_scale_update();}
    if(name==w->compositor_name||name==w->shm_name||(name==w->wm_name&&w->page.xdg_surface))w->closed=true;
}
static const struct wl_registry_listener shell_wl_registry_listener={.global=shell_wl_global,.global_remove=shell_wl_global_remove};
static void shell_wl_xdg_configure(void*data,struct xdg_surface*surface,uint32_t serial){
    ShellWayland *w=data;xdg_surface_ack_configure(surface,serial);
    desktop_window_light_attach(&w->window_light,w->page.surface);
    w->page.configured=true;w->page.ready=true;w->app->dirty=true;
}
static const struct xdg_surface_listener shell_wl_xdg_listener={.configure=shell_wl_xdg_configure};
static void shell_wl_toplevel_configure(void*data,struct xdg_toplevel*toplevel,int32_t width,int32_t height,struct wl_array*states){
    (void)toplevel;ShellWayland*w=data;
    if(!w->page.configured&&desktop_window_page){
        if(width<=0&&w->bounds_width>0)width=MIN(w->page.width,w->bounds_width);
        if(height<=0&&w->bounds_height>0)height=MIN(w->page.height,w->bounds_height);
    }
    if(desktop_window_page&&getenv("MAINLINE_SHELL_DIRECT")){
        bool floating=true;
        uint32_t *each;
        wl_array_for_each(each,states){
            if(desktop_resize_state_blocks(*each)||*each==XDG_TOPLEVEL_STATE_RESIZING)floating=false;
            /* The user chose a size by hand: Settings stops fitting its pages. */
            if(*each==XDG_TOPLEVEL_STATE_RESIZING)desktop_settings_motion_user_sized();
        }
        if(desktop_settings_motion_keeps(width,height,floating))width=height=0;
    }
    if(!shell_wl_size(width,height))w->closed=true;
    if(desktop_window_page&&getenv("MAINLINE_SHELL_DIRECT")){
        bool was_fullscreen=w->square_frame;
        uint32_t *state;
        desktop_caption_maximized=false;
        w->square_frame=false;
        w->resize_blocked=false;
        wl_array_for_each(state,states){
            if(*state==XDG_TOPLEVEL_STATE_MAXIMIZED)desktop_caption_maximized=true;
            if(*state==XDG_TOPLEVEL_STATE_FULLSCREEN)w->square_frame=true;
            if(desktop_resize_state_blocks(*state))w->resize_blocked=true;
        }
        if(was_fullscreen&&!w->square_frame&&w->client_fullscreen&&desktop_browser_fullscreen(w->app)){
            desktop_browser_toggle_fullscreen(w->app);
            w->client_fullscreen=false;
        }
        shell_wl_update_cursor(w,false);
    }
}
static void shell_wl_toplevel_bounds(void*data,struct xdg_toplevel*toplevel,int32_t width,int32_t height){
    ShellWayland*w=data;w->bounds_width=width;w->bounds_height=height;
    if(desktop_files_own_frame){
        int minimum=(int)ceil(CW*DESKTOP_FILES_CANVAS_SCALE)+18;
        xdg_toplevel_set_min_size(toplevel,width>0?MIN(width,minimum):minimum,height>0?MIN(height,400):400);
    }
}
static void shell_wl_toplevel_close(void*data,struct xdg_toplevel*toplevel){
    (void)data;(void)toplevel;App*a=shell_wl.app;
    if(a->fs_dirty||a->fs_new_file){
        a->qs.visible=false;screen(a,FILE_EDIT);toast(a,"Save or discard this text before closing");return;
    }
    shell_wl.closed=true;
}
static bool desktop_caption_action(App*a,int id){
    if(id==D_CAPTION_CLOSE){shell_wl_toplevel_close(NULL,shell_wl.page.xdg_toplevel);return true;}
    if(id==D_DESKTOP_PANELS&&getenv("MAINLINE_SHELL_DESKTOP")){
        desktop_settings_chrome_panel(a,"editor","Configure the panel from its context menu in this session");
        return true;
    }
    if(id!=D_CAPTION_MIN&&id!=D_CAPTION_MAX&&id!=D_DESKTOP_PANELS)return false;
    if(id==D_CAPTION_MIN)xdg_toplevel_set_minimized(shell_wl.page.xdg_toplevel);
    else if(id==D_CAPTION_MAX){
        if(desktop_caption_maximized)xdg_toplevel_unset_maximized(shell_wl.page.xdg_toplevel);
        else xdg_toplevel_set_maximized(shell_wl.page.xdg_toplevel);
    }
    return true;
}
static const struct xdg_toplevel_listener shell_wl_xdg_toplevel_listener={
    .configure=shell_wl_toplevel_configure,.close=shell_wl_toplevel_close,.configure_bounds=shell_wl_toplevel_bounds
};
static void shell_wl_layer_configure(void*data,struct zwlr_layer_surface_v1*surface,uint32_t serial,uint32_t width,uint32_t height){
    (void)data;zwlr_layer_surface_v1_ack_configure(surface,serial);
    ShellWayland *w=&shell_wl;
    int output_width,output_height;
    if(w->mobile&&shell_wl_output_logical(w,&output_width,&output_height)&&(int)height!=output_height&&
       (w->geometry!=SHELL_GEOMETRY_PAGE||(int)height==w->strip_height)){
        /* The surface is the bar's strip (or this configure answers the strip it was a moment ago): the frame
           keeps the size of the output. */
        height=(uint32_t)output_height;
        if(!width)width=(uint32_t)output_width;
    }
    if(width>8192||height>8192||!shell_wl_size((int)width,(int)height)){shell_wl.closed=true;return;}
    shell_wl.page.configured=true;shell_wl.page.ready=true;shell_wl.app->dirty=true;
}
static void shell_wl_clear_previews(ShellWayland *w){
    if(w->mobile_previews)mainline_overview_view_v1_destroy(w->mobile_previews);
    w->mobile_previews=NULL;
}

static void shell_wl_layer_closed(void*data,struct zwlr_layer_surface_v1*surface){
    ShellWayland *w=data;
    if(!w->mobile){w->closed=true;return;}
    /* A lost connector closes its role before the replacement is advertised.
     * Keep the model and application state, and create a fresh surface for a
     * live output. Ignore the rejected global until the registry removes it. */
    for(int n=0;n<MS_WL_OUTPUTS;n++){
        ShellWlOutput *output=&w->outputs[n];
        if(output->name==w->mobile_output)output->layer_rejected=true;
    }
    w->page.entered=0;
    if(w->page.frame){wl_callback_destroy(w->page.frame);w->page.frame=NULL;}
    if(w->motion_probe){wl_callback_destroy(w->motion_probe);w->motion_probe=NULL;}
    if(w->strip_viewport){wp_viewport_destroy(w->strip_viewport);w->strip_viewport=NULL;}
    shell_wl_destroy_page_viewport(w);
    shell_wl_clear_previews(w);
    w->geometry=SHELL_GEOMETRY_PAGE;w->geometry_width=w->geometry_height=w->strip_offset=w->touch_offset=0;
    zwlr_layer_surface_v1_destroy(surface);
    shell_wl_media_inhibitor_clear(w);
    wl_surface_destroy(w->page.surface);
    w->page.layer_surface=NULL;
    w->page.surface=NULL;
    w->mobile_output=0;
    w->page.configured=false;
    w->page.ready=false;
    w->last_visible=0;
    w->repeat_at=0;
    w->page.pointer_inside=false;
    w->pointer_pressed=false;
    w->app->mouse_down=false;
    w->app->mouse_shown=false;
    w->app->hw_mods=0;
    shell_wl_touch_cancel(NULL,NULL);
    if(w->compose)xkb_compose_state_reset(w->compose);
    shell_wl_scale_update();
}
static const struct zwlr_layer_surface_v1_listener shell_wl_layer_listener={.configure=shell_wl_layer_configure,.closed=shell_wl_layer_closed};

static bool shell_wl_create_layer(ShellWayland *w){
    struct wl_output *target=NULL;
    if(w->mobile){
        for(int n=0;n<MS_WL_OUTPUTS;n++){
            ShellWlOutput *output=&w->outputs[n];
            if(!output->handle||output->layer_rejected)continue;
            target=output->handle;
            w->mobile_output=output->name;
            break;
        }
        if(!target)return true;
        shell_wl_scale_update();
    }
    w->page.surface=wl_compositor_create_surface(w->compositor);
    if(!w->page.surface)return false;
    wl_surface_add_listener(w->page.surface,&shell_wl_surface_listener,w);
    if(w->mobile)shell_wl_enable_fractional(w);
    /* The phone's surface starts as a page; its first frame takes the strip's place when an application is in front. */
    w->page.layer_surface=zwlr_layer_shell_v1_get_layer_surface(w->layer_shell,w->page.surface,target,
        w->overlay||w->mobile?ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY:ZWLR_LAYER_SHELL_V1_LAYER_BACKGROUND,"mainline-shell");
    if(!w->page.layer_surface)return false;
    zwlr_layer_surface_v1_add_listener(w->page.layer_surface,&shell_wl_layer_listener,w);
    zwlr_layer_surface_v1_set_anchor(w->page.layer_surface,ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP|ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM|ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT|ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT);
    zwlr_layer_surface_v1_set_size(w->page.layer_surface,0,0);
    zwlr_layer_surface_v1_set_exclusive_zone(w->page.layer_surface,w->overlay||w->mobile?-1:0);
    shell_wl_layer_keyboard(w->overlay);
    wl_surface_commit(w->page.surface);
    return true;
}

static const struct { const char *name,*title,*id; int action,width,height; } desktop_windows[] = {
    {NULL,"Mainline Shell","org.dodaskot.MainlineShell",0,540,1200},
    {"files","Files","org.dodaskot.MainlineShell.Files",D_OPEN_FILES,1040,712},
    {"browser","Browser","org.dodaskot.MainlineShell.Browser",D_BROWSER,1120,720},
    {"player","Player","org.dodaskot.MainlineShell.Player",D_MEDIA,710,620},
    {"terminal","Terminal","org.dodaskot.MainlineShell.Terminal",A_TERMINAL,710,488},
    {"settings","Settings","org.dodaskot.MainlineShell.Settings",D_SETTINGS,DSETTINGS_OVERVIEW_W,DSETTINGS_OVERVIEW_H},
    {"home","Home","org.dodaskot.MainlineShell",D_HOME,600,660},
};

static unsigned desktop_window_index(const char *name){
    for(unsigned n=1;name&&n<sizeof(desktop_windows)/sizeof(*desktop_windows);n++)
        if(!strcmp(name,desktop_windows[n].name))return n;
    return 0;
}

/* The connection alone, for a mode: no page surface. */
static bool shell_wl_connect(App *a){
    ShellWayland *w=&shell_wl;w->app=a;w->page.scale=1;w->repeat_rate=25;w->repeat_delay=500;w->touch_id=-1;w->pid_fd=-1;
    w->extra_surfaces=true;
    w->mode_globals=shell_wl_mode?shell_wl_mode->globals:0;
    desktop_client.wanted=(w->mode_globals&SHELL_WL_BIND_DESKTOP)!=0;
    w->xkb=xkb_context_new(XKB_CONTEXT_NO_FLAGS);if(!w->xkb)return false;
    const char*locale=setlocale(LC_CTYPE,"");if(!locale)locale="C";
    w->compose_table=xkb_compose_table_new_from_locale(w->xkb,locale,XKB_COMPOSE_COMPILE_NO_FLAGS);
    if(w->compose_table)w->compose=xkb_compose_state_new(w->compose_table,XKB_COMPOSE_STATE_NO_FLAGS);
    w->display=wl_display_connect(NULL);if(!w->display){fprintf(stderr,"mainline-shell: no Wayland display: %s\n",strerror(errno));return false;}
    w->registry=wl_display_get_registry(w->display);wl_registry_add_listener(w->registry,&shell_wl_registry_listener,w);
    /* globals, then their first events (output names, the desktop snapshot) */
    for(int round=0;round<3;round++)if(wl_display_roundtrip(w->display)<0)return false;
    return w->compositor&&w->shm;
}
static bool shell_wl_open(App*a,bool layer){
    ShellWayland*w=&shell_wl;w->app=a;w->page.width=540;w->page.height=1200;w->page.scale=1;w->repeat_rate=25;w->repeat_delay=500;w->touch_id=-1;w->pid_fd=-1;
    const char*profile=getenv("MAINLINE_SHELL_PROFILE");shell_profile.enabled=profile&&!strcmp(profile,"1");
    const char*session=getenv("MAINLINE_SHELL_SESSION_PROFILE"),*direct=getenv("MAINLINE_SHELL_DIRECT");
    w->mobile=desktop_mobile_session=layer&&session&&!strcmp(session,"mobile")&&direct&&!strcmp(direct,"1");
    w->extra_surfaces=w->mobile;
    const char*size=getenv("MAINLINE_SHELL_SIZE");int sw,sh;
    unsigned page=desktop_window_index(desktop_window_page);
    desktop_own_glass_frame=!layer&&page&&direct&&!strcmp(direct,"1")&&(!session||strcmp(session,"mobile"));
    desktop_files_own_frame=desktop_own_glass_frame&&desktop_files_window();
    w->window_light.eligible=!layer&&page;
    w->native_cursor=!layer&&page&&direct&&!strcmp(direct,"1")&&(!session||strcmp(session,"mobile"));
    if(page&&!shell_wl_size(desktop_windows[page].width,desktop_windows[page].height))return false;
    if(size&&sscanf(size,"%dx%d",&sw,&sh)==2&&!shell_wl_size(sw,sh))return false;
    if(size&&page)desktop_settings_motion_user_sized();  /* a size given by hand stays */
    if(!shell_wl_size(w->page.width,w->page.height))return false;
    w->xkb=xkb_context_new(XKB_CONTEXT_NO_FLAGS);if(!w->xkb)return false;
    const char*locale=setlocale(LC_CTYPE,"");if(!locale)locale="C";
    w->compose_table=xkb_compose_table_new_from_locale(w->xkb,locale,XKB_COMPOSE_COMPILE_NO_FLAGS);
    if(w->compose_table)w->compose=xkb_compose_state_new(w->compose_table,XKB_COMPOSE_STATE_NO_FLAGS);
    w->display=wl_display_connect(NULL);if(!w->display){fprintf(stderr,"mainline-shell: no Wayland display: %s\n",strerror(errno));return false;}
    w->registry=wl_display_get_registry(w->display);wl_registry_add_listener(w->registry,&shell_wl_registry_listener,w);
    if(wl_display_roundtrip(w->display)<0||wl_display_roundtrip(w->display)<0||!w->compositor||!w->shm)return false;
    if(layer&&w->layer_shell){
        w->mobile_apps=w->mobile&&shell_wl_visible_apps();
        w->overlay=w->mobile&&!w->mobile_apps;
        if(!shell_wl_create_layer(w))return false;
    }else{
        if(layer)fprintf(stderr,"mainline-shell: layer-shell unavailable; using an xdg-shell preview window\n");
        if(!w->wm)return false;
        w->page.surface=wl_compositor_create_surface(w->compositor);if(!w->page.surface)return false;
        wl_surface_add_listener(w->page.surface,&shell_wl_surface_listener,w);
        shell_wl_enable_fractional(w);
        w->page.xdg_surface=xdg_wm_base_get_xdg_surface(w->wm,w->page.surface);xdg_surface_add_listener(w->page.xdg_surface,&shell_wl_xdg_listener,w);
        w->page.xdg_toplevel=xdg_surface_get_toplevel(w->page.xdg_surface);xdg_toplevel_add_listener(w->page.xdg_toplevel,&shell_wl_xdg_toplevel_listener,w);
        xdg_toplevel_set_title(w->page.xdg_toplevel,tr(desktop_windows[page].title));
        xdg_toplevel_set_app_id(w->page.xdg_toplevel,desktop_windows[page].id);
        int minimum=desktop_files_own_frame?(int)ceil(CW*DESKTOP_FILES_CANVAS_SCALE)+18:240;
        /* Settings opens as the small category grid (reference 05) and grows with its pages. */
        bool settings=desktop_own_glass_frame&&!g_strcmp0(desktop_window_page,"settings");
        xdg_toplevel_set_min_size(w->page.xdg_toplevel,settings?360:minimum,settings?DSETTINGS_OVERVIEW_H:400);
        wl_surface_commit(w->page.surface);
    }
    wl_display_flush(w->display);
    fprintf(stderr,"mainline-shell: backend=%s window_management=%s uid=%ld\n",layer&&w->layer_shell?"layer-shell":"xdg-shell",w->toplevel_manager?"available":"unavailable",(long)geteuid());
    return true;
}
static int chrome_ipc_fd=-1;
static bool shell_wl_wait(int timeout){
    ShellWayland*w=&shell_wl;
    while(wl_display_prepare_read(w->display)!=0)if(wl_display_dispatch_pending(w->display)<0)return false;
    int flushed=wl_display_flush(w->display);
    if(flushed<0&&errno!=EAGAIN){wl_display_cancel_read(w->display);return false;}
    /* The AT-SPI bridge receives requests on GLib's main context. Include
     * those descriptors in the same wait as Wayland so an idle screen can
     * answer assistive clients immediately, without periodic busy polling. */
    enum { shell_fds=9, local_capacity=16 };
    GPollFD local[shell_fds+local_capacity],*fds=local;
    GMainContext *context=g_main_context_default();
    bool acquired=g_main_context_acquire(context);
    int priority=0,count=0;
    if(acquired){
        bool ready=g_main_context_prepare(context,&priority);
        int due=-1,capacity=local_capacity;
        while((count=g_main_context_query(context,priority,&due,fds+shell_fds,capacity))>capacity){
            if(fds!=local)g_free(fds);
            capacity=count;
            fds=g_new(GPollFD,(size_t)capacity+shell_fds);
        }
        if(ready)timeout=0;
        else if(due>=0)timeout=MIN(timeout,due);
    }
    fds[0]=(GPollFD){wl_display_get_fd(w->display),G_IO_IN|(flushed<0?G_IO_OUT:0),0};
    fds[1]=(GPollFD){w->app->job.pid?w->app->job.fdout:-1,G_IO_IN,0};
    fds[2]=(GPollFD){w->app->job.pid?w->app->job.fderr:-1,G_IO_IN,0};
    fds[3]=(GPollFD){w->app->web_fd,G_IO_IN,0};
    fds[4]=(GPollFD){desktop_motion_fd(),G_IO_IN,0};
    fds[5]=(GPollFD){clipboard.receiving?clipboard.fd:-1,G_IO_IN,0};
    fds[6]=(GPollFD){chrome_ipc_fd,G_IO_IN,0};
    fds[7]=(GPollFD){controls.fd,G_IO_IN,0};
    fds[8]=(GPollFD){notices.fd,G_IO_IN,0};
    int rc=g_poll(fds,(guint)count+shell_fds,timeout);
    bool ok=rc>=0||errno==EINTR;
    if(rc>0&&(fds[0].revents&G_IO_IN))ok=wl_display_read_events(w->display)>=0;
    else wl_display_cancel_read(w->display);
    if(fds[0].revents&(G_IO_ERR|G_IO_HUP|G_IO_NVAL))ok=false;
    /* Dispatch callbacks only after completing the prepared Wayland read. */
    if(acquired){
        if(rc>=0&&ok&&g_main_context_check(context,priority,fds+shell_fds,count))
            g_main_context_dispatch(context);
        g_main_context_release(context);
    }
    if(fds!=local)g_free(fds);
    return ok&&wl_display_dispatch_pending(w->display)>=0;
}
/* Desktop windows with a picture behind their glass (Aurora, imported themes) lay their
   fixed groups over the part of the picture each group will cover, as the phone's fixed
   pages do. Otherwise a shadow round a tile carried the picture from its canvas position
   and showed as a plate where the group moved. */
static bool shell_wl_desktop_rebased(const App *a){
    return desktop_window_page&&!desktop_mobile_session&&theme_frame_backdrop(a)&&
        (desktop_settings_fixed(a)||desktop_home_fixed(a)||desktop_apps_fixed(a)||desktop_theme_fixed(a)||
         desktop_glass_fixed(a)||desktop_system_fixed(a)||desktop_power_fixed(a));
}
/* Every page of the phone that is composed from groups is drawn over the part of the picture its groups will
   cover, whatever the page: a page left out of a list here (Display settings, System) kept the picture of its canvas
   position in its tiles' shadows, a square plate round each tile (2026-12-04, the owner). The photo viewer, the
   full-screen player and the full-screen browser are pictures of their own on black. */
static bool shell_wl_mobile_rebased(const App *a){
    return desktop_mobile_session&&!mobile_photo_fixed(a)&&!(mobile_player_fixed(a)&&a->mu.full)&&
        !mobile_browser_fullscreen(a);
}
static const char *shell_wl_mobile_launcher_ink(const App *a){
    if(!mobile_home_fixed(a)||mobile_dock_alone||desktop_state.view>1)return NULL;
    return desktop_state.view==1?"mobile-apps":"mobile-home";
}

static void shell_wl_render(App *a,bool live){
    ShellWayland *w=&shell_wl;
    ShellReflowBackdrop *backdrop=&w->reflow_backdrop;
    uint32_t *wall=a->backdrop;
    bool gutter=false,mapped=false,rebuilt=false;
    bool fixed_panel=mobile_panel_fixed(a);
    bool panel=!fixed_panel&&desktop_panel_landscape(a,w->page.width,w->page.height);
    bool fixed_surface=mobile_bt_pairing_fixed(a)||mobile_home_fixed(a)||mobile_files_fixed(a)||mobile_link_info_fixed(a)||mobile_file_volumes_fixed(a)||mobile_settings_fixed(a)||mobile_settings_leaf_fixed(a)||
                       mobile_notices_history_fixed(a)||mobile_theme_fixed(a)||fixed_panel||(mobile_player_fixed(a)&&!a->mu.full)||mobile_text_fixed(a)||mobile_text_dialog_fixed(a)||mobile_browser_reflow(a)||shell_wl_desktop_rebased(a);
    bool landscape_home=!fixed_surface&&w->mobile&&w->page.width>w->page.height&&a->screen==HOME&&desktop_state.view==0&&
                        !a->soft_blanked&&!a->display_blanked&&!a->qs.visible;
    fixed_surface=fixed_surface||shell_wl_mobile_rebased(a);
    if(panel||landscape_home||fixed_surface){
        ShellLayout layout=layout_home(a,w->page.width,w->page.height,true);
        gutter=landscape_home&&layout.count!=0;
        if(layout.count&&ui_theme->backdrop&&wall){
            /* the buffer shell_wl_present will fill: at a fractional scale not the surface times an integer */
            ShellRasterGrid grid={.surface_width=w->page.width,.surface_height=w->page.height};
            (void)shell_wl_raster_size(w,&grid.width,&grid.height);
            if(!backdrop->pixels)backdrop->pixels=malloc((size_t)NW*NH*sizeof(*backdrop->pixels));
            if(backdrop->pixels){
                bool whole=backdrop->width!=w->page.width||backdrop->height!=w->page.height||
                           backdrop->raster_width!=grid.width||backdrop->raster_height!=grid.height||
                           backdrop->revision!=a->backdrop_revision||!backdrop->layout.count;
                unsigned added[G_N_ELEMENTS(layout.groups)],added_count=0;
                ShellLayout covered=backdrop->layout;
                /* another page of the same column: the copy serves as it is, or only its new part is laid */
                if(!whole&&layout_rebase_extend(&covered,&layout,added,&added_count)){
                    for(unsigned n=0;n<added_count&&!whole;n++)whole=!layout_rebase_valid(&layout.groups[added[n]],&grid);
                    if(!whole){
                        for(unsigned n=0;n<added_count;n++)layout_rebase_group(&layout.groups[added[n]],wall,backdrop->pixels,&grid);
                        backdrop->layout=covered;backdrop->stale=backdrop->stale||added_count;mapped=true;
                    }
                }else whole=true;
                if(whole){
                    mapped=layout_rebase_backdrop(&layout,wall,backdrop->pixels,&grid);
                    if(mapped){
                        backdrop->width=w->page.width;backdrop->height=w->page.height;
                        backdrop->raster_width=grid.width;backdrop->raster_height=grid.height;
                        backdrop->revision=a->backdrop_revision;backdrop->layout=layout;
                        backdrop->stale=false;rebuilt=true;
                    }else backdrop->layout.count=0;  /* a failed rebase has written over the copy: it is no page's */
                }
            }
            gutter=gutter&&mapped;
        }
    }
    backdrop->mapped=mapped;
    if(mapped){
        a->backdrop=backdrop->pixels;
        /* a part laid for a new page changes the frost only there: it is cut again once no transition runs */
        if(backdrop->stale&&!a->tr.armed&&!a->tr.active){backdrop->stale=false;rebuilt=true;}
        if(rebuilt){
            a->shell.glass_theme=NULL;
            aero_bar_theme=NULL;
            frame_backdrop_serial++;  /* the frost cut from the picture is cut again (pane_frost) */
        }
    }
    a->painting_home_gutter=gutter;
    desktop_file_ink_count=0;
    desktop_file_dialog_entry_deferred=false;
    desktop_file_defer_ink=true;
    fixed_label_count=0;
    fixed_symbol_count=0;
    desktop_browser_entry_ink.pending=false;
    fixed_defer_ink=live&&(((mobile_files_fixed(a)||mobile_file_volumes_fixed(a)||
                            mobile_panel_fixed(a)||mobile_glass_fixed(a)||shell_wl_mobile_launcher_ink(a)||
                            (mobile_browser_fixed(a)&&!a->web_menu&&!a->web_grid))&&
                           !mobile_dock.held[0])||
                          desktop_settings_window_fixed(a)||desktop_home_fixed(a)||desktop_apps_fixed(a)||
                          desktop_browser_fixed(a)||desktop_text_fixed(a)||desktop_photo_viewer(a)||desktop_player_view(a)||
                          (shell_terminal_window()&&shell_terminal_fixed(a)))&&
        !w7_on()&&!a->toast_until&&
        !sound_overlay_active(a)&&!pip_shown(a)&&!web_float_visible(a)&&!a->bt.pairing_kind;
    gg_page_icons.count=0;
    bool mobile_icons=live&&desktop_mobile_session&&
        ((mobile_home_fixed(a)&&!mobile_dock_popup_open())||mobile_settings_fixed(a)||
         mobile_settings_leaf_fixed(a)||mobile_browser_fixed(a))&&
        !w7_on()&&!a->toast_until&&!a->qs.visible&&!a->web_menu&&
        !sound_overlay_active(a)&&!pip_shown(a)&&!web_float_visible(a)&&!a->bt.pairing_kind;
    bool files_icons=live&&desktop_file_workspace(a)&&!desktop_file_fixed_dialog(a)&&!desktop_file_fixed_menu(a)&&
        !w7_on()&&!sound_overlay_active(a)&&!pip_shown(a)&&!web_float_visible(a);
    ml_glass_icon_recording=(fixed_defer_ink||mobile_icons||files_icons)&&gg.masked_icons?&gg_page_icons:NULL;
    mainline_optical_begin(&shell_wl.page,a->now<shell_wl.page.optical_key_until?shell_wl.page.optical_key:(Rect){0});
    render(a);
    shell_wl.page.optics_animating=mainline_optical_end();
    ml_glass_icon_recording=NULL;
    fixed_defer_ink=false;
    desktop_file_defer_ink=false;
    a->painting_home_gutter=false;
    if(mapped)a->backdrop=wall;
}

/* The picture the last page was drawn over, as the canvas has it. */
static const uint32_t *shell_wl_page_backdrop(const App *a){
    const ShellReflowBackdrop *backdrop=&shell_wl.reflow_backdrop;
    return backdrop->mapped?backdrop->pixels:theme_frame_backdrop(a);
}

static unsigned shell_wl_glass_rows(const App *a,const ShellLayout *layout){
    if((!desktop_files_own_frame||!desktop_file_workspace(a))&&!desktop_leaf_window(a)&&!shell_terminal_fixed(a)&&!mobile_home_fixed(a)&&!mobile_files_fixed(a)&&!mobile_link_info_fixed(a)&&!mobile_file_volumes_fixed(a)&&
       !mobile_settings_fixed(a)&&!mobile_settings_leaf_fixed(a)&&!mobile_notices_history_fixed(a)&&!mobile_theme_fixed(a)&&!mobile_panel_fixed(a)&&!mobile_player_fixed(a)&&
       !mobile_photo_fixed(a)&&!mobile_text_fixed(a)&&!mobile_text_dialog_fixed(a)&&!mobile_browser_reflow(a)&&
       !mobile_browser_fullscreen(a)&&!mobile_bt_pairing_fixed(a))return 0;
    /* Match layout_compose's physical source coordinates, including the
       pixels a reflowed group can paint below its nominal bounds. */
    int rows=0;
    for(unsigned i=0;i<layout->count-(unsigned)layout->file_dialog;i++){
        ShellGroup group=layout->groups[i];
        rows=MAX(rows,nx(group.source.y)+nx(group.source.h)+nx(group.paint_after));
    }
    return rows<NH?(unsigned)rows:0;
}
/* The canvas columns the same groups compose (0: all), so the GPU helper draws only that part of OUT. */
static unsigned shell_wl_glass_cols(const ShellLayout *layout,unsigned rows){
    if(!rows)return 0;
    int cols=0;
    for(unsigned i=0;i<layout->count-(unsigned)layout->file_dialog;i++)
        cols=MAX(cols,nx(layout->groups[i].source.x+layout->groups[i].source.w));
    return cols<NW?(unsigned)cols:0;
}

static uint64_t shell_wl_gpu_warm_up(App *a, uint64_t deadline){
    if(!gg.warming)return 0;
    if(!gg.ready){
        struct pollfd hello={gg.sock,POLLIN,0};
        if(poll(&hello,1,0)<=0&&a->now<deadline)return deadline;
        if(!gg_client_receive_hello(0))return 0;
        gg.warming=false;
        shell_wl_render(a,false);
        a->dirty=true;
        ShellWayland *w=&shell_wl;
        ShellLayout layout=layout_home(a,w->page.width,w->page.height,a->frame_uses_home_gutter);
        unsigned rows=shell_wl_glass_rows(a,&layout);
        if(!gg_mode||!gg_hand_part(a,GG_UPLOAD_FRAME|GG_UPLOAD_UNDER|GG_NEW_PANES|GG_OUT,rows,shell_wl_glass_cols(&layout,rows)))return 0;
        /* Warm the shader using this page while the live UI keeps drawing on the CPU. */
        gg_mode=false;
        gg.warming=true;
        return a->now+GG_STARTUP_TIMEOUT_MS;
    }
    if(!gg_answered()&&a->now<deadline)return deadline;
    if(gg_take(0))gg.warming=false;
    /* The user may have changed screens during warm-up. Render the current page. */
    a->dirty=true;
    return 0;
}

static uint32_t shell_wl_premultiply(uint32_t color,unsigned alpha){
    unsigned red=(((color>>16)&255u)*alpha+127u)/255u;
    unsigned green=(((color>>8)&255u)*alpha+127u)/255u;
    unsigned blue=((color&255u)*alpha+127u)/255u;
    return alpha<<24|red<<16|green<<8|blue;
}

static float shell_wl_rim_lobe(float depth,float center,float half_width){
    return MAX(0.f,1.f-fabsf(depth-center)/half_width);
}

static float shell_wl_rim_depth(int x,int y,int radius,float logical_per_pixel){
    float px=(float)x+.5f,py=(float)y+.5f;
    float cx=MAX(0.f,radius-px),cy=MAX(0.f,radius-py);
    float depth=cx>0.f&&cy>0.f?radius-sqrtf(cx*cx+cy*cy):MIN(px,py);
    return depth*logical_per_pixel;
}

/* The inner highlight sits behind a narrow, more transmissive groove.
 * A rounded distance keeps both bands the same width around each corner. */
static void shell_wl_daylight_rim(uint32_t *pixels,int width,int height,int radius,uint32_t scale,
                                   unsigned body_alpha,bool files_frame){
    const float logical_per_pixel=(float)SHELL_SCALE_DENOMINATOR/(float)scale;
    const int thickness=(int)ceilf(DESKTOP_FRAME_RIM_LP/logical_per_pixel);
    const float inverse_alpha=1.f/body_alpha,inverse_width=1.f/MAX(1,width-1);
    uint32_t white=shell_wl_premultiply(0xffffffu,body_alpha);
    uint32_t shadow=shell_wl_premultiply(ui_theme->shadow,body_alpha);
    for(int y=0;y<height;y++){
        int edge_y=MIN(y,height-1-y);
        int first=MAX(0,rim_inset((float)radius,edge_y)-1);
        int last=edge_y<thickness?(width+1)/2:
                 MIN((width+1)/2,thickness+rim_inset((float)MAX(0,radius-thickness),edge_y-thickness)+1);
        float vertical=(float)y/MAX(1,height-1);
        float warm=vertical*vertical;
        uint32_t lavender=shell_wl_premultiply(canvas_mix(0xc9c5f9u,0xe9bff2u,warm),body_alpha);
        uint32_t aqua=shell_wl_premultiply(canvas_mix(0xbdebf3u,0xffefb9u,warm),body_alpha);
        uint32_t *line=pixels+(size_t)y*width;
        for(int x=first;x<last;x++){
            float lp=shell_wl_rim_depth(x,edge_y,radius,logical_per_pixel);
            if(lp<-.65f||lp>=DESKTOP_FRAME_RIM_LP)continue;
            float groove=shell_wl_rim_lobe(lp,2.1f,1.55f);
            float shoulder=shell_wl_rim_lobe(lp,4.65f,1.85f);
            float pigment=.72f*shell_wl_rim_lobe(lp,1.6f,2.6f);
            float shine=(.84f+.14f*(1.f-vertical))*shoulder;
            float shading=(files_frame?.29f:.18f)*groove+
                          (files_frame?.20f:.13f)*shell_wl_rim_lobe(lp,7.f,2.f);
            float edge=(.30f+.28f*(1.f-vertical))*shell_wl_rim_lobe(lp,.48f,.92f);
            unsigned alpha=body_alpha==255?255u:(unsigned)CLAMP(
                body_alpha-48.f*groove+(files_frame?45.f:28.f)*shoulder+.5f,0.f,255.f);
            float alpha_ratio=alpha*inverse_alpha;
            float across=x*inverse_width;
            for(int side=0;side<2;side++){
                int column=side?width-1-x:x;
                uint32_t ink=canvas_mix(lavender,aqua,side?1.f-across:across);
                uint32_t color=canvas_mix(line[column],ink,pigment);
                color=canvas_mix(color,shadow,shading);
                color=canvas_mix(color,white,MAX(shine,edge));
                unsigned red=(unsigned)(((color>>16)&255u)*alpha_ratio+.5f);
                unsigned green=(unsigned)(((color>>8)&255u)*alpha_ratio+.5f);
                unsigned blue=(unsigned)((color&255u)*alpha_ratio+.5f);
                line[column]=alpha<<24|red<<16|green<<8|blue;
                if(column==width-1-column)break;
            }
        }
    }
}

static uint32_t shell_wl_frame_coverage(uint32_t pixel,unsigned coverage){
    unsigned alpha=((pixel>>24)*coverage+127u)/255u;
    return (shell_wl_premultiply(pixel,coverage)&0xffffffu)|(alpha<<24);
}

static void shell_wl_desktop_frame(ShellWlBuffer *buffer,uint32_t scale,bool square,bool glass_body,bool files_frame,
                                    bool frosted,int radius_lp){
    int width=buffer->width,height=buffer->height;
    uint32_t *pixels=buffer->pixels;
    bool glass=ui_effects!=FX_OFF&&!fx_aero();
    bool daylight=ui_theme->material==MATERIAL_DAYLIGHT&&glass;
    int radius=square?0:MIN((int)shell_wl_scaled_extent(radius_lp,scale),MIN(width,height)/2);
    bool tinted=radius&&daylight&&glass_body;
    /* With scene glass, let the live stack show through every theme, including its tiles. */
    unsigned body_alpha=!square&&glass&&glass_body&&frosted?(ui_effects==FX_MAX?190u:218u):255u;
    if(daylight&&files_frame&&body_alpha<255)body_alpha=ui_effects==FX_MAX?208u:228u;
    if(tinted){
        /* The approved desktop's iridescent body (sampled from references/01-files.png):
           rose at the top left, lavender at the top right, aqua down the left, a blue
           lavender at the bottom right. */
        const uint32_t top_left=0xf0d6efu,top_right=0xe0d9fbu,bottom_left=0xcbeefbu,bottom_right=0xcfd3f6u;
        /* Shadows and glows around controls are drawn over BG. Keying only exact BG left
           them untinted, as square islands round every pane. Move every pixel by the
           tint's offset from BG, weighted by how close it is to BG: the ground and soft
           effects follow the body, content keeps its colour, and no threshold shows. */
        int br=(int)(BG>>16&255u),bgc=(int)(BG>>8&255u),bb=(int)(BG&255u);
        float inverse_width=1.f/MAX(1,width-1);
        for(int y=0;y<height;y++){
            float fy=(float)y/MAX(1,height-1);
            uint32_t left=canvas_mix(top_left,bottom_left,fy),right=canvas_mix(top_right,bottom_right,fy);
            uint32_t *row=pixels+(size_t)y*width;
            for(int x=0;x<width;x++){
                uint32_t tint=canvas_mix(left,right,(float)x*inverse_width);
                uint32_t c=row[x]&0xffffffu;
                if(c==BG){row[x]=tint;continue;}
                int dr=(int)(tint>>16&255u)-br,dg=(int)(tint>>8&255u)-bgc,db=(int)(tint&255u)-bb;
                int r=(int)(c>>16&255u),g=(int)(c>>8&255u),b=(int)(c&255u);
                int d=MAX(abs(r-br),MAX(abs(g-bgc),abs(b-bb)));
                if(d>=56)continue;
                int w=56-d;  /* of 56 */
                r=CLAMP(r+dr*w/56,0,255);g=CLAMP(g+dg*w/56,0,255);b=CLAMP(b+db*w/56,0,255);
                row[x]=(uint32_t)r<<16|(uint32_t)g<<8|(uint32_t)b;
            }
        }
    }
    if(radius&&!daylight&&glass){
        Bounds bounds={0,0,width,height};
        Rect outer={0,0,width,height};
        glass_root_rim(pixels,width,bounds,outer,(float)radius,
                       (int)shell_wl_scaled_extent(ui_effects==FX_MAX?3:2,scale));
    }

    /* The canvas's top byte represents optical coverage. XDG needs premultiplied surface alpha. */
    size_t count=(size_t)width*height;
    if(body_alpha==255)for(size_t i=0;i<count;i++)pixels[i]|=0xff000000u;
    else for(size_t i=0;i<count;i++)pixels[i]=shell_wl_premultiply(pixels[i],body_alpha);
    if(!radius)return;
    if(daylight)shell_wl_daylight_rim(pixels,width,height,radius,scale,body_alpha,files_frame);
    const CanvasCorner *corner=canvas_corner((float)radius,radius);
    for(int y=0;y<radius;y++){
        uint32_t *top=pixels+(size_t)y*width,*bottom=pixels+(size_t)(height-1-y)*width;
        const float *coverage=corner?corner->cover+(size_t)y*radius:NULL;
        int limit=corner?corner->full[y]:radius;
        for(int x=0;x<limit;x++){
            float opacity=coverage?coverage[x]:canvas_corner_coverage((float)radius,y,x);
            int right=width-1-x;
            unsigned coverage_byte=(unsigned)(opacity*255.f+.5f);
            top[x]=shell_wl_frame_coverage(top[x],coverage_byte);
            top[right]=shell_wl_frame_coverage(top[right],coverage_byte);
            bottom[x]=shell_wl_frame_coverage(bottom[x],coverage_byte);
            bottom[right]=shell_wl_frame_coverage(bottom[right],coverage_byte);
        }
    }
}

#define MAINLINE_WAYLAND_SURFACE_IMPLEMENTATION
#include "wayland_surface.h"
#include "wayland_tooltip.h"

/* Keep the decoded picture opaque inside its own viewport. The window and
 * the inlaid controls still use the common rounded ARGB frame. */
/* Keep these panes' pigment through Daylight's tint, with the same live backdrop as the rest of the window. */
typedef struct {Rect shape,copy;float radius;uint32_t *pixels;} ShellWlSolidPane;
static int shell_wl_solid_panes_save(ShellWlBuffer *buffer,const ShellLayout *layout,const ShellRasterGrid *grid,
                                      ShellWlSolidPane keys[DESKTOP_SOLID_PANES_MAX]){
    if(layout->file_dialog||ui_theme->material!=MATERIAL_DAYLIGHT||ui_effects==FX_OFF||fx_aero())return 0;
    int count=0;
    for(int i=0;i<desktop_solid_pane_count;i++){
        DesktopSolidPane key=desktop_solid_panes[i];
        Rect box;
        if(key.r.w<=0||key.r.h<=0||!layout_control(layout,key.r,&box))continue;
        Rect shape=layout_raster_box(grid,box);
        int x0=CLAMP(shape.x,0,buffer->width),x1=CLAMP(shape.x+shape.w,0,buffer->width);
        int y0=CLAMP(shape.y,0,buffer->height),y1=CLAMP(shape.y+shape.h,0,buffer->height);
        if(x1<=x0||y1<=y0)continue;
        uint32_t *pixels=malloc((size_t)(x1-x0)*(size_t)(y1-y0)*sizeof(uint32_t));
        if(!pixels)continue;
        for(int y=y0;y<y1;y++)
            memcpy(pixels+(size_t)(y-y0)*(size_t)(x1-x0),buffer->pixels+(size_t)y*buffer->width+x0,(size_t)(x1-x0)*sizeof(uint32_t));
        keys[count++]=(ShellWlSolidPane){shape,{x0,y0,x1-x0,y1-y0},(float)key.radius*(float)shape.w/(float)key.r.w,pixels};
    }
    return count;
}

static void shell_wl_solid_panes_restore(ShellWlBuffer *buffer,ShellWlSolidPane *keys,int count,unsigned alpha){
    for(int k=0;k<count;k++){
        ShellWlSolidPane *key=&keys[k];
        Rect s=key->shape,c=key->copy;
        float radius=MIN(key->radius,MIN(s.w,s.h)*.5f);
        for(int y=c.y;y<c.y+c.h;y++)for(int x=c.x;x<c.x+c.w;x++){
            /* coverage of the rounded shape: whole inside, a pixel's antialiased fraction on a corner */
            float px=(float)(x-s.x)+.5f,py=(float)(y-s.y)+.5f,cover=1.f;
            float dx=px<radius?radius-px:(px>s.w-radius?px-(s.w-radius):0.f);
            float dy=py<radius?radius-py:(py>s.h-radius?py-(s.h-radius):0.f);
            if(dx>0.f&&dy>0.f)cover=CLAMP(radius+.5f-sqrtf(dx*dx+dy*dy),0.f,1.f);
            if(cover<=0.f)continue;
            uint32_t source=shell_wl_premultiply(key->pixels[(size_t)(y-c.y)*(size_t)c.w+(size_t)(x-c.x)],alpha);
            uint32_t *target=&buffer->pixels[(size_t)y*buffer->width+x];
            if(cover>=1.f){*target=source;continue;}
            uint32_t out=0;
            for(int shift=0;shift<32;shift+=8){
                float mixed=(float)(source>>shift&255u)*cover+(float)(*target>>shift&255u)*(1.f-cover);
                out|=(uint32_t)CLAMP((int)(mixed+.5f),0,255)<<shift;
            }
            *target=out;
        }
        free(key->pixels);
    }
}

static void shell_wl_opaque_media(ShellWlBuffer *buffer,const ShellLayout *layout,const ShellRasterGrid *grid){
    Rect box;
    if(desktop_media_pixels.w<=0||desktop_media_pixels.h<=0||!layout_control(layout,desktop_media_pixels,&box))return;
    box=layout_raster_box(grid,box);
    int x0=CLAMP(box.x,0,buffer->width),x1=CLAMP(box.x+box.w,0,buffer->width);
    int y0=CLAMP(box.y,0,buffer->height),y1=CLAMP(box.y+box.h,0,buffer->height);
    for(int y=y0;y<y1;y++)for(int x=x0;x<x1;x++){
        uint32_t *target=&buffer->pixels[(size_t)y*buffer->width+x];
        uint32_t color=*target;
        unsigned alpha=color>>24;
        if(!alpha||alpha==255)continue;
        unsigned r=MIN(255u,(((color>>16)&255u)*255u+alpha/2u)/alpha);
        unsigned g=MIN(255u,(((color>>8)&255u)*255u+alpha/2u)/alpha);
        unsigned b=MIN(255u,((color&255u)*255u+alpha/2u)/alpha);
        *target=0xff000000u|(r<<16)|(g<<8)|b;
    }
}

/* One box pass of 2*radius+1 pixels along a line of packed pixels, the three channels at once (alpha kept). */
static void shell_wl_frost_line(uint32_t *line,int count,int stride,int radius,uint32_t *copy){
    for(int n=0;n<count;n++)copy[n]=line[(size_t)n*stride];
    uint32_t sum[3]={0,0,0};
    for(int n=-radius;n<=radius;n++){uint32_t p=copy[CLAMP(n,0,count-1)];sum[0]+=p>>16&255u;sum[1]+=p>>8&255u;sum[2]+=p&255u;}
    const uint32_t taps=(uint32_t)(2*radius+1);
    for(int n=0;n<count;n++){
        line[(size_t)n*stride]=(copy[n]&0xff000000u)|((sum[0]+taps/2)/taps)<<16|((sum[1]+taps/2)/taps)<<8|(sum[2]+taps/2)/taps;
        uint32_t in=copy[MIN(n+radius+1,count-1)],out=copy[MAX(n-radius,0)];
        sum[0]+=(in>>16&255u)-(out>>16&255u);sum[1]+=(in>>8&255u)-(out>>8&255u);sum[2]+=(in&255u)-(out&255u);
    }
}

/* Behind a Files dialog the window is softened, not greyed (renders 20 and 24): it stays itself and its text stays
   readable, only a little out of focus (2026-12-04, render review 24: a halved picture softened 5 halved pixels each
   way hid every word). One box pass of 1 lp either side each way at the buffer's own density (physical pixels per
   logical one). The returned false: no memory, the old scrim instead. */
static bool shell_wl_frost_behind_dialog(uint32_t *pixels,int width,int height,double density){
    int radius=MAX(1,(int)lround(density));
    uint32_t *copy=malloc((size_t)MAX(width,height)*sizeof(uint32_t));
    if(!copy)return false;
    for(int y=0;y<height;y++)shell_wl_frost_line(pixels+(size_t)y*width,width,1,radius,copy);
    for(int x=0;x<width;x++)shell_wl_frost_line(pixels+x,height,width,radius,copy);
    free(copy);
    return true;
}

static void shell_wl_file_dialog_scrim(ShellWlBuffer *buffer,const ShellRasterGrid *grid){
    int width=buffer->width,height=buffer->height;
    /* Minimal (Material) keeps the plain scrim: no effects there. Frosted, the window is dimmed only half as much,
       so the dialog still stands in front and the frost reaches every side (a lift toward white was undone by
       Daylight's frame, which tints whatever is near the ground back into it). */
    double density=(double)width/MAX(1,grid->surface_width);
    bool frosted=ui_effects!=FX_OFF&&shell_wl_frost_behind_dialog(buffer->pixels,width,height,density);
    uint32_t scrim=fx_light()?0x15152cu:0;
    unsigned opacity=frosted?(fx_light()?26:60):(fx_light()?54:82);
    for(int y=0;y<height;y++)canvas_span(buffer->pixels+(size_t)y*width,0,width,scrim,opacity);
}

static void shell_wl_file_dialog_frame(ShellWlBuffer *buffer,const ShellLayout *layout,const ShellRasterGrid *grid,
                                       bool context_menu,bool daylight_modal){
    int width=buffer->width,height=buffer->height;
    ShellGroup group=layout->groups[layout->count-1];
    Rect box=layout_raster_box(grid,group.destination);
    if(box.w<1||box.h<1)return;
    int sample_width=nx(group.source.w),sample_height=nx(group.source.h);
    int radius=MIN(layout_raster_coordinate(context_menu?16:DESKTOP_FRAME_RADIUS_LP,grid->surface_width,width),MIN(box.w,box.h)/2);
    float logical_per_pixel=(float)grid->surface_width/(float)width;
    int rim=(int)ceilf(DESKTOP_FRAME_RIM_LP/logical_per_pixel);
    const CanvasCorner *corner=canvas_corner((float)radius,radius);
    int left=MAX(0,-box.x),right=MIN(box.w,width-box.x);
    ShellRasterSample columns[8192];
    for(int x=left;x<right;x++)columns[x]=layout_sample(x,0,sample_width,box.w,0,sample_width-1);
    for(int y=MAX(0,-box.y);y<MIN(box.h,height-box.y);y++){
        ShellRasterSample row=layout_sample(y,0,sample_height,box.h,0,sample_height-1);
        const uint32_t *top=desktop_file_dialog_pixels+(size_t)row.low*NW;
        const uint32_t *bottom=desktop_file_dialog_pixels+(size_t)row.high*NW;
        uint32_t *out=buffer->pixels+(size_t)(box.y+y)*width;
        int edge_y=MIN(y,box.h-1-y);
        float vertical=(float)y/MAX(1,box.h-1);
        uint32_t left_ink=canvas_mix(0xe4ccffu,0xa9e7f2u,vertical);
        uint32_t right_ink=canvas_mix(0xd0cefbu,0xffddb4u,vertical);
        for(int x=left;x<right;x++){
            int edge_x=MIN(x,box.w-1-x);
            float coverage=1.f;
            if(edge_x<radius&&edge_y<radius)
                coverage=corner?corner->cover[(size_t)edge_y*radius+edge_x]:
                         canvas_corner_coverage((float)radius,edge_y,edge_x);
            if(coverage<=0.f)continue;
            ShellRasterSample col=columns[x];
            uint32_t upper=layout_lerp(top[col.low],top[col.high],col.weight);
            uint32_t lower=layout_lerp(bottom[col.low],bottom[col.high],col.weight);
            uint32_t color=layout_lerp(upper,lower,row.weight);
            uint32_t *target=&out[box.x+x];
            if(!daylight_modal){
                *target=canvas_blend(*target,color,(unsigned)(coverage*(context_menu&&ui_effects!=FX_OFF?236.f:255.f)+.5f));
                continue;
            }
            /* The dialog sits above the frosted window. Keep its controls clear
             * and let more of the window show through the rim's narrow groove. */
            float alpha=232.f;
            if(edge_x<rim||edge_y<rim||(edge_x<radius&&edge_y<radius)){
                float depth=shell_wl_rim_depth(edge_x,edge_y,radius,logical_per_pixel);
                float groove=shell_wl_rim_lobe(depth,2.1f,1.55f);
                float shoulder=shell_wl_rim_lobe(depth,4.65f,1.85f);
                float falloff=shell_wl_rim_lobe(depth,7.f,2.f);
                float edge=shell_wl_rim_lobe(depth,.48f,.92f);
                uint32_t tint=canvas_mix(left_ink,right_ink,(float)x/MAX(1,box.w-1));
                color=canvas_mix(color,tint,.76f*groove+.22f*shoulder);
                color=canvas_mix(color,ui_theme->shadow,.30f*groove+.21f*falloff);
                color=canvas_mix(color,0xffffffu,MAX(.74f*edge,.98f*shoulder));
                alpha+=23.f*shoulder-65.f*groove;
            }
            unsigned source_alpha=(unsigned)(coverage*alpha+.5f);
            unsigned composite_alpha=source_alpha+((*target>>24)*(255u-source_alpha)+127u)/255u;
            *target=(canvas_blend(*target,color,source_alpha)&0xffffffu)|(composite_alpha<<24);
        }
    }
}

static void shell_wl_browser_footer(const App *a,ShellWlBuffer *buffer,const ShellRasterGrid *grid){
    if(!desktop_browser_start_scrolls(a)||ui_effects==FX_OFF||fx_aero())return;
    int inset=DESKTOP_CONTENT_MARGIN_LP-6;
    int height=DESKTOP_CONTROL_LP+12;
    Rect rail=layout_raster_box(grid,(Rect){inset,grid->surface_height-height-inset,
                    grid->surface_width-2*inset,height});
    Bounds bounds={0,0,buffer->width,buffer->height};
    int width=MAX(1,layout_raster_coordinate(1,grid->surface_width,grid->width));
    int radius=layout_raster_coordinate(18,grid->surface_width,grid->width);
    glass_edge_pixels(buffer->pixels,buffer->width,bounds,rail,(float)radius,width,
                      0xffffffu,fx_light()?170u:62u,fx_light()?90u:24u);
}

static void shell_wl_browser_fullscreen_frame(const App *a,ShellWlBuffer *buffer,const ShellRasterGrid *grid,
                                               const uint32_t *chrome,size_t chrome_stride){
    bool mobile=mobile_browser_fullscreen(a);
    bool ready=mobile?mobile_browser_frame_ready(a,mobile_browser_page_viewport(a)):desktop_browser_live_frame(a);
    const uint32_t *page=ready?web_current_frame(a):NULL;
    int width=buffer->width,height=buffer->height;
    if(page){
        Rect target={0,0,width,height};
        web_copy_picture(buffer->pixels,width,height,page,a->web_fw,a->web_fh,target,true);
    }else{
        for(size_t i=0,n=(size_t)width*height;i<n;i++)buffer->pixels[i]=0xff000000u;
    }
    if(!mobile)return;
    Rect local=mobile_browser_fullscreen_exit();
    Rect box=layout_raster_box(grid,local);
    int radius=MIN(layout_raster_coordinate(14,grid->surface_width,width),MIN(box.w,box.h)/2);
    const CanvasCorner *corner=canvas_corner((float)radius,radius);
    int sx=nx(local.x),sy=nx(local.y),sw=nx(local.w),sh=nx(local.h);
    for(int y=0;y<box.h&&box.y+y<height;y++){
        ShellRasterSample row=layout_sample(y,sy,sh,box.h,sy,sy+sh-1);
        const uint32_t *upper=chrome+(size_t)row.low*chrome_stride;
        const uint32_t *lower=chrome+(size_t)row.high*chrome_stride;
        uint32_t *target=buffer->pixels+(size_t)(box.y+y)*width+box.x;
        int edge_y=MIN(y,box.h-1-y);
        for(int x=0;x<box.w&&box.x+x<width;x++){
            ShellRasterSample col=layout_sample(x,sx,sw,box.w,sx,sx+sw-1);
            uint32_t top=layout_lerp(upper[col.low],upper[col.high],col.weight);
            uint32_t bottom=layout_lerp(lower[col.low],lower[col.high],col.weight);
            uint32_t color=layout_lerp(top,bottom,row.weight);
            int edge_x=MIN(x,box.w-1-x);
            unsigned alpha=255;
            if(edge_x<radius&&edge_y<radius){
                float coverage=corner?corner->cover[(size_t)edge_y*radius+edge_x]:
                                      canvas_corner_coverage((float)radius,edge_y,edge_x);
                alpha=(unsigned)(coverage*255.f+.5f);
            }
            target[x]=canvas_blend(target[x],color,alpha)|0xff000000u;
        }
    }
}

static void shell_wl_browser_frame(const App *a,ShellWlBuffer *buffer,const ShellRasterGrid *grid){
    bool mobile=mobile_browser_fixed(a);
    if(mobile){
        if(!mobile_browser_live_frame(a)||mobile_browser_notice_active(a))return;
    }else if(!desktop_browser_live_frame(a))return;
    const uint32_t *source=web_current_frame(a);
    if(!source)return;
    Rect view=shell_wl_browser_viewport(a);
    Rect box=layout_raster_box(grid,view);
    if(box.w<1||box.h<1||box.w>8192)return;
    /* Chromium drew the page at these very pixels (shell_wl_browser_pixels): copied 1:1, the engine's
       rounding of a pixel either way repeating the edge. Only a page larger than a slot is stretched. */
    int fw=a->web_fw,fh=a->web_fh;
    bool exact=abs(fw-box.w)<=2&&abs(fh-box.h)<=2;
    int xmap[8192];
    for(int x=0;x<box.w;x++)xmap[x]=exact?MIN(x,fw-1):x*fw/box.w;
    int radius=mobile?0:MIN(layout_raster_coordinate(aero_corner(DESKTOP_BROWSER_PAGE_RADIUS),grid->surface_width,grid->width),MIN(box.w,box.h)/2);
    const CanvasCorner *corner=canvas_corner((float)radius,radius);
    for(int y=0;y<box.h;y++){
        const uint32_t *row=source+(size_t)(exact?MIN(y,fh-1):y*fh/box.h)*fw;
        uint32_t *out=buffer->pixels+(size_t)(box.y+y)*buffer->width+box.x;
        int edge=MIN(y,box.h-y-1);
        int inset=edge<radius?(corner?corner->full[edge]:radius):0;
        if(exact&&box.w<=fw)memcpy(out+inset,row+inset,(size_t)(box.w-2*inset)*sizeof(*out));
        else for(int x=inset;x<box.w-inset;x++)out[x]=row[xmap[x]];
        for(int x=0;x<inset;x++){
            float coverage=corner?corner->cover[(size_t)edge*radius+x]:canvas_corner_coverage((float)radius,edge,x);
            unsigned opacity=(unsigned)(coverage*255.f+.5f);
            for(int side=0;side<2;side++){
                int column=side?box.w-1-x:x;
                uint32_t front=row[xmap[column]],back=out[column];
                unsigned alpha=((front>>24)*opacity+(back>>24)*(255u-opacity)+127u)/255u;
                out[column]=(canvas_blend(back,front,opacity)&0xffffffu)|(alpha<<24);
            }
        }
    }
}

static void shell_wl_browser_tab_motion(App *a,ShellWlBuffer *buffer,const ShellRasterGrid *grid){
    if(!a->web_tab_motion.from)return;
    if(a->animation==ANIM_OFF||a->web_grid||a->web_menu||a->web_fullscreen||!web_page_shown(a)||
       (!mobile_browser_fixed(a)&&!desktop_browser_fixed(a))){
        web_tab_motion_clear(a);
        return;
    }
    bool ready=mobile_browser_fixed(a)?mobile_browser_live_frame(a):desktop_browser_live_frame(a);
    uint64_t now=a->now;
    if(!a->web_tab_motion.started&&ready)a->web_tab_motion.started=now;
    uint64_t elapsed=a->web_tab_motion.started?now-a->web_tab_motion.started:0;
    if(elapsed>=WEB_TAB_MOTION_MS||(!a->web_tab_motion.started&&now-a->web_tab_motion.armed>WEB_TAB_MOTION_WAIT_MS)){
        web_tab_motion_clear(a);
        return;
    }
    Rect box=layout_raster_box(grid,shell_wl_browser_viewport(a));
    if(box.w<1||box.w>8192||box.h<1||box.x<0||box.y<0||
       box.x>buffer->width-box.w||box.y>buffer->height-box.h||(size_t)box.w*box.h>WEB_TAB_MOTION_PIXELS){
        web_tab_motion_clear(a);
        return;
    }
    if(a->web_tab_motion.shown_width!=box.w||a->web_tab_motion.shown_height!=box.h){
        free(a->web_tab_motion.shown);
        a->web_tab_motion.shown=malloc((size_t)box.w*box.h*sizeof(uint32_t));
        a->web_tab_motion.shown_width=box.w;a->web_tab_motion.shown_height=box.h;
    }
    float t=(float)elapsed/WEB_TAB_MOTION_MS,u=1.f-t,ease=t*t*(3.f-2.f*t);
    float delta=-20.f*a->web_tab_motion.direction,velocity=a->web_tab_motion.initial_velocity;
    float offset=delta*ease+velocity*WEB_TAB_MOTION_MS*t*u*u;
    a->web_tab_motion.velocity=delta*6.f*t*u/WEB_TAB_MOTION_MS+velocity*u*(1.f-3.f*t);
    int shift=(int)lroundf(offset*grid->width/grid->surface_width);
    int old_w=a->web_tab_motion.width,old_h=a->web_tab_motion.height;
    int start=MAX(0,shift),end=MIN(box.w,box.w+shift),xmap[8192];
    for(int x=start;x<end;x++)xmap[x]=(x-shift)*old_w/box.w;
    unsigned opacity=(unsigned)lroundf(255.f*(1.f-ease));
    int radius=mobile_browser_fixed(a)?0:MIN(layout_raster_coordinate(aero_corner(DESKTOP_BROWSER_PAGE_RADIUS),
        grid->surface_width,grid->width),MIN(box.w,box.h)/2);
    for(int y=0;y<box.h;y++){
        uint32_t *dst=buffer->pixels+(size_t)(box.y+y)*buffer->width+box.x;
        const uint32_t *old=a->web_tab_motion.from+(size_t)(y*old_h/box.h)*old_w;
        int edge=MIN(y,box.h-1-y);
        for(int x=start;x<end;x++){
            float coverage=1.f;
            int side=MIN(x,box.w-1-x);
            if(side<radius&&edge<radius)
                coverage=CLAMP(radius-hypotf(radius-side-.5f,radius-edge-.5f)+.5f,0.f,1.f);
            unsigned alpha=(unsigned)lroundf(coverage*opacity);
            unsigned final_alpha=alpha+((dst[x]>>24)*(255u-alpha)+127u)/255u;
            dst[x]=canvas_blend(dst[x],old[xmap[x]],alpha)|(final_alpha<<24);
        }
        if(a->web_tab_motion.shown)memcpy(a->web_tab_motion.shown+(size_t)y*box.w,dst,(size_t)box.w*sizeof(*dst));
    }
}

/* The dock's layout uses the centered shell canvas. Wayland input and the
   compositor's backdrop marker use the corresponding surface coordinates. */
static Rect shell_wl_mobile_overlay_box(const ShellWayland *w,Rect box){
    box.x+=(w->page.width-mobile_home_width())/2;
    return box;
}

static void shell_wl_mobile_tooltip_tick(App *a){
    ShellWayland *w=&shell_wl;
    const char *label=NULL,*output=NULL;
    Rect control={0};
    bool focus=w->page.keyboard_focused&&desktop_focus_visible&&a->focus>=0;
    int index=focus?a->focus:a->mouse_shown?button_at(a,a->mouse_x,a->mouse_y):-1;
    if(index>=0&&index<a->button_count&&w->page.configured&&w->page.submitted&&
       (mobile_home_fixed(a)||mobile_panel_fixed(a))&&!a->pointer_down&&!a->tr.active&&
       !mobile_dock_popup_open()&&!mobile_dock.fullscreen_hidden&&!mobile_dock.dragging&&
       !mobile_dock_animating(a)){
        const Button *button=&a->buttons[index];
        int action=button->action;
        if(button->enabled&&(action==A_TAB+TAB_OVERVIEW||action==A_TAB+TAB_SYSTEMS||
           (action>=D_DOCK_APP&&action<D_DOCK_APP+MOBILE_DOCK_APPS))&&
           inside(mobile_dock.body,button->r.x+button->r.w/2,button->r.y+button->r.h/2)&&
           layout_control(&w->page.layout,button->r,&control)){
            label=a->accessible_labels[index];
            for(int i=0;i<MS_WL_OUTPUTS;i++){
                if(w->outputs[i].handle&&w->outputs[i].name==w->mobile_output){
                    output=w->outputs[i].connector;
                    break;
                }
            }
        }
    }
    int x=control.x+control.w/2;
    int bottom=CLAMP(w->page.height-control.y+6,0,MAX(0,w->page.height-34));
    shell_tooltip_update(a,label,output,w->page.width,x,bottom,focus);
}

static void shell_wl_mobile_overlay_input(ShellWayland *w,bool was_strip){
    if(w->geometry!=SHELL_GEOMETRY_STRIP){
        if(was_strip)wl_surface_set_input_region(w->page.surface,NULL);
        return;
    }
    Rect body=shell_wl_mobile_overlay_box(w,mobile_dock.body);
    body.y-=w->strip_offset;
    int edge=w->app->nav_mode==NAV_GESTURES||mobile_dock.fullscreen_hidden?12:0;
    if(was_strip&&edge==w->mobile_input_edge&&!memcmp(&body,&w->mobile_input_body,sizeof(body)))return;
    struct wl_region *region=wl_compositor_create_region(w->compositor);
    if(!region)return;
    if(body.w>0&&body.h>0)wl_region_add(region,body.x,body.y,body.w,body.h);
    if(edge)wl_region_add(region,0,w->strip_height-edge,w->page.width,edge);
    wl_surface_set_input_region(w->page.surface,region);
    wl_region_destroy(region);
    w->mobile_input_body=body;w->mobile_input_edge=edge;
}

/* Preserve the rendered material inside the rounded body and composite it
   over the actual Wayland scene. Outside the dock the strip is clear. */
static void shell_wl_mobile_overlay_pixels(ShellWlBuffer *b,const ShellWayland *w,const ShellRasterGrid *grid){
    bool popup=mobile_dock_popup_open();
    Rect boxes[MOBILE_DOCK_CARDS+2];
    int radii[MOBILE_DOCK_CARDS+2],count=0;
    double scale=(double)grid->width/grid->surface_width;
    Rect body=mobile_dock.body;
    if(body.w>0){
        boxes[count]=layout_raster_box(grid,shell_wl_mobile_overlay_box(w,body));
        radii[count++]=(int)lround(24.*scale);
    }
    if(!mobile_dock.fullscreen_hidden&&w->app->nav_mode==NAV_GESTURES){
        int width=MIN(126,(mobile_home_width()-2*MOBILE_PAGE_MARGIN_LP)/2);
        Rect grip={(mobile_home_width()-width)/2,mobile_home_height()-9,width,4};
        boxes[count]=layout_raster_box(grid,shell_wl_mobile_overlay_box(w,grip));
        radii[count++]=(int)lround(2.*scale);
    }
    for(int i=0;popup&&i<mobile_dock.card_count;i++){
        boxes[count]=layout_raster_box(grid,shell_wl_mobile_overlay_box(w,mobile_dock.cards[i]));
        radii[count++]=(int)lround(20.*scale);
    }
    int strip=(int)floor((w->page.height-shell_wl_strip_height(w->app))*scale);
    const unsigned shade=popup?60u:0u;
    const uint32_t outside=shade<<24;
    for(int y=popup?0:MAX(0,strip);y<b->height;y++){
        uint32_t *row=b->pixels+(size_t)y*b->width;
        int left=0,right=0,radius=0,height=0,local_y=0;
        for(int i=0;i<count;i++){
            Rect rect=boxes[i];
            if(y<rect.y||y>=rect.y+rect.h)continue;
            left=MAX(0,rect.x);right=MIN(b->width,rect.x+rect.w);
            height=rect.h;local_y=y-rect.y;radius=MIN(radii[i],MIN(rect.w,rect.h)/2);
            break;
        }
        for(int x=0;x<left;x++)row[x]=outside;
        for(int x=right;x<b->width;x++)row[x]=outside;
        float dy=fmaxf(0.f,radius-.5f-MIN(local_y,height-1-local_y));
        for(int x=left;x<right;x++){
            float dx=fmaxf(0.f,radius-.5f-MIN(x-left,right-1-x));
            float coverage=dx>0.f&&dy>0.f?CLAMP(radius-hypotf(dx,dy)+.5f,0.f,1.f):1.f;
            unsigned opacity=ui_effects==FX_OFF?255u:height<16?255u:176u;
            unsigned alpha=(unsigned)lroundf(opacity*coverage);
            uint32_t pixel=shell_wl_frame_coverage(row[x]|0xff000000u,alpha);
            row[x]=pixel|((alpha+(shade*(255u-alpha)+127u)/255u)<<24);
        }
    }
}
/* Maximum's glass throws its shade and light as far as Recovery's does, past the few units a layout group keeps
   round its tiles. A group's band is composed over the wallpaper it will cover in the window, so what crossed its
   edge was cut square. Each pane is kept to the group that carries it: the shader fades a shadow toward its
   pane's clip, and samples the scene within it. */
static void shell_wl_glass_groups(const ShellLayout *layout){
    if(!gg_mode||ui_effects!=FX_MAX||!layout->count)return;
    for(int k=0;k<gg_count;k++){
        GgPane *p=&gg.panes[k];
        /* the last group that holds the whole pane; a pane the layout cuts across several (a stretched field)
           keeps all of them */
        float held[4]={0},across[4]={0};bool inside=false,any=false;
        for(int i=(int)layout->count-1;i>=0&&!inside;i--){
            ShellGroup g=layout->groups[i];Rect s=g.source;
            float x0=(float)nx(s.x),y0=(float)nx(s.y-g.paint_before),x1=(float)nx(s.x+s.w),y1=(float)nx(s.y+s.h+g.paint_after);
            if(p->box[2]<=x0||p->box[0]>=x1||p->box[3]<=y0||p->box[1]>=y1)continue;
            if(p->box[0]>=x0&&p->box[1]>=y0&&p->box[2]<=x1&&p->box[3]<=y1){held[0]=x0;held[1]=y0;held[2]=x1;held[3]=y1;inside=true;break;}
            if(!any){across[0]=x0;across[1]=y0;across[2]=x1;across[3]=y1;any=true;}
            else{across[0]=fminf(across[0],x0);across[1]=fminf(across[1],y0);across[2]=fmaxf(across[2],x1);across[3]=fmaxf(across[3],y1);}
        }
        const float *group=inside?held:(any?across:NULL);
        if(!group)continue;
        p->clip[0]=fmaxf(p->clip[0],group[0]);p->clip[1]=fmaxf(p->clip[1],group[1]);
        p->clip[2]=fminf(p->clip[2],group[2]);p->clip[3]=fminf(p->clip[3],group[3]);
    }
}
static void shell_wl_mobile_previews(ShellWayland *w,App *a,bool transition){
    if(!w->overview||!w->mobile)return;
    if(transition||a->qs.visible||!mobile_overview_shown(a)||
       w->geometry!=SHELL_GEOMETRY_PAGE||!mobile_previews.count){
        shell_wl_clear_previews(w);
        return;
    }
    if(!w->mobile_previews)w->mobile_previews=mainline_overview_v1_get_view(w->overview,w->page.surface);
    if(!w->mobile_previews)return;
    int margin=(w->page.width-mobile_home_width())/2;
    for(unsigned n=0;n<mobile_previews.count;n++){
        struct zwlr_foreign_toplevel_handle_v1 *handle=NULL;
        for(int i=0;i<WINDOW_ACTION_CAPACITY;i++){
            if(w->windows[i].id==mobile_previews.slots[n].id){
                handle=w->windows[i].handle;
                break;
            }
        }
        if(!handle)continue;
        Rect r=mobile_previews.slots[n].box;
        mainline_overview_view_v1_set_toplevel_slot(w->mobile_previews,handle,
                                                   r.x+margin,r.y,r.w,r.h);
    }
    mainline_overview_view_v1_commit(w->mobile_previews);
}

static bool shell_wl_present(App*a,bool light_only,bool transition){
    ShellWayland*w=&shell_wl;
    if(!w->page.configured||!w->page.ready||w->page.frame)return true;
    ShellRasterGrid grid={.surface_width=w->page.width,.surface_height=w->page.height};
    uint32_t raster_scale=shell_wl_raster_size(w,&grid.width,&grid.height);
    ShellWlBuffer*b=shell_wl_buffer(grid.width,grid.height);if(!b){a->dirty=true;return errno==EAGAIN;}
    uint64_t start_ns=shell_profile.enabled?profile_now(CLOCK_MONOTONIC):0,read_ns=start_ns,copy_ns=start_ns;
    const uint32_t*pixels=a->pixels;size_t stride=NW;
    w->page.layout=layout_home(a,w->page.width,w->page.height,a->frame_uses_home_gutter);
    unsigned rows=shell_wl_glass_rows(a,&w->page.layout);
    /* Transition endpoints already contain the glass. Replaying the standing
       pane list here would paint the destination glass over moving content. */
    if(gg_mode&&gg.ready&&!transition){
        unsigned flags=light_only?GG_OUT:GG_UPLOAD_FRAME|GG_UPLOAD_UNDER|GG_NEW_PANES|GG_OUT;
        if(!light_only)shell_wl_glass_groups(&w->page.layout);
        if(gg_client_frame_part(a,flags,rows,shell_wl_glass_cols(&w->page.layout,rows))){
            if(start_ns)read_ns=profile_now(CLOCK_MONOTONIC);
            pixels=gg.out;stride=GG_STRIDE;gg_synced=true;
        }else{
            fprintf(stderr,"mainline-shell: GPU helper failed; CPU material fallback\n");
            shell_wl_render(a,true);pixels=a->pixels;
            w->page.layout=layout_home(a,w->page.width,w->page.height,a->frame_uses_home_gutter);
        }
    }
    if(start_ns)copy_ns=profile_now(CLOCK_MONOTONIC);
    bool fullscreen_web=mobile_browser_fullscreen(a)||desktop_browser_fullscreen(a);
    bool files_frame=desktop_files_own_frame&&desktop_file_workspace(a);
    bool file_dialog=w->page.layout.file_dialog;
    bool context_menu=desktop_file_fixed_menu(a)&&desktop_files.menu!=FILE_MENU_SORT;
    bool daylight_modal=file_dialog&&files_frame&&desktop_file_fixed_dialog(a)&&
                        ui_theme->material==MATERIAL_DAYLIGHT&&ui_effects!=FX_OFF&&!fx_aero();
    if(fullscreen_web){
        shell_wl_browser_fullscreen_frame(a,b,&grid,pixels,stride);
    }else if(w->page.layout.count){
        /* The canvas shows through wherever it still is the picture it was drawn over: the rebased copy whenever
           the last page was drawn over one (shell_wl_render), a transition's two ends included. */
        const uint32_t *source_wall=w->reflow_backdrop.mapped?w->reflow_backdrop.pixels:NULL;
        layout_compose(a,&w->page.layout,pixels,source_wall,stride,b->pixels,&grid);
        if(desktop_file_reflow_list(a))
            layout_file_foreground(a,&w->page.layout,b->pixels,&grid);
        layout_files_ink(&w->page.layout,b->pixels,&grid);
        if(!transition){
            const char *role=shell_wl_mobile_launcher_ink(a);
            if(!role)role=mobile_panel_fixed(a)?"mobile-panel":mobile_files_fixed(a)?"mobile-files":
                          mobile_file_volumes_fixed(a)?"mobile-volumes":
                          desktop_window_page?desktop_window_page:"desktop";
            layout_fixed_labels(&w->page.layout,b->pixels,&grid,(double)raster_scale/SHELL_SCALE_DENOMINATOR,role);
            layout_browser_address_ink(&w->page.layout,b->pixels,&grid,(double)raster_scale/SHELL_SCALE_DENOMINATOR,true);
            layout_fixed_symbols(&w->page.layout,b->pixels,&grid,role);
        }
        desktop_text_paint_foreground(a,b->pixels,grid.width,grid.height,(double)grid.width/MAX(1,grid.surface_width));
        desktop_photo_paint_foreground(a,b->pixels,grid.width,grid.height,(double)grid.width/MAX(1,grid.surface_width));
        if(file_dialog){
            if(!context_menu)shell_wl_file_dialog_scrim(b,&grid);
            if(!daylight_modal)shell_wl_file_dialog_frame(b,&w->page.layout,&grid,context_menu,false);
        }
        uint64_t terminal_ns=start_ns?profile_now(CLOCK_MONOTONIC):0;
        shell_terminal_paint(a,b->pixels,grid.width,grid.height,(double)grid.width/MAX(1,grid.surface_width));
        if(terminal_ns&&shell_terminal_fixed(a))
            fprintf(stderr,"shell-profile terminal frame=%u paint_us=%" PRIu64 "\n",w->page.submitted+1,(profile_now(CLOCK_MONOTONIC)-terminal_ns)/1000);
    }else{
        Rect box=layout_raster_box(&grid,(Rect){w->vx,w->vy,w->vw,w->vh});
        if(!compose_native_stride(pixels,stride,b->pixels,b->width,b->height,box.x,box.y,box.w,box.h))return false;
    }
    if(desktop_own_glass_frame&&!fullscreen_web){
        bool glass_body=files_frame;
        glass_body=glass_body||!strcmp(desktop_window_page,"settings")||desktop_home_fixed(a)||desktop_apps_fixed(a);
        glass_body=glass_body||desktop_media_fixed(a);
        glass_body=glass_body||desktop_browser_fixed(a)||desktop_leaf_window(a)||shell_terminal_fixed(a);
        /* A compositor without frost (a software renderer) exports MAINLINE_SCENE_GLASS=0. */
        const char *scene_glass=getenv("MAINLINE_SCENE_GLASS");
        bool frosted=!(scene_glass&&!strcmp(scene_glass,"0"));
        shell_wl_browser_footer(a,b,&grid);
        ShellWlSolidPane solid_panes[DESKTOP_SOLID_PANES_MAX];
        int solid_pane_count=w->page.layout.count?shell_wl_solid_panes_save(b,&w->page.layout,&grid,solid_panes):0;
        shell_wl_desktop_frame(b,raster_scale,w->square_frame,glass_body,files_frame,frosted,aero_corner(DESKTOP_FRAME_RADIUS_LP));
        unsigned pane_alpha=!w->square_frame&&glass_body&&frosted?(ui_effects==FX_MAX?208u:228u):255u;
        shell_wl_solid_panes_restore(b,solid_panes,solid_pane_count,pane_alpha);
        if(desktop_media_fixed(a)&&!w->square_frame)shell_wl_opaque_media(b,&w->page.layout,&grid);
    }
    if(daylight_modal)shell_wl_file_dialog_frame(b,&w->page.layout,&grid,false,true);
    if(file_dialog&&desktop_file_dialog_entry_deferred){
        Rect field=desktop_file_dialog_field(a);
        Rect dialog=w->page.layout.groups[w->page.layout.count-1].destination;
        Rect box=layout_raster_box(&grid,(Rect){dialog.x+field.x,dialog.y+field.y,field.w,field.h});
        desktop_file_dialog_output_scale=(double)grid.width/grid.surface_width;
        cairo_surface_t *surface=cairo_image_surface_create_for_data((unsigned char *)b->pixels,
            b->alpha?CAIRO_FORMAT_ARGB32:CAIRO_FORMAT_RGB24,b->width,b->height,b->width*4);
        cairo_t *cr=cairo_create(surface);
        desktop_file_dialog_entry_ink(a,cr,box,field.w,desktop_file_dialog_output_scale);
        cairo_destroy(cr);
        cairo_surface_flush(surface);
        cairo_surface_destroy(surface);
    }
    if(!fullscreen_web)shell_wl_browser_frame(a,b,&grid);
    shell_wl_browser_tab_motion(a,b,&grid);
    if(start_ns){
        uint64_t composed=profile_now(CLOCK_MONOTONIC);
        fprintf(stderr,"shell-profile submit frame=%u draw_us=%" PRIu64 " helper_us=%" PRIu64 " copy_us=%" PRIu64 " compose_us=%" PRIu64 " light_only=%d\n",
            w->page.submitted+1,(start_ns-shell_profile.draw_ns)/1000,(read_ns-start_ns)/1000,(copy_ns-read_ns)/1000,(composed-copy_ns)/1000,light_only);
        if(read_ns!=start_ns)
            fprintf(stderr,"shell-profile glass frame=%u upload_us=%u draw_us=%u requested_rows=%u light_stamp=%u light=%a,%a,%a canvas_scale=%d helper_raster=%ux%u\n",
                    w->page.submitted+1,gg.last.upload_us,gg.last.draw_us,rows?rows:(unsigned)NH,
                    glass_live.stamp,(double)glass_live.azimuth,(double)glass_live.height_exact,(double)glass_live.power_exact,
                    canvas_scale,gg.sh->w,gg.sh->h);
        profile_commit(w->page.surface,w->page.submitted+1);
    }
    if(b->alpha&&w->mobile)shell_wl_mobile_overlay_pixels(b,w,&grid);
    w->page.frame=wl_surface_frame(w->page.surface);wl_callback_add_listener(w->page.frame,&shell_wl_frame_listener,&w->page);
    w->frame_requested=milliseconds();
    bool was_strip=w->geometry==SHELL_GEOMETRY_STRIP;
    shell_wl_layer_geometry(w);
    shell_wl_page_viewport(w,b,was_strip);
    if(w->mobile)shell_wl_mobile_overlay_input(w,was_strip);
    if(w->compositor_version>=3)wl_surface_set_buffer_scale(w->page.surface,w->page.viewport?1:w->page.scale);
    wl_surface_attach(w->page.surface,b->buffer,0,0);
    if(w->compositor_version>=4)wl_surface_damage_buffer(w->page.surface,0,0,b->width,b->height);
    else wl_surface_damage(w->page.surface,0,0,w->page.width,w->page.height);
    if(w->preview_privacy&&w->page.xdg_toplevel){
        bool hidden=accessible_protected(a)||a->screen==FILE_PROMPT;
        if(hidden!=w->preview_hidden){
            mainline_preview_privacy_v1_set_hidden(w->preview_privacy,w->page.surface,hidden);
            w->preview_hidden=hidden;
        }
    }
    b->busy=true;w->page.ready=false;wl_surface_commit(w->page.surface);w->page.submitted++;
    shell_wl_mobile_previews(w,a,transition);
    int rc=wl_display_flush(w->display);return rc>=0||errno==EAGAIN;
}
static void shell_wl_browser_focus(ShellWayland *w){
    App *a=w->app;
    if(a->web_fd<0||!a->web_viewport_generation){w->browser_focus_pid=0;return;}
    bool focused=w->page.keyboard_focused&&web_page_shown(a)&&!a->web_menu&&a->web_mode!=1&&!a->qs.visible&&!a->locked;
    if(!focused)clipboard_cancel_browser();
    if((a->web_pid!=w->browser_focus_pid||focused!=w->browser_focus_sent)&&web_send(a,focused?"k1":"k0")){
        w->browser_focus_pid=a->web_pid;w->browser_focus_sent=focused;
    }
}
/* The Terminal page's links to its window (shell_terminal.h). */
static bool shell_wl_has_keyboard_focus(void){return shell_wl.mobile||shell_wl.page.keyboard_focused;}
static void shell_wl_terminal_title(const char *title){
    if(shell_wl.page.xdg_toplevel&&title&&g_utf8_validate(title,-1,NULL))xdg_toplevel_set_title(shell_wl.page.xdg_toplevel,title);
}
static void shell_wl_terminal_close(void){shell_wl.closed=true;}
static void shell_wl_signal(int sig){
    if(sig==SIGRTMIN)shell_wl_apps=1;
    else if(sig==SIGRTMIN+1)shell_wl_windows=1;
    else if(sig==SIGRTMIN+2)shell_wl_panel=1;
    else if(sig==SIGRTMIN+3)shell_wl_caption=1;
    else if(sig==SIGUSR2)shell_wl_home=1;
    else shell_wl_toggle=1;
}
static bool shell_wl_paths(App*a){
    const char*runtime=getenv("XDG_RUNTIME_DIR");struct stat st;
    if(!runtime||runtime[0]!='/'||lstat(runtime,&st)<0||!S_ISDIR(st.st_mode)||st.st_uid!=geteuid()||(st.st_mode&0077)){
        fprintf(stderr,"mainline-shell: a private user-owned XDG_RUNTIME_DIR is required\n");return false;
    }
    if(snprintf(a->workdir,sizeof(a->workdir),"%s/mainline-shell",runtime)>=(int)sizeof(a->workdir)||!private_workdir(a->workdir))return false;
    const char*lib=getenv("MAINLINE_SHELL_LIBDIR");if(!lib||!*lib)lib="/usr/lib/mainline-shell";
    if(lib[0]!='/'){fprintf(stderr,"mainline-shell: MAINLINE_SHELL_LIBDIR must be absolute\n");return false;}
    if(!strcmp(a->filesystem_helper,"/opt/a22x-recovery/filesystem.py"))snprintf(a->filesystem_helper,sizeof(a->filesystem_helper),"%s/files.py",lib);
    if(!strcmp(a->terminal_helper,"/opt/a22x-recovery/terminal.py"))snprintf(a->terminal_helper,sizeof(a->terminal_helper),"%s/terminal.py",lib);
    if(snprintf(desktop_browser_helper,sizeof(desktop_browser_helper),"%s/web_launch.py",lib)>=(int)sizeof(desktop_browser_helper))return false;
    if(snprintf(desktop_theme_helper,sizeof(desktop_theme_helper),"%s/theme_store.py",lib)>=(int)sizeof(desktop_theme_helper))return false;
    if(!desktop_helper_path[0]){const char*helper=getenv("MAINLINE_SHELL_HELPER");if(helper&&*helper)copy(desktop_helper_path,sizeof(desktop_helper_path),helper);else snprintf(desktop_helper_path,sizeof(desktop_helper_path),"%s/desktop.py",lib);}
    if(desktop_helper_path[0]!='/'){fprintf(stderr,"mainline-shell: desktop helper path must be absolute\n");return false;}
    /* Runtime helpers only receive the unprivileged desktop adapters. */
    a->device=false;a->allow_power=false;a->fixture[0]=0;a->haptic_fd=-1;
    return true;
}
static void shell_wl_close(void){
    ShellWayland*w=&shell_wl;
    shell_wl_clipboard_close(w);
    g_clear_pointer(&w->page.touch_ids,g_slist_free);
    shell_tooltip_close();
    shell_wl_surfaces_close();
    desktop_client_close();
    if(w->session_lock_manager)ext_session_lock_manager_v1_destroy(w->session_lock_manager);
    shell_wl_media_inhibitor_clear(w);
    if(w->idle_inhibit_manager)zwp_idle_inhibit_manager_v1_destroy(w->idle_inhibit_manager);
    if(w->virtual_keyboard_manager)zwp_virtual_keyboard_manager_v1_destroy(w->virtual_keyboard_manager);
    shell_wl_clear_previews(w);
    if(w->overview)mainline_overview_v1_destroy(w->overview);
    if(w->preview_privacy)mainline_preview_privacy_v1_destroy(w->preview_privacy);
    if(w->data_manager)wl_data_device_manager_destroy(w->data_manager);
    if(w->page.frame)wl_callback_destroy(w->page.frame);
    if(w->motion_probe)wl_callback_destroy(w->motion_probe);
    desktop_window_light_close(&w->window_light);
    for(int n=0;n<MS_WL_BUFFERS;n++)shell_wl_buffer_free(&w->page.buffers[n]);
    for(int n=0;n<WINDOW_ACTION_CAPACITY;n++)if(w->windows[n].handle)zwlr_foreign_toplevel_handle_v1_destroy(w->windows[n].handle);
    if(w->page.layer_surface)zwlr_layer_surface_v1_destroy(w->page.layer_surface);
    if(w->page.xdg_toplevel)xdg_toplevel_destroy(w->page.xdg_toplevel);
    if(w->page.xdg_surface)xdg_surface_destroy(w->page.xdg_surface);
    shell_wl_destroy_page_viewport(w);
    if(w->strip_viewport)wp_viewport_destroy(w->strip_viewport);
    if(w->fractional_manager)wp_fractional_scale_manager_v1_destroy(w->fractional_manager);
    if(w->viewporter)wp_viewporter_destroy(w->viewporter);
    if(w->cursor_surface)wl_surface_destroy(w->cursor_surface);
    if(w->cursor_theme)wl_cursor_theme_destroy(w->cursor_theme);
    if(w->page.surface)wl_surface_destroy(w->page.surface);
    if(w->pointer)wl_pointer_destroy(w->pointer);
    if(w->keyboard)wl_keyboard_destroy(w->keyboard);
    if(w->touch)wl_touch_destroy(w->touch);
    if(w->seat)wl_seat_destroy(w->seat);
    if(w->toplevel_manager)zwlr_foreign_toplevel_manager_v1_destroy(w->toplevel_manager);
    if(w->layer_shell){if(w->layer_version>=3)zwlr_layer_shell_v1_destroy(w->layer_shell);else wl_proxy_destroy((struct wl_proxy*)w->layer_shell);}
    if(w->wm)xdg_wm_base_destroy(w->wm);
    if(w->shm)wl_shm_destroy(w->shm);
    profile_close();
    if(w->compositor)wl_compositor_destroy(w->compositor);
    for(int n=0;n<MS_WL_OUTPUTS;n++)if(w->outputs[n].handle)shell_wl_release_output(w->outputs[n].handle);
    if(w->registry)wl_registry_destroy(w->registry);
    if(w->display){wl_display_flush(w->display);wl_display_disconnect(w->display);}
    if(w->compose)xkb_compose_state_unref(w->compose);
    if(w->compose_table)xkb_compose_table_unref(w->compose_table);
    if(w->keys)xkb_state_unref(w->keys);
    if(w->keymap)xkb_keymap_unref(w->keymap);
    if(w->xkb)xkb_context_unref(w->xkb);
    if(w->pid_fd>=0){unlink(w->pid_path);close(w->pid_fd);}
    free(w->reflow_backdrop.pixels);
    w->reflow_backdrop.pixels=NULL;
}
/* settings.json changed: the theme, effects and language of every made surface follow it. */
static void shell_wl_mode_settings(App *a,struct timespec *seen,uint64_t *checked){
    if(a->now<*checked+500)return;
    *checked=a->now;
    struct stat st;
    if(stat(desktop_state.config_path,&st)<0)return;
    if(st.st_mtim.tv_sec==seen->tv_sec&&st.st_mtim.tv_nsec==seen->tv_nsec)return;
    bool first=!seen->tv_sec&&!seen->tv_nsec;
    *seen=st.st_mtim;
    if(first)return;
    desktop_prefs_load(a);
    a->shell.glass_theme=NULL;aero_bar_theme=NULL;
    for(int n=0;n<MS_WL_SURFACES;n++)shell_wl_surface_damage(shell_wl.surfaces[n]);
}
/* A mode's loop: its surfaces, the accessibility bridge, nothing of the page. No helper process is started. */
static int shell_wl_mode_run(App *a,unsigned smoke_frames){
    ShellWayland *w=&shell_wl;
    const ShellWlMode *mode=shell_wl_mode;
    if(!shell_wl_paths(a))return 2;
    if(!desktop_initialize_settings(a))return 1;
    if(!shell_wl_connect(a)){shell_wl_close();return 1;}
    char name[192];
    snprintf(name,sizeof(name),mode->accessible_name?mode->accessible_name:"Mainline Shell %s",
             shell_wl_mode_argument?shell_wl_mode_argument:"");
    accessible_start_named(a,name,false);
    signal(SIGINT,on_signal);signal(SIGTERM,on_signal);
    a->now=milliseconds();a->last_activity=a->now;a->dirty=false;
    int rc=mode->start(a,shell_wl_mode_argument)?0:1;
    fprintf(stderr,"mainline-shell: mode %s%s%s surfaces=%d desktop=%s overview=%s session_lock=%s uid=%ld\n",mode->option,
            shell_wl_mode_argument?" ":"",shell_wl_mode_argument?shell_wl_mode_argument:"",shell_wl_surfaces_count(),
            desktop_client.proxy?"available":"unavailable",w->overview?"available":"unavailable",
            w->session_lock_manager?"available":"unavailable",(long)geteuid());
    uint64_t began=a->now,checked=0;struct timespec seen={0};
    unsigned frames=0;
    while(!rc&&a->running&&!w->closed&&!stop_signal){
        a->now=milliseconds();
        for(int events=0;events<16&&g_main_context_iteration(NULL,FALSE);events++){}
        shell_wl_mode_settings(a,&seen,&checked);
        {int minute=(int)(time(NULL)/60);if(minute!=a->clock_minute){a->clock_minute=minute;
            for(int n=0;n<MS_WL_SURFACES;n++)shell_wl_surface_damage(shell_wl.surfaces[n]);}}
        if(mode->tick)mode->tick(a);
        shell_wl_surfaces_tick(a);
        if(!shell_wl_surfaces_count()&&strcmp(mode->option,"--lock")&&strcmp(mode->option,"--polkit")){fprintf(stderr,"mainline-shell: no surface left\n");break;}
        if(!shell_wl_surfaces_present(a)){rc=1;break;}
        accessible_sync_surfaces();
        if(smoke_frames){
            frames=~0u;
            for(int n=0;n<MS_WL_SURFACES;n++)if(w->surfaces[n])frames=MIN(frames,w->surfaces[n]->callbacks);
            if(frames>=smoke_frames)break;
            if(a->now-began>20000u){fprintf(stderr,"mainline-shell: smoke timeout\n");rc=1;break;}
            for(int n=0;n<MS_WL_SURFACES;n++)shell_wl_surface_damage(w->surfaces[n]);
        }
        if(!shell_wl_wait(shell_wl_surfaces_busy()?16:250)){fprintf(stderr,"mainline-shell: Wayland connection ended: %s\n",strerror(errno));rc=1;break;}
    }
    if(smoke_frames){
        unsigned submitted=0,callbacks=0,released=0;
        for(int n=0;n<MS_WL_SURFACES;n++)if(w->surfaces[n]){
            submitted+=w->surfaces[n]->submitted;callbacks+=w->surfaces[n]->callbacks;released+=w->surfaces[n]->released;
        }
        printf("{\"ok\":%s,\"mode\":\"%s\",\"surfaces\":%d,\"submitted\":%u,\"frame_callbacks\":%u,\"buffer_releases\":%u}\n",
               !rc&&frames>=smoke_frames?"true":"false",mode->option,shell_wl_surfaces_count(),submitted,callbacks,released);
    }
    if(mode->stop)mode->stop(a);
    accessible_stop();
    shell_wl_close();
    return rc;
}
/* A transparent top-edge gesture catcher only while an external app is
 * in front. It reserves no work area and never receives keyboard focus. */
static ShellWlSurface *mobile_panel_edge;
static bool mobile_edge_down;
static double mobile_edge_x,mobile_edge_y;
static void mobile_edge_render(ShellWlSurface *s,App *a){
    (void)a;
    shell_wl_surface_strip(s,0,0,MIN(s->width,CW),s->height);
}
static void mobile_edge_finish(ShellWlSurface *s,App *a,ShellWlBuffer *buffer,const ShellRasterGrid *grid){
    (void)s;(void)a;(void)grid;
    memset(buffer->pixels,0,(size_t)buffer->width*buffer->height*sizeof(uint32_t));
}
static bool mobile_edge_pointer(ShellWlSurface *s,App *a,ShellWlPointerEvent event,double x,double y,uint32_t button){
    (void)s;(void)a;
    if(event==SHELL_WL_PRESS&&(!button||button==BTN_LEFT)){
        mobile_edge_down=true;mobile_edge_x=x;mobile_edge_y=y;
    }else if(event==SHELL_WL_CANCEL||event==SHELL_WL_LEAVE){
        mobile_edge_down=false;
    }else if(event==SHELL_WL_RELEASE&&(!button||button==BTN_LEFT)){
        if(mobile_edge_down&&y-mobile_edge_y>=32&&y-mobile_edge_y>fabs(x-mobile_edge_x))
            shell_wl_panel=1;
        mobile_edge_down=false;
    }
    return true;
}
static void mobile_edge_closed(ShellWlSurface *s,App *a){
    (void)s;(void)a;mobile_panel_edge=NULL;mobile_edge_down=false;
}
static const ShellWlSurfaceOps mobile_edge_ops={
    .render=mobile_edge_render,.finish=mobile_edge_finish,.pointer=mobile_edge_pointer,.closed=mobile_edge_closed,
};
static void mobile_edge_update(bool wanted){
    if(wanted&&!mobile_panel_edge){
        ShellWlSurfaceSpec spec={
            .role=SHELL_WL_LAYER,.name="mainline-panel-edge",.title="Panel gesture edge",
            .layer=SHELL_WL_LAYER_OVERLAY,.anchor=SHELL_WL_ANCHOR_TOP|SHELL_WL_ANCHOR_LEFT|SHELL_WL_ANCHOR_RIGHT,
            .height=12,.exclusive_zone=-1,.keyboard=SHELL_WL_KEYBOARD_NONE,.ops=&mobile_edge_ops,
        };
        mobile_panel_edge=shell_wl_surface_create(&spec);
    }else if(!wanted&&mobile_panel_edge){
        shell_wl_surface_destroy(mobile_panel_edge);
        mobile_panel_edge=NULL;mobile_edge_down=false;
    }
}

/* Live scale changes keep the UI model and Wayland surfaces. Replace the
 * software rasters together so input, snapshots and optics share one grid. */
static bool shell_wl_retarget_mobile_canvas(ShellWayland *w){
    if(!w->mobile||!w->page.configured)return false;
    const char *forced=getenv("MAINLINE_SHELL_CANVAS_DENSITY");
    if(forced&&forced[0])return false;
    uint32_t preferred=w->page.viewport?w->page.preferred_scale:(uint32_t)w->page.scale*SHELL_SCALE_DENOMINATOR;
    if(!preferred)return false;
    int scale=(int)CLAMP(preferred,CANVAS_SCALE_ONE,2u*CANVAS_SCALE_ONE);
    if(scale==canvas_scale||scale==w->canvas_scale_rejected)return false;

    App *a=w->app;
    int width=CW*scale/CANVAS_SCALE_ONE,height=CH*scale/CANVAS_SCALE_ONE;
    struct {
        uint32_t **current;
        bool preserve;
        uint32_t *replacement;
    } raster[]={
        {&a->pixels,true,NULL},
        {&a->backdrop,false,NULL},
        {&a->tr.from,false,NULL},
        {&a->tr.to,false,NULL},
        {&a->qs.backdrop,true,NULL},
        {&a->menu_backdrop,true,NULL},
        {&a->lock_backdrop,true,NULL},
        {&a->web_menu_plain,true,NULL},
    };
    for(unsigned i=0;i<G_N_ELEMENTS(raster);i++){
        if(!*raster[i].current)continue;
        raster[i].replacement=malloc((size_t)width*height*sizeof(uint32_t));
        if(!raster[i].replacement){
            for(unsigned k=0;k<i;k++)free(raster[k].replacement);
            w->canvas_scale_rejected=scale;
            fprintf(stderr,"mainline-shell: cannot allocate a mobile canvas at %d/120\n",scale);
            return false;
        }
    }

    gg_client_stop(false);
    gg_synced=gg_light_dirty=false;
    transition_cancel(a);
    optical_begin(NULL);
    for(unsigned i=0;i<G_N_ELEMENTS(raster);i++){
        uint32_t *old=*raster[i].current,*replacement=raster[i].replacement;
        /* A frozen image underneath a modal keeps its contents until the
         * modal closes. Interactive controls are painted again from their layout. */
        if(raster[i].preserve&&old)
            compose_native_stride(old,NW,replacement,width,height,0,0,width,height);
        free(old);
        *raster[i].current=replacement;
    }
    g_clear_pointer(&a->tr.soft_from,free);g_clear_pointer(&a->tr.soft_to,free);
    g_clear_pointer(&a->shell.glass,free);a->shell.glass_theme=NULL;
    g_clear_pointer(&pane_frost_pixels,free);
    g_clear_pointer(&aero_bar_glass,free);aero_bar_theme=NULL;
    g_clear_pointer(&aero_base,free);
    g_clear_pointer(&a->w7.snap,free);g_clear_pointer(&a->w7.scratch,free);a->w7.anim=W7_ANIM_NONE;
    free(w->reflow_backdrop.pixels);w->reflow_backdrop=(ShellReflowBackdrop){0};
    g_clear_pointer(&w->surface_canvas,free);
    for(unsigned i=0;i<G_N_ELEMENTS(w->surfaces);i++)shell_wl_surface_damage(w->surfaces[i]);
    canvas_set_density(scale);
    /* The mobile editor shapes its Pango rows at the canvas density. */
    a->text_row_count=0;
    theme_backdrop(a);
    a->dirty=true;
    if(shell_profile.enabled)fprintf(stderr,"shell-profile mobile canvas scale=%d raster=%dx%d\n",scale,NW,NH);
    return true;
}

static int wayland_run(App*a,bool layer,unsigned smoke_frames,const char*gpu_helper,const char*gpu_libs){
    if(geteuid()==0){fprintf(stderr,"mainline-shell: run the Wayland session as an ordinary user\n");return 2;}
    if(shell_wl_mode)return shell_wl_mode_run(a,smoke_frames);
    const char *profile=getenv("MAINLINE_SHELL_SESSION_PROFILE");
    if(desktop_files_window()&&(!profile||strcmp(profile,"mobile"))){
        uint32_t *pixels=realloc(a->pixels,(size_t)NW*nx(CANVAS_ATLAS_LP)*sizeof(*pixels));
        if(!pixels){perror("desktop Files canvas");return 1;}
        a->pixels=pixels;
        canvas_height=nx(CANVAS_ATLAS_LP);
        if(a->backdrop){free(a->backdrop);a->backdrop=NULL;theme_backdrop(a);}
    }
    if(!shell_wl_paths(a))return 2;
    if(!desktop_initialize(a))return 1;
    if(!shell_wl_open(a,layer)){desktop_shutdown(a);shell_wl_close();return 1;}
    ShellWayland*w=&shell_wl;
    if(layer){
        signal(SIGUSR2,shell_wl_signal);signal(SIGRTMIN,shell_wl_signal);
        signal(SIGRTMIN+1,shell_wl_signal);signal(SIGRTMIN+2,shell_wl_signal);
        snprintf(w->pid_path,sizeof(w->pid_path),"%s/shell.pid",a->workdir);
        w->pid_fd=open(w->pid_path,O_CREAT|O_RDWR|O_CLOEXEC|O_NOFOLLOW,0600);
        struct stat st;
        if(w->pid_fd<0||fstat(w->pid_fd,&st)<0||!S_ISREG(st.st_mode)||st.st_uid!=geteuid()||st.st_nlink!=1||flock(w->pid_fd,LOCK_EX|LOCK_NB)<0){
            fprintf(stderr,"mainline-shell: another shell owns this user runtime\n");if(w->pid_fd>=0){close(w->pid_fd);w->pid_fd=-1;}
            desktop_shutdown(a);shell_wl_close();return 1;
        }
        if(ftruncate(w->pid_fd,0)<0||dprintf(w->pid_fd,"%ld\n",(long)getpid())<0){desktop_shutdown(a);shell_wl_close();return 1;}
    }
    char gpu_path[PATH_LEN];const char*lib=getenv("MAINLINE_SHELL_LIBDIR");if(!lib||!*lib)lib="/usr/lib/mainline-shell";
    if(!gpu_helper){gpu_helper=getenv("MAINLINE_SHELL_GPU");if(!gpu_helper||!*gpu_helper){snprintf(gpu_path,sizeof(gpu_path),"%s/glass_gpu",lib);gpu_helper=gpu_path;}}
    desktop_gpu_helper=gpu_helper;desktop_gpu_libs=gpu_libs;
    bool start_gpu=a->glass_gpu&&desktop_gpu_available();
    uint64_t gpu_deadline=0;
    if(!start_gpu)fprintf(stderr,"mainline-shell: CPU material (GPU helper disabled or unavailable)\n");
    signal(SIGINT,on_signal);signal(SIGTERM,on_signal);signal(SIGUSR1,shell_wl_signal);
    if(desktop_window_page)signal(SIGRTMIN+3,shell_wl_signal);
    a->screen=HOME;a->dirty=true;a->now=milliseconds();a->last_activity=a->now;
    a->tr.from=malloc((size_t)NW*NH*sizeof(uint32_t));a->tr.to=malloc((size_t)NW*NH*sizeof(uint32_t));a->animate=a->animation!=ANIM_OFF&&a->tr.from&&a->tr.to;
    notices.session=layer&&getenv("MAINLINE_SHELL_NOTIFICATIONS_SOCKET");
    controls_start(a,layer);
    accessible_start(a);
    if(!w->window_light.manager)desktop_motion_start();
    unsigned page=desktop_window_index(desktop_window_page);
    if(page){
        int action=desktop_windows[page].action;
        bool animate=a->animate;
        a->animate=false;
        if(action==D_OPEN_FILES)a->screen=FILE_BROWSER;
        tap_action(a,action);
        desktop_settings_follow_link(a);
        a->animate=animate;
    }
    uint64_t began=a->now;int rc=0;
    while(a->running&&!w->closed&&!stop_signal){
        /* Discard input which finished without scheduling a repaint, such
         * as releasing Tab after its focus change was already submitted.
         * It must not be attributed to the next gesture or timer frame. */
        if(!a->dirty)shell_profile.input_ns=0;
        a->now=milliseconds();
        for(int events=0;events<16&&g_main_context_iteration(NULL,FALSE);events++){}
        if(smoke_frames&&a->now-began>20000u){fprintf(stderr,"mainline-shell: smoke timeout, submitted=%u callbacks=%u\n",w->page.submitted,w->page.callbacks);rc=1;break;}
        if(w->mobile){
            bool apps=shell_wl_visible_apps();
            if(apps!=w->mobile_keyboard_target&&
               shell_wl_mobile_control(apps?"external-app-available":"external-app-unavailable")){
                w->mobile_keyboard_target=apps;
            }
            if(w->mobile_activated&&apps)wayland_home_hide();
            if(w->mobile_apps&&!apps&&!w->overlay){
                shell_wl_set_overlay(true);
                desktop_show(a,0);
            }
            w->mobile_apps=apps;w->mobile_activated=false;
            /* Over an external application the shell is its dock alone. */
            bool alone=wayland_mobile_app_front();
            if(alone&&(a->screen!=HOME||desktop_state.view||a->qs.visible)&&!a->locked){
                desktop_show(a,0);transition_cancel(a);
            }
            if(alone!=mobile_dock_alone){mobile_dock_alone=alone;a->focus=-1;a->dirty=true;}
            bool fullscreen=alone&&shell_wl_external_fullscreen(w);
            if(!fullscreen)mobile_dock.reveal_until=0;
            else if(a->pointer_down&&!mobile_dock.fullscreen_hidden)mobile_dock.reveal_until=a->now+5000;
            bool hidden=fullscreen&&a->now>=mobile_dock.reveal_until&&!mobile_dock_popup_open();
            if(hidden!=mobile_dock.fullscreen_hidden){mobile_dock.fullscreen_hidden=hidden;a->dirty=true;}
            if(shell_wl_geometry_wanted(w)!=w->geometry)a->dirty=true;
            mobile_edge_update(alone&&!a->locked);
        }
        if(shell_wl_home){
            shell_wl_home=0;shell_wl_set_overlay(w->mobile);tap_action(a,A_NAV_HOME);a->dirty=true;
        }
        if(shell_wl_apps){
            shell_wl_apps=0;shell_wl_set_overlay(w->mobile);desktop_show(a,1);
        }
        if(shell_wl_windows){
            shell_wl_windows=0;shell_wl_set_overlay(w->mobile);desktop_show(a,2);
        }
        if(shell_wl_panel){
            shell_wl_panel=0;shell_wl_set_overlay(w->mobile);desktop_show(a,0);shell_wl_render(a,false);qs_open(a,true);
        }
        if(shell_wl_caption){shell_wl_caption=0;desktop_caption_maximized=!desktop_caption_maximized;a->dirty=true;}
        if(shell_wl_toggle){
            shell_wl_toggle=0;
            shell_wl_set_overlay((w->mobile&&!w->mobile_apps)||!w->overlay);
            tap_action(a,A_NAV_HOME);a->dirty=true;
        }
        if(w->mobile&&w->layer_shell&&!w->page.surface&&!shell_wl_create_layer(w)){rc=1;break;}
        web_poll(a);desktop_browser_request_viewport(a);mobile_browser_request_viewport(a);web_tick(a);shell_wl_browser_focus(w);
        if(web_frame_wanted(a)||web_animating(a))a->dirty=true;
        clipboard_tick(a);notices_tick(a);controls_tick(a);desktop_tick(a);poll_job(a);desktop_player_tick(a);photo_pump(a);desktop_file_preview_tick(a);terminal_pump(a);tick_inertia(a,a->now);
        if(w->page.xdg_toplevel){
            bool full=desktop_browser_fullscreen(a)||(desktop_media_fixed(a)&&
                ((a->screen==PLAYER&&a->mu.full)||(a->screen==PHOTO_VIEW&&desktop_photo_expanded)));
            if(full!=w->client_fullscreen){
                if(full)xdg_toplevel_set_fullscreen(w->page.xdg_toplevel,NULL);
                else xdg_toplevel_unset_fullscreen(w->page.xdg_toplevel);
                w->client_fullscreen=full;
            }
        }
        if(a->mu.full&&a->mu.controls&&a->now>=a->mu.controls_until)a->dirty=true;
        if(w->repeat_at&&a->now>=w->repeat_at){shell_wl_key_text(w->repeat_key,true);w->repeat_at=a->now+(unsigned)(1000/(w->repeat_rate?w->repeat_rate:25));}
        if(a->nav_settle_end){if(a->now>=a->nav_settle_end)a->nav_settle_end=0;a->dirty=true;}
        if(a->kb_bubble_until){if(a->now>=a->kb_bubble_until){a->kb_bubble_until=0;a->kb_bubble_cp=0;}a->dirty=true;}
        if(a->toast_until&&a->now>=a->toast_until){a->toast_until=0;a->dirty=true;}
        if(desktop_home_fixed(a)||(mobile_home_fixed(a)&&desktop_state.view==0))
            native_home_resources_tick(a);
        animation_demo_tick(a);
        if(a->pointer_down||a->kinetic.active||recents_animating(a)||mobile_overview_animating(a)||mobile_dock_animating(a)||
           w->page.optics_animating)a->dirty=true;
        if(a->qs.visible&&!a->pointer_down&&!a->qs.dragging&&a->qs.target>0){
            int height=desktop_panel_height(a);
            if(a->qs.target!=height)qs_settle(a,(float)height);
        }
        if(a->qs.visible&&a->qs.settle_at){qs_tick(a);a->dirty=true;}
        hold_tick(a);
        mobile_dock_tick(a);
        {int minute=(int)(time(NULL)/60);if(minute!=a->clock_minute){a->clock_minute=minute;a->dirty=true;}}
        if(shell_wl_retarget_mobile_canvas(w)){
            start_gpu=a->glass_gpu&&desktop_gpu_available();
            gpu_deadline=0;
        }
        if(start_gpu&&w->page.callbacks){
            start_gpu=false;
            if(a->glass_gpu&&gg.sock<0&&gg_client_spawn(gpu_helper,gpu_libs,-1)){
                gg.warming=true;
                gpu_deadline=a->now+GG_STARTUP_TIMEOUT_MS;
            }
        }
        if(gpu_deadline)gpu_deadline=shell_wl_gpu_warm_up(a,gpu_deadline);
        if(smoke_frames&&w->page.submitted<smoke_frames)a->dirty=true;
        if(w->page.xdg_toplevel&&w->page.configured){
            int fit_w,fit_h;
            if(desktop_settings_window_motion(a,w->page.width,w->page.height,w->bounds_width,w->bounds_height,w->resize_blocked,&fit_w,&fit_h)&&
               shell_wl_size(fit_w,fit_h)){
                a->dirty=true;
                if(shell_profile.enabled)fprintf(stderr,"shell-profile settings-size %dx%d at=%" PRIu64 "\n",fit_w,fit_h,a->now);
            }
        }
        if(w->window_light.manager)desktop_window_light_tick(a,&w->window_light);
        else shell_wl_motion(a);
        if(w->page.configured&&w->page.ready&&!w->page.frame&&(a->dirty||gg_light_dirty)){
            bool light_only=gg_light_dirty&&!a->dirty&&gg_mode&&gg.ready&&gg_synced&&!a->tr.active&&!a->tr.armed;
            bool transition=false;
            uint64_t before=milliseconds();
            unsigned submitted=w->page.submitted;
            if(shell_profile.enabled)shell_profile.draw_ns=profile_now(CLOCK_MONOTONIC);
            if(!light_only){
                if(a->tr.armed)transition_start(a);
                transition=a->tr.active&&transition_frame(a,a->now);
                if(!transition)shell_wl_render(a,true);
            }
            gg_light_dirty=false;
            if(!shell_wl_present(a,light_only,transition)){rc=1;break;}
            if(a->tr.active&&w->page.submitted!=submitted){
                a->tr.frames++;
                a->tr.worst=MAX(a->tr.worst,milliseconds()-before);
            }
            if(!light_only)accessible_sync(a);
            if(a->tr.active)a->dirty=true;
        }
        shell_wl_update_media_inhibitor(w);
        /* Surfaces beside the page (banners, ...) draw after it, in the same shared canvas's turn. */
        if(w->mobile)shell_wl_mobile_tooltip_tick(a);
        shell_wl_surfaces_tick(a);
        if(!shell_wl_surfaces_present(a)){rc=1;break;}
        accessible_sync_surfaces();
        if(smoke_frames&&w->page.callbacks>=smoke_frames)break;
        int timeout=a->pointer_down||a->kinetic.active||a->tr.active||a->tr.armed||w->repeat_at||w->window_light.active||
            recents_animating(a)||mobile_overview_animating(a)||mobile_dock_animating(a)||animation_demo_active(a)||desktop_settings_motion_busy()||
            w->page.optics_animating||
            shell_wl_surfaces_busy()?16:(a->job.pid||terminal_session_open(a)?40:100);
        if(!shell_wl_wait(timeout)){fprintf(stderr,"mainline-shell: Wayland connection ended: %s\n",strerror(errno));rc=1;break;}
    }
    if(smoke_frames)printf("{\"ok\":%s,\"backend\":\"%s\",\"submitted\":%u,\"frame_callbacks\":%u,\"buffer_releases\":%u,\"buffer_scale\":%d,\"windows\":%d,\"gpu\":%s}\n",
        !rc&&w->page.callbacks>=smoke_frames?"true":"false",w->page.layer_surface?"layer-shell":"xdg-shell",w->page.submitted,w->page.callbacks,w->page.released,w->page.scale,wayland_window_count(),gg.ready?"true":"false");
    desktop_motion_stop();
    accessible_stop();
    web_close(a);desktop_stop_child(a->web_pid);
    clipboard_stop();notices_disconnect();desktop_player_stop(a);photo_stop_decoder(a);desktop_file_preview_clear();controls_stop();gg_client_stop(false);desktop_shutdown(a);shell_wl_close();
    desktop_gpu_helper=NULL;desktop_gpu_libs=NULL;
    free(a->tr.from);free(a->tr.to);a->tr.from=a->tr.to=NULL;
    return rc;
}
#endif

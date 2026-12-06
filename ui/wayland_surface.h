/* SPDX-License-Identifier: MIT
 * Surfaces of the Mainline Shell renderer: one Wayland connection, several surfaces, no GTK.
 *
 * The connection (ShellWayland, wayland_backend.h) owns the display, registry, seat, xkb state, outputs, toplevel
 * list, fractional-scale manager, viewporter, layer shell and the shell's own protocols. A surface (ShellWlSurface)
 * owns everything one wl_surface needs: its role (xdg-toplevel or layer), namespace, layer, anchors, exclusive
 * zone, margins, keyboard interactivity, input region, three buffers, frame callback, scale / fractional scale /
 * viewport, the ShellLayout that places its canvas strips, its own buttons[] and focus.
 *
 * Two kinds of surface exist:
 *   - the page (shell_wl.page): the renderer's App page as before, an xdg-toplevel window of the PC (--desktop-page)
 *     or the phone's layer session. Its drawing, input and presentation keep their own code paths in
 *     wayland_backend.h; only its state moved into a ShellWlSurface.
 *   - surfaces made with shell_wl_surface_create() (chrome, lock, banners, ...): each has ops, is drawn in turn into
 *     the shared canvas and composed into its own buffer. Pointer, touch and keyboard events are routed to the
 *     surface the compositor names (wl_surface).
 *
 * USING IT (directions A, B and C)
 *
 *   0. A mode: a header with one ShellWlMode (wayland_backend.h) and one row in shell_wl_modes[] (main,
 *      recovery_ui.c), as chrome.h (--chrome OUTPUT), session_lock.h (--lock) and notice_banner.h (--banners):
 *
 *        static const ShellWlMode my_mode = {"--my-mode", "ARG" or NULL, "summary for --help",
 *                                            my_start, my_tick, my_stop, "Mainline Shell ... %s", SHELL_WL_BIND_DESKTOP};
 *
 *      A mode runs without the page: the connection, its surfaces, the AT-SPI bridge (the application named by
 *      accessible_name, %s the argument), settings.json followed live, the clock's minute redrawing every surface.
 *      Its data: desktop_client (desktop_protocol_client.h: outputs, windows, workspaces of mainline_desktop_v1,
 *      with SHELL_WL_BIND_DESKTOP), shell_wl.overview (SHELL_WL_BIND_OVERVIEW), shell_wl.session_lock_manager
 *      (SHELL_WL_BIND_SESSION_LOCK), application icons through icon_theme_app() and icon_raster_draw().
 *      A surface beside the page (a banner in the phone's --shell session) is made the same way; the page's loop
 *      draws made surfaces after the page.
 *
 *   1. Describe the surface and create it once the connection is up (a mode's start function):
 *
 *        static const ShellWlSurfaceOps bar_ops = {.render = bar_render, .action = bar_action, .tick = bar_tick};
 *        ShellWlSurfaceSpec spec = {
 *            .role = SHELL_WL_LAYER, .name = "mainline-topbar", .output = "HDMI-A-1",
 *            .layer = SHELL_WL_LAYER_TOP, .anchor = SHELL_WL_ANCHOR_TOP|SHELL_WL_ANCHOR_LEFT|SHELL_WL_ANCHOR_RIGHT,
 *            .height = 42, .exclusive_zone = 42, .margin = {4, 4, 0, 4},          // top, right, bottom, left
 *            .keyboard = SHELL_WL_KEYBOARD_NONE, .exit_on_close = true,
 *            .title = "Top panel", .ops = &bar_ops, .data = &bar,
 *        };
 *        ShellWlSurface *s = shell_wl_surface_create(&spec);   // NULL: the output or the role is unavailable
 *
 *   2. Draw. ops.render(s, a) runs whenever the surface is dirty and the compositor is ready for a frame. It
 *      draws with the renderer's own widgets (surface(), glass_button(), text(), icon(), register_labeled_button()...)
 *      into strips of the shared canvas, in layout units (lp):
 *
 *        Rect strip = shell_wl_surface_strip(s, x, y, width, height);  // canvas rect, shown at (x,y) lp of s
 *        glass_button(a, (Rect){strip.x + 8, strip.y + 4, 120, 34}, 17);
 *        register_labeled_button(a, (Rect){...}, MY_ACTION, true, 0, "Workspace 1");
 *
 *      A strip is at most CW (720) lp wide; a wide surface uses several strips side by side (left, centre and
 *      right zones of a bar). Strips start on the surface's ground (BG). Buttons registered while drawing become
 *      the surface's own buttons (s->buttons), with their accessible labels. The canvas density is the process's
 *      (canvas_unit); a strip lands 1:1 on the buffer when the output's scale equals it and is filtered otherwise.
 *      A standalone mode at Maximum uses the Recovery GLES material in-process when GPU glass is enabled.
 *      Its strips share a GPU context, their pane list and optical inputs reset for every submission.
 *      ops.finish (optional) post-processes the composed buffer; shell_wl_surface_glass_body() gives the body the
 *      material of the renderer's windows: rounded, tinted and translucent over the compositor's frost
 *      (scene-glass.h finds the body by the namespace), solid in Minimal or without frost.
 *
 *   3. Input. Without ops.pointer the surface handles pointer and touch itself: hover and press on s->buttons
 *      (drawn through a->mouse_x/y and pressed()), and a release on the pressed control calls
 *      ops.action(s, a, action). Keyboard: Tab / Shift+Tab / arrows move s->focus, Enter / Space activate, every
 *      key is first offered to ops.key. ops.pointer (optional) sees each event first. An input callback that
 *      closes its own surface must return true to consume the event.
 *
 *   4. Change it: shell_wl_surface_set_size(), _set_exclusive_zone(), _set_margin(), _set_keyboard(),
 *      _set_layer(), _set_input() take effect with the next frame; shell_wl_surface_damage(s) asks for one.
 *      shell_wl_surface_destroy(s) unmaps and frees it (a popup closed). ops.closed runs when the compositor
 *      closes the layer (output gone); with exit_on_close the process ends there.
 *
 *   5. Accessibility: each surface is one FRAME (or WINDOW, spec.accessible_window) under the application node,
 *      named spec.title; its children are its buttons, with extents from its own layout. ops.accessible_role
 *      gives a button another role (SHELL_WL_ROLE_MENU_ITEM, _TOGGLE, _LIST, _SEARCH, ...).
 *
 * Everything runs on the renderer's one thread; nothing here spawns a process.
 */
#ifndef MAINLINE_WAYLAND_SURFACE_H
#define MAINLINE_WAYLAND_SURFACE_H

/* API functions a mode may or may not use. */
#define SHELL_WL_API static __attribute__((unused))
#define MS_WL_BUFFERS 3
#define MS_WL_OUTPUTS 8
#define MS_WL_SURFACES 16
#define MS_WL_SURFACE_BUTTONS 96
#define MS_WL_SURFACE_LABEL 160
#define MS_WL_INPUT_RECTS 8

typedef struct ShellWlSurface ShellWlSurface;

typedef struct {
    struct wl_buffer *buffer;
    uint32_t *pixels;
    size_t bytes;
    int width,height;
    bool busy,alpha;
    ShellWlSurface *owner;
} ShellWlBuffer;

typedef enum { SHELL_WL_ROLE_NONE, SHELL_WL_TOPLEVEL, SHELL_WL_LAYER, SHELL_WL_SESSION_LOCK, SHELL_WL_POPUP } ShellWlRole;
/* The values of zwlr_layer_surface_v1 and zwlr_layer_shell_v1. */
enum { SHELL_WL_ANCHOR_TOP=1, SHELL_WL_ANCHOR_BOTTOM=2, SHELL_WL_ANCHOR_LEFT=4, SHELL_WL_ANCHOR_RIGHT=8 };
enum { SHELL_WL_LAYER_BACKGROUND=0, SHELL_WL_LAYER_BOTTOM=1, SHELL_WL_LAYER_TOP=2, SHELL_WL_LAYER_OVERLAY=3 };
enum { SHELL_WL_KEYBOARD_NONE=0, SHELL_WL_KEYBOARD_EXCLUSIVE=1, SHELL_WL_KEYBOARD_ON_DEMAND=2 };
enum { SHELL_WL_MARGIN_TOP, SHELL_WL_MARGIN_RIGHT, SHELL_WL_MARGIN_BOTTOM, SHELL_WL_MARGIN_LEFT };
/* Accessible roles a surface's button may take besides the push button (ops.accessible_role). */
enum { SHELL_WL_ROLE_BUTTON, SHELL_WL_ROLE_MENU_ITEM, SHELL_WL_ROLE_TOGGLE, SHELL_WL_ROLE_TOGGLE_ON,
       SHELL_WL_ROLE_LIST, SHELL_WL_ROLE_LIST_ITEM, SHELL_WL_ROLE_SEARCH, SHELL_WL_ROLE_LABEL, SHELL_WL_ROLE_SLIDER };

typedef enum { SHELL_WL_PRESS, SHELL_WL_MOTION, SHELL_WL_RELEASE, SHELL_WL_LEAVE, SHELL_WL_CANCEL, SHELL_WL_AXIS } ShellWlPointerEvent;

typedef struct {
    void (*render)(ShellWlSurface *s,App *a);                    /* draw canvas strips and register buttons; NULL for a finish-only raster */
    void (*background)(ShellWlSurface *s,App *a,ShellWlBuffer *buffer,const ShellRasterGrid *grid);
    void (*finish)(ShellWlSurface *s,App *a,ShellWlBuffer *buffer,const ShellRasterGrid *grid);
    bool (*action)(ShellWlSurface *s,App *a,int action);         /* a button was activated */
    /* x,y in surface-local logical pixels; button: BTN_* (0 for touch); for SHELL_WL_AXIS, x is the value */
    bool (*pointer)(ShellWlSurface *s,App *a,ShellWlPointerEvent event,double x,double y,uint32_t button);
    bool (*key)(ShellWlSurface *s,App *a,uint32_t key,xkb_keysym_t symbol,bool pressed);
    void (*tick)(ShellWlSurface *s,App *a);                      /* every loop turn: timers, clocks */
    void (*configure)(ShellWlSurface *s,App *a,int width,int height);
    void (*closed)(ShellWlSurface *s,App *a);                    /* the compositor closed the role */
    const char *(*accessible_text)(ShellWlSurface *s,int action);
    bool (*set_text)(ShellWlSurface *s,int action,const char *value);
    int (*get_level)(ShellWlSurface *s,int action);
    bool (*set_level)(ShellWlSurface *s,int action,int value);
    const char *(*description)(ShellWlSurface *s,int action);
    bool (*selected)(ShellWlSurface *s,int action);
    int (*accessible_role)(ShellWlSurface *s,int index);         /* SHELL_WL_ROLE_* of button INDEX */
} ShellWlSurfaceOps;

typedef struct {
    ShellWlRole role;
    const char *name;           /* layer namespace, or the toplevel's app_id */
    const char *title;          /* toplevel title and the accessible frame's name */
    const char *output;         /* connector name (wl_output.name); NULL: the compositor chooses */
    struct ext_session_lock_v1 *lock; /* required for SHELL_WL_SESSION_LOCK */
    struct xdg_surface *parent;
    Rect anchor_rect;
    uint32_t grab_serial;
    uint32_t layer,anchor,keyboard;
    int width,height;           /* logical size asked for; 0 along a stretched edge */
    int exclusive_zone;
    int margin[4];              /* top, right, bottom, left */
    bool opaque;                /* XRGB buffers */
    bool exit_on_close;         /* the process ends when the compositor closes this surface */
    bool accessible_window;     /* WINDOW instead of FRAME */
    const ShellWlSurfaceOps *ops;
    void *data;
} ShellWlSurfaceSpec;

struct ShellWlSurface {
    ShellWlSurfaceSpec spec;
    char name[64],title[128],output_name[64];
    struct wl_surface *surface;
    struct xdg_surface *xdg_surface;
    struct xdg_toplevel *xdg_toplevel;
    struct xdg_popup *xdg_popup;
    struct zwlr_layer_surface_v1 *layer_surface;
    struct ext_session_lock_surface_v1 *lock_surface;
    struct wp_fractional_scale_v1 *fractional_scale;
    struct wp_viewport *viewport;
    uint32_t preferred_scale;
    struct wl_callback *frame;
    ShellWlBuffer buffers[MS_WL_BUFFERS];
    uint32_t entered;           /* outputs the surface is on: bits of ShellWayland.outputs[] */
    uint32_t output_global;     /* the registry name of spec.output */
    int width,height,scale;
    bool configured,ready,dirty,closed,pointer_inside,keyboard_focused,animating,optics_animating;
    unsigned submitted,released,callbacks;
    ShellLayout layout;         /* canvas strips (source, layout units) to the surface (destination, logical) */
    int strip_rows;             /* canvas rows (lp) the strips of this frame take */
    Rect input[MS_WL_INPUT_RECTS];
    int input_count;            /* -1: the whole surface; 0: none (input-transparent) */
    bool input_changed;
    Button buttons[MS_WL_SURFACE_BUTTONS];
    char labels[MS_WL_SURFACE_BUTTONS][MS_WL_SURFACE_LABEL];
    int button_count,focus,hover,pressed;
    uint64_t pressed_at;
    uint64_t optical_key_until;
    Rect optical_key;
    double pointer_x,pointer_y;
    GSList *touch_ids;           /* contacts that went down on this surface */
    int touch_id;                /* contact driving the control; -1 after a multi-touch cancel */
    void *accessible;           /* AtkObject: this surface's frame */
};

/* The connection-level API, implemented in the second half below. */
SHELL_WL_API ShellWlSurface *shell_wl_surface_create(const ShellWlSurfaceSpec *spec);
SHELL_WL_API void shell_wl_surface_destroy(ShellWlSurface *s);
SHELL_WL_API void shell_wl_surface_damage(ShellWlSurface *s);
SHELL_WL_API void shell_wl_surface_set_size(ShellWlSurface *s,int width,int height);
SHELL_WL_API void shell_wl_surface_set_exclusive_zone(ShellWlSurface *s,int zone);
SHELL_WL_API void shell_wl_surface_set_margin(ShellWlSurface *s,int top,int right,int bottom,int left);
SHELL_WL_API void shell_wl_surface_set_keyboard(ShellWlSurface *s,uint32_t mode);
SHELL_WL_API void shell_wl_surface_set_layer(ShellWlSurface *s,uint32_t layer);
SHELL_WL_API void shell_wl_surface_set_input(ShellWlSurface *s,const Rect *rects,int count);
SHELL_WL_API Rect shell_wl_surface_strip(ShellWlSurface *s,int x,int y,int width,int height);
SHELL_WL_API void shell_wl_surface_glass_body(ShellWlSurface *s,ShellWlBuffer *buffer,const ShellRasterGrid *grid,int radius);
/* For the connection's own code (wayland_backend.h). */
static ShellWlSurface *shell_wl_surface_of(const struct wl_surface *surface);
static bool shell_wl_surface_made(const ShellWlSurface *s);
static ShellWlBuffer *shell_wl_surface_buffer(ShellWlSurface *s,int width,int height,bool alpha);
static void shell_wl_buffer_free(ShellWlBuffer *b);
static void shell_wl_surface_pointer(ShellWlSurface *s,ShellWlPointerEvent event,double x,double y,uint32_t button);
static void shell_wl_surface_key(ShellWlSurface *s,uint32_t raw_key,bool pressed);
static void shell_wl_surface_rescale(ShellWlSurface *s);
static const struct wl_callback_listener shell_wl_frame_listener;
static bool shell_wl_surface_control(const ShellWlSurface *s,int index,Rect *out);
static void shell_wl_surface_activate(ShellWlSurface *s,App *a,int index);
static void accessible_surface_added(ShellWlSurface *s);
static void accessible_surface_removed(ShellWlSurface *s);
#endif

/* ---------------------------------------------------------------------------------------------------------------
 * Implementation: included a second time by wayland_backend.h, after ShellWayland, the page's frame material and
 * the seat's listeners are defined.
 */
#if defined(MAINLINE_WAYLAND_SURFACE_IMPLEMENTATION) && !defined(MAINLINE_WAYLAND_SURFACE_IMPLEMENTED)
#define MAINLINE_WAYLAND_SURFACE_IMPLEMENTED

SHELL_WL_API const ShellWlOutput *shell_wl_output_named(const char *name){
    if(!name||!*name)return NULL;
    for(int n=0;n<MS_WL_OUTPUTS;n++)
        if(shell_wl.outputs[n].handle&&!strcmp(shell_wl.outputs[n].connector,name))return &shell_wl.outputs[n];
    return NULL;
}

/* The surface the compositor means by SURFACE: the page, one of the made surfaces, or none. */
static ShellWlSurface *shell_wl_surface_of(const struct wl_surface *surface){
    if(!surface)return NULL;
    if(surface==shell_wl.page.surface)return &shell_wl.page;
    for(int n=0;n<MS_WL_SURFACES;n++)
        if(shell_wl.surfaces[n]&&shell_wl.surfaces[n]->surface==surface)return shell_wl.surfaces[n];
    return NULL;
}
static bool shell_wl_surface_made(const ShellWlSurface *s){return s&&s!=&shell_wl.page;}

static uint32_t shell_wl_surface_raster(const ShellWlSurface *s,int *width,int *height){
    if(s->viewport&&s->preferred_scale){
        uint64_t fw=shell_wl_scaled_extent(s->width,s->preferred_scale),fh=shell_wl_scaled_extent(s->height,s->preferred_scale);
        if(fw>0&&fh>0&&fw<=8192&&fh<=8192&&fw*fh<=16u*1024u*1024u){*width=(int)fw;*height=(int)fh;return s->preferred_scale;}
    }
    *width=s->width*s->scale;*height=s->height*s->scale;
    return (uint32_t)s->scale*SHELL_SCALE_DENOMINATOR;
}

static void shell_wl_surface_rescale(ShellWlSurface *s){
    int scale=1;bool any=false;
    for(int n=0;n<MS_WL_OUTPUTS;n++){
        const ShellWlOutput *o=&shell_wl.outputs[n];
        bool on=(s->entered>>n)&1u;
        if(!o->handle||!(on||(!s->entered&&o->name==s->output_global)))continue;
        any=true;if(o->scale>scale)scale=o->scale;
    }
    if(!any)scale=MAX(1,s->scale);
    if(shell_wl.compositor_version<3)scale=1;
    if(scale!=s->scale){s->scale=scale;s->dirty=true;}
}

static void shell_wl_made_enter(void *data,struct wl_surface *surface,struct wl_output *output){
    (void)surface;ShellWlSurface *s=data;
    for(int n=0;n<MS_WL_OUTPUTS;n++)if(shell_wl.outputs[n].handle==output)s->entered|=1u<<n;
    shell_wl_surface_rescale(s);
}
static void shell_wl_made_leave(void *data,struct wl_surface *surface,struct wl_output *output){
    (void)surface;ShellWlSurface *s=data;
    for(int n=0;n<MS_WL_OUTPUTS;n++)if(shell_wl.outputs[n].handle==output)s->entered&=~(1u<<n);
    shell_wl_surface_rescale(s);
}
static const struct wl_surface_listener shell_wl_made_surface_listener={.enter=shell_wl_made_enter,.leave=shell_wl_made_leave};

static void shell_wl_made_scale(void *data,struct wp_fractional_scale_v1 *fractional,uint32_t scale){
    (void)fractional;ShellWlSurface *s=data;
    if(scale&&scale!=s->preferred_scale){s->preferred_scale=scale;s->dirty=true;}
}
static const struct wp_fractional_scale_v1_listener shell_wl_made_scale_listener={.preferred_scale=shell_wl_made_scale};

static void shell_wl_made_configured(ShellWlSurface *s,int width,int height){
    if(width<=0)width=s->spec.width;
    if(height<=0)height=s->spec.height;
    if(width<1||height<1||width>8192||height>8192){s->closed=true;return;}
    s->width=width;s->height=height;s->configured=true;s->ready=true;s->dirty=true;
    shell_wl_surface_rescale(s);
    if(s->spec.ops&&s->spec.ops->configure)s->spec.ops->configure(s,shell_wl.app,width,height);
}
static void shell_wl_made_lock_configure(void *data,struct ext_session_lock_surface_v1 *lock,uint32_t serial,uint32_t width,uint32_t height){
    ext_session_lock_surface_v1_ack_configure(lock,serial);
    shell_wl_made_configured(data,(int)width,(int)height);
}
static const struct ext_session_lock_surface_v1_listener shell_wl_made_lock_listener={.configure=shell_wl_made_lock_configure};
static void shell_wl_made_layer_configure(void *data,struct zwlr_layer_surface_v1 *layer,uint32_t serial,uint32_t width,uint32_t height){
    ShellWlSurface *s=data;zwlr_layer_surface_v1_ack_configure(layer,serial);
    shell_wl_made_configured(s,(int)width,(int)height);
}
static void shell_wl_made_layer_closed(void *data,struct zwlr_layer_surface_v1 *layer){
    (void)layer;ShellWlSurface *s=data;s->closed=true;
}
static const struct zwlr_layer_surface_v1_listener shell_wl_made_layer_listener={
    .configure=shell_wl_made_layer_configure,.closed=shell_wl_made_layer_closed
};
static void shell_wl_made_xdg_configure(void *data,struct xdg_surface *xdg,uint32_t serial){
    ShellWlSurface *s=data;xdg_surface_ack_configure(xdg,serial);
    shell_wl_made_configured(s,s->width,s->height);
}
static const struct xdg_surface_listener shell_wl_made_xdg_listener={.configure=shell_wl_made_xdg_configure};
static void shell_wl_made_popup_configure(void *data,struct xdg_popup *popup,int32_t x,int32_t y,
                                        int32_t width,int32_t height){
    (void)popup;(void)x;(void)y;
    ShellWlSurface *s=data;
    s->width=width;s->height=height;
}
static void shell_wl_made_popup_done(void *data,struct xdg_popup *popup){
    (void)popup;((ShellWlSurface *)data)->closed=true;
}
static const struct xdg_popup_listener shell_wl_made_popup_listener={
    .configure=shell_wl_made_popup_configure,.popup_done=shell_wl_made_popup_done
};
static void shell_wl_made_toplevel_configure(void *data,struct xdg_toplevel *toplevel,int32_t width,int32_t height,struct wl_array *states){
    (void)toplevel;(void)states;ShellWlSurface *s=data;
    if(width>0)s->width=width;
    if(height>0)s->height=height;
}
static void shell_wl_made_toplevel_close(void *data,struct xdg_toplevel *toplevel){
    (void)toplevel;ShellWlSurface *s=data;s->closed=true;
}
static void shell_wl_made_toplevel_bounds(void *data,struct xdg_toplevel *toplevel,int32_t width,int32_t height){
    (void)data;(void)toplevel;(void)width;(void)height;
}
static const struct xdg_toplevel_listener shell_wl_made_toplevel_listener={
    .configure=shell_wl_made_toplevel_configure,.close=shell_wl_made_toplevel_close,.configure_bounds=shell_wl_made_toplevel_bounds
};

static void shell_wl_buffer_release(void *data,struct wl_buffer *buffer){
    (void)buffer;ShellWlBuffer *b=data;b->busy=false;if(b->owner)b->owner->released++;
}
static const struct wl_buffer_listener shell_wl_buffer_listener={.release=shell_wl_buffer_release};
static void shell_wl_buffer_free(ShellWlBuffer *b){
    ShellWlSurface *owner=b->owner;
    if(b->buffer)wl_buffer_destroy(b->buffer);
    if(b->pixels)munmap(b->pixels,b->bytes);
    memset(b,0,sizeof(*b));b->owner=owner;
}
/* A free buffer of S at WIDTH x HEIGHT (allocated or reused); NULL with errno EAGAIN while all three are held. */
static ShellWlBuffer *shell_wl_surface_buffer(ShellWlSurface *s,int width,int height,bool alpha){
    errno=ENOMEM;
    for(int n=0;n<MS_WL_BUFFERS;n++){
        ShellWlBuffer *b=&s->buffers[n];b->owner=s;if(b->busy)continue;
        if(b->buffer&&(b->width!=width||b->height!=height||b->alpha!=alpha))shell_wl_buffer_free(b);
        if(b->buffer)return b;
        size_t bytes=(size_t)width*(size_t)height*4u;
        int fd=memfd_create("mainline-shell-frame",MFD_CLOEXEC|MFD_ALLOW_SEALING);
        if(fd<0||ftruncate(fd,(off_t)bytes)<0){if(fd>=0)close(fd);return NULL;}
        (void)fcntl(fd,F_ADD_SEALS,F_SEAL_SHRINK|F_SEAL_GROW);
        void *p=mmap(NULL,bytes,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0);
        if(p==MAP_FAILED){close(fd);return NULL;}
        struct wl_shm_pool *pool=wl_shm_create_pool(shell_wl.shm,fd,(int)bytes);
        if(!pool){munmap(p,bytes);close(fd);return NULL;}
        uint32_t format=alpha?WL_SHM_FORMAT_ARGB8888:WL_SHM_FORMAT_XRGB8888;
        b->buffer=wl_shm_pool_create_buffer(pool,0,width,height,width*4,format);
        wl_shm_pool_destroy(pool);close(fd);
        if(!b->buffer){munmap(p,bytes);return NULL;}
        b->pixels=p;b->bytes=bytes;b->width=width;b->height=height;b->alpha=alpha;
        wl_buffer_add_listener(b->buffer,&shell_wl_buffer_listener,b);return b;
    }
    errno=EAGAIN;return NULL;
}
static void shell_wl_frame_done(void *data,struct wl_callback *callback,uint32_t time){
    (void)time;ShellWlSurface *s=data;
    wl_callback_destroy(callback);s->frame=NULL;s->ready=true;s->callbacks++;
    if(s==&shell_wl.page)shell_wl.last_visible=milliseconds();
}
static const struct wl_callback_listener shell_wl_frame_listener={.done=shell_wl_frame_done};

static void shell_wl_surface_apply(ShellWlSurface *s){
    if(!s->layer_surface)return;
    const ShellWlSurfaceSpec *p=&s->spec;
    zwlr_layer_surface_v1_set_anchor(s->layer_surface,p->anchor);
    zwlr_layer_surface_v1_set_size(s->layer_surface,(uint32_t)MAX(0,p->width),(uint32_t)MAX(0,p->height));
    zwlr_layer_surface_v1_set_exclusive_zone(s->layer_surface,p->exclusive_zone);
    zwlr_layer_surface_v1_set_margin(s->layer_surface,p->margin[0],p->margin[1],p->margin[2],p->margin[3]);
    uint32_t keyboard=p->keyboard;
    if(keyboard==SHELL_WL_KEYBOARD_ON_DEMAND&&shell_wl.layer_version<4)keyboard=SHELL_WL_KEYBOARD_NONE;
    zwlr_layer_surface_v1_set_keyboard_interactivity(s->layer_surface,keyboard);
    if(shell_wl.layer_version>=2)zwlr_layer_surface_v1_set_layer(s->layer_surface,p->layer);
}

SHELL_WL_API ShellWlSurface *shell_wl_surface_create(const ShellWlSurfaceSpec *spec){
    ShellWayland *w=&shell_wl;
    if(!spec||!spec->ops||(!spec->ops->render&&!spec->ops->finish)||!w->compositor||!w->shm)return NULL;
    int slot=-1;
    for(int n=0;n<MS_WL_SURFACES&&slot<0;n++)if(!w->surfaces[n])slot=n;
    if(slot<0)return NULL;
    const ShellWlOutput *output=NULL;
    if(spec->output&&*spec->output){
        output=shell_wl_output_named(spec->output);
        if(!output){fprintf(stderr,"mainline-shell: no output named %s\n",spec->output);return NULL;}
    }
    if(spec->role==SHELL_WL_LAYER&&!w->layer_shell){fprintf(stderr,"mainline-shell: layer-shell unavailable\n");return NULL;}
    if((spec->role==SHELL_WL_TOPLEVEL||spec->role==SHELL_WL_POPUP)&&!w->wm)return NULL;
    if(spec->role==SHELL_WL_SESSION_LOCK&&(!spec->lock||!output))return NULL;
    if(spec->role==SHELL_WL_POPUP&&(!spec->parent||!w->seat||!spec->grab_serial))return NULL;
    if(spec->role==SHELL_WL_ROLE_NONE)return NULL;
    ShellWlSurface *s=calloc(1,sizeof(*s));
    if(!s)return NULL;
    s->spec=*spec;
    copy(s->name,sizeof(s->name),spec->name?spec->name:"mainline-shell");
    copy(s->title,sizeof(s->title),spec->title?spec->title:s->name);
    copy(s->output_name,sizeof(s->output_name),spec->output?spec->output:"");
    s->spec.name=s->name;s->spec.title=s->title;s->spec.output=s->output_name[0]?s->output_name:NULL;
    s->focus=s->hover=s->pressed=-1;s->touch_id=-1;s->input_count=-1;s->scale=output?MAX(1,output->scale):1;
    s->output_global=output?output->name:0;
    s->width=MAX(1,spec->width);s->height=MAX(1,spec->height);
    for(int n=0;n<MS_WL_BUFFERS;n++)s->buffers[n].owner=s;
    s->surface=wl_compositor_create_surface(w->compositor);
    if(!s->surface){free(s);return NULL;}
    wl_surface_add_listener(s->surface,&shell_wl_made_surface_listener,s);
    if(w->fractional_manager&&w->viewporter){
        s->viewport=wp_viewporter_get_viewport(w->viewporter,s->surface);
        s->fractional_scale=s->viewport?wp_fractional_scale_manager_v1_get_fractional_scale(w->fractional_manager,s->surface):NULL;
        if(s->fractional_scale)wp_fractional_scale_v1_add_listener(s->fractional_scale,&shell_wl_made_scale_listener,s);
        else if(s->viewport){wp_viewport_destroy(s->viewport);s->viewport=NULL;}
    }
    if(spec->role==SHELL_WL_LAYER){
        s->layer_surface=zwlr_layer_shell_v1_get_layer_surface(w->layer_shell,s->surface,output?output->handle:NULL,
                                                               spec->layer,s->name);
        if(!s->layer_surface){wl_surface_destroy(s->surface);free(s);return NULL;}
        zwlr_layer_surface_v1_add_listener(s->layer_surface,&shell_wl_made_layer_listener,s);
        shell_wl_surface_apply(s);
    }else if(spec->role==SHELL_WL_SESSION_LOCK){
        s->lock_surface=ext_session_lock_v1_get_lock_surface(spec->lock,s->surface,output->handle);
        if(!s->lock_surface){
            if(s->fractional_scale)wp_fractional_scale_v1_destroy(s->fractional_scale);
            if(s->viewport)wp_viewport_destroy(s->viewport);
            wl_surface_destroy(s->surface);free(s);return NULL;
        }
        ext_session_lock_surface_v1_add_listener(s->lock_surface,&shell_wl_made_lock_listener,s);
    }else if(spec->role==SHELL_WL_POPUP){
        struct xdg_positioner *position=xdg_wm_base_create_positioner(w->wm);
        Rect r=spec->anchor_rect;
        xdg_positioner_set_size(position,s->width,s->height);
        xdg_positioner_set_anchor_rect(position,r.x,r.y,r.w,r.h);
        xdg_positioner_set_anchor(position,XDG_POSITIONER_ANCHOR_BOTTOM_RIGHT);
        xdg_positioner_set_gravity(position,XDG_POSITIONER_GRAVITY_BOTTOM_RIGHT);
        xdg_positioner_set_constraint_adjustment(position,XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_FLIP_X|
                XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_FLIP_Y|XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_SLIDE_X|
                XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_SLIDE_Y);
        s->xdg_surface=xdg_wm_base_get_xdg_surface(w->wm,s->surface);
        xdg_surface_add_listener(s->xdg_surface,&shell_wl_made_xdg_listener,s);
        s->xdg_popup=xdg_surface_get_popup(s->xdg_surface,spec->parent,position);
        xdg_positioner_destroy(position);
        xdg_popup_add_listener(s->xdg_popup,&shell_wl_made_popup_listener,s);
        xdg_popup_grab(s->xdg_popup,w->seat,spec->grab_serial);
    }else{
        s->xdg_surface=xdg_wm_base_get_xdg_surface(w->wm,s->surface);
        xdg_surface_add_listener(s->xdg_surface,&shell_wl_made_xdg_listener,s);
        s->xdg_toplevel=xdg_surface_get_toplevel(s->xdg_surface);
        xdg_toplevel_add_listener(s->xdg_toplevel,&shell_wl_made_toplevel_listener,s);
        xdg_toplevel_set_title(s->xdg_toplevel,s->title);
        xdg_toplevel_set_app_id(s->xdg_toplevel,s->name);
    }
    /* ext-session-lock forbids commits before the first configure. */
    if(spec->role!=SHELL_WL_SESSION_LOCK)wl_surface_commit(s->surface);
    wl_display_flush(w->display);
    w->surfaces[slot]=s;
    accessible_surface_added(s);
    return s;
}

static void shell_wl_surface_release_input(ShellWlSurface *s){
    ShellWayland *w=&shell_wl;
    if(w->pointer_focus==s)w->pointer_focus=NULL;
    if(w->keyboard_focus==s)w->keyboard_focus=NULL;
    g_clear_pointer(&s->touch_ids,g_slist_free);
}

SHELL_WL_API void shell_wl_surface_destroy(ShellWlSurface *s){
    ShellWayland *w=&shell_wl;
    if(!shell_wl_surface_made(s))return;
    for(int n=0;n<MS_WL_SURFACES;n++)if(w->surfaces[n]==s)w->surfaces[n]=NULL;
    mainline_optical_forget(s);
    shell_wl_surface_release_input(s);
    accessible_surface_removed(s);
    if(s->frame)wl_callback_destroy(s->frame);
    for(int n=0;n<MS_WL_BUFFERS;n++)shell_wl_buffer_free(&s->buffers[n]);
    if(s->lock_surface)ext_session_lock_surface_v1_destroy(s->lock_surface);
    if(s->layer_surface)zwlr_layer_surface_v1_destroy(s->layer_surface);
    if(s->xdg_popup)xdg_popup_destroy(s->xdg_popup);
    if(s->xdg_toplevel)xdg_toplevel_destroy(s->xdg_toplevel);
    if(s->xdg_surface)xdg_surface_destroy(s->xdg_surface);
    if(s->fractional_scale)wp_fractional_scale_v1_destroy(s->fractional_scale);
    if(s->viewport)wp_viewport_destroy(s->viewport);
    if(s->surface)wl_surface_destroy(s->surface);
    if(w->display)wl_display_flush(w->display);
    free(s);
}

SHELL_WL_API void shell_wl_surface_damage(ShellWlSurface *s){if(s)s->dirty=true;}
static void shell_wl_surface_changed(ShellWlSurface *s){shell_wl_surface_apply(s);s->dirty=true;}
SHELL_WL_API void shell_wl_surface_set_size(ShellWlSurface *s,int width,int height){
    if(!s||(s->spec.width==width&&s->spec.height==height))return;
    s->spec.width=width;s->spec.height=height;
    if(s->xdg_toplevel){if(width>0)s->width=width;if(height>0)s->height=height;}
    shell_wl_surface_changed(s);
}
SHELL_WL_API void shell_wl_surface_set_exclusive_zone(ShellWlSurface *s,int zone){
    if(!s||s->spec.exclusive_zone==zone)return;
    s->spec.exclusive_zone=zone;shell_wl_surface_changed(s);
}
SHELL_WL_API void shell_wl_surface_set_margin(ShellWlSurface *s,int top,int right,int bottom,int left){
    if(!s)return;
    int margin[4]={top,right,bottom,left};
    if(!memcmp(margin,s->spec.margin,sizeof(margin)))return;
    memcpy(s->spec.margin,margin,sizeof(margin));shell_wl_surface_changed(s);
}
SHELL_WL_API void shell_wl_surface_set_keyboard(ShellWlSurface *s,uint32_t mode){
    if(!s||s->spec.keyboard==mode)return;
    s->spec.keyboard=mode;shell_wl_surface_changed(s);
}
SHELL_WL_API void shell_wl_surface_set_layer(ShellWlSurface *s,uint32_t layer){
    if(!s||s->spec.layer==layer)return;
    s->spec.layer=layer;shell_wl_surface_changed(s);
}
/* COUNT < 0: the whole surface takes input; 0: none does; else the RECTS (surface-local logical pixels). */
SHELL_WL_API void shell_wl_surface_set_input(ShellWlSurface *s,const Rect *rects,int count){
    if(!s)return;
    count=MIN(count,MS_WL_INPUT_RECTS);
    if(count==s->input_count&&(count<=0||!memcmp(rects,s->input,sizeof(*rects)*(size_t)count)))return;
    s->input_count=count;
    if(count>0)memcpy(s->input,rects,sizeof(*rects)*(size_t)count);
    s->input_changed=true;s->dirty=true;
}

/* A strip of the shared canvas for the frame being drawn: WIDTH x HEIGHT layout units shown at (X, Y) of the
   surface. Strips stack down the canvas with a gap for shadows; each starts on the ground. */
#include "surface_glass.h"
enum { SHELL_WL_STRIP_GAP=16 };
SHELL_WL_API Rect shell_wl_surface_strip(ShellWlSurface *s,int x,int y,int width,int height){
    width=CLAMP(width,0,CW);
    int top=s->strip_rows+SHELL_WL_STRIP_GAP;
    if(s->layout.count>=G_N_ELEMENTS(s->layout.groups)||top+height+SHELL_WL_STRIP_GAP>canvas_units(NH)||width<=0||height<=0)
        return (Rect){0,top,0,0};
    for(int y=nx(top-SHELL_WL_STRIP_GAP);y<MIN(NH,nx(top+height+SHELL_WL_STRIP_GAP));y++){
        canvas_span(shell_wl.surface_canvas+(size_t)y*NW,0,NW,BG,255);
        if(gg_mode)canvas_span(gg.under+(size_t)y*GG_STRIDE,0,NW,BG,255);
    }
    Rect source={0,top,width,height};
    s->layout.groups[s->layout.count++]=(ShellGroup){.source=source,.destination={x,y,width,height}};
    s->strip_rows=top+height;
    return source;
}

/* The surface's body with the material of the renderer's windows (shell_wl_desktop_frame): rounded by RADIUS
   logical pixels, translucent over the compositor's frost in Balanced and Maximum, solid in Minimal. */
SHELL_WL_API void shell_wl_surface_glass_body(ShellWlSurface *s,ShellWlBuffer *buffer,const ShellRasterGrid *grid,int radius){
    (void)s;
    const char *scene_glass=getenv("MAINLINE_SCENE_GLASS");
    bool frosted=ui_effects!=FX_OFF&&!(scene_glass&&!strcmp(scene_glass,"0"));
    uint32_t scale=(uint32_t)((uint64_t)buffer->width*SHELL_SCALE_DENOMINATOR/(uint64_t)MAX(1,grid->surface_width));
    shell_wl_desktop_frame(buffer,scale,false,true,false,frosted,radius);
}

/* The canvas strips of S into its buffer: 1:1 where the buffer's density is the canvas's, filtered otherwise. */
static void shell_wl_surface_compose(const ShellWlSurface *s,const uint32_t *canvas,ShellWlBuffer *b,const ShellRasterGrid *grid){
    if(!s->spec.ops->background){
        size_t count=(size_t)b->width*(size_t)b->height;
        for(size_t i=0;i<count;i++)b->pixels[i]=BG;
    }
    for(unsigned i=0;i<s->layout.count;i++){
        ShellGroup g=s->layout.groups[i];
        Rect d=layout_raster_box(grid,g.destination);
        int sx=nx(g.source.x),sy=nx(g.source.y),sw=nx(g.source.w),sh=nx(g.source.h);
        if(d.w<=0||d.h<=0||sw<=0||sh<=0)continue;
        int left=MAX(0,-d.x),right=MIN(d.w,b->width-d.x),top=MAX(0,-d.y),bottom=MIN(d.h,b->height-d.y);
        if(left>=right||top>=bottom)continue;
        if(d.w==sw&&d.h==sh){
            for(int y=top;y<bottom;y++)
                memcpy(b->pixels+(size_t)(d.y+y)*b->width+d.x+left,canvas+(size_t)(sy+y)*NW+sx+left,
                       (size_t)(right-left)*sizeof(uint32_t));
            continue;
        }
        for(int y=top;y<bottom;y++){
            ShellRasterSample row=layout_sample(y,sy,sh,d.h,sy,sy+sh-1);
            const uint32_t *upper=canvas+(size_t)row.low*NW,*lower=canvas+(size_t)row.high*NW;
            uint32_t *out=b->pixels+(size_t)(d.y+y)*b->width+d.x;
            for(int x=left;x<right;x++){
                ShellRasterSample col=layout_sample(x,sx,sw,d.w,sx,sx+sw-1);
                out[x]=layout_lerp(layout_lerp(upper[col.low],upper[col.high],col.weight),
                                   layout_lerp(lower[col.low],lower[col.high],col.weight),row.weight);
            }
        }
    }
}

/* Surface-local logical pixels to the canvas position (layout units) of S's strips. */
static bool shell_wl_surface_canvas_point(const ShellWlSurface *s,double x,double y,int *cx,int *cy){
    for(int n=(int)s->layout.count-1;n>=0;n--){
        ShellGroup g=s->layout.groups[n];Rect d=g.destination;
        if(x<d.x||y<d.y||x>=d.x+d.w||y>=d.y+d.h||d.w<=0||d.h<=0)continue;
        *cx=g.source.x+(int)((x-d.x)*g.source.w/d.w);
        *cy=g.source.y+(int)((y-d.y)*g.source.h/d.h);
        return true;
    }
    return false;
}
static int shell_wl_surface_hit(const ShellWlSurface *s,double x,double y){
    int cx,cy;
    if(!shell_wl_surface_canvas_point(s,x,y,&cx,&cy))return -1;
    for(int i=s->button_count-1;i>=0;i--)if(s->buttons[i].enabled&&inside(s->buttons[i].r,cx,cy))return i;
    return -1;
}
/* A button's rectangle on the surface (logical pixels), for accessibility. */
SHELL_WL_API bool shell_wl_surface_control(const ShellWlSurface *s,int index,Rect *out){
    if(index<0||index>=s->button_count)return false;
    return layout_control(&s->layout,s->buttons[index].r,out);
}

/* Draw S into the shared canvas with the renderer's widgets. The page keeps its own canvas, buttons and press. */
static Button shell_wl_saved_buttons[MAX_BUTTONS];
static char shell_wl_saved_labels[MAX_BUTTONS][sizeof(((App *)0)->accessible_labels[0])];
static bool shell_wl_surface_draw(ShellWlSurface *s,App *a){
    ShellWayland *w=&shell_wl;
    if(!w->surface_canvas){
        w->surface_canvas=malloc((size_t)NW*NH*sizeof(uint32_t));
        if(!w->surface_canvas)return false;
    }
    uint32_t *pixels=a->pixels;
    const uint32_t *icon_cover_pixels=glass_icon_cover.pixels;
    Rect icon_cover_box=glass_icon_cover.box;
    uint32_t icon_cover_tint=glass_icon_cover.tint;
    int count=a->button_count,focus=a->focus,pressed_action=a->pressed_action,mouse_x=a->mouse_x,mouse_y=a->mouse_y;
    bool pointer_down=a->pointer_down,mouse_shown=a->mouse_shown,clip_active=a->clip_active,dirty=a->dirty,gpu=gg_mode;
    bool symbols=optical_symbols;
    uint64_t pressed_at=a->pressed_at;Rect clip=a->clip;Rect pressed_rect=a->pressed_rect;
    int panes=gg_count;
    memcpy(shell_wl_saved_buttons,a->buttons,(size_t)count*sizeof(Button));
    memcpy(shell_wl_saved_labels,a->accessible_labels,(size_t)count*sizeof(a->accessible_labels[0]));

    a->pixels=w->surface_canvas;a->button_count=0;a->focus=-1;a->clip_active=false;gg_mode=false;optical_symbols=false;
    glass_icon_cover.pixels=NULL;
    a->pointer_down=s->pressed>=0&&s->pressed<s->button_count;
    a->pressed_action=a->pointer_down?s->buttons[s->pressed].action:0;
    a->pressed_rect=a->pointer_down?s->buttons[s->pressed].r:(Rect){0};
    a->pressed_at=s->pressed_at;
    int cx=0,cy=0;
    a->mouse_shown=s->pointer_inside&&shell_wl_surface_canvas_point(s,s->pointer_x,s->pointer_y,&cx,&cy);
    a->mouse_x=cx;a->mouse_y=cy;
    /* the strips of the last frame give the pointer's place in this one; the focus is drawn by index */
    if(s->focus>=0&&s->focus<s->button_count)a->focus=s->focus;
    /* Standalone modes own their optical ink and pane list. A surface embedded beside an App page
       leaves its retained GPU frame intact. All standalone surfaces reuse a single GLES context. */
    bool optics=shell_wl_mode&&!w->page.surface&&surface_glass_begin(a);
    uint32_t *saved_under=gg.under;
    for(;;){
        a->button_count=0;s->layout=(ShellLayout){0};s->strip_rows=0;
        if(optics){
            gg.under=surface_glass.under;gg_mode=true;gg_count=0;
            optical_begin(a->pixels);
        }
        surface_glass.icons.count=0;
        ml_glass_icon_recording=optics?&surface_glass.icons:NULL;
        mainline_optical_begin(s,a->now<s->optical_key_until?s->optical_key:(Rect){0});
        s->spec.ops->render(s,a);
        s->optics_animating=mainline_optical_end();
        ml_glass_icon_recording=NULL;
        if(!optics)break;
        shell_wl_glass_groups(&s->layout);
        bool ok=surface_glass_finish(a,MIN(NH,nx(s->strip_rows+SHELL_WL_STRIP_GAP)));
        optical_begin(NULL);gg_mode=false;gg.under=saved_under;
        if(ok)break;
        optics=false;  /* redo this surface with its CPU material, including its foreground */
        glass_icon_cover.pixels=NULL;
    }
    s->button_count=MIN(a->button_count,MS_WL_SURFACE_BUTTONS);
    memcpy(s->buttons,a->buttons,(size_t)s->button_count*sizeof(Button));
    for(int i=0;i<s->button_count;i++)copy(s->labels[i],sizeof(s->labels[i]),a->accessible_labels[i]);
    if(s->focus>=s->button_count)s->focus=-1;
    if(s->hover>=s->button_count)s->hover=-1;
    if(s->pressed>=s->button_count)s->pressed=-1;

    memcpy(a->buttons,shell_wl_saved_buttons,(size_t)count*sizeof(Button));
    memcpy(a->accessible_labels,shell_wl_saved_labels,(size_t)count*sizeof(a->accessible_labels[0]));
    a->pixels=pixels;a->button_count=count;a->focus=focus;a->pressed_action=pressed_action;a->mouse_x=mouse_x;a->mouse_y=mouse_y;
    a->pointer_down=pointer_down;a->mouse_shown=mouse_shown;a->clip_active=clip_active;a->clip=clip;a->dirty=dirty;
    a->pressed_at=pressed_at;a->pressed_rect=pressed_rect;gg_mode=gpu;gg_count=panes;optical_symbols=symbols;
    glass_icon_cover.pixels=icon_cover_pixels;
    glass_icon_cover.box=icon_cover_box;glass_icon_cover.tint=icon_cover_tint;
    return true;
}

static bool shell_wl_surface_present(ShellWlSurface *s,App *a){
    ShellWayland *w=&shell_wl;
    if(!shell_wl_surface_made(s)||!s->configured||!s->ready||s->frame||!s->dirty||s->closed)return true;
    ShellRasterGrid grid={.surface_width=s->width,.surface_height=s->height};
    (void)shell_wl_surface_raster(s,&grid.width,&grid.height);
    ShellWlBuffer *b=shell_wl_surface_buffer(s,grid.width,grid.height,!s->spec.opaque);
    if(!b)return errno==EAGAIN;
    if(s->spec.ops->background)s->spec.ops->background(s,a,b,&grid);
    if(s->spec.ops->render){
        if(!shell_wl_surface_draw(s,a))return false;
        shell_wl_surface_compose(s,w->surface_canvas,b,&grid);
    }
    if(s->spec.ops->finish)s->spec.ops->finish(s,a,b,&grid);
    else if(!s->spec.opaque)for(size_t i=0,n=(size_t)b->width*b->height;i<n;i++)b->pixels[i]|=0xff000000u;
    s->frame=wl_surface_frame(s->surface);wl_callback_add_listener(s->frame,&shell_wl_frame_listener,s);
    if(s->input_changed){
        if(s->input_count<0)wl_surface_set_input_region(s->surface,NULL);
        else{
            struct wl_region *region=wl_compositor_create_region(w->compositor);
            for(int i=0;i<s->input_count;i++)wl_region_add(region,s->input[i].x,s->input[i].y,s->input[i].w,s->input[i].h);
            wl_surface_set_input_region(s->surface,region);
            wl_region_destroy(region);
        }
        s->input_changed=false;
    }
    if(s->viewport)wp_viewport_set_destination(s->viewport,s->width,s->height);
    if(w->compositor_version>=3)wl_surface_set_buffer_scale(s->surface,s->viewport?1:s->scale);
    wl_surface_attach(s->surface,b->buffer,0,0);
    if(w->compositor_version>=4)wl_surface_damage_buffer(s->surface,0,0,b->width,b->height);
    else wl_surface_damage(s->surface,0,0,s->width,s->height);
    b->busy=true;s->ready=false;s->dirty=false;wl_surface_commit(s->surface);s->submitted++;
    return true;
}

/* -- input: the seat's events for a made surface --------------------------------------------------------------- */
static void shell_wl_surface_activate(ShellWlSurface *s,App *a,int index){
    if(index<0||index>=s->button_count||!s->buttons[index].enabled)return;
    int action=s->buttons[index].action;
    s->dirty=true;
    if(s->spec.ops->action)(void)s->spec.ops->action(s,a,action);
}
static void shell_wl_surface_pointer(ShellWlSurface *s,ShellWlPointerEvent event,double x,double y,uint32_t button){
    App *a=shell_wl.app;
    if(event!=SHELL_WL_AXIS){s->pointer_x=x;s->pointer_y=y;}
    if(s->spec.ops->pointer){
        if(s->spec.ops->render&&!s->spec.ops->background)s->dirty=true;
        if(s->spec.ops->pointer(s,a,event,x,y,button))return;
    }
    int hit=event==SHELL_WL_AXIS?s->hover:shell_wl_surface_hit(s,x,y);
    switch(event){
    case SHELL_WL_MOTION:
        s->pointer_inside=true;
        if(hit!=s->hover){s->hover=hit;s->dirty=true;}
        break;
    case SHELL_WL_PRESS:
        if(button&&button!=BTN_LEFT)break;
        s->pointer_inside=button!=0;s->hover=hit;s->pressed=hit;s->pressed_at=milliseconds();s->dirty=true;
        if(hit>=0){s->focus=-1;}
        break;
    case SHELL_WL_RELEASE:
        if(button&&button!=BTN_LEFT)break;
        {
            bool activate=hit>=0&&hit==s->pressed;
            s->pressed=-1;s->dirty=true;
            if(!button){s->pointer_inside=false;s->hover=-1;}
            /* An action can close and free its own surface. */
            if(activate)shell_wl_surface_activate(s,a,hit);
        }
        break;
    case SHELL_WL_LEAVE:case SHELL_WL_CANCEL:
        s->pointer_inside=false;s->hover=-1;s->pressed=-1;s->dirty=true;
        break;
    case SHELL_WL_AXIS:break;
    }
}
static void shell_wl_surface_key(ShellWlSurface *s,uint32_t raw_key,bool pressed){
    ShellWayland *w=&shell_wl;App *a=w->app;
    xkb_keysym_t symbol=w->keys?xkb_state_key_get_one_sym(w->keys,raw_key+8):XKB_KEY_NoSymbol;
    if(s->spec.ops->key){
        s->dirty=true;
        if(s->spec.ops->key(s,a,raw_key,symbol,pressed))return;
    }
    if(!pressed||!s->button_count)return;
    bool back=symbol==XKB_KEY_ISO_Left_Tab||symbol==XKB_KEY_Left||symbol==XKB_KEY_Up||
              (symbol==XKB_KEY_Tab&&(a->hw_mods&HW_SHIFT));
    if(symbol==XKB_KEY_Tab||symbol==XKB_KEY_ISO_Left_Tab||symbol==XKB_KEY_Left||symbol==XKB_KEY_Right||
       symbol==XKB_KEY_Up||symbol==XKB_KEY_Down){
        int step=back?-1:1,f=s->focus<0?(step<0?0:-1):s->focus;
        for(int n=0;n<s->button_count;n++){
            f=(f+step+s->button_count)%s->button_count;
            if(s->buttons[f].enabled){s->focus=f;break;}
        }
        desktop_focus_visible=true;s->dirty=true;
        return;
    }
    if((symbol==XKB_KEY_Return||symbol==XKB_KEY_KP_Enter||symbol==XKB_KEY_space)&&s->focus>=0&&s->focus<s->button_count){
        s->optical_key=s->buttons[s->focus].r;
        s->optical_key_until=milliseconds()+90u;
        shell_wl_surface_activate(s,a,s->focus);
    }
}

/* -- the loop's part -------------------------------------------------------------------------------------------- */
SHELL_WL_API void shell_wl_surfaces_tick(App *a){
    for(int n=0;n<MS_WL_SURFACES;n++){
        ShellWlSurface *s=shell_wl.surfaces[n];
        if(!s)continue;
        if(s->closed){
            bool end=s->spec.exit_on_close;
            if(s->spec.ops->closed)s->spec.ops->closed(s,a);
            if(end)shell_wl.closed=true;
            if(shell_wl.surfaces[n]==s)shell_wl_surface_destroy(s);
            continue;
        }
        if(s->optics_animating||a->now<s->optical_key_until)s->dirty=true;
        if(s->spec.ops->tick)s->spec.ops->tick(s,a);
    }
}
SHELL_WL_API bool shell_wl_surfaces_present(App *a){
    bool ok=true;
    for(int n=0;n<MS_WL_SURFACES;n++)if(shell_wl.surfaces[n])ok=shell_wl_surface_present(shell_wl.surfaces[n],a)&&ok;
    /* Deliver this batch together. A cold material render must not expose a partially painted desktop. */
    int rc=wl_display_flush(shell_wl.display);
    return ok&&(rc>=0||errno==EAGAIN);
}
SHELL_WL_API int shell_wl_surfaces_count(void){
    int count=0;
    for(int n=0;n<MS_WL_SURFACES;n++)count+=shell_wl.surfaces[n]!=NULL;
    return count;
}
SHELL_WL_API bool shell_wl_surfaces_busy(void){
    for(int n=0;n<MS_WL_SURFACES;n++){
        const ShellWlSurface *s=shell_wl.surfaces[n];
        if(s&&(s->pressed>=0||s->dirty||s->animating||s->optics_animating||shell_wl.app->now<s->optical_key_until))return true;
    }
    return false;
}
static void shell_wl_surfaces_close(void){
    for(int n=0;n<MS_WL_SURFACES;n++)if(shell_wl.surfaces[n])shell_wl_surface_destroy(shell_wl.surfaces[n]);
    surface_glass_close();
    free(shell_wl.surface_canvas);shell_wl.surface_canvas=NULL;
}
#endif

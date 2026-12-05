/* SPDX-License-Identifier: MIT
 * mainline-shell --lock: placeholder of direction C (ui/session_lock.h, ui/unlock_pam.c).
 *
 * It does NOT lock the session yet. It shows one overlay surface (mainline-lock) with a stand-in card and binds
 * ext_session_lock_manager_v1 (shell_wl.session_lock_manager) so the protocol's availability is known. Direction C
 * replaces lock_start: ext_session_lock_v1.lock, one ext_session_lock_surface_v1 per output (a made surface whose
 * role is the lock surface), the PAM helper through a descriptor; a failure never unlocks.
 */
#ifndef MAINLINE_SESSION_LOCK_H
#define MAINLINE_SESSION_LOCK_H

enum { LOCK_PLACEHOLDER_CLOSE=57000 };
static ShellWlSurface *lock_placeholder;

static void placeholder_card(App *a,Rect card,const char *title,const char *note,int close_action){
    desktop_settings_tile(a,(Rect){card.x+12,card.y+12,card.w-24,card.h-24},0,22,-1);
    desktop_settings_label(a,(Rect){card.x+32,card.y+20,card.w-120,30},DESKTOP_FONT_TITLE,1,TEXT,title);
    desktop_settings_label(a,(Rect){card.x+32,card.y+52,card.w-120,card.h-72},DESKTOP_FONT_SECONDARY,2,MUTED,note);
    Rect close={card.x+card.w-72,card.y+(card.h-44)/2,44,44};
    desktop_settings_tile(a,close,close_action,22,-1);
    icon(a,ICON_CLOSE,close.x+11,close.y+11,22,ORANGE);
    register_labeled_button(a,close,close_action,true,0,tr("Close"));
}
static void lock_placeholder_render(ShellWlSurface *s,App *a){
    int width=MIN(s->width,560),height=140;
    Rect strip=shell_wl_surface_strip(s,(s->width-width)/2,(s->height-height)/2,width,height);
    if(!strip.w)return;
    placeholder_card(a,strip,"Session lock",shell_wl.session_lock_manager?
                     "Placeholder (direction C). ext-session-lock-v1 is available.":
                     "Placeholder (direction C). ext-session-lock-v1 is unavailable.",LOCK_PLACEHOLDER_CLOSE);
}
static bool lock_placeholder_action(ShellWlSurface *s,App *a,int action){
    (void)a;
    if(action!=LOCK_PLACEHOLDER_CLOSE)return false;
    s->closed=true;return true;
}
static bool lock_placeholder_key(ShellWlSurface *s,App *a,uint32_t key,xkb_keysym_t symbol,bool pressed){
    (void)a;(void)key;
    if(symbol!=XKB_KEY_Escape)return false;
    if(pressed)s->closed=true;
    return true;
}
static const ShellWlSurfaceOps lock_placeholder_ops={.render=lock_placeholder_render,.action=lock_placeholder_action,.key=lock_placeholder_key};
static bool lock_start(App *a,const char *argument){
    (void)a;(void)argument;
    ShellWlSurfaceSpec spec={
        .role=SHELL_WL_LAYER,.name="mainline-lock",.title="Session lock",.layer=SHELL_WL_LAYER_OVERLAY,
        .anchor=SHELL_WL_ANCHOR_TOP|SHELL_WL_ANCHOR_BOTTOM|SHELL_WL_ANCHOR_LEFT|SHELL_WL_ANCHOR_RIGHT,
        .exclusive_zone=-1,.keyboard=SHELL_WL_KEYBOARD_EXCLUSIVE,.opaque=true,.exit_on_close=true,.ops=&lock_placeholder_ops,
    };
    lock_placeholder=shell_wl_surface_create(&spec);
    return lock_placeholder!=NULL;
}
static const ShellWlMode lock_mode={
    "--lock",NULL,"the session lock (placeholder: direction C)",lock_start,NULL,NULL,"Mainline Shell lock",
    SHELL_WL_BIND_SESSION_LOCK,
};
#endif

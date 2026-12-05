/* SPDX-License-Identifier: MIT
 * mainline-shell --banners: placeholder of direction B (notification banners, ui/notice_banner.h).
 *
 * One overlay surface (mainline-notification-banner, anchored top/right, input only on its card) with a stand-in
 * card. Direction B replaces it with the banners of the notification daemon's socket (mobile_notice_item), one
 * surface per shown banner, and removes Banner from shell/notifications.py.
 */
#ifndef MAINLINE_NOTICE_BANNER_H
#define MAINLINE_NOTICE_BANNER_H

enum { BANNER_PLACEHOLDER_CLOSE=57100, BANNER_WIDTH=380, BANNER_HEIGHT=112 };
static void banner_placeholder_render(ShellWlSurface *s,App *a){
    Rect strip=shell_wl_surface_strip(s,0,0,s->width,s->height);
    if(!strip.w)return;
    placeholder_card(a,strip,"Notification banner","Placeholder (direction B).",BANNER_PLACEHOLDER_CLOSE);
}
static bool banner_placeholder_action(ShellWlSurface *s,App *a,int action){
    (void)a;
    if(action!=BANNER_PLACEHOLDER_CLOSE)return false;
    s->closed=true;return true;
}
static void banner_placeholder_finish(ShellWlSurface *s,App *a,ShellWlBuffer *buffer,const ShellRasterGrid *grid){
    (void)a;shell_wl_surface_glass_body(s,buffer,grid,26);
}
static const ShellWlSurfaceOps banner_placeholder_ops={.render=banner_placeholder_render,.finish=banner_placeholder_finish,
                                                       .action=banner_placeholder_action};
static bool banners_start(App *a,const char *argument){
    (void)a;(void)argument;
    ShellWlSurfaceSpec spec={
        .role=SHELL_WL_LAYER,.name="mainline-notification-banner",.title="Notification banner",.layer=SHELL_WL_LAYER_OVERLAY,
        .anchor=SHELL_WL_ANCHOR_TOP|SHELL_WL_ANCHOR_RIGHT,.width=BANNER_WIDTH,.height=BANNER_HEIGHT,.margin={8,8,0,0},
        .keyboard=SHELL_WL_KEYBOARD_NONE,.exit_on_close=true,.ops=&banner_placeholder_ops,
    };
    return shell_wl_surface_create(&spec)!=NULL;
}
static const ShellWlMode banners_mode={
    "--banners",NULL,"notification banners (placeholder: direction B)",banners_start,NULL,NULL,"Mainline Shell notifications",0,
};
#endif

/* SPDX-License-Identifier: MIT */
#ifndef MAINLINE_WAYLAND_TOOLTIP_H
#define MAINLINE_WAYLAND_TOOLTIP_H

static struct {
    ShellWlSurface *surface;
    char label[192];
    char output[64];
    uint64_t since;
    int x,bottom;
} shell_tooltip;

static void shell_tooltip_close(void){
    if(shell_tooltip.surface)shell_wl_surface_destroy(shell_tooltip.surface);
    shell_tooltip.surface=NULL;
}

static void shell_tooltip_closed(ShellWlSurface *s,App *a){
    (void)s;(void)a;
    shell_tooltip.surface=NULL;
}

static void shell_tooltip_render(ShellWlSurface *s,App *a){
    Rect body=shell_wl_surface_strip(s,0,0,s->width,s->height);
    if(body.w<20)return;
    desktop_settings_tile(a,body,0,12,-1);
    DesktopText *layout=desktop_layout(shell_tooltip.label,DESKTOP_FONT_SECONDARY,body.w-20,1,nx(16),true);
    desktop_paint_layout(a,nx(body.x+10),nx(body.y+(body.h-16)/2),TEXT,layout);
}

static void shell_tooltip_finish(ShellWlSurface *s,App *a,ShellWlBuffer *b,const ShellRasterGrid *grid){
    (void)a;
    shell_wl_surface_glass_body(s,b,grid,12);
}

static const ShellWlSurfaceOps shell_tooltip_ops={
    .render=shell_tooltip_render,.finish=shell_tooltip_finish,.closed=shell_tooltip_closed,
};

static void shell_tooltip_update(App *a,const char *label,const char *output,int width,int x,int bottom,bool focus){
    if(!label||!label[0]||!output||!output[0]){
        shell_tooltip_close();
        shell_tooltip.label[0]=0;
        return;
    }
    if(strcmp(shell_tooltip.label,label)||strcmp(shell_tooltip.output,output)||
       shell_tooltip.x!=x||shell_tooltip.bottom!=bottom){
        shell_tooltip_close();
        copy(shell_tooltip.label,sizeof(shell_tooltip.label),label);
        copy(shell_tooltip.output,sizeof(shell_tooltip.output),output);
        shell_tooltip.x=x;shell_tooltip.bottom=bottom;shell_tooltip.since=a->now;
    }
    if(shell_tooltip.surface||(!focus&&a->now<shell_tooltip.since+480))return;
    int limit=MIN(width-24,300);
    if(limit<48)return;
    int body=CLAMP(canvas_units_ceil(desktop_single_line(label,DESKTOP_FONT_SECONDARY,limit-20)->measured)+20,48,limit);
    int left=CLAMP(x-body/2,12,width-body-12);
    ShellWlSurfaceSpec spec={.role=SHELL_WL_LAYER,.name="mainline-dock-tooltip",.title=tr("Dock tooltip"),
        .output=output,.layer=SHELL_WL_LAYER_OVERLAY,
        .anchor=SHELL_WL_ANCHOR_LEFT|SHELL_WL_ANCHOR_BOTTOM,.width=body,.height=30,.exclusive_zone=-1,
        .margin={0,0,bottom,left},.ops=&shell_tooltip_ops};
    shell_tooltip.surface=shell_wl_surface_create(&spec);
    if(shell_tooltip.surface)shell_wl_surface_set_input(shell_tooltip.surface,NULL,0);
}

#endif

/* SPDX-License-Identifier: MIT
 * Standalone Wayland surfaces share one in-process instance of the Recovery optical renderer.
 * It needs only the strips' rows. FRAME and ROOM have canvas pitch; the pane recorder writes
 * UNDER with Recovery's padded pitch. The resulting pixels go back to the canvas before composition.
 */
#ifndef MAINLINE_SURFACE_GLASS_H
#define MAINLINE_SURFACE_GLASS_H
#include "icon_glass_draw.h"

static void shell_wl_glass_groups(const ShellLayout *layout);
static struct {
    Gg gpu;
    GgIcons icons;
    uint32_t *under,*room;
    bool failed;
} surface_glass;

static void surface_glass_release_gpu(void){
    Gg *g=&surface_glass.gpu;
    gg_stop(g);
    if(g->gl_lib)dlclose(g->gl_lib);
    if(g->egl_lib)dlclose(g->egl_lib);
    *g=(Gg){0};
}
static void surface_glass_close(void){
    surface_glass_release_gpu();
    free(surface_glass.under);free(surface_glass.room);
    surface_glass.under=surface_glass.room=NULL;
    surface_glass.failed=false;
}
static bool surface_glass_fail(const char *reason){
    fprintf(stderr,"mainline-shell: surface glass: %s; using CPU material\n",reason);
    surface_glass_close();surface_glass.failed=true;
    return false;
}
static bool surface_glass_begin(const App *a){
    const char *gpu=getenv("MAINLINE_SHELL_GPU");
    if(ui_effects!=FX_MAX||!a->glass_gpu||fx_aero()||surface_glass.failed||(gpu&&!strcmp(gpu,"0")))
        return false;
    /* A strip can register a pane anywhere on the canvas. calloc reserves the address space;
       only rows actually drawn acquire backing pages. */
    if(!surface_glass.under)surface_glass.under=calloc(GG_STRIDE*(size_t)NH,sizeof(uint32_t));
    return surface_glass.under!=NULL||surface_glass_fail("insufficient canvas memory");
}
static bool surface_glass_finish(App *a,int rows){
    if((!gg_count&&!surface_glass.icons.count)||rows<=0)return true;
    Gg *g=&surface_glass.gpu;
    if(!g->started||g->h<rows){
        /* Keep the context for both the panel and dock. Round up so small layout changes reuse
           its textures and compiled shaders. Growth is limited to the current canvas height. */
        int height=MIN(NH,(rows+255)/256*256);
        surface_glass_release_gpu();
        if(!gg_start(g,NW,height))return surface_glass_fail(g->error);
        uint32_t *room=realloc(surface_glass.room,(size_t)NW*height*sizeof(*room));
        if(!room)return surface_glass_fail("insufficient optical input memory");
        surface_glass.room=room;
        fprintf(stderr,"mainline-shell: Recovery surface glass on %s (%dx%d)\n",g->renderer,NW,height);
    }
    for(int y=0;y<rows;y++)
        optical_room_row(surface_glass.room+(size_t)y*NW,a->pixels+(size_t)y*NW,y,0,NW);
    /* The shader can sample beyond the last strip. Never leave another surface in its inputs. */
    for(int y=rows;y<g->h;y++){
        canvas_span(a->pixels+(size_t)y*NW,0,NW,BG,255);
        canvas_span(surface_glass.room+(size_t)y*NW,0,NW,BG,255);
        canvas_span(surface_glass.under+(size_t)y*GG_STRIDE,0,NW,BG,255);
    }
    g->stride=NW;
    gg_upload(g,a->pixels,NULL,surface_glass.room);
    g->stride=(int)GG_STRIDE;
    gg_upload(g,NULL,surface_glass.under,NULL);
    g->stride=NW;g->out_rows=rows;
    gg_panes(g,gg.panes,gg_count,1.f/canvas_ratio);
    g->no_surface_reflections=!glass_mirror_wanted;
    if(surface_glass.icons.count&&!gg_mask_setup(g))
        return surface_glass_fail("cannot initialize GPU icon masks");
    GgLook material=gg_theme()->look;
    material.dispersion=glass_light.dispersion;
    gg_draw(g,&material,glass_live.azimuth,glass_live.height_exact,glass_live.power_exact);
    if(!ml_icon_glass_draw(g,&surface_glass.icons))return surface_glass_fail("GPU icon draw failed");
    if(!gg_out(g,a->pixels)||gg_glGetError()!=0)
        return surface_glass_fail("GLES draw or readback failed");
    return true;
}
#endif

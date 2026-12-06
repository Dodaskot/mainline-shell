/* SPDX-License-Identifier: MIT */
#ifndef MAINLINE_PROCEDURAL_ICONS_UI_H
#define MAINLINE_PROCEDURAL_ICONS_UI_H

static bool mainline_procedural_icon(App *a,const char *name,Rect box)
{
    if(mainline_record_glass_icon(a,name,box,255))return true;
    int size=nx(box.w),left=nx(box.x),top=nx(box.y);
    const MlIconGeometry *geometry=ml_icon_geometry(name,size);
    if(!geometry)return false;
    fx_over(a,box);
    Bounds clip=canvas_bounds(a);
    int stride=size+2*GG_MASK_GUTTER;
    for(int layer=0;layer<geometry->count;layer++){
        const MlIconLayer *ink=&geometry->layers[layer];
        for(int y=MAX(0,clip.y0-top);y<MIN(size,clip.y1-top);y++){
            uint32_t *row=a->pixels+(size_t)(top+y)*NW;
            const _Float16 *mask=ink->mask.pixels+2*((size_t)(y+GG_MASK_GUTTER)*stride+GG_MASK_GUTTER);
            for(int x=MAX(0,clip.x0-left);x<MIN(size,clip.x1-left);x++){
                unsigned alpha=(unsigned)lroundf(255.f*ink->opacity*mask[2*x+1]);
                row[left+x]=canvas_blend(row[left+x],ink->pigment,alpha);
            }
        }
    }
    return true;
}

static bool mainline_animation_icon(App *a,Rect box,int kind,bool selected)
{
    static const char *const modes[]={"zoom","blur","slide","fade","dissolve","off"};
    enum { SAMPLE_STEP_MS=25 };
    unsigned elapsed=ANIMATION_DEMO_MS;
    if(selected&&kind!=ANIM_OFF&&animation_demo_active(a))
        elapsed=(unsigned)MIN((uint64_t)ANIMATION_DEMO_MS,a->now-a->anim_demo_at);
    elapsed=(elapsed+SAMPLE_STEP_MS/2)/SAMPLE_STEP_MS*SAMPLE_STEP_MS;
    char name[GG_ICON_NAME];
    snprintf(name,sizeof(name),"animation-%s-%u",modes[kind],elapsed);
    return mainline_procedural_icon(a,name,box);
}

static void mainline_tab_counter_icon(App *a,Rect box)
{
    int edge=MIN(box.w,box.h)-4;
    Rect mark={box.x+(box.w-edge)/2,box.y+(box.h-edge)/2,edge,edge};
    Rect saved=ml_optical_hit;
    ml_optical_hit=box;
    (void)mainline_procedural_icon(a,"browser-tab-count",mark);
    ml_optical_hit=saved;
}

#endif

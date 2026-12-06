/* SPDX-License-Identifier: MIT */
#ifndef MAINLINE_DESKTOP_FIXED_INK_H
#define MAINLINE_DESKTOP_FIXED_INK_H

typedef struct {
    Rect box,clip;
    int font,lines,step;
    uint32_t color;
    bool strong,ceramic,centered;
    char text[PATH_LEN];
} FixedPageLabel;

/* Fixed desktop pages queue only visible or partially visible foreground. */
static FixedPageLabel fixed_labels[96];
static unsigned fixed_label_count;
static bool fixed_defer_ink;

typedef struct {
    Rect box,clip;
    int glyph;
    uint32_t color,cover;
    char image[PATH_LEN];
} FixedPageSymbol;

enum { FIXED_HOME_CAPTION=-20 };

static FixedPageSymbol fixed_symbols[96];
static unsigned fixed_symbol_count;

static bool desktop_fixed_queue_image(App *a,int glyph,int x,int y,int size,uint32_t color,const char *image)
{
    if(!fixed_defer_ink||fixed_symbol_count>=G_N_ELEMENTS(fixed_symbols))return false;
    Rect clip=a->clip_active?a->clip:(Rect){0,0,CW,CH};
    if(x>=clip.x+clip.w||x+size<=clip.x||y>=clip.y+clip.h||y+size<=clip.y)return true;
    Rect box={x,y,size,size};
    FixedPageSymbol *symbol=&fixed_symbols[fixed_symbol_count++];
    symbol->box=box;
    symbol->clip=clip;
    symbol->glyph=glyph;
    symbol->color=color;
    symbol->cover=glass_icon_cover_tint(a,box);
    copy(symbol->image,sizeof(symbol->image),image?image:"");
    return true;
}

static bool desktop_fixed_queue_symbol(App *a,int glyph,int x,int y,int size,uint32_t color)
{
    const char *name=glyph==FIXED_HOME_CAPTION?"home-grid-caption":
                     glyph==ICON_THEME?"appearance-cube":mainline_material_icon_name(glyph);
    if(mainline_record_glass_icon(a,name,(Rect){x,y,size,size},mainline_material_level(color)))
        return true;
    return desktop_fixed_queue_image(a,glyph,x,y,size,color,NULL);
}

static void desktop_fixed_label(App *a,Rect box,int font,int lines,int step,bool centered,uint32_t color,const char *s)
{
    if(fixed_defer_ink&&fixed_label_count<G_N_ELEMENTS(fixed_labels)&&box.w>0&&strlen(s)<PATH_LEN){
        Rect clip=a->clip_active?a->clip:(Rect){0,0,CW,CH};
        if(box.x>=clip.x+clip.w||box.x+box.w<=clip.x||box.y>=clip.y+clip.h||box.y+box.h<=clip.y)return;
        FixedPageLabel *label=&fixed_labels[fixed_label_count++];
        label->box=box;
        label->clip=clip;
        label->font=font;
        label->lines=lines;
        label->step=step;
        label->color=color;
        label->strong=desktop_text_strong;
        label->ceramic=mainline_material_ceramic(font);
        label->centered=centered;
        copy(label->text,sizeof(label->text),s);
        return;
    }
    DesktopText *layout=desktop_layout(s,font,box.w,lines,nx(step),centered);
    int top=box.y+(box.h-layout->lines*step)/2;
    desktop_paint_layout(a,nx(box.x),nx(top),color,layout);
}

static void desktop_settings_label(App *a,Rect box,int font,int lines,uint32_t color,const char *s){
    int step=font==DESKTOP_FONT_SECONDARY?16:font==DESKTOP_FONT_TITLE?21:font==DESKTOP_FONT_CAPTION?25:18;
    desktop_fixed_label(a,box,font,lines,step,false,color,s);
}

static DesktopText *desktop_fixed_paint_label(const FixedPageLabel *label,uint32_t *pixels,int pitch,
                                                Bounds clip,int x,int y,int width,int height,double scale)
{
    bool strong=desktop_text_strong_use(label->strong);
    DesktopText *item=desktop_layout_scaled(label->text,label->font,label->box.w,label->lines,
                                          (int)lround(label->step*scale),label->centered,scale);
    desktop_text_strong_use(strong);
    int top=y+(height-item->lines*item->spacing)/2;
    desktop_paint_raster_text(pixels,pitch,clip,x,top,width,label->color,item,label->ceramic);
    return item;
}

/* The standing page defers ink, but transition endpoints contain a complete canvas. */
static void desktop_fixed_snapshot_labels(uint32_t *pixels)
{
    for(unsigned i=0;i<fixed_label_count;i++){
        const FixedPageLabel *label=&fixed_labels[i];
        Rect box=label->box,clip=label->clip;
        Bounds bounds={MAX(0,nx(clip.x)),MAX(0,nx(clip.y)),MIN(NW,nx(clip.x+clip.w)),MIN(NH,nx(clip.y+clip.h))};
        desktop_fixed_paint_label(label,pixels,NW,bounds,nx(box.x),nx(box.y),nx(box.w),nx(box.h),canvas_unit);
    }
}

#endif

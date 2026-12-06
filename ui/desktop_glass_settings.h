/* SPDX-License-Identifier: MIT */
#ifndef MAINLINE_DESKTOP_GLASS_SETTINGS_H
#define MAINLINE_DESKTOP_GLASS_SETTINGS_H

/* Light and glass of the PC Settings window (reference 16): quality, the material on samples,
 * the light in 40 lp rows of − track +, three switches and Reset. */
enum {
    DESKTOP_GLASS_ROW_LP = DESKTOP_CONTROL_LP + 8,
    DESKTOP_GLASS_WIDE_LP = 480,
};

static bool desktop_glass_fixed(const App *a){
    return desktop_settings_window_fixed(a)&&a->screen==GLASS_SETTINGS;
}

static Rect desktop_glass_viewport(const App *a){
    return desktop_settings_column(desktop_settings_body(a),desktop_settings_page_width(a));
}

static void desktop_glass_label(App *a,Rect r,int inset,const char *label,uint32_t ink){
    r.x+=inset;r.w-=inset+8;
    desktop_settings_label(a,r,DESKTOP_FONT_BODY,1,ink,tr(label));
}

/* A choice of a group: the chosen one takes a tone and glows, the others stay clear glass. */
static void desktop_glass_option(App *a,Rect r,int id,const char *label,bool chosen,int tone,int offset){
    if(chosen)desktop_settings_glow(a,r,12,tone);
    desktop_settings_tile(a,r,id,12,chosen?tone:-1);
    DesktopText *layout=desktop_layout(tr(label),DESKTOP_FONT_BODY,-1,1,0,false);
    int text_w=(int)lround((double)layout->measured/nx(100)*100);
    int inset=MAX(8,(r.w-text_w)/2);
    desktop_glass_label(a,r,inset,label,TEXT);
    desktop_settings_control(a,r,id,true,label,offset);
}

static void desktop_glass_toggle(App *a,Rect row,int id,int glyph,const char *label,const char *detail,
                                 bool on,bool enabled,int offset){
    icon(a,glyph,row.x+12,row.y+9,22,enabled?ORANGE:MUTED);
    Rect title={row.x+46,row.y,row.w-116,detail?23:row.h};
    desktop_settings_label(a,title,DESKTOP_FONT_BODY,1,enabled?TEXT:MUTED,tr(label));
    if(detail){
        title.y+=20;title.h=20;
        desktop_settings_label(a,title,DESKTOP_FONT_SECONDARY,1,MUTED,tr(detail));
    }
    desktop_settings_switch(a,(Rect){row.x+row.w-58,row.y+8,46,24},on,enabled);
    desktop_settings_control(a,row,id,enabled,label,offset);
}

enum { APP_LENS_TITLE_HEIGHT=28, APP_LENS_OPTION_HEIGHT=82, APP_LENS_OPTION_GAP=8 };
static int app_lens_options_columns(int width){return width>=440?4:2;}
static int app_lens_options_height(int width){
    return APP_LENS_TITLE_HEIGHT+(APP_LENS_COUNT/app_lens_options_columns(width))*
           (APP_LENS_OPTION_HEIGHT+APP_LENS_OPTION_GAP);
}

static void app_lens_options(App *a,Rect area,int origin){
    static const char *const labels[]={"Square","Continuous corners","Circle","Symbol only"};
    int columns=app_lens_options_columns(area.w);
    int gap=APP_LENS_OPTION_GAP,width=(area.w-gap*(columns-1))/columns;
    desktop_settings_label(a,(Rect){area.x,area.y,area.w,APP_LENS_TITLE_HEIGHT},
                           DESKTOP_FONT_BODY,1,TEXT,tr("App icon shape"));
    for(int shape=0;shape<APP_LENS_COUNT;shape++){
        Rect key={area.x+(shape%columns)*(width+gap),
                  area.y+APP_LENS_TITLE_HEIGHT+(shape/columns)*(APP_LENS_OPTION_HEIGHT+gap),
                  width,APP_LENS_OPTION_HEIGHT};
        int id=D_APP_LENS+shape;
        desktop_settings_tile(a,key,id,14,mainline_app_lens_shape==shape?3:-1);
        mainline_app_lens(a,(Rect){key.x+(key.w-36)/2,key.y+5,36,36},shape);
        icon(a,ICON_BROWSER,key.x+(key.w-24)/2,key.y+11,24,ORANGE);
        desktop_settings_label(a,(Rect){key.x+6,key.y+41,key.w-12,key.h-41},
                               DESKTOP_FONT_SECONDARY,2,TEXT,tr(labels[shape]));
        desktop_settings_control(a,key,id,true,labels[shape],key.y-origin);
    }
}

static void render_desktop_glass_settings(App *a){
    Rect body=desktop_settings_page_begin(a,"Light and glass",ICON_LAYERS);
    Rect view=desktop_glass_viewport(a);
    const int gap=DESKTOP_GRID_GAP_LP,row_height=DESKTOP_CONTROL_LP,step=DESKTOP_GLASS_ROW_LP;
    bool wide=view.w>=DESKTOP_GLASS_WIDE_LP;
    int performance_height=wide?64:112,sample_height=wide?112:84;
    int adjust_height=MAINLINE_GLASS_LIGHT_CONTROLS*step+8,toggle_height=4*step+8;
    a->page_content=performance_height+sample_height+adjust_height+toggle_height+row_height+gap*5+8+
                    app_lens_options_height(view.w);
    a->page_scroll=MIN(a->page_scroll,page_max_scroll(a));
    int origin=view.y-(int)a->page_scroll,y=origin;
    Rect previous=a->clip;bool clipped=a->clip_active;
    desktop_settings_clip(a,body);

    Rect performance={view.x,y,view.w,performance_height};
    desktop_settings_tile(a,performance,0,16,-1);
    int text_width=wide?view.w-3*112-36:view.w-24;
    desktop_settings_label(a,(Rect){view.x+14,y+(wide?10:8),text_width,22},DESKTOP_FONT_BODY,1,TEXT,tr("Performance"));
    desktop_settings_label(a,(Rect){view.x+14,y+(wide?32:30),text_width,20},DESKTOP_FONT_SECONDARY,1,MUTED,
                           tr("Visual quality of light and glass"));
    int options_x=wide?view.x+view.w-12-(3*108+2*6):view.x+12,options_y=y+(wide?12:60);
    int option_width=wide?108:(view.w-24-2*6)/FX_COUNT;
    for(int i=0;i<FX_COUNT;i++)
        desktop_glass_option(a,(Rect){options_x+i*(option_width+6),options_y,option_width,row_height},
                             A_EFFECTS+i,effects_names[i],ui_effects==(unsigned)i,1,options_y-origin);

    y+=performance_height+gap;
    Rect sample={view.x,y,view.w,sample_height};
    desktop_settings_tile(a,sample,0,16,-1);
    /* The sample alone: the shell has one glass, and the «Realistic glass / Rainbow» choice that stood beside it
       is retired (2026-12-04, the owner: «outdated options»). */
    int tile_width=MIN(104,(view.w-24-16)/3),tile_h=wide?84:56;
    for(int n=0;n<3;n++)
        desktop_settings_tile(a,(Rect){sample.x+14+n*(tile_width+8),y+14,tile_width,tile_h},0,18,n);

    y+=sample_height+gap;
    Rect adjust={view.x,y,view.w,adjust_height};
    desktop_settings_tile(a,adjust,0,16,-1);
    static const char *titles[]={"Light direction","Light height","Light strength"};
    static const int glyphs[]={ICON_SUN,ICON_EXPAND,ICON_TORCH};
    bool changed=!a->glass_motion||!glass_mirror_wanted||!glass_refraction_wanted;
    for(int k=0;k<MAINLINE_GLASS_LIGHT_CONTROLS;k++){
        int row_y=y+4+k*step;
        if(k)line(a,view.x+12,row_y-4,view.x+view.w-12,row_y-4,1,LINE);
        int value=glass_setting(k);
        char amount[24];
        snprintf(amount,sizeof(amount),k<2?"%d°":"%d%%",value);
        int label_w=wide?MIN(190,view.w*36/100):view.w-24;
        if(wide)icon(a,glyphs[k],view.x+12,row_y+9,22,ORANGE);
        int lx=view.x+(wide?46:12);
        desktop_settings_label(a,(Rect){lx,row_y,label_w-(lx-view.x),23},DESKTOP_FONT_BODY,1,TEXT,tr(titles[k]));
        desktop_settings_label(a,(Rect){lx,row_y+20,label_w-(lx-view.x),20},DESKTOP_FONT_SECONDARY,1,MUTED,amount);
        Rect area={view.x+label_w+8,row_y,view.w-label_w-20,row_height};
        if(!wide){area.x=view.x+view.w/2;area.w=view.w/2-12;}
        desktop_settings_slider(a,area,D_GLASS_SLIDER+k,A_GLASS_DOWN+k,A_GLASS_UP+k,value,glass_ranges[k].low,
                                glass_ranges[k].high,glass_ranges[k].wraps,true,titles[k],titles[k],row_y-origin);
        changed|=value!=glass_ranges[k].initial;
    }

    y+=adjust_height+gap;
    Rect toggles={view.x,y,view.w,toggle_height};
    desktop_settings_tile(a,toggles,0,16,-1);
    bool gpu=desktop_gpu_available(),sensor=desktop_motion_present();
    DesktopSensorState motion=desktop_motion_state();
    const char *sensor_detail=!sensor?"Requires a motion sensor":
        motion==DESKTOP_SENSOR_BUSY?"Sensor busy: screen rotation only":
        motion==DESKTOP_SENSOR_LIVE||!a->glass_motion?"Tilt the phone: the light turns":"Waiting for sensor data";
    struct {int id,glyph;const char *name,*detail;bool on,enabled;} switches[]={
        {A_GLASS_MIRROR,ICON_LAYERS,"Reflection on the glass",NULL,glass_mirror_wanted,true},
        {A_GLASS_REFRACTION,ICON_IMAGE,"Refraction",NULL,glass_refraction_wanted,true},
        {A_GLASS_GPU,ICON_CPU,"Glass on the GPU",!gpu?"This build has no GPU renderer":
            gg.failed?"The GPU renderer failed: drawn by the CPU":NULL,gg.ready,gpu},
        {A_GLASS_MOTION,ICON_PHONE,"Light follows the phone",sensor_detail,a->glass_motion&&sensor,sensor},
    };
    for(unsigned n=0;n<G_N_ELEMENTS(switches);n++){
        Rect row={view.x,y+4+(int)n*step,view.w,row_height};
        if(n)line(a,view.x+12,row.y-4,view.x+view.w-12,row.y-4,1,LINE);
        desktop_glass_toggle(a,row,switches[n].id,switches[n].glyph,switches[n].name,switches[n].detail,
            switches[n].on,switches[n].enabled,row.y-origin);
    }
    y+=toggle_height+gap;
    Rect reset={view.x,y,view.w,row_height};
    desktop_settings_tile(a,reset,A_GLASS_RESET,14,changed?4:-1);
    DesktopText *layout=desktop_layout(tr("Reset light and glass"),DESKTOP_FONT_BODY,-1,1,0,false);
    int text_w=(int)lround((double)layout->measured/nx(100)*100);
    int start=reset.x+MAX(12,(reset.w-text_w-32)/2);
    icon(a,ICON_ROTATE,start,reset.y+9,22,changed?ORANGE:MUTED);
    desktop_settings_label(a,(Rect){start+32,reset.y,reset.x+reset.w-start-40,reset.h},DESKTOP_FONT_BODY,1,
                           changed?TEXT:MUTED,tr("Reset light and glass"));
    desktop_settings_control(a,reset,A_GLASS_RESET,changed,"Reset light and glass",reset.y-origin);
    app_lens_options(a,(Rect){view.x,y+row_height+gap,view.w,app_lens_options_height(view.w)},origin);
    a->clip=previous;a->clip_active=clipped;
    desktop_settings_scrollbar(a,view,a->page_scroll,a->page_content);
}
#endif

/* SPDX-License-Identifier: MIT */
#ifndef MAINLINE_MOBILE_GLASS_SETTINGS_H
#define MAINLINE_MOBILE_GLASS_SETTINGS_H

enum {
    MOBILE_GLASS_SAMPLE_LP = 156,
    MOBILE_GLASS_ADJUST_LP = 70,
    MOBILE_GLASS_SWITCH_LP = 60,
};

static bool mobile_glass_fixed(const App *a){
    return a->screen==GLASS_SETTINGS&&mobile_settings_leaf_fixed(a);
}
static bool mobile_glass_slider(int action){
    return action>=D_GLASS_SLIDER&&action<D_GLASS_SLIDER+MAINLINE_GLASS_LIGHT_CONTROLS;
}

static bool mobile_glass_set(App *a,int field,int value){
    int previous=glass_setting(field);
    glass_setting_set(field,value);
    if(glass_setting(field)!=previous){settings_changed(a);a->dirty=true;}
    return true;
}

static Rect mobile_glass_track(Rect hit){
    return (Rect){hit.x+10,hit.y+(hit.h-7)/2,hit.w-20,7};
}

/* A stationary tap or horizontal drag sets the light. Vertical movement belongs
 * to the page scroller and never edits a value while browsing the controls. */
static bool mobile_glass_slider_pointer(App *a,bool down,int x,int y){
    if(!a->pointer_down||!mobile_glass_fixed(a)||!mobile_glass_slider(a->pressed_action))return false;
    int dx=abs(x-a->scroll_start_x),dy=abs(y-a->scroll_start_y);
    if(a->scroll_touch){
        if(down&&(dx<=SWIPE_THRESHOLD||dy>=dx))return false;
        if(!down&&!inside(a->pressed_rect,x,y))return false;
        a->scroll_touch=false;
        a->scroll_surface=SCROLL_NONE;
    }
    int field=a->pressed_action-D_GLASS_SLIDER;
    Rect track=mobile_glass_track(a->pressed_rect);
    double fraction=(double)CLAMP(x-track.x,0,track.w)/track.w;
    int value=glass_ranges[field].low+(int)lround(fraction*(glass_ranges[field].high-glass_ranges[field].low));
    mobile_glass_set(a,field,value);
    if(!down){a->pressed_action=0;a->pointer_down=false;a->dirty=true;}
    return true;
}

static void mobile_glass_option(App *a,Rect row,int id,const char *label,bool selected,int tone,int font,int offset){
    desktop_settings_tile(a,row,id,16,selected?tone:-1);
    if(selected)mobile_state_glow(a,row,16,tone);
    mobile_home_label(a,(Rect){row.x+4,row.y,row.w-8,row.h},font,2,TEXT,tr(label),true);
    desktop_settings_control(a,row,id,true,label,offset);
}

/* The quality keys' widths in a row TOTAL wide, and the face their names are set in. Equal keys while every name
   fits one; in a narrow landscape column a long name takes the room a short one leaves («Вимк.» beside
   «Збалансовано»), and the smaller face before any word is broken in two (2026-12-04, the owner: «the text does
   not change in landscape»: it read «Збалансов-ано»). */
static int mobile_glass_option_widths(int total,int gap,int widths[FX_COUNT]){
    const int room=total-gap*(FX_COUNT-1),inset=12;
    static const int fonts[]={MOBILE_FONT_BODY,MOBILE_FONT_SECONDARY};
    for(unsigned f=0;f<G_N_ELEMENTS(fonts);f++){
        int need[FX_COUNT],sum=0,widest=0;
        for(int n=0;n<FX_COUNT;n++){
            int measured=desktop_layout(tr(effects_names[n]),fonts[f],-1,1,nx(mobile_label_step(fonts[f])),false)->measured;
            need[n]=(measured*100+nx(100)-1)/nx(100)+inset;
            sum+=need[n];widest=MAX(widest,need[n]);
        }
        if(widest<=room/FX_COUNT){
            for(int n=0;n<FX_COUNT;n++)widths[n]=room*(n+1)/FX_COUNT-room*n/FX_COUNT;
            return fonts[f];
        }
        if(sum<=room){
            int spare=room-sum;
            for(int n=0;n<FX_COUNT;n++)widths[n]=need[n]+spare*(n+1)/FX_COUNT-spare*n/FX_COUNT;
            return fonts[f];
        }
    }
    for(int n=0;n<FX_COUNT;n++)widths[n]=room*(n+1)/FX_COUNT-room*n/FX_COUNT;
    return MOBILE_FONT_SECONDARY;
}

static void mobile_glass_sample(App *a,Rect preview){
    int cx=preview.x+preview.w/2;
    int width=MIN(154,(preview.w-24)*5/9);
    Rect behind={cx-width+25,preview.y+14,width,96};
    Rect front={cx-25,preview.y+44,width,96};
    desktop_settings_tile(a,behind,0,21,2);
    desktop_settings_tile(a,front,0,22,3);
}

static void mobile_glass_adjusters(App *a,Rect card,Rect view){
    static const char *names[]={"Light direction","Light height","Light strength"};
    static const int glyphs[]={ICON_SUN,ICON_EXPAND,ICON_TORCH};
    desktop_settings_tile(a,card,0,17,3);
    for(int field=0;field<MAINLINE_GLASS_LIGHT_CONTROLS;field++){
        int y=card.y+field*MOBILE_GLASS_ADJUST_LP;
        if(y+MOBILE_GLASS_ADJUST_LP<=view.y||y>=view.y+view.h){
            desktop_settings_control(a,(Rect){card.x,y+22,card.w,MOBILE_CONTROL_LP},D_GLASS_SLIDER+field,true,
                                     names[field],y+22-view.y+(int)a->page_scroll);
            continue;
        }
        if(field)line(a,card.x+12,y,card.x+card.w-12,y,1,LINE);
        icon(a,glyphs[field],card.x+12,y+6,21,ORANGE);
        mobile_home_label(a,(Rect){card.x+42,y+2,card.w-104,28},MOBILE_FONT_BODY,1,TEXT,tr(names[field]),false);
        int level=glass_setting(field),low=glass_ranges[field].low,high=glass_ranges[field].high;
        char value[24];snprintf(value,sizeof(value),field<2?"%d°":"%d%%",level);
        mobile_home_label(a,(Rect){card.x+card.w-54,y+2,44,28},MOBILE_FONT_SECONDARY,1,MUTED,value,true);
        Rect hit={card.x+6,y+22,card.w-12,MOBILE_CONTROL_LP},track=mobile_glass_track(hit);
        int progress=(level-low)*track.w/(high-low);
        flat_fill(a,track,4,LINE);
        if(progress>0)flat_fill(a,(Rect){track.x,track.y,progress,track.h},4,ORANGE);
        vector_circle(a,track.x+progress,track.y+3,9,9,ui_theme->knob);
        desktop_settings_control(a,hit,D_GLASS_SLIDER+field,true,names[field],hit.y-view.y+(int)a->page_scroll);
    }
}

/* A switch's name and the note under it are whole in up to two lines each; the row grows for them. In a
   landscape column «Світло стежить за телефоном» ended in an ellipsis in its one line. */
enum { MOBILE_GLASS_SWITCH_TEXT_INSET = 45, MOBILE_GLASS_SWITCH_TEXT_OUTSET = 64 };
static int mobile_glass_switch_lines(const char *text,int font,int row_width){
    if(!text)return 0;
    int width=row_width-MOBILE_GLASS_SWITCH_TEXT_INSET-MOBILE_GLASS_SWITCH_TEXT_OUTSET;
    return desktop_layout(tr(text),font,width,2,nx(mobile_label_step(font)),false)->lines;
}
static int mobile_glass_switch_height(const char *name,const char *detail,int row_width){
    int lines=mobile_glass_switch_lines(name,MOBILE_FONT_BODY,row_width);
    int notes=mobile_glass_switch_lines(detail,MOBILE_FONT_SECONDARY,row_width);
    return MAX(MOBILE_GLASS_SWITCH_LP,8+20*lines+(notes?3+17*notes:0)+8);
}

static void mobile_glass_switch(App *a,Rect row,Rect view,int id,int glyph,int tone,const char *name,
                                const char *detail,bool on,bool enabled){
    desktop_settings_tile(a,row,id,17,tone);
    icon(a,glyph,row.x+12,row.y+(row.h-24)/2,24,enabled?ORANGE:MUTED);
    Rect toggle={row.x+row.w-60,row.y+(row.h-26)/2,47,26};
    int text_x=row.x+MOBILE_GLASS_SWITCH_TEXT_INSET,text_w=row.w-MOBILE_GLASS_SWITCH_TEXT_INSET-MOBILE_GLASS_SWITCH_TEXT_OUTSET;
    int lines=mobile_glass_switch_lines(name,MOBILE_FONT_BODY,row.w);
    int notes=mobile_glass_switch_lines(detail,MOBILE_FONT_SECONDARY,row.w);
    /* The name and its note as one block in the middle of the row. */
    int block=20*lines+(notes?3+17*notes:0),top=row.y+(row.h-block)/2;
    mobile_home_label(a,(Rect){text_x,detail?top:row.y,text_w,detail?20*lines:row.h},
                      MOBILE_FONT_BODY,2,enabled?TEXT:MUTED,tr(name),false);
    if(detail)mobile_home_label(a,(Rect){text_x,top+20*lines+3,text_w,17*notes},
                               MOBILE_FONT_SECONDARY,2,MUTED,tr(detail),false);
    flat_fill(a,toggle,13,on&&enabled?ORANGE:LINE);
    vector_circle(a,toggle.x+(on&&enabled?34:13),toggle.y+13,10,10,ui_theme->knob);
    desktop_settings_control(a,row,id,enabled,name,row.y-view.y+(int)a->page_scroll);
}

static void render_mobile_glass_settings(App *a){
    const int gap=MOBILE_GRID_GAP_LP,touch=MOBILE_CONTROL_LP;
    desktop_settings.focus_count=0;
    mobile_settings_caption(a,"Light and glass");
    Rect view=mobile_settings_leaf_viewport(a);
    bool columns=view.w>=594&&desktop_file_output_width>desktop_file_output_height;
    int left=columns?(view.w-gap)/2:view.w;
    int right=view.w-(columns?left+gap:0);
    /* Quality and the sample. The shell has one glass: the «Realistic glass / Rainbow» pair that stood under the
       sample is retired (2026-12-04, the owner: «outdated options»), with its "glass_style" in the settings. */
    int upper=touch+MOBILE_GLASS_SAMPLE_LP+gap;
    bool sensor=desktop_motion_present();
    DesktopSensorState state=desktop_motion_state();
    const char *motion=!sensor?"No motion sensor found":state==DESKTOP_SENSOR_BUSY?"Sensor busy: screen rotation only":
        state==DESKTOP_SENSOR_LIVE||!a->glass_motion?NULL:"Waiting for sensor data";
    bool gpu=desktop_gpu_available();
    const char *gpu_text=!gpu?"This build has no GPU renderer":gg.failed?"The GPU renderer failed: drawn by the CPU":NULL;
    const struct {int id,glyph,tone;const char *name,*detail;bool on,enabled;} switches[]={
        {A_GLASS_MIRROR,ICON_LAYERS,2,"Reflection on the glass",NULL,glass_mirror_wanted,true},
        {A_GLASS_REFRACTION,ICON_IMAGE,2,"Refraction",NULL,glass_refraction_wanted,true},
        {A_GLASS_MOTION,ICON_PHONE,3,"Light follows the phone",motion,a->glass_motion&&sensor,sensor},
        {A_GLASS_GPU,ICON_CPU,4,"Glass on the GPU",gpu_text,gg.ready,gpu},
    };
    int switch_heights[G_N_ELEMENTS(switches)],switches_height=0;
    for(unsigned n=0;n<G_N_ELEMENTS(switches);n++){
        switch_heights[n]=mobile_glass_switch_height(switches[n].name,switches[n].detail,right);
        switches_height+=switch_heights[n]+gap;
    }
    int lower=MAINLINE_GLASS_LIGHT_CONTROLS*MOBILE_GLASS_ADJUST_LP+gap+switches_height+touch+gap+
              app_lens_options_height(right);
    a->page_content=columns?MAX(upper,lower):upper+gap+lower;
    a->page_scroll=MIN(a->page_scroll,page_max_scroll(a));
    int y=view.y-(int)a->page_scroll;
    Rect saved=a->clip;bool clipped=a->clip_active;
    a->clip=view;a->clip_active=true;

    int option_x=view.x,option_widths[FX_COUNT];
    int option_font=mobile_glass_option_widths(left,gap,option_widths);
    for(int n=0;n<FX_COUNT;n++){
        mobile_glass_option(a,(Rect){option_x,y,option_widths[n],touch},A_EFFECTS+n,effects_names[n],
                            ui_effects==(unsigned)n,1,option_font,0);
        option_x+=option_widths[n]+gap;
    }
    mobile_glass_sample(a,(Rect){view.x,y+touch+gap,left,MOBILE_GLASS_SAMPLE_LP});

    int x=view.x+(columns?left+gap:0);
    if(!columns)y+=upper+gap;
    mobile_glass_adjusters(a,(Rect){x,y,right,MAINLINE_GLASS_LIGHT_CONTROLS*MOBILE_GLASS_ADJUST_LP},view);
    y+=MAINLINE_GLASS_LIGHT_CONTROLS*MOBILE_GLASS_ADJUST_LP+gap;
    Rect row={x,y,right,0};
    for(unsigned n=0;n<G_N_ELEMENTS(switches);n++){
        row.h=switch_heights[n];
        mobile_glass_switch(a,row,view,switches[n].id,switches[n].glyph,switches[n].tone,switches[n].name,
                            switches[n].detail,switches[n].on,switches[n].enabled);
        row.y+=row.h+gap;
    }
    row.h=touch;
    bool changed=!a->glass_motion||!glass_mirror_wanted||!glass_refraction_wanted;
    for(int field=0;field<MAINLINE_GLASS_LIGHT_CONTROLS;field++)changed|=glass_setting(field)!=glass_ranges[field].initial;
    desktop_settings_tile(a,row,A_GLASS_RESET,16,5);
    icon(a,ICON_ROTATE,row.x+12,row.y+12,24,changed?ORANGE:MUTED);
    mobile_home_label(a,(Rect){row.x+45,row.y,row.w-58,row.h},MOBILE_FONT_BODY,2,changed?TEXT:MUTED,
                      tr("Reset light and glass"),false);
    desktop_settings_control(a,row,A_GLASS_RESET,changed,"Reset light and glass",row.y-view.y+(int)a->page_scroll);
    app_lens_options(a,(Rect){x,row.y+row.h+gap,right,app_lens_options_height(right)},view.y-(int)a->page_scroll);
    a->clip=saved;a->clip_active=clipped;
    scroll_indicator(a,(Rect){view.x+view.w+3,view.y,3,view.h},a->page_scroll,a->page_content,ORANGE);
}

#endif

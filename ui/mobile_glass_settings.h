/* SPDX-License-Identifier: MIT */
#ifndef MAINLINE_MOBILE_GLASS_SETTINGS_H
#define MAINLINE_MOBILE_GLASS_SETTINGS_H

enum {
    MOBILE_GLASS_SAMPLE_LP = 156,
    MOBILE_GLASS_OPTION_LP = 52,
    MOBILE_GLASS_ADJUST_LP = 70,
    MOBILE_GLASS_SWITCH_LP = 60,
};

static bool mobile_glass_fixed(const App *a){
    return desktop_mobile_session&&a->screen==GLASS_SETTINGS&&!a->locked&&!a->qs.visible&&
        !a->mu.output_sheet&&!a->bt.pairing_kind&&!pip_shown(a)&&!task_shown(a)&&!w7_on()&&
        desktop_file_output_width>=320&&desktop_file_output_height>=320;
}

static Rect mobile_glass_viewport(const App *a){
    const int pad=MOBILE_PAGE_MARGIN_LP,top=mobile_settings_header_end();
    return (Rect){pad,top,mobile_home_width()-2*pad,MAX(0,mobile_display_bottom(a)-top-pad)};
}

static bool mobile_glass_slider(int action){
    return action>=D_GLASS_SLIDER&&action<D_GLASS_SLIDER+GLASS_SETTING_COUNT;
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

static void mobile_glass_option(App *a,Rect row,int id,const char *label,bool selected,int tone,int offset){
    desktop_settings_tile(a,row,id,16,selected?tone:-1);
    if(selected)tile_outline(a,row,16,1,ORANGE,135);
    mobile_home_label(a,(Rect){row.x+4,row.y,row.w-8,row.h},MOBILE_FONT_BODY,2,TEXT,tr(label),true);
    desktop_settings_control(a,row,id,true,label,offset);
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
    static const char *names[]={"Light direction","Light height","Light strength","Rainbow"};
    static const int glyphs[]={ICON_SUN,ICON_EXPAND,ICON_TORCH,ICON_TUNE};
    desktop_settings_tile(a,card,0,17,3);
    for(int field=0;field<GLASS_SETTING_COUNT;field++){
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

static void mobile_glass_switch(App *a,Rect row,Rect view,int id,int glyph,int tone,const char *name,
                                const char *detail,bool on,bool enabled){
    desktop_settings_tile(a,row,id,17,tone);
    icon(a,glyph,row.x+12,row.y+(row.h-24)/2,24,enabled?ORANGE:MUTED);
    Rect toggle={row.x+row.w-60,row.y+(row.h-26)/2,47,26};
    mobile_home_label(a,(Rect){row.x+45,row.y,toggle.x-row.x-49,detail?34:row.h},
                      MOBILE_FONT_BODY,detail?1:2,enabled?TEXT:MUTED,tr(name),false);
    if(detail)mobile_home_label(a,(Rect){row.x+45,row.y+29,toggle.x-row.x-49,26},
                               MOBILE_FONT_SECONDARY,1,MUTED,tr(detail),false);
    flat_fill(a,toggle,13,on&&enabled?ORANGE:LINE);
    vector_circle(a,toggle.x+(on&&enabled?34:13),toggle.y+13,10,10,ui_theme->knob);
    desktop_settings_control(a,row,id,enabled,name,row.y-view.y+(int)a->page_scroll);
}

static void render_mobile_glass_settings(App *a){
    const int gap=MOBILE_GRID_GAP_LP,touch=MOBILE_CONTROL_LP;
    desktop_settings.focus_count=0;
    mobile_settings_caption(a,"Light and glass");
    Rect view=mobile_glass_viewport(a);
    bool columns=view.w>=594&&desktop_file_output_width>desktop_file_output_height;
    int left=columns?(view.w-gap)/2:view.w;
    int right=view.w-(columns?left+gap:0);
    int upper=touch+MOBILE_GLASS_SAMPLE_LP+MOBILE_GLASS_OPTION_LP+2*gap;
    int lower=GLASS_SETTING_COUNT*MOBILE_GLASS_ADJUST_LP+3*MOBILE_GLASS_SWITCH_LP+touch+4*gap;
    a->page_content=columns?MAX(upper,lower):upper+gap+lower;
    a->page_scroll=MIN(a->page_scroll,page_max_scroll(a));
    int y=view.y-(int)a->page_scroll;
    Rect saved=a->clip;bool clipped=a->clip_active;
    a->clip=view;a->clip_active=true;

    int option_x=view.x;
    for(int n=0;n<FX_COUNT;n++){
        int width=(left-gap*(FX_COUNT-1))*(n+1)/FX_COUNT-(left-gap*(FX_COUNT-1))*n/FX_COUNT;
        mobile_glass_option(a,(Rect){option_x,y,width,touch},A_EFFECTS+n,effects_names[n],
                            ui_effects==(unsigned)n,1,0);
        option_x+=width+gap;
    }
    mobile_glass_sample(a,(Rect){view.x,y+touch+gap,left,MOBILE_GLASS_SAMPLE_LP});
    static const char *styles[]={"Realistic glass","Rainbow"};
    int style_y=y+touch+MOBILE_GLASS_SAMPLE_LP+2*gap,half=(left-gap)/2;
    for(int n=0;n<GLASS_STYLE_COUNT;n++){
        mobile_glass_option(a,(Rect){view.x+n*(half+gap),style_y,half,MOBILE_GLASS_OPTION_LP},
                            A_GLASS_STYLE+n,styles[n],glass_light.style==n,n?5:0,style_y-y);
    }

    int x=view.x+(columns?left+gap:0);
    if(!columns)y+=upper+gap;
    mobile_glass_adjusters(a,(Rect){x,y,right,GLASS_SETTING_COUNT*MOBILE_GLASS_ADJUST_LP},view);
    y+=GLASS_SETTING_COUNT*MOBILE_GLASS_ADJUST_LP+gap;
    Rect row={x,y,right,MOBILE_GLASS_SWITCH_LP};
    mobile_glass_switch(a,row,view,A_GLASS_MIRROR,ICON_LAYERS,2,"Reflection on the glass",NULL,glass_mirror_wanted,true);
    row.y+=row.h+gap;
    bool sensor=desktop_motion_present();
    DesktopSensorState state=desktop_motion_state();
    const char *motion=!sensor?"No motion sensor found":state==DESKTOP_SENSOR_BUSY?"Sensor busy: screen rotation only":
        state==DESKTOP_SENSOR_LIVE||!a->glass_motion?NULL:"Waiting for sensor data";
    mobile_glass_switch(a,row,view,A_GLASS_MOTION,ICON_PHONE,3,"Light follows the phone",motion,a->glass_motion&&sensor,sensor);
    row.y+=row.h+gap;
    bool gpu=desktop_gpu_available();
    const char *gpu_text=!gpu?"This build has no GPU renderer":gg.failed?"The GPU renderer failed: drawn by the CPU":NULL;
    mobile_glass_switch(a,row,view,A_GLASS_GPU,ICON_CPU,4,"Glass on the GPU",gpu_text,gg.ready,gpu);
    row.y+=row.h+gap;row.h=touch;
    bool changed=!a->glass_motion||!glass_mirror_wanted||glass_light.style!=GLASS_REAL;
    for(int field=0;field<GLASS_SETTING_COUNT;field++)changed|=glass_setting(field)!=glass_ranges[field].initial;
    desktop_settings_tile(a,row,A_GLASS_RESET,16,5);
    icon(a,ICON_ROTATE,row.x+12,row.y+12,24,changed?ORANGE:MUTED);
    mobile_home_label(a,(Rect){row.x+45,row.y,row.w-58,row.h},MOBILE_FONT_BODY,2,changed?TEXT:MUTED,
                      tr("Reset light and glass"),false);
    desktop_settings_control(a,row,A_GLASS_RESET,changed,"Reset light and glass",row.y-view.y+(int)a->page_scroll);
    a->clip=saved;a->clip_active=clipped;
    scroll_indicator(a,(Rect){view.x+view.w+3,view.y,3,view.h},a->page_scroll,a->page_content,ORANGE);
}

#endif

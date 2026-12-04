/* SPDX-License-Identifier: MIT */
#ifndef MAINLINE_MOBILE_PANEL_H
#define MAINLINE_MOBILE_PANEL_H

enum {
    MOBILE_PANEL_HEADER_LP=112, MOBILE_PANEL_RADIO_LP=84, MOBILE_PANEL_BRIGHTNESS_LP=66,
    MOBILE_PANEL_VOLUME_LP=98, MOBILE_PANEL_QUICK_LP=84, MOBILE_PANEL_MEDIA_LP=102,
};

static struct {int offset,origin;bool body_touch,dragging;} mobile_panel_scroll;

static bool mobile_panel_fixed(const App *a){
    return desktop_mobile_session&&a->qs.visible&&
        !a->tr.active&&!a->tr.armed&&!a->locked&&!a->soft_blanked&&!a->display_blanked&&
        !a->bt.pairing_kind&&!sound_overlay_active(a)&&desktop_file_output_width>=320&&
        desktop_file_output_height>=320;
}

static bool mobile_panel_side(void){
    return desktop_file_output_width>=600&&desktop_file_output_width>desktop_file_output_height;
}

static int mobile_panel_bottom(const App *a){
    return (mobile_panel_side()?mobile_home_height():mobile_home_nav_top(a))-MOBILE_GRID_GAP_LP;
}

static int mobile_panel_width(void){
    int canvas=mobile_home_width();
    return mobile_panel_side()?MAX(324,canvas*56/100):canvas-2*MOBILE_PAGE_MARGIN_LP;
}

static int mobile_panel_content_height(const App *a){
    if(desktop_panel_notices)
        return mobile_notices_list_height(mobile_panel_width()-2*MOBILE_GRID_GAP_LP,true)+MOBILE_NOTICE_TOOLS_LP;
    return MOBILE_PANEL_RADIO_LP+MOBILE_PANEL_BRIGHTNESS_LP+MOBILE_PANEL_VOLUME_LP+MOBILE_PANEL_QUICK_LP+
        3*MOBILE_GRID_GAP_LP+(a->media.playing?MOBILE_GRID_GAP_LP+MOBILE_PANEL_MEDIA_LP:0);
}

static int mobile_panel_height(const App *a){
    /* Portrait: one full page for both tabs, as the Panel reference draws it; a sheet that changed its height with
       the tab jumped and left the page above it bare. The landscape side sheet keeps its content's height. */
    if(desktop_panel_notices||!mobile_panel_side())return mobile_panel_bottom(a)-MOBILE_HOME_STATUS_HEIGHT;
    return MIN(MOBILE_PANEL_HEADER_LP+mobile_panel_content_height(a)+MOBILE_GRID_GAP_LP,
               mobile_panel_bottom(a)-MOBILE_HOME_STATUS_HEIGHT);
}

static Rect mobile_panel_bounds(const App *a){
    int canvas=mobile_home_width(),pad=MOBILE_PAGE_MARGIN_LP;
    int width=mobile_panel_width();
    int shown=MIN(mobile_panel_height(a),MAX(0,(int)lroundf(a->qs.height)));
    return (Rect){canvas-width-pad,mobile_panel_bottom(a)-shown,width,shown};
}

static int mobile_panel_top(const App *a){return mobile_panel_bounds(a).y;}

static Rect mobile_panel_body(const App *a){
    Rect r=mobile_panel_bounds(a);
    int gap=MOBILE_GRID_GAP_LP;
    return (Rect){r.x+gap,r.y+MOBILE_PANEL_HEADER_LP,r.w-2*gap,
                  MAX(0,r.h-MOBILE_PANEL_HEADER_LP-gap)};
}

static int mobile_panel_scroll_limit(const App *a){
    return MAX(0,mobile_panel_content_height(a)-mobile_panel_body(a).h);
}

static void mobile_panel_scroll_to(App *a,int offset){
    int scroll=CLAMP(offset,0,mobile_panel_scroll_limit(a));
    if(scroll!=mobile_panel_scroll.offset){mobile_panel_scroll.offset=scroll;a->dirty=true;}
}

static void mobile_panel_scroll_reset(void){mobile_panel_scroll.offset=0;mobile_panel_scroll.body_touch=false;}

static void mobile_panel_begin_touch(const App *a,int x,int y){
    mobile_panel_scroll.origin=mobile_panel_scroll.offset;
    mobile_panel_scroll.body_touch=mobile_panel_scroll_limit(a)>0&&inside(mobile_panel_body(a),x,y);
    mobile_panel_scroll.dragging=false;
}

static bool mobile_panel_scroll_drag(App *a,int x,int y){
    Shade *s=&a->qs;
    int distance=s->down_y-y;
    if(!mobile_panel_scroll.body_touch||s->dragging||s->slider)return false;
    if(!mobile_panel_scroll.dragging){
        int sideways=abs(x-s->down_x);
        if(sideways>QS_TAP_SLOP&&sideways>abs(distance)){
            mobile_panel_scroll.body_touch=false;
            return false;
        }
        if(abs(distance)<=QS_TAP_SLOP)return false;
        mobile_panel_scroll.dragging=true;
    }
    s->moved=true;s->press=0;a->pressed_action=0;
    mobile_panel_scroll_to(a,mobile_panel_scroll.origin+distance);
    return true;
}

static bool mobile_panel_wheel(App *a,int notches){
    if(!mobile_panel_fixed(a))return false;
    mobile_panel_scroll_to(a,mobile_panel_scroll.offset+notches*MOBILE_CONTROL_LP);
    return true;
}

static void mobile_panel_page(App *a,int direction){
    int page=MAX(MOBILE_CONTROL_LP,mobile_panel_body(a).h-MOBILE_CONTROL_LP);
    mobile_panel_scroll_to(a,mobile_panel_scroll.offset+direction*page);
}

static unsigned mobile_panel_slider_value(const App *a,int x){
    Rect body=mobile_panel_body(a);
    const int left=body.x+14,right=body.x+body.w-14;
    return (unsigned)((CLAMP(x,left,right)-left)*100+(right-left)/2)/(unsigned)(right-left);
}

static void mobile_panel_left_nav(App *a){
    if(!mobile_panel_side()){mobile_home_nav(a);return;}
    Rect sheet=mobile_panel_bounds(a);
    int left=MOBILE_PAGE_MARGIN_LP,width=MIN(152,sheet.x-left-MOBILE_GRID_GAP_LP);
    Rect bar={left,mobile_home_height()-231,width,215};
    desktop_settings_tile(a,bar,0,18,-1);
    static const int glyphs[]={ICON_HOME,ICON_LAYERS,ICON_OVERVIEW,ICON_TUNE};
    for(int n=0;n<TAB_COUNT;n++){
        Rect key={bar.x+5,bar.y+5+n*52,bar.w-10,MOBILE_CONTROL_LP};
        const char *label=desktop_tab_label(n);
        if(n==TAB_TOOLS)veil(a,key,12,ui_theme->tile_fill[3],140);
        icon(a,glyphs[n],key.x+8,key.y+12,MOBILE_ICON_LP,n==TAB_TOOLS?ORANGE:MUTED);
        mobile_home_label(a,(Rect){key.x+40,key.y,key.w-46,key.h},MOBILE_FONT_SECONDARY,1,TEXT,label,false);
        register_labeled_button(a,key,A_TAB+n,true,0,label);
    }
}

/* The shown tab is lavender glass that glows, its ink full; the other a plain glass key. The shown tab's pale tone
   read weaker than the white key beside it (2026-12-04). */
static void mobile_panel_tab(App *a,Rect tab,int id,const char *label,bool shown){
    desktop_settings_tile(a,tab,id,14,shown?3:-1);
    if(shown)mobile_state_glow(a,tab,14,3);
    mobile_home_label(a,(Rect){tab.x+6,tab.y,tab.w-12,tab.h},MOBILE_FONT_BODY,1,shown?TEXT:MUTED,label,true);
    register_labeled_button(a,tab,id,true,0,label);
}

static void mobile_panel_radio(App *a,Rect tile,int glyph,int toggle,int details,const char *label,
                               const char *detail,bool available,bool on,int tone){
    desktop_settings_tile(a,tile,toggle,18,tone);
    Rect open={tile.x,tile.y,tile.w-MOBILE_CONTROL_LP,tile.h};
    Rect key={open.x+open.w,tile.y+(tile.h-MOBILE_CONTROL_LP)/2,MOBILE_CONTROL_LP,MOBILE_CONTROL_LP};
    uint32_t ink=available?ORANGE:MUTED;
    icon(a,glyph,tile.x+10,tile.y+8,MOBILE_ICON_LP,ink);
    mobile_home_label(a,(Rect){tile.x+10,tile.y+32,tile.w-36,24},MOBILE_FONT_BODY,1,available?TEXT:MUTED,tr(label),false);
    mobile_home_label(a,(Rect){tile.x+10,tile.y+54,tile.w-19,25},MOBILE_FONT_SECONDARY,1,MUTED,detail,false);
    Rect track={key.x+3,tile.y+9,40,22};
    flat_fill(a,track,11,available&&on?ORANGE:LINE);
    vector_circle(a,track.x+(available&&on?28:12),track.y+11,8,8,available?ui_theme->knob:MUTED);
    /* A radio's text and details are separate from its switch, including the hit regions. */
    key.y=tile.y+3;
    register_labeled_button(a,open,details,available,0,tr(label));
    char name[144];
    snprintf(name,sizeof(name),"%s, %s",tr(label),available?tr(on?"On":"Off"):detail);
    register_labeled_button(a,key,toggle,available,0,name);
}

static void mobile_panel_slider(App *a,Rect row,int glyph,int id,const char *label,
                                unsigned percent,bool available,bool outputs,int tone){
    desktop_settings_tile(a,row,id,16,tone);
    const int touch=MOBILE_CONTROL_LP;
    icon(a,glyph,row.x+10,row.y+8,MOBILE_ICON_LP,available?ORANGE:MUTED);
    int value_right=row.x+row.w-(outputs?108:8);
    char value[24];
    if(available)snprintf(value,sizeof(value),"%u%%",percent);
    else copy(value,sizeof(value),"—");
    mobile_home_label(a,(Rect){row.x+42,row.y+3,value_right-row.x-90,35},MOBILE_FONT_BODY,1,
                      available?TEXT:MUTED,tr(label),false);
    mobile_home_label(a,(Rect){value_right-48,row.y+3,44,35},MOBILE_FONT_SECONDARY,1,MUTED,value,false);
    if(outputs){
        Rect output={row.x+row.w-102,row.y+2,98,touch};
        unsigned opacity=pressed(a,A_QS_OUTPUT)?230u:174u;
        if(pressed(a,A_QS_OUTPUT))mobile_touch_glow(a,output,14,tone,true);
        veil(a,output,14,PANEL2,opacity);
        /* a light rim, as on every glass control; the dark edge line read as an outline */
        if(ui_effects!=FX_OFF)glass_edge(a,output,14,1,0,0xffffffu,fx_light()?210u:90u,fx_light()?90u:30u);
        mobile_home_label(a,(Rect){output.x+6,output.y,output.w-12,output.h},MOBILE_FONT_SECONDARY,
                          1,available?TEXT:MUTED,tr("Outputs"),true);
        register_labeled_button(a,output,A_QS_OUTPUT,available,0,tr("Outputs"));
    }
    int left=row.x+14,right=row.x+row.w-14,center=row.y+row.h-18;
    int cursor=left+(right-left)*(int)MIN(percent,100u)/100;
    flat_fill(a,(Rect){left,center-3,right-left,6},3,LINE);
    if(available){
        if(cursor>left)flat_fill(a,(Rect){left,center-3,cursor-left,6},3,ORANGE);
        vector_circle(a,cursor,center,8,8,ui_theme->knob);
    }
    register_labeled_button(a,(Rect){row.x,row.y+row.h-touch,row.w,touch},id,available,0,tr(label));
}

static void mobile_panel_quick(App *a,Rect body,int y){
    int gap=MOBILE_GRID_GAP_LP;
    const struct {const char *name;int id,glyph,tone;bool available,on,has_state;} quick[]={
        {"Do not disturb",NOTICE_DND,ICON_MUTE,0,notices.ready,notices.dnd,true},
        {"Rotation",D_ROTATION,ICON_ROTATE,2,controls.rotation_available,controls.rotation_enabled,true},
        {"Keyboard",D_PANEL_KEYBOARD,ICON_KEYBOARD,5,desktop_system_keyboard_available(),false,false},
    };
    int w=(body.w-2*gap)/3;
    for(unsigned n=0;n<G_N_ELEMENTS(quick);n++){
        Rect key={body.x+(int)n*(w+gap),y,w,MOBILE_PANEL_QUICK_LP};
        bool available=quick[n].available;
        desktop_settings_tile(a,key,quick[n].id,16,quick[n].tone);
        if(quick[n].on)mobile_state_glow(a,key,16,quick[n].tone);
        icon(a,quick[n].glyph,key.x+(key.w-MOBILE_ICON_LP)/2,key.y+5,MOBILE_ICON_LP,available?ORANGE:MUTED);
        mobile_home_label(a,(Rect){key.x+5,key.y+25,key.w-10,36},MOBILE_FONT_SECONDARY,2,
                          available?TEXT:MUTED,tr(quick[n].name),true);
        const char *state=available?(quick[n].has_state?tr(quick[n].on?"On":"Off"):NULL):tr("Unavailable");
        char name[112];
        if(state){
            mobile_home_label(a,(Rect){key.x+5,key.y+60,key.w-10,20},MOBILE_FONT_SECONDARY,1,MUTED,state,true);
            snprintf(name,sizeof(name),"%s, %s",tr(quick[n].name),state);
        }
        register_labeled_button(a,key,quick[n].id,available,0,state?name:tr(quick[n].name));
    }
}

static void mobile_panel_media(App *a,Rect row){
    desktop_settings_tile(a,row,0,16,3);
    icon(a,ICON_MUSIC,row.x+12,row.y+12,MOBILE_ICON_LP,ORANGE);
    mobile_home_label(a,(Rect){row.x+48,row.y+4,row.w-60,40},MOBILE_FONT_BODY,1,TEXT,a->media.title,false);
    register_labeled_button(a,(Rect){row.x+4,row.y+2,row.w-8,MOBILE_CONTROL_LP},A_QS_MEDIA_OPEN,
        desktop_media_allowed(a,A_QS_MEDIA_OPEN),0,a->media.title);
    static const int actions[]={A_QS_MEDIA_PREV,A_QS_MEDIA_PLAY,A_QS_MEDIA_NEXT};
    static const int icons[]={ICON_PREV,ICON_PAUSE,ICON_NEXT};
    static const char *const labels[]={"Previous","Pause","Next"};
    for(int i=0;i<3;i++){
        int x=row.x+row.w/2+(i-1)*60-MOBILE_CONTROL_LP/2;
        mobile_home_button(a,(Rect){x,row.y+50,MOBILE_CONTROL_LP,MOBILE_CONTROL_LP},
                           actions[i],icons[i],tr(labels[i]),desktop_media_allowed(a,actions[i]));
    }
}

static void render_mobile_panel(App *a){
    backdrop_again(a,(Rect){0,0,CW,CH});
    char clock[24],date[128];
    clock_text(a,clock,sizeof(clock),date,sizeof(date));
    mobile_home_status(a,clock);
    Rect sheet=mobile_panel_bounds(a),body=mobile_panel_body(a);
    if(sheet.h>0){
        a->clip=sheet;a->clip_active=true;
        Rect material=sheet;material.h=mobile_panel_height(a);
        /* The sheet is the root beneath the raised cards. Inlaid buttons are
           composed in the same pass, so an inlaid sheet would cover its children. */
        if(ui_effects==FX_OFF)flat_fill(a,material,20,PANEL);
        else glass_surface(a,material,20,false);
        flat_fill(a,(Rect){sheet.x+sheet.w/2-20,sheet.y+5,40,3},2,MUTED);
        mobile_home_label(a,(Rect){sheet.x+12,sheet.y+9,sheet.w-130,48},MOBILE_HOME_TITLE_FONT,1,TEXT,
                          desktop_tab_label(TAB_TOOLS),false);
        const int touch=MOBILE_CONTROL_LP;
        Rect close={sheet.x+sheet.w-touch-8,sheet.y+9,touch,touch};
        mobile_home_button(a,(Rect){close.x-touch-6,close.y,touch,touch},A_QS_GEAR,ICON_TUNE,tr("Settings"),true);
        mobile_home_button(a,close,A_NAV_BACK,ICON_CLOSE,tr("Close"),true);
        int tab_width=(sheet.w-30)/2;
        Rect tab={sheet.x+12,sheet.y+60,tab_width,MOBILE_CONTROL_LP};
        mobile_panel_tab(a,tab,D_PANEL_CONTROLS,tr("Controls"),!desktop_panel_notices);
        tab.x+=tab.w+6;
        mobile_panel_tab(a,tab,D_PANEL_NOTICES,tr("Notifications"),desktop_panel_notices);
        a->clip_active=false;
    }
    mobile_panel_scroll_to(a,mobile_panel_scroll.offset);
    if(desktop_panel_notices)mobile_notices_shade(a,body,mobile_panel_scroll.offset);
    else if(body.h>0){
        int gap=MOBILE_GRID_GAP_LP,half=(body.w-gap)/2;
        int y=body.y-mobile_panel_scroll.offset;
        a->clip=body;a->clip_active=true;
        const char *wifi=!a->wifi_available?tr(controls.android_preview?"Managed in Android":"Unavailable"):
            (a->wifi_connected&&a->wifi_ssid[0]?a->wifi_ssid:tr(a->wifi_on?"Not connected":"Off"));
        char bluetooth[128];bt_tile_status(a,bluetooth,sizeof(bluetooth));
        mobile_panel_radio(a,(Rect){body.x,y,half,MOBILE_PANEL_RADIO_LP},ICON_WIFI,A_QS_WIFI,A_WIFI,"Wi-Fi",
                           wifi,controls.wifi_hardware,a->wifi_on,0);
        mobile_panel_radio(a,(Rect){body.x+half+gap,y,body.w-half-gap,MOBILE_PANEL_RADIO_LP},ICON_BLUETOOTH,
                           A_QS_BT,A_BLUETOOTH,"Bluetooth",
                           a->bt.available?bluetooth:tr(controls.android_preview?"Managed in Android":"Unavailable"),
                           a->bt.available&&controls.adapter[0],a->bt.powered,3);
        y+=MOBILE_PANEL_RADIO_LP+gap;
        mobile_panel_slider(a,(Rect){body.x,y,body.w,MOBILE_PANEL_BRIGHTNESS_LP},ICON_SUN,A_QS_BRIGHTNESS,
                            "Brightness",display_shown_percent(a),display_slider_ready(a),false,1);
        y+=MOBILE_PANEL_BRIGHTNESS_LP+gap;
        mobile_panel_slider(a,(Rect){body.x,y,body.w,MOBILE_PANEL_VOLUME_LP},controls.muted?ICON_MUTE:ICON_SPEAKER,
                            A_QS_VOLUME,sound_volume_label(),(unsigned)a->sound_volume,a->sound_available,true,2);
        y+=MOBILE_PANEL_VOLUME_LP+gap;
        mobile_panel_quick(a,body,y);
        y+=MOBILE_PANEL_QUICK_LP+gap;
        if(a->media.playing)mobile_panel_media(a,(Rect){body.x,y,body.w,MOBILE_PANEL_MEDIA_LP});
        a->clip_active=false;
        scroll_indicator(a,(Rect){body.x+body.w+4,body.y,3,body.h},mobile_panel_scroll.offset,
                         mobile_panel_content_height(a),ORANGE);
    }
    mobile_panel_left_nav(a);
}

#endif

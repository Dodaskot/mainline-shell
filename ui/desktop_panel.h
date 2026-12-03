/* SPDX-License-Identifier: MIT */
#ifndef MAINLINE_DESKTOP_PANEL_H
#define MAINLINE_DESKTOP_PANEL_H

static void panel_control_icon(App *a, Rect box, int glyph, int action, const char *label) {
    surface(a, box, 24, PANEL, action);
    icon(a, glyph, box.x+(box.w-36)/2, box.y+(box.h-36)/2, 36, TEXT);
    register_labeled_button(a, box, action, true, 0, tr(label));
}

static void panel_radio(App *a, int y, const char *name, const char *status, int icon_id,
                        int toggle, int details, bool available, bool enabled) {
    Rect link = {28,y,489,90};
    icon(a, icon_id, 48, y+23, 42, available ? ORANGE : MUTED);
    text(a, 108, y+11, 1, TEXT, name);
    raw_text(true);
    ellipsis(a, 110, y+54, 350, 0, MUTED, status);
    raw_text(false);
    if (available) icon(a, ICON_CHEVRON, 468, y+29, 29, MUTED);
    register_labeled_button(a, link, details, available, 0, tr(name));
    Rect hit = {528,y,160,90};
    Rect track = {556,y+24,104,42};
    bool on = available && enabled;
    /* The track is drawn on the radio group's optical surface. A second
       refracting pane here would overwrite the group's shared backing. */
    if (gg_mode && gg_modern()) {
        if (on) accent_fill(a, track, 21, false);
        else glass_button(a, track, 21);
    } else rounded(a, track, 21, on?ORANGE:PANEL2);
    bool previous_symbols=optical_symbols;
    optical_symbols=true;
    vector_circle(a, enabled?635:580, y+45, 16, 16, available?ui_theme->knob:MUTED);
    optical_symbols=previous_symbols;
    const char *state = tr(enabled?"On":"Off");
    char label[144];
    snprintf(label, sizeof(label), "%s, %s", tr(name), available?state:status);
    register_labeled_button(a, hit, toggle, available, 0, label);
}

static void panel_slider(App *a, int y, const char *name, int glyph, unsigned int percent,
                         bool available, int action, bool outputs) {
    Rect box = {28,y,664,124};
    rounded(a, box, 26, PANEL);
    icon(a, glyph, 48, y+14, 38, available?ORANGE:MUTED);
    text(a, 104, y+17, 1, TEXT, name);
    char value[24];
    if (available) snprintf(value, sizeof(value), "%u%%", percent);
    else copy(value, sizeof(value), "—");
    text(a, outputs?406:664-text_width(value,0), y+23, 0, MUTED, value);
    if (outputs) button(a, (Rect){500,y+8,174,55}, "Outputs", A_QS_OUTPUT, available, false, 0);
    qs_slider(a, box, percent, available, action);
}

#include "mobile_panel.h"

static int desktop_panel_height(const App *a) {
    if(mobile_panel_fixed(a))return mobile_panel_height(a);
    if (desktop_panel_notices) return 1030;
    bool quick=notices.ready||controls.rotation_available||desktop_system_keyboard_available();
    return 690+(quick?90:0)+(a->media.playing?116:0);
}

static void panel_controls(App *a, int y) {
    Rect radios = {28,y,664,180};
    desktop_tile_surface(a, radios, 26, 0);
    glass_close_inlay(a, radios, (Rect){0});
    const char *wifi = !a->wifi_available
        ? tr(controls.android_preview?"Managed in Android":"Unavailable")
        : (a->wifi_connected&&a->wifi_ssid[0]?a->wifi_ssid:tr(a->wifi_on?"Not connected":"Off"));
    panel_radio(a,y,"Wi-Fi",wifi,ICON_WIFI,A_QS_WIFI,A_WIFI,controls.wifi_hardware,a->wifi_on);
    rectangle(a,(Rect){48,y+89,624,1},LINE);
    char bt[128];
    bt_tile_status(a,bt,sizeof(bt));
    const char *bluetooth = a->bt.available?bt:tr(controls.android_preview?"Managed in Android":"Unavailable");
    panel_radio(a,y+90,"Bluetooth",bluetooth,ICON_BLUETOOTH,A_QS_BT,A_BLUETOOTH,
                a->bt.available&&controls.adapter[0],a->bt.powered);
    y += 196;
    const struct { const char *label; int action; bool available, active; } quick[]={
        {"Do not disturb",NOTICE_DND,notices.ready,notices.dnd},
        {"Rotation",D_ROTATION,controls.rotation_available,controls.rotation_enabled},
        {"Keyboard",D_PANEL_KEYBOARD,desktop_system_keyboard_available(),false},
    };
    int buttons=0;
    for(unsigned n=0;n<sizeof(quick)/sizeof(*quick);++n)buttons+=quick[n].available;
    if(buttons){
        int width=(664-16*(buttons-1))/buttons,x=28;
        for(unsigned n=0;n<sizeof(quick)/sizeof(*quick);++n){
            if(!quick[n].available)continue;
            button(a,(Rect){x,y,width,74},quick[n].label,quick[n].action,true,quick[n].active,0);
            x+=width+16;
        }
        y+=90;
    }
    panel_slider(a,y,"Brightness",ICON_SUN,display_shown_percent(a),display_slider_ready(a),A_QS_BRIGHTNESS,false);
    y += 140;
    panel_slider(a,y,sound_volume_label(),controls.muted?ICON_MUTE:ICON_SPEAKER,
                 (unsigned)a->sound_volume,a->sound_available,A_QS_VOLUME,true);
    if (a->media.playing) desktop_home_media(a,y+140);
}

static void panel_notifications(App *a, int y) {
    if (!notices.ready) {
        wrapped(a,40,y+20,640,1,MUTED,"Notification history requires the dedicated session service",3);
        return;
    }
    DesktopNotice *detail = notice_detail();
    if (detail) {
        raw_text(true);
        ellipsis(a,44,y+10,632,0,ORANGE,detail->app);
        wrapped(a,44,y+50,632,1,TEXT,detail->summary,3);
        wrapped(a,44,y+174,632,0,TEXT,detail->body,8);
        for (int i=0;i<detail->action_count;i++)
            button(a,(Rect){28+(i%2)*344,y+474+(i/2)*68,320,64},detail->actions[i],NOTICE_INVOKE+i,true,false,0);
        raw_text(false);
        button(a,(Rect){28,y+690,320,76},"History",NOTICE_LIST,true,false,0);
        button(a,(Rect){372,y+690,320,76},"Remove",NOTICE_REMOVE,true,false,0);
        return;
    }
    button(a,(Rect){28,y,212,74},"Do not disturb",NOTICE_DND,true,notices.dnd,0);
    button(a,(Rect){254,y,212,74},"History",D_NOTIFICATIONS,true,false,0);
    button(a,(Rect){480,y,212,74},"Clear history",NOTICE_CLEAR,notices.total>0,false,0);
    y+=88;
    for (int i=0;i<notices.count;i++){
        DesktopNotice *row=&notices.rows[i];
        Rect box={28,y,664,130};
        desktop_tile_surface(a,box,23,NOTICE_ROW+i);
        glass_close_inlay(a,box,(Rect){0});
        raw_text(true);
        ellipsis(a,50,y+12,410,0,ORANGE,row->app);
        ellipsis(a,470,y+12,200,0,MUTED,row->time);
        ellipsis(a,50,y+45,620,1,TEXT,row->summary);
        ellipsis(a,50,y+86,620,0,MUTED,row->body);
        raw_text(false);
        register_labeled_button(a,box,NOTICE_ROW+i,true,0,row->summary);
        y+=142;
    }
    if (!notices.total) text(a,42,y+32,1,MUTED,"No notifications");
    else {
        button(a,(Rect){28,y,320,74},"Previous",NOTICE_PREVIOUS,notices.page>0,false,0);
        button(a,(Rect){372,y,320,74},"Next",NOTICE_NEXT,(notices.page+1)*NOTICE_PAGE_SIZE<notices.total,false,0);
    }
}

static bool desktop_panel_landscape(const App *a,int width,int height){
    return desktop_mobile_session&&a->qs.visible&&width>=600&&height>=240&&width>height&&
           !a->tr.active&&!a->tr.armed&&!a->locked&&!a->soft_blanked&&!a->display_blanked&&
           !a->bt.pairing_kind&&!sound_overlay_active(a);
}

static void render_desktop_shade(App *a) {
    if(mobile_panel_fixed(a)){render_mobile_panel(a);return;}
    int bottom=tab_top(a)-12, height=(int)a->qs.height, top=bottom-height;
    bool landscape=desktop_panel_landscape(a,desktop_file_output_width,desktop_file_output_height);
    if(landscape)
        backdrop_again(a,(Rect){0,0,CW,CH});
    else{
        memcpy(a->pixels,a->qs.backdrop,(size_t)NW*NH*sizeof(uint32_t));
        veil(a,(Rect){0,0,CW,CH},0,BG,130);
    }
    status_row(a);
    if (height<1) return;
    a->clip_active=true;
    a->clip=(Rect){0,top,CW,height};
    Rect sheet={10,top,CW-20,qs_compact_height(a)};
    shell_glass(a,sheet,38);
    rounded(a,(Rect){CW/2-34,top+14,68,7},4,MUTED);
    text(a,32,top+40,2,TEXT,desktop_tab_label(TAB_TOOLS));
    panel_control_icon(a,(Rect){512,top+28,78,72},ICON_GEAR,A_QS_GEAR,"Settings");
    panel_control_icon(a,(Rect){604,top+28,78,72},ICON_CLOSE,A_NAV_BACK,"Close");
    button(a,(Rect){28,top+112,324,72},"Controls",D_PANEL_CONTROLS,true,!desktop_panel_notices,0);
    button(a,(Rect){368,top+112,324,72},"Notifications",D_PANEL_NOTICES,true,desktop_panel_notices,0);
    if (desktop_panel_notices) panel_notifications(a,top+202);
    else panel_controls(a,top+202);
    a->clip_active=false;
    render_tab_bar(a);
    if(landscape&&a->nav_mode==NAV_GESTURES)render_nav(a);
}

#endif

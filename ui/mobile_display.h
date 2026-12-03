/* SPDX-License-Identifier: MIT */
#ifndef MAINLINE_MOBILE_DISPLAY_H
#define MAINLINE_MOBILE_DISPLAY_H

static bool mobile_display_fixed(const App *a){
    return desktop_mobile_session&&a->screen==DISPLAY_SETTINGS&&!a->locked&&!a->qs.visible;
}

static int mobile_display_width(void){return MIN(CW,desktop_file_output_width);}

static int mobile_display_bottom(const App *a){
    int reserve=a->nav_mode==NAV_BUTTONS?60:a->nav_mode==NAV_GESTURES?28:0;
    return MIN(CH-76,MAX(0,desktop_file_output_height-reserve));
}

static Rect mobile_display_viewport(const App *a){
    int end=mobile_display_bottom(a)-MOBILE_PAGE_MARGIN_LP;
    if(desktop_display.seconds)end-=124;
    return (Rect){0,104,mobile_display_width(),MAX(0,end-104)};
}

static void mobile_display_label(App *a,Rect box,int font,int lines,uint32_t color,const char *label){
    int step=font==MOBILE_FONT_SECONDARY?17:20;
    DesktopText *layout=desktop_layout(label,font,box.w,lines,nx(step),false);
    desktop_paint_layout(a,nx(box.x),nx(box.y+(box.h-layout->lines*step)/2),color,layout);
}

static void mobile_display_button(App *a,Rect key,const char *label,int action,int glyph,int tint,bool enabled){
    desktop_settings_tile(a,key,action,14,tint);
    int x=key.x+12;
    if(glyph){
        icon(a,glyph,x,key.y+(key.h-MOBILE_ICON_LP)/2,MOBILE_ICON_LP,enabled?ORANGE:MUTED);
        x+=MOBILE_ICON_LP+8;
    }
    if(label)mobile_display_label(a,(Rect){x,key.y,key.x+key.w-x-10,key.h},MOBILE_FONT_BODY,2,
                                  enabled?TEXT:MUTED,tr(label));
    if(action)register_labeled_button(a,key,action,enabled,0,tr(label?label:"Back"));
}

static void mobile_display_fact(App *a,Rect row,const char *name,const char *value,int glyph,int tint){
    desktop_settings_tile(a,row,0,14,tint);
    icon(a,glyph,row.x+12,row.y+(row.h-MOBILE_ICON_LP)/2,MOBILE_ICON_LP,ORANGE);
    int x=row.x+48,w=row.w-62;
    mobile_display_label(a,(Rect){x,row.y+4,w,24},MOBILE_FONT_BODY,1,TEXT,tr(name));
    mobile_display_label(a,(Rect){x,row.y+28,w,24},MOBILE_FONT_SECONDARY,1,MUTED,value);
}

static void mobile_display_pair(App *a,int x,int y,int width,const char *first,int first_action,
                                const char *second,int second_action,bool first_enabled,bool second_enabled){
    int w=(width-8)/2;
    mobile_display_button(a,(Rect){x,y,w,MOBILE_CONTROL_LP},first,first_action,0,4,first_enabled);
    mobile_display_button(a,(Rect){x+w+8,y,width-w-8,MOBILE_CONTROL_LP},second,second_action,0,3,second_enabled);
}

static void render_mobile_display(App *a){
    const int pad=MOBILE_PAGE_MARGIN_LP,gap=MOBILE_GRID_GAP_LP;
    Rect view=mobile_display_viewport(a);
    int width=view.w-2*pad;
    char time[16],date[96];
    clock_text(a,time,sizeof(time),date,sizeof(date));
    icon(a,ICON_LAYERS,pad,9,20,ORANGE);
    mobile_display_label(a,(Rect){pad+28,2,68,34},MOBILE_FONT_BODY,1,TEXT,time);
    int right=view.w-pad;
    if(a->battery[0]){
        right-=42;
        mobile_display_label(a,(Rect){right,2,42,34},MOBILE_FONT_SECONDARY,1,
                             a->battery_percent<20&&!a->battery_charging?RED:TEXT,a->battery);
    }
    if(a->wifi_connected){right-=26;icon(a,ICON_WIFI,right,9,20,TEXT);}
    if(a->bt.known&&a->bt.powered){right-=26;icon(a,ICON_BLUETOOTH,right,9,20,TEXT);}

    Rect header={pad,40,width,54};
    desktop_settings_tile(a,header,0,16,3);
    mobile_display_button(a,(Rect){header.x+3,header.y+3,MOBILE_CONTROL_LP,MOBILE_CONTROL_LP},NULL,A_BACK,ICON_BACK,-1,true);
    mobile_display_label(a,(Rect){header.x+58,header.y,header.w-100,header.h},DESKTOP_FONT_TITLE,1,TEXT,tr("Display settings"));
    icon(a,ICON_TUNE,header.x+header.w-36,header.y+15,MOBILE_ICON_LP,ORANGE);

    if(!desktop_display.count){
        const char *title=desktop_display.notice[0]?"Display unavailable":"Reading active displays…";
        Rect notice={pad,view.y,width,MAX(0,MIN(100,view.h))};
        desktop_settings_tile(a,notice,0,16,-1);
        mobile_display_label(a,(Rect){pad+14,notice.y+8,width-28,28},MOBILE_FONT_BODY,1,TEXT,tr(title));
        mobile_display_label(a,(Rect){pad+14,notice.y+36,width-28,56},MOBILE_FONT_SECONDARY,3,MUTED,desktop_display.notice);
        a->page_content=a->page_scroll=0;
        return;
    }

    const bool ready=!desktop_display.busy&&!desktop_display.seconds;
    const bool columns=width>=650||(width>=580&&desktop_file_output_width>desktop_file_output_height);
    const int column_width=columns?(width-gap)/2:width, column_x=columns?pad+column_width+gap:pad;
    const int fact_step=MOBILE_ROW_MIN_LP+8, action_step=MOBILE_CONTROL_LP+8;
    const int facts_height=3*fact_step+(desktop_display.count>1?action_step:0);
    const int actions_height=(desktop_display.mode_count?fact_step+3*action_step:fact_step)+fact_step+action_step;
    a->page_content=(columns?MAX(facts_height,actions_height):facts_height+actions_height)+8;
    a->page_scroll=MIN(a->page_scroll,page_max_scroll(a));
    const int top=view.y+4-(int)a->page_scroll;
    int y=top;
    a->clip_active=true;a->clip=view;
    char output[330];
    snprintf(output,sizeof(output),"%s%s%s",desktop_display.name,desktop_display.model[0]?" · ":"",desktop_display.model);
    mobile_display_fact(a,(Rect){pad,y,column_width,MOBILE_ROW_MIN_LP},"Output",output,ICON_MONITOR,0);y+=fact_step;
    if(desktop_display.count>1){
        mobile_display_pair(a,pad,y,column_width,"Previous output",D_DISPLAY_PREV,"Next output",D_DISPLAY_NEXT,ready,ready);
        y+=action_step;
    }
    mobile_display_fact(a,(Rect){pad,y,column_width,MOBILE_ROW_MIN_LP},"Current resolution",desktop_display.mode,ICON_EXPAND,1);y+=fact_step;
    mobile_display_fact(a,(Rect){pad,y,column_width,MOBILE_ROW_MIN_LP},"Logical size",desktop_display.logical,ICON_LAYERS,2);y+=fact_step;
    if(columns)y=top;
    const char *mode=desktop_display.preferred?"Supported mode · preferred":"Supported mode";
    const char *choice=desktop_display.mode_count?desktop_display.choice:tr("This compositor does not advertise switchable modes.");
    mobile_display_fact(a,(Rect){column_x,y,column_width,MOBILE_ROW_MIN_LP},mode,choice,ICON_MONITOR,3);y+=fact_step;
    if(desktop_display.mode_count){
        bool modes=ready&&desktop_display.can_mode&&desktop_display.mode_count>1;
        mobile_display_pair(a,column_x,y,column_width,"Previous mode",D_DISPLAY_PREV_MODE,"Next mode",D_DISPLAY_NEXT_MODE,modes,modes);y+=action_step;
        bool apply=ready&&desktop_display.can_mode&&strcmp(desktop_display.mode_current,desktop_display.mode_pick);
        mobile_display_button(a,(Rect){column_x,y,column_width,MOBILE_CONTROL_LP},"Apply mode",D_DISPLAY_APPLY_MODE,ICON_CHECK,1,apply);y+=action_step;
        mobile_display_button(a,(Rect){column_x,y,column_width,MOBILE_CONTROL_LP},"Use preferred mode",D_DISPLAY_PREFERRED,ICON_MONITOR,2,ready&&desktop_display.can_prefer);y+=action_step;
    }
    char scale[48];
    snprintf(scale,sizeof(scale),"%.2f%%",desktop_display.scale/100.);
    mobile_display_fact(a,(Rect){column_x,y,column_width,MOBILE_ROW_MIN_LP},"Scale",scale,ICON_TUNE,4);y+=fact_step;
    mobile_display_pair(a,column_x,y,column_width,"Smaller scale",D_DISPLAY_SMALLER,"Larger scale",D_DISPLAY_LARGER,
                        ready&&desktop_display.scale>5000,ready&&desktop_display.scale<40000);
    a->clip_active=false;
    scroll_indicator(a,(Rect){view.w-6,view.y,3,view.h},a->page_scroll,a->page_content,ORANGE);

    if(desktop_display.seconds){
        Rect confirmation={pad,view.y+view.h+gap,width,112};
        desktop_settings_tile(a,confirmation,0,16,0);
        mobile_display_label(a,(Rect){pad+12,confirmation.y+3,width-24,28},MOBILE_FONT_BODY,1,TEXT,tr("Keep this display change?"));
        char remaining[64];
        snprintf(remaining,sizeof(remaining),"%s %u s",tr("Reverting in"),desktop_display.seconds);
        mobile_display_label(a,(Rect){pad+12,confirmation.y+33,width-24,20},MOBILE_FONT_SECONDARY,1,MUTED,remaining);
        mobile_display_pair(a,pad+8,confirmation.y+57,width-16,"Revert",D_DISPLAY_REVERT,"Keep change",D_DISPLAY_KEEP,
                            !desktop_display.busy,!desktop_display.busy);
    }
}
#endif

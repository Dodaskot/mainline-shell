/* SPDX-License-Identifier: MIT */
#ifndef MAINLINE_DESKTOP_SETTINGS_H
#define MAINLINE_DESKTOP_SETTINGS_H

#define SETTINGS_ROW_STEP 120

enum {
    SETTINGS_SEARCH_Y = DESKTOP_CAPTION_LP + DESKTOP_GRID_GAP_LP,
    SETTINGS_VIEW_Y = SETTINGS_SEARCH_Y + DESKTOP_CONTROL_LP + DESKTOP_GRID_GAP_LP,
    SETTINGS_TWO_COLUMNS_LP = 620,
    SETTINGS_KEYBOARD_Y = 914,
    SETTINGS_KEYBOARD_HEIGHT = 432,
};

enum SettingsGroup {
    SETTINGS_CONNECTIONS, SETTINGS_DISPLAY, SETTINGS_SOUND, SETTINGS_APPEARANCE,
    SETTINGS_INPUT, SETTINGS_SESSION, SETTINGS_GROUPS
};

static const struct { const char *label; int icon; } settings_groups[SETTINGS_GROUPS]={
    {"Connections",ICON_WIFI},
    {"Screen",ICON_DISPLAY},
    {"Sound",ICON_SPEAKER},
    {"Appearance",ICON_THEME},
    {"Input and navigation",ICON_NAV},
    {"System and session",ICON_TUNE},
};

typedef struct DesktopSetting {
    int group,id,icon;
    const char *label, *hint;
} DesktopSetting;

typedef struct { int action, top, height; } SettingsFocusable;

static const DesktopSetting desktop_setting_items[]={
    {SETTINGS_CONNECTIONS,D_NETWORK,ICON_WIFI,"Wi-Fi","Wireless networks"},
    {SETTINGS_CONNECTIONS,D_BLUETOOTH,ICON_PHONE_BT,"Bluetooth","Connected devices"},
    {SETTINGS_DISPLAY,A_DISPLAY,ICON_DISPLAY,"Display settings","Resolution, scale and refresh rate"},
    {SETTINGS_DISPLAY,D_ROTATION,ICON_DISPLAY,"Auto-rotate","Display orientation"},
    {SETTINGS_SOUND,D_SOUND,ICON_SPEAKER,"Sound settings","Volume and audio output"},
    {SETTINGS_APPEARANCE,A_THEME,ICON_THEME,"Theme",NULL},
    {SETTINGS_APPEARANCE,D_SETTINGS_WALLPAPER,ICON_IMAGE,"Wallpaper",NULL},
    {SETTINGS_APPEARANCE,D_SETTINGS_WALLPAPER_RESET,ICON_IMAGE,"Use theme wallpaper",NULL},
    {SETTINGS_APPEARANCE,A_GLASS,ICON_SUN,"Glass",NULL},
    {SETTINGS_APPEARANCE,A_ANIMATIONS,ICON_ANIMATION,"Animations",NULL},
    {SETTINGS_APPEARANCE,D_DESKTOP_PANELS,ICON_TUNE,"Configure panel",NULL},
    {SETTINGS_APPEARANCE,A_TERMINAL_THEME,ICON_TERM_COLORS,"Terminal colors",NULL},
    {SETTINGS_INPUT,A_NAV_MODE,ICON_NAV,"Gestures","Navigation"},
    {SETTINGS_INPUT,A_NAV_MODE+1,ICON_NAV,"Buttons","Navigation"},
    {SETTINGS_INPUT,A_NAV_MODE+2,ICON_NAV,"Hidden","Navigation"},
    {SETTINGS_INPUT,D_PANEL_KEYBOARD,ICON_TERMINAL,"On-screen keyboard",NULL},
    {SETTINGS_INPUT,A_LANGUAGE,ICON_LANGUAGE,"Language",NULL},
    {SETTINGS_SESSION,A_SYSTEM,ICON_INFO,"System information",NULL},
    {SETTINGS_SESSION,A_POWER,A_POWER,"Power",NULL},
    {SETTINGS_SESSION,D_LOCK,ICON_LOCK,"Lock session",NULL},
    {SETTINGS_SESSION,D_SYSTEM_SETTINGS,ICON_TUNE,"System settings",NULL},
};

static struct {
    int group;
    int64_t overview_scroll;
    bool keyboard,touch_action;
    char query[192];
    SettingsFocusable focus_order[G_N_ELEMENTS(desktop_setting_items)+8];
    size_t focus_count;
    int focus_action;
} desktop_settings={.group=-1};

static bool desktop_settings_visible(const App *a){
    return desktop_mode&&a->screen==TOOLS&&!a->qs.visible;
}

static bool desktop_settings_fixed(const App *a){
    return desktop_own_glass_frame&&desktop_window_page&&!strcmp(desktop_window_page,"settings")&&
        desktop_settings_visible(a)&&!a->locked&&!a->mu.output_sheet&&!a->bt.pairing_kind;
}

static int desktop_settings_width(void){
    return MIN(desktop_file_output_width,CW);
}

static int desktop_settings_caption_controls(void){
    return desktop_settings_width()-DESKTOP_CONTENT_MARGIN_LP-3*DESKTOP_CONTROL_LP-8;
}

/* Only the inherited touch keyboard uses its own canvas units. The search,
 * card grid and titlebar share one unit with the window's logical pixels. */
static double desktop_settings_keyboard_scale(void){
    int room=desktop_file_output_height-SETTINGS_VIEW_Y-64;
    return fmax(0.,fmin(DESKTOP_TOUCH_TARGET_LP/70.,
        fmin((double)desktop_settings_width()/CW,(double)room/SETTINGS_KEYBOARD_HEIGHT)));
}

static Rect desktop_settings_viewport(const App *a){
    (void)a;
    int bottom=MIN(desktop_file_output_height-DESKTOP_CONTENT_MARGIN_LP,
                   desktop_settings.keyboard?SETTINGS_KEYBOARD_Y:CH);
    if(desktop_settings.keyboard)
        bottom=MIN(bottom,desktop_file_output_height-(int)lround(SETTINGS_KEYBOARD_HEIGHT*desktop_settings_keyboard_scale()));
    return (Rect){0,SETTINGS_VIEW_Y,desktop_settings_width(),MAX(0,bottom-SETTINGS_VIEW_Y)};
}

static void desktop_settings_control(App *a,Rect r,int id,bool enabled,const char *label,int offset){
    if(enabled&&desktop_settings.focus_count<G_N_ELEMENTS(desktop_settings.focus_order))
        desktop_settings.focus_order[desktop_settings.focus_count++]=(SettingsFocusable){id,offset,r.h};
    int before=a->button_count;
    register_labeled_button(a,r,id,enabled,0,tr(label));
    if(a->button_count>before&&desktop_settings.focus_action==id){
        a->focus=before;
        desktop_settings.focus_action=0;
    }
}

static void desktop_settings_focus_search(App *a){
    cancel_pointer(a);
    a->tools_scroll=0;
    a->focus=-1;
    desktop_settings.focus_action=D_SETTINGS_SEARCH;
    a->dirty=true;
}

static void desktop_settings_step_focus(App *a,int step){
    size_t count=desktop_settings.focus_count;
    if(!count)return;
    int current=a->focus>=0&&a->focus<a->button_count?a->buttons[a->focus].action:0;
    size_t n=0;
    while(n<count&&desktop_settings.focus_order[n].action!=current)n++;
    if(n==count)n=step>0?0:count-1;
    else n=step>0?(n+1)%count:(n+count-1)%count;
    SettingsFocusable focus=desktop_settings.focus_order[n];
    bool page=desktop_theme_fixed(a)||desktop_glass_fixed(a)||desktop_system_fixed(a)||desktop_power_fixed(a)||mobile_settings_leaf_fixed(a);
    int64_t scroll=page?a->page_scroll:a->tools_scroll;
    if(focus.top>=0){
        int height=page?page_viewport(a).h:tools_viewport(a).h;
        if(focus.top<scroll)scroll=focus.top;
        else if(focus.top+focus.height>scroll+height)scroll=focus.top+focus.height-height;
    }
    cancel_pointer(a);
    if(page)page_scroll_to(a,scroll);
    else tools_scroll_to(a,scroll);
    desktop_settings.focus_action=focus.action;
}

static bool desktop_settings_keyboard(const App *a){
    return desktop_settings_visible(a)&&desktop_settings.keyboard;
}

static bool desktop_settings_input(const App *a){
    return desktop_settings_visible(a)&&(desktop_settings.keyboard||
        (a->focus>=0&&a->focus<a->button_count&&a->buttons[a->focus].action==D_SETTINGS_SEARCH));
}

static void desktop_settings_changed(App *a){
    a->tools_scroll=0;
    a->dirty=true;
    stop_inertia(a,"settings-search");
}

static void desktop_settings_append(App *a,uint32_t cp){
    char bytes[5];
    size_t length=strlen(desktop_settings.query), n=utf8_encode(cp,bytes);
    if(cp<32||cp==127||!n||length+n>=sizeof(desktop_settings.query))return;
    memcpy(desktop_settings.query+length,bytes,n+1);
    desktop_settings_changed(a);
}

static void desktop_settings_open(App *a){
    desktop_settings.group=-1;
    desktop_settings.overview_scroll=0;
    desktop_settings.keyboard=false;
    desktop_settings.query[0]=0;
    desktop_settings.focus_count=0;
    desktop_settings.focus_action=0;
    a->qs.visible=false;
    screen(a,TOOLS);
    desktop_settings_changed(a);
}

static bool desktop_setting_matches(const DesktopSetting *item,char **words){
    char label[512];
    snprintf(label,sizeof(label),"%s %s %s",tr(item->label),tr(settings_groups[item->group].label),
             item->hint?tr(item->hint):"");
    char *folded=g_utf8_casefold(label,-1);
    bool matches=true;
    for(char **word=words;*word;word++)
        if(**word&&!strstr(folded,*word)){matches=false;break;}
    g_free(folded);
    return matches;
}

static void desktop_setting_row(App *a,Rect row,int id,int glyph,const char *label,
                                const char *detail,bool enabled,bool chosen){
    desktop_tile_surface(a,row,24,id);
    Rect mark={row.x+20,row.y+27,52,52};
    icon(a,glyph,mark.x,mark.y,44,enabled?ORANGE:MUTED);
    glass_close_inlay(a,row,mark);
    ellipsis(a,row.x+96,row.y+(detail?17:37),row.w-161,1,enabled?TEXT:MUTED,label);
    if(detail)ellipsis(a,row.x+96,row.y+64,row.w-161,0,MUTED,detail);
    icon(a,chosen?ICON_CHECK:ICON_CHEVRON,row.x+row.w-47,row.y+36,29,chosen?ORANGE:MUTED);
    register_labeled_button(a,row,id,enabled,0,tr(label));
}

static void desktop_settings_label(App *a,Rect box,int font,int lines,uint32_t color,const char *s){
    int step=font==DESKTOP_FONT_SECONDARY?16:font==DESKTOP_FONT_TITLE?21:18;
    DesktopText *layout=desktop_layout(s,font,box.w,lines,nx(step),false);
    int top=box.y+(box.h-layout->lines*step)/2;
    desktop_paint_layout(a,nx(box.x),nx(top),color,layout);
}

static void desktop_settings_group_icon(App *a,int glyph,int x,int y,int size,uint32_t c){
    if(glyph==ICON_THEME){
        if(mainline_material_draw_named(a,"appearance-cube",x,y,size,c))return;
        ICON_PATH(24,5,41,15,41,34,24,44,7,34,7,15,24,5);
        ICON_PATH(7,15,24,25,41,15);
        ICON_PATH(24,25,24,44);
    }else icon(a,glyph,x,y,size,c);
}

static void desktop_settings_tile(App *a,Rect row,int id,int radius,int tone){
    if(tone>=0){
        uint32_t color=ui_theme->tile_fill[tone];
        if(ui_effects==FX_OFF){
            flat_fill(a,row,radius,color);
        }else{
            int previous_tone=fx_tone;
            fx_tone=tone;
            glass_inlay=true;
            if(!gg_mode)float_shadow(a,row,radius,42);
            liquid_glass(a,row,radius,true,mix_rgb(color,0xffffffu,28),color,fx_light()?210u:156u);
            /* The material takes the pigment; the icon and text stay crisp in front. */
            glass_close_inlay(a,row,(Rect){0});
            fx_tone=previous_tone;
        }
    }else{
        desktop_tile_surface(a,row,radius,id);
        glass_close_inlay(a,row,(Rect){0});
    }
    /* PC panes glow under the pointer in their own material (desktop_pane_glass). */
    if(!desktop_pc_glass()&&(pressed(a,id)|| (a->mouse_shown&&inside(row,a->mouse_x,a->mouse_y))))
        veil(a,row,radius,ORANGE,pressed(a,id)?58u:24u);
}

static void desktop_settings_row_fixed(App *a,Rect row,int id,int glyph,const char *label,
                                       const char *detail,bool enabled,bool chosen,int tone){
    int radius=tone>=0?16:12;
    int panes_before=gg_count;
    desktop_settings_tile(a,row,id,radius,tone);
    if(tone>=0&&!desktop_mobile_session&&ui_theme->material==MATERIAL_DAYLIGHT&&
       gg_mode&&gg_count==panes_before+1&&gg.panes[panes_before].kind==GG_INLAID_BUTTON)
        gg.panes[panes_before].kind=GG_DESKTOP_DAYLIGHT_TILE;
    desktop_settings_group_icon(a,glyph,row.x+16,row.y+(row.h-22)/2,22,enabled?ORANGE:MUTED);
    Rect title={row.x+48,row.y,row.w-82,row.h};
    if(detail)title.h=34;
    desktop_settings_label(a,title,DESKTOP_FONT_BODY,detail?1:2,enabled?TEXT:MUTED,tr(label));
    if(detail){
        Rect line={title.x,row.y+27,title.w,24};
        desktop_settings_label(a,line,DESKTOP_FONT_SECONDARY,1,MUTED,tr(detail));
    }
    icon(a,chosen?ICON_CHECK:ICON_CHEVRON,row.x+row.w-30,row.y+(row.h-18)/2,18,chosen?ORANGE:MUTED);
}

static bool desktop_setting_enabled(const DesktopSetting *item){
    return item->id==D_ROTATION?desktop_can_rotate():item->id==D_LOCK?desktop_state.locker:
        item->id==D_PANEL_KEYBOARD?desktop_system_keyboard_available():true;
}

static bool desktop_setting_selected(const App *a,const DesktopSetting *item,bool enabled){
    return (item->id>=A_NAV_MODE&&item->id<A_NAV_MODE+3&&a->nav_mode==(unsigned)(item->id-A_NAV_MODE))||
        (item->id==D_ROTATION&&enabled&&desktop_rotation_enabled());
}

static void desktop_tools_fixed(App *a,const DesktopSetting *const *shown,int count,bool overview,bool searching){
    desktop_settings.focus_count=0;
    Rect view=desktop_settings_viewport(a);
    int available=view.w-2*DESKTOP_CONTENT_MARGIN_LP;
    int columns=overview&&available>=SETTINGS_TWO_COLUMNS_LP?2:1;
    int gap=DESKTOP_GRID_GAP_LP;
    int max_width=2*DESKTOP_SETTINGS_TILE_WIDTH_LP+gap;
    int width=MIN(available,overview?DESKTOP_SETTINGS_TILE_WIDTH_LP:max_width);
    int grid_width=columns*width+(columns-1)*gap;
    int left=(view.w-grid_width)/2;
    int field_width=MIN(available,max_width);
    Rect search={(view.w-field_width)/2,SETTINGS_SEARCH_Y,field_width,DESKTOP_CONTROL_LP};
    if(desktop_settings.group>=0){
        Rect back={search.x,search.y,DESKTOP_CONTROL_LP,search.h};
        desktop_settings_tile(a,back,A_BACK,12,-1);
        icon(a,ICON_BACK,back.x+10,back.y+9,22,ORANGE);
        desktop_settings_control(a,back,A_BACK,true,"Back",-1);
        search.x+=back.w+8;
        search.w-=back.w+8;
    }
    Rect field=search;
    if(searching)field.w-=DESKTOP_CONTROL_LP;
    desktop_settings_tile(a,search,D_SETTINGS_SEARCH,12,-1);
    icon(a,ICON_SEARCH,field.x+12,field.y+9,22,ORANGE);
    desktop_settings_label(a,(Rect){field.x+44,field.y,field.w-52,field.h},DESKTOP_FONT_BODY,1,
        searching?TEXT:MUTED,searching?desktop_settings.query:tr("Search settings"));
    desktop_settings_control(a,field,D_SETTINGS_SEARCH,true,"Search settings",-1);
    if(searching){
        Rect clear={field.x+field.w,field.y,DESKTOP_CONTROL_LP,field.h};
        desktop_settings_tile(a,clear,D_SETTINGS_CLEAR,12,-1);
        icon(a,ICON_CLOSE,clear.x+9,clear.y+9,22,ORANGE);
        desktop_settings_control(a,clear,D_SETTINGS_CLEAR,true,"Clear search",-1);
    }

    int stride=DESKTOP_SETTINGS_TILE_HEIGHT_LP+gap;
    int rows=(count+columns-1)/columns;
    a->tools_content=MAX(1,rows*stride-gap+8);
    int64_t limit=tools_max_scroll(a);
    a->tools_scroll=MIN(a->tools_scroll,limit);
    a->clip_active=true;a->clip=view;
    for(int n=0;n<count;n++){
        /* Three paired rows reproduce the reference's two columns. The
         * same reading order survives on a single narrow column. */
        int group=(n%2)*3+n/2;
        int offset=4+(n/columns)*stride;
        Rect row={left+(n%columns)*(width+gap),view.y+offset-(int)a->tools_scroll,width,DESKTOP_SETTINGS_TILE_HEIGHT_LP};
        const DesktopSetting *item=overview?NULL:shown[n];
        bool enabled=!item||desktop_setting_enabled(item);
        int action=item?item->id:D_SETTINGS_GROUP+group;
        int glyph=item?item->icon:group==SETTINGS_DISPLAY?ICON_SUN:settings_groups[group].icon;
        const char *label=item?item->label:settings_groups[group].label;
        const char *detail=item?(searching?settings_groups[item->group].label:item->hint):NULL;
        if(row.y+row.h>view.y&&row.y<view.y+view.h)
            desktop_settings_row_fixed(a,row,action,glyph,label,detail,enabled,
                item&&desktop_setting_selected(a,item,enabled),overview?group:-1);
        desktop_settings_control(a,row,action,enabled,label,offset);
    }
    if(!count)desktop_settings_label(a,(Rect){search.x,view.y+8,search.w,32},DESKTOP_FONT_BODY,1,
        MUTED,tr("No settings found"));
    a->clip_active=false;
    scroll_indicator(a,(Rect){view.w-8,view.y,3,view.h},a->tools_scroll,a->tools_content,ORANGE);
    if(desktop_settings.keyboard)render_keyboard(a);
}

static void desktop_tools_legacy(App *a,const DesktopSetting *const *shown,int count,bool overview,bool searching){
    const char *title=desktop_settings.group<0||searching?"Settings":settings_groups[desktop_settings.group].label;
    heading(a,title,NULL,true);
    Rect search={28,197,664,76};
    desktop_tile_surface(a,search,26,D_SETTINGS_SEARCH);
    icon(a,ICON_SEARCH,50,218,36,ORANGE);
    glass_close_inlay(a,search,(Rect){50,218,36,36});
    if(searching){
        raw_text(true);ellipsis(a,106,223,490,0,TEXT,desktop_settings.query);raw_text(false);
    }else{
        ellipsis(a,106,223,490,0,MUTED,"Search settings");
    }
    Rect field=search;
    if(searching)field.w-=86;
    register_labeled_button(a,field,D_SETTINGS_SEARCH,true,0,tr("Search settings"));
    if(searching){
        Rect clear={606,197,86,76};
        surface(a,clear,24,PANEL,D_SETTINGS_CLEAR);
        centered(a,clear,1,TEXT,"×");
        register_labeled_button(a,clear,D_SETTINGS_CLEAR,true,0,tr("Clear search"));
    }

    Rect view=tools_viewport(a);
    const int stride=SETTINGS_ROW_STEP;
    a->tools_content=count?count*stride:1;
    int64_t limit=tools_max_scroll(a);
    if(a->tools_scroll>limit)a->tools_scroll=limit;
    a->clip_active=true;a->clip=view;
    for(int n=0;n<count;n++){
        Rect row={28,view.y+n*stride-(int)a->tools_scroll,664,106};
        if(row.y+row.h<=view.y)continue;
        if(row.y>=view.y+view.h)break;
        if(overview){
            desktop_setting_row(a,row,D_SETTINGS_GROUP+n,settings_groups[n].icon,
                                settings_groups[n].label,NULL,true,false);
        }else{
            const DesktopSetting *item=shown[n];
            bool enabled=desktop_setting_enabled(item);
            bool chosen=desktop_setting_selected(a,item,enabled);
            const char *detail=searching?settings_groups[item->group].label:item->hint;
            desktop_setting_row(a,row,item->id,item->icon,item->label,detail,enabled,chosen);
        }
    }
    if(!count)centered(a,(Rect){28,view.y+32,664,84},0,MUTED,"No settings found");
    a->clip_active=false;
    scroll_indicator(a,(Rect){698,view.y,5,view.h},a->tools_scroll,a->tools_content,ORANGE);
    if(desktop_settings.keyboard)render_keyboard(a);
}

static void desktop_tools(App *a){
    bool searching=desktop_settings.query[0];
    bool overview=desktop_settings.group<0&&!searching;
    const DesktopSetting *shown[G_N_ELEMENTS(desktop_setting_items)];
    int count=0;
    if(overview)count=SETTINGS_GROUPS;
    else{
        char *folded=searching?g_utf8_casefold(desktop_settings.query,-1):NULL;
        char **words=searching?g_strsplit_set(folded," \t\r\n",-1):NULL;
        for(size_t n=0;n<G_N_ELEMENTS(desktop_setting_items);n++){
            const DesktopSetting *item=&desktop_setting_items[n];
            if(item->id==D_DESKTOP_PANELS&&!desktop_window_page)continue;
            if(item->id==D_SETTINGS_WALLPAPER_RESET&&(!desktop_independent_wallpaper()||!desktop_has_wallpaper()))continue;
            if(searching?desktop_setting_matches(item,words):item->group==desktop_settings.group)shown[count++]=item;
        }
        g_strfreev(words);g_free(folded);
    }
    if(mobile_settings_fixed(a))render_mobile_settings(a,shown,count,overview,searching);
    else if(desktop_settings_fixed(a))desktop_tools_fixed(a,shown,count,overview,searching);
    else desktop_tools_legacy(a,shown,count,overview,searching);
}

static bool desktop_settings_action(App *a,int id){
    if(!desktop_settings_visible(a))return false;
    if(id==D_SETTINGS_SEARCH){
        if(desktop_settings_fixed(a)){
            if(desktop_settings.touch_action)desktop_settings.keyboard=!desktop_settings.keyboard;
            desktop_settings_focus_search(a);
        }else if(mobile_settings_fixed(a)){
            desktop_settings.keyboard=true;
            desktop_settings_focus_search(a);
        }else{
            desktop_settings.keyboard=!desktop_settings.keyboard;
            a->dirty=true;
        }
        return true;
    }
    if(id==D_SETTINGS_CLEAR){
        desktop_settings.query[0]=0;
        desktop_settings_changed(a);
        if(desktop_settings_fixed(a)||mobile_settings_fixed(a))desktop_settings_focus_search(a);
        return true;
    }
    if(id>=D_SETTINGS_GROUP&&id<D_SETTINGS_GROUP+SETTINGS_GROUPS){
        desktop_settings.overview_scroll=a->tools_scroll;
        desktop_settings.group=id-D_SETTINGS_GROUP;
        desktop_settings_changed(a);
        if(desktop_settings_fixed(a)||mobile_settings_fixed(a)){a->focus=-1;desktop_settings.focus_action=A_BACK;}
        return true;
    }
    if(id==A_BACK){
        if(desktop_settings.keyboard){desktop_settings.keyboard=false;a->dirty=true;return true;}
        if(desktop_settings.query[0]){
            desktop_settings.query[0]=0;
            desktop_settings_changed(a);
            if(desktop_settings_fixed(a)||mobile_settings_fixed(a))desktop_settings_focus_search(a);
            return true;
        }
        if(desktop_settings.group>=0){
            int previous=desktop_settings.group;
            desktop_settings.group=-1;
            desktop_settings_changed(a);
            a->tools_scroll=desktop_settings.overview_scroll;
            if(desktop_settings_fixed(a)||mobile_settings_fixed(a)){a->focus=-1;desktop_settings.focus_action=D_SETTINGS_GROUP+previous;}
            return true;
        }
    }
    if(id==D_SETTINGS_WALLPAPER){
        desktop_settings.keyboard=false;
        screen(a,THEME);tap_action(a,A_THEME_PHOTO);
        a->desktop_wallpaper_pick=desktop_independent_wallpaper();
        return true;
    }
    if(id==D_SETTINGS_WALLPAPER_RESET&&desktop_independent_wallpaper()){
        if(!desktop_reset_wallpaper())toast(a,"The background could not be set");
        desktop_settings_changed(a);
        return true;
    }
    if(id==A_KB_BACKSPACE&&desktop_settings_input(a)){
        size_t length=strlen(desktop_settings.query);
        if(length){desktop_settings.query[utf8_previous(desktop_settings.query,length)]=0;desktop_settings_changed(a);}
        return true;
    }
    if(desktop_settings.keyboard){
        if(id>=A_KB_KEY&&id<A_KB_KEY+a->keyboard_count){desktop_settings_append(a,a->keyboard_keys[id-A_KB_KEY]);return true;}
        switch(id){
        case A_KB_SPACE:desktop_settings_append(a,' ');return true;
        case A_KB_ENTER:desktop_settings.keyboard=false;a->dirty=true;return true;
        case A_KB_SHIFT:a->kb_shift=!a->kb_shift;a->dirty=true;return true;
        case A_KB_LANG:a->kb_uk=!a->kb_uk;a->dirty=true;return true;
        case A_KB_SYMBOLS:a->kb_symbols=!a->kb_symbols;a->dirty=true;return true;
        }
    }
    return false;
}

#endif

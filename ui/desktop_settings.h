/* SPDX-License-Identifier: MIT */
#ifndef MAINLINE_DESKTOP_SETTINGS_H
#define MAINLINE_DESKTOP_SETTINGS_H

#define SETTINGS_ROW_STEP 120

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

typedef struct {
    int group,id,icon;
    const char *label, *hint;
} DesktopSetting;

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
    bool keyboard;
    char query[192];
} desktop_settings={.group=-1};

static bool desktop_settings_visible(const App *a){
    return desktop_mode&&a->screen==TOOLS&&!a->qs.visible;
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

static void desktop_tools(App *a){
    bool searching=desktop_settings.query[0];
    bool overview=desktop_settings.group<0&&!searching;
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

    const DesktopSetting *shown[sizeof(desktop_setting_items)/sizeof(*desktop_setting_items)];
    int count=0;
    if(overview)count=SETTINGS_GROUPS;
    else{
        char *folded=searching?g_utf8_casefold(desktop_settings.query,-1):NULL;
        char **words=searching?g_strsplit_set(folded," \t\r\n",-1):NULL;
        for(unsigned n=0;n<sizeof(desktop_setting_items)/sizeof(*desktop_setting_items);n++){
            const DesktopSetting *item=&desktop_setting_items[n];
            if(item->id==D_DESKTOP_PANELS&&!desktop_window_page)continue;
            if(item->id==D_SETTINGS_WALLPAPER_RESET&&(!desktop_independent_wallpaper()||!desktop_has_wallpaper()))continue;
            if(searching?desktop_setting_matches(item,words):item->group==desktop_settings.group)shown[count++]=item;
        }
        g_strfreev(words);g_free(folded);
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
            bool enabled=item->id==D_ROTATION?desktop_can_rotate():item->id==D_LOCK?desktop_state.locker:
                         item->id==D_PANEL_KEYBOARD?desktop_system_keyboard_available():true;
            bool chosen=(item->id>=A_NAV_MODE&&item->id<A_NAV_MODE+3&&a->nav_mode==(unsigned)(item->id-A_NAV_MODE))||
                        (item->id==D_ROTATION&&enabled&&desktop_rotation_enabled());
            const char *detail=searching?settings_groups[item->group].label:item->hint;
            desktop_setting_row(a,row,item->id,item->icon,item->label,detail,enabled,chosen);
        }
    }
    if(!count)centered(a,(Rect){28,view.y+32,664,84},0,MUTED,"No settings found");
    a->clip_active=false;
    scroll_indicator(a,(Rect){698,view.y,5,view.h},a->tools_scroll,a->tools_content,ORANGE);
    if(desktop_settings.keyboard)render_keyboard(a);
}

static bool desktop_settings_action(App *a,int id){
    if(!desktop_settings_visible(a))return false;
    if(id==D_SETTINGS_SEARCH){
        desktop_settings.keyboard=!desktop_settings.keyboard;
        a->dirty=true;
        return true;
    }
    if(id==D_SETTINGS_CLEAR){
        desktop_settings.query[0]=0;
        desktop_settings_changed(a);
        return true;
    }
    if(id>=D_SETTINGS_GROUP&&id<D_SETTINGS_GROUP+SETTINGS_GROUPS){
        desktop_settings.overview_scroll=a->tools_scroll;
        desktop_settings.group=id-D_SETTINGS_GROUP;
        desktop_settings_changed(a);
        return true;
    }
    if(id==A_BACK){
        if(desktop_settings.keyboard){desktop_settings.keyboard=false;a->dirty=true;return true;}
        if(desktop_settings.query[0]){desktop_settings.query[0]=0;desktop_settings_changed(a);return true;}
        if(desktop_settings.group>=0){
            desktop_settings.group=-1;
            desktop_settings_changed(a);
            a->tools_scroll=desktop_settings.overview_scroll;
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

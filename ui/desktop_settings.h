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

/* The PC window (2026-12-03, the owner: «tiles of the settings on the left, the chosen window on the
 * right, as in Plasma»). A small window shows the six categories as the reference grid. A category or
 * a page opens beside a column of the categories. The column has its own band of the canvas below the
 * page band, so a page keeps the whole 720 lp of the canvas width. */
enum {
    DSETTINGS_OVERVIEW_W = SETTINGS_TWO_COLUMNS_LP + 2*DESKTOP_CONTENT_MARGIN_LP,
    DSETTINGS_OVERVIEW_H = SETTINGS_VIEW_Y + 4 + 3*DESKTOP_SETTINGS_TILE_HEIGHT_LP + 2*DESKTOP_GRID_GAP_LP + 24,
    DSETTINGS_RAIL_W = 240,
    DSETTINGS_RAIL_ROW = 44,
    DSETTINGS_RAIL_STEP = DSETTINGS_RAIL_ROW + 8,
    DSETTINGS_RAIL_PAD = 12,
    DSETTINGS_RAIL_X = DESKTOP_CONTENT_MARGIN_LP,
    DSETTINGS_RAIL_H = DESKTOP_CONTROL_LP + DESKTOP_GRID_GAP_LP + 6*DSETTINGS_RAIL_ROW + 5*8,
    DSETTINGS_RAIL_CANVAS_Y = 1180,
    DSETTINGS_PANE_GAP = 24,
    DSETTINGS_PANE_X = DSETTINGS_RAIL_X + DSETTINGS_RAIL_W,
    DSETTINGS_SPLIT_MIN_W = 760,
    DSETTINGS_SPLIT_MIN_H = SETTINGS_SEARCH_Y + DSETTINGS_RAIL_H + DESKTOP_CONTENT_MARGIN_LP,
    DSETTINGS_BODY_Y = SETTINGS_SEARCH_Y + DESKTOP_CONTROL_LP + DESKTOP_GRID_GAP_LP,
    DSETTINGS_ROW_H = 56,
    DSETTINGS_ROW_STEP = DSETTINGS_ROW_H + 8,
    DSETTINGS_PAGE_W = 560,
};

/* Inline controls of the category pages and the per-device actions of Bluetooth. */
enum { D_SETTINGS_VOLUME_DOWN=53760, D_SETTINGS_VOLUME_UP, D_SETTINGS_LIGHT_DOWN, D_SETTINGS_LIGHT_UP,
       D_SETTINGS_MUTE, D_SETTINGS_SHORTCUTS, D_SETTINGS_RAIL_CLEAR, D_SETTINGS_WALLPAPER_PAGE,
       D_BT_CONNECT=53800 /* ..53823 */, D_BT_FORGET=53830 /* ..53853 */ };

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

/* What a row of a category does: open a page, switch, slide or start something. */
enum { DSETTING_PAGE, DSETTING_TOGGLE, DSETTING_SLIDER, DSETTING_ACTION };
/* Touch rows stay in the phone and recovery layouts; PC rows only in the PC window. */
enum { DSETTING_ALL, DSETTING_PC, DSETTING_TOUCH };

typedef struct DesktopSetting {
    int group,id,icon;
    const char *label, *hint;
    int kind, scope;
    const char *detail;
} DesktopSetting;

typedef struct { int action, top, height; } SettingsFocusable;

static const DesktopSetting desktop_setting_items[]={
    {SETTINGS_CONNECTIONS,D_NETWORK,ICON_WIFI,"Wi-Fi","Wireless networks",DSETTING_PAGE,DSETTING_ALL,NULL},
    {SETTINGS_CONNECTIONS,D_BLUETOOTH,ICON_BLUETOOTH,"Bluetooth","Connected devices",DSETTING_PAGE,DSETTING_ALL,
     "Headphones, keyboards and mice"},
    {SETTINGS_DISPLAY,A_DISPLAY,ICON_MONITOR,"Displays","Resolution, refresh rate and scale",DSETTING_PAGE,DSETTING_PC,NULL},
    {SETTINGS_DISPLAY,A_DISPLAY,ICON_DISPLAY,"Display settings","Resolution, scale and refresh rate",DSETTING_PAGE,DSETTING_TOUCH,NULL},
    {SETTINGS_DISPLAY,A_QS_BRIGHTNESS,ICON_SUN,"Brightness",NULL,DSETTING_SLIDER,DSETTING_PC,NULL},
    {SETTINGS_DISPLAY,D_ROTATION,ICON_ROTATE,"Auto-rotate","Display orientation",DSETTING_TOGGLE,DSETTING_ALL,NULL},
    {SETTINGS_SOUND,A_QS_VOLUME,ICON_SPEAKER,"Output volume",NULL,DSETTING_SLIDER,DSETTING_PC,NULL},
    {SETTINGS_SOUND,D_SETTINGS_MUTE,ICON_MUTE,"Mute",NULL,DSETTING_TOGGLE,DSETTING_PC,"Silence every output"},
    {SETTINGS_SOUND,D_SOUND,ICON_SPEAKER_BOX,"Sound mixer",NULL,DSETTING_ACTION,DSETTING_PC,"Output devices and the volume of each application"},
    {SETTINGS_SOUND,D_SOUND,ICON_SPEAKER,"Sound settings","Volume and audio output",DSETTING_PAGE,DSETTING_TOUCH,NULL},
    {SETTINGS_APPEARANCE,A_THEME,ICON_THEME,"Theme",NULL,DSETTING_PAGE,DSETTING_ALL,"Colors of the desktop and its windows"},
    {SETTINGS_APPEARANCE,A_GLASS,ICON_LAYERS,"Light and glass",NULL,DSETTING_PAGE,DSETTING_PC,"Quality, light and reflections"},
    {SETTINGS_APPEARANCE,D_SETTINGS_WALLPAPER_PAGE,ICON_IMAGE,"Wallpaper",NULL,DSETTING_PAGE,DSETTING_PC,"The picture behind the desktop"},
    {SETTINGS_APPEARANCE,D_SETTINGS_WALLPAPER,ICON_IMAGE,"Wallpaper",NULL,DSETTING_ACTION,DSETTING_TOUCH,NULL},
    {SETTINGS_APPEARANCE,D_SETTINGS_WALLPAPER_RESET,ICON_IMAGE,"Use theme wallpaper",NULL,DSETTING_ACTION,DSETTING_TOUCH,NULL},
    {SETTINGS_APPEARANCE,A_GLASS,ICON_SUN,"Glass",NULL,DSETTING_PAGE,DSETTING_TOUCH,NULL},
    {SETTINGS_APPEARANCE,A_ANIMATIONS,ICON_ANIMATION,"Animations",NULL,DSETTING_PAGE,DSETTING_ALL,"Motion between pages and windows"},
    {SETTINGS_APPEARANCE,D_DESKTOP_PANELS,ICON_TUNE,"Configure panel",NULL,DSETTING_ACTION,DSETTING_ALL,"Panels, dock and their items"},
    {SETTINGS_APPEARANCE,A_TERMINAL_THEME,ICON_TERM_COLORS,"Terminal colors",NULL,DSETTING_PAGE,DSETTING_ALL,"Background, text and palette"},
    {SETTINGS_INPUT,A_NAV_MODE,ICON_NAV,"Gestures","Navigation",DSETTING_PAGE,DSETTING_TOUCH,NULL},
    {SETTINGS_INPUT,A_NAV_MODE+1,ICON_NAV,"Buttons","Navigation",DSETTING_PAGE,DSETTING_TOUCH,NULL},
    {SETTINGS_INPUT,A_NAV_MODE+2,ICON_NAV,"Hidden","Navigation",DSETTING_PAGE,DSETTING_TOUCH,NULL},
    {SETTINGS_INPUT,D_SETTINGS_SHORTCUTS,ICON_KEYBOARD,"Keyboard shortcuts",NULL,DSETTING_ACTION,DSETTING_PC,
     "Key bindings and i3 or Sway import"},
    {SETTINGS_INPUT,D_PANEL_KEYBOARD,ICON_TERMINAL,"On-screen keyboard",NULL,DSETTING_ACTION,DSETTING_ALL,"Show or hide the keyboard"},
    {SETTINGS_INPUT,A_LANGUAGE,ICON_LANGUAGE,"Language",NULL,DSETTING_PAGE,DSETTING_ALL,NULL},
    {SETTINGS_SESSION,A_SYSTEM,ICON_INFO,"System information",NULL,DSETTING_PAGE,DSETTING_ALL,"Hardware, session and storage"},
    {SETTINGS_SESSION,A_POWER,A_POWER,"Power",NULL,DSETTING_PAGE,DSETTING_ALL,"Suspend, log out, restart or power off"},
    {SETTINGS_SESSION,D_LOCK,ICON_LOCK,"Lock session",NULL,DSETTING_ACTION,DSETTING_ALL,NULL},
    {SETTINGS_SESSION,D_SYSTEM_SETTINGS,ICON_TUNE,"System settings",NULL,DSETTING_ACTION,DSETTING_ALL,
     "The settings application of the system"},
};

static struct {
    int group;
    int64_t overview_scroll;
    bool keyboard,touch_action;
    char query[192];
    SettingsFocusable focus_order[G_N_ELEMENTS(desktop_setting_items)+96];
    size_t focus_count;
    int focus_action;
    App *app;
    /* One drag of an inline slider: its action, the drawn track and the level it shows. */
    int slider_action, slider_level;
    /* A page of a category drawn in place (Wallpaper), and a page asked for on the command line. */
    int subpage;
    const char *link;
} desktop_settings={.group=-1};

enum { DSETTINGS_SUB_NONE, DSETTINGS_SUB_WALLPAPER };

static bool desktop_settings_visible(const App *a){
    return desktop_mode&&a->screen==TOOLS&&!a->qs.visible;
}

static bool desktop_settings_prompt_page(const App *a){
    return a->screen==FILE_PROMPT&&(a->fs_prompt_kind==J_WIFI_SSID||a->fs_prompt_kind==J_WIFI_PASS||
                                    a->fs_prompt_kind==J_THEME_NAME);
}

/* Every page of the PC Settings window: drawn at fixed logical sizes beside the category column. */
static bool desktop_settings_window_fixed(const App *a){
    if(!desktop_mode||!desktop_own_glass_frame||g_strcmp0(desktop_window_page,"settings")||
       a->locked||a->qs.visible||a->mu.output_sheet)return false;
    switch(a->screen){
    case TOOLS: case THEME: case THEME_EDITOR: case GLASS_SETTINGS: case SYSTEM: case POWER: case POWER_MENU:
    case POWER_CONFIRM: case DISPLAY_SETTINGS: case WIFI: case ANIMATIONS: case LANGUAGE: case TERMINAL_THEME:
        return !a->bt.pairing_kind;
    case BT_PAGE: return true;
    case FILE_PROMPT: return desktop_settings_prompt_page(a)&&!a->bt.pairing_kind;
    default: return false;
    }
}

static bool desktop_settings_fixed(const App *a){
    return desktop_settings_window_fixed(a)&&a->screen==TOOLS&&!a->bt.pairing_kind;
}

static int desktop_settings_width(void){
    return MIN(desktop_file_output_width,CW);
}

static int desktop_settings_caption_controls(void){
    return desktop_settings_width()-DESKTOP_CONTENT_MARGIN_LP-3*DESKTOP_CONTROL_LP-8;
}

/* The overview: the six categories, or what the search found, before a category is chosen. */
static bool desktop_settings_overview(const App *a){
    return a->screen==TOOLS&&desktop_settings.group<0&&!desktop_settings.subpage;
}

static bool desktop_settings_split(const App *a){
    return desktop_settings_window_fixed(a)&&!desktop_settings_overview(a)&&
        desktop_file_output_width>=DSETTINGS_SPLIT_MIN_W&&desktop_file_output_height>=DSETTINGS_SPLIT_MIN_H;
}

/* The category a page belongs to: it stays lit in the column while the page is open. */
static int desktop_settings_screen_group(const App *a){
    switch(a->screen){
    case WIFI: case BT_PAGE: return SETTINGS_CONNECTIONS;
    case DISPLAY_SETTINGS: return SETTINGS_DISPLAY;
    case THEME: case THEME_EDITOR: case GLASS_SETTINGS: case ANIMATIONS: case TERMINAL_THEME: return SETTINGS_APPEARANCE;
    case LANGUAGE: return SETTINGS_INPUT;
    case SYSTEM: case POWER: case POWER_MENU: case POWER_CONFIRM: return SETTINGS_SESSION;
    case FILE_PROMPT: return a->fs_prompt_kind==J_THEME_NAME?SETTINGS_APPEARANCE:SETTINGS_CONNECTIONS;
    default: return desktop_settings.group;
    }
}

typedef struct { bool split; int band_x, band_w, bottom; Rect pane; } DesktopSettingsFrame;

/* The page band: canvas x 0..band_w maps to the window at band_x. Below the 48 lp caption the pane
 * starts with its header row; the column band (split only) lies below DSETTINGS_RAIL_CANVAS_Y. */
static DesktopSettingsFrame desktop_settings_frame(const App *a){
    DesktopSettingsFrame f={0};
    int width=desktop_file_output_width,height=desktop_file_output_height,pad=DESKTOP_CONTENT_MARGIN_LP;
    f.split=desktop_settings_split(a);
    f.bottom=MIN(height,f.split?DSETTINGS_RAIL_CANVAS_Y-pad:CH)-pad;
    if(f.split){
        int room=MAX(0,width-DSETTINGS_PANE_X);
        f.band_w=MIN(room,CW);
        f.band_x=DSETTINGS_PANE_X+(room-f.band_w)/2;
        f.pane=(Rect){DSETTINGS_PANE_GAP,SETTINGS_SEARCH_Y,MAX(0,f.band_w-2*DSETTINGS_PANE_GAP),0};
    }else{
        f.band_w=MIN(width,CW);
        f.band_x=(width-f.band_w)/2;
        f.pane=(Rect){pad,SETTINGS_SEARCH_Y,MAX(0,f.band_w-2*pad),0};
    }
    f.pane.h=MAX(0,f.bottom-f.pane.y);
    return f;
}

/* Below the pane's header: what a page scrolls. */
static Rect desktop_settings_body(const App *a){
    Rect pane=desktop_settings_frame(a).pane;
    int top=DSETTINGS_BODY_Y;
    return (Rect){pane.x,top,pane.w,MAX(0,pane.y+pane.h-top)};
}

/* A page's own column: at most WIDTH, centred in the pane. */
static Rect desktop_settings_column(Rect body,int width){
    int w=MIN(body.w,width);
    return (Rect){body.x+(body.w-w)/2,body.y,w,body.h};
}

/* Only the inherited touch keyboard uses its own canvas units. The search,
 * card grid and titlebar share one unit with the window's logical pixels. */
static double desktop_settings_keyboard_scale(void){
    int room=desktop_file_output_height-SETTINGS_VIEW_Y-64;
    return fmax(0.,fmin(DESKTOP_TOUCH_TARGET_LP/70.,
        fmin((double)desktop_settings_width()/CW,(double)room/SETTINGS_KEYBOARD_HEIGHT)));
}

static Rect desktop_settings_viewport(const App *a){
    if(!desktop_settings_overview(a))return desktop_settings_body(a);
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
    /* A narrow window has no column: its search field is the overview's. */
    if(desktop_settings_window_fixed(a)&&a->screen==TOOLS&&!desktop_settings_split(a)&&!desktop_settings.query[0])
        desktop_settings.group=-1;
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
    bool page=(desktop_settings_window_fixed(a)&&a->screen!=TOOLS)||mobile_settings_leaf_fixed(a);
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
    desktop_settings.app=a;
    desktop_settings.group=-1;
    desktop_settings.subpage=DSETTINGS_SUB_NONE;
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
    snprintf(label,sizeof(label),"%s %s %s %s",tr(item->label),tr(settings_groups[item->group].label),
             item->hint?tr(item->hint):"",item->detail&&item->scope==DSETTING_PC?tr(item->detail):"");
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

typedef struct {
    Rect box,clip;
    int font,lines,step;
    uint32_t color;
    bool strong,ceramic;
    char text[PATH_LEN];
} SettingsInk;

/* Settings pages only queue visible or partially visible labels. */
static SettingsInk settings_ink[96];
static unsigned settings_ink_count;
static bool settings_defer_ink;

typedef struct {
    Rect box,clip;
    int glyph;
    uint32_t color,cover;
} SettingsSymbol;

static SettingsSymbol settings_symbols[96];
static unsigned settings_symbol_count;

static bool desktop_settings_queue_symbol(App *a,int glyph,int x,int y,int size,uint32_t color)
{
    if(!settings_defer_ink||settings_symbol_count>=G_N_ELEMENTS(settings_symbols))return false;
    Rect clip=a->clip_active?a->clip:(Rect){0,0,CW,CH};
    if(x>=clip.x+clip.w||x+size<=clip.x||y>=clip.y+clip.h||y+size<=clip.y)return true;
    Rect box={x,y,size,size};
    settings_symbols[settings_symbol_count++]=(SettingsSymbol){
        .box=box,.clip=clip,.glyph=glyph,.color=color,.cover=glass_icon_cover_tint(a,box),
    };
    return true;
}

static void desktop_settings_label(App *a,Rect box,int font,int lines,uint32_t color,const char *s){
    int step=font==DESKTOP_FONT_SECONDARY?16:font==DESKTOP_FONT_TITLE?21:font==DESKTOP_FONT_CAPTION?25:18;
    if(settings_defer_ink&&settings_ink_count<G_N_ELEMENTS(settings_ink)&&box.w>0&&strlen(s)<PATH_LEN){
        Rect clip=a->clip_active?a->clip:(Rect){0,0,CW,CH};
        if(box.x>=clip.x+clip.w||box.x+box.w<=clip.x||box.y>=clip.y+clip.h||box.y+box.h<=clip.y)return;
        SettingsInk *label=&settings_ink[settings_ink_count++];
        label->box=box;
        label->clip=clip;
        label->font=font;
        label->lines=lines;
        label->step=step;
        label->color=color;
        label->strong=desktop_text_strong;
        label->ceramic=mainline_material_ceramic(font);
        copy(label->text,sizeof(label->text),s);
        return;
    }
    DesktopText *layout=desktop_layout(s,font,box.w,lines,nx(step),false);
    int top=box.y+(box.h-layout->lines*step)/2;
    desktop_paint_layout(a,nx(box.x),nx(top),color,layout);
}

static DesktopText *desktop_settings_paint_ink(const SettingsInk *label,uint32_t *pixels,int pitch,
                                                Bounds clip,int x,int y,int width,int height,double scale)
{
    bool strong=desktop_text_strong_use(label->strong);
    DesktopText *item=desktop_layout_scaled(label->text,label->font,label->box.w,label->lines,
                                          (int)lround(label->step*scale),false,scale);
    desktop_text_strong_use(strong);
    int top=y+(height-item->lines*item->spacing)/2;
    desktop_paint_raster_text(pixels,pitch,clip,x,top,width,label->color,item,label->ceramic);
    return item;
}

/* The standing page defers ink, but transition endpoints contain a complete canvas. */
static void desktop_settings_snapshot_ink(uint32_t *pixels)
{
    for(unsigned i=0;i<settings_ink_count;i++){
        const SettingsInk *label=&settings_ink[i];
        Rect box=label->box,clip=label->clip;
        Bounds bounds={MAX(0,nx(clip.x)),MAX(0,nx(clip.y)),MIN(NW,nx(clip.x+clip.w)),MIN(NH,nx(clip.y+clip.h))};
        desktop_settings_paint_ink(label,pixels,NW,bounds,nx(box.x),nx(box.y),nx(box.w),nx(box.h),canvas_unit);
    }
}

static void desktop_settings_group_icon(App *a,int glyph,int x,int y,int size,uint32_t c){
    switch(glyph){
    case ICON_THEME: case ICON_WIFI: case ICON_SUN: case ICON_DISPLAY: case ICON_SPEAKER:
    case ICON_NAV: case ICON_TUNE: case ICON_BACK: case ICON_SEARCH: case ICON_CLOSE:
    case ICON_CHECK: case ICON_CHEVRON:
        if(desktop_settings_queue_symbol(a,glyph,x,y,size,c))return;
        break;
    }
    if(glyph==ICON_THEME){
        if(mainline_material_draw_named(a,"appearance-cube",x,y,size,c))return;
        ICON_PATH(24,5,41,15,41,34,24,44,7,34,7,15,24,5);
        ICON_PATH(7,15,24,25,41,15);
        ICON_PATH(24,25,24,44);
    }else icon(a,glyph,x,y,size,c);
}

static void mobile_touch_halo(App *a,Rect r,int radius,int tone,bool down);
static void mobile_touch_face(App *a,Rect r,int radius,bool down);
static void desktop_settings_tile(App *a,Rect row,int id,int radius,int tone){
    /* A card without an action (id 0) does not glow under the pointer. */
    bool was_static=desktop_pane_static;
    desktop_pane_static=id==0;
    /* PC panes glow under the pointer in their own material (desktop_pane_glass); a phone's tile glows under the
       finger: its light halo first, the glass on it, then its lifted face. */
    bool touched=pressed(a,id)||(a->mouse_shown&&inside(row,a->mouse_x,a->mouse_y));
    bool glowing=desktop_mobile_session&&id&&touched;
    if(glowing)mobile_touch_halo(a,row,radius,tone,pressed(a,id));
    if(tone>=0){
        uint32_t color=ui_theme->tile_fill[tone];
        if(ui_effects==FX_OFF){
            flat_fill(a,row,radius,color);
        }else{
            int previous_tone=fx_tone;
            fx_tone=tone;
            glass_inlay=true;
            if(!gg_mode&&!glowing)float_shadow(a,row,radius,42);
            liquid_glass(a,row,radius,true,mix_rgb(color,0xffffffu,28),color,fx_light()?210u:156u);
            /* The material takes the pigment. The symbol is inlaid when the control draws it. */
            glass_close_inlay(a,row,(Rect){0});
            fx_tone=previous_tone;
        }
    }else{
        desktop_tile_surface(a,row,radius,id);
        glass_close_inlay(a,row,(Rect){0});
    }
    desktop_pane_static=was_static;
    if(glowing)mobile_touch_face(a,row,radius,pressed(a,id));
    else if(id&&!desktop_mobile_session&&!desktop_pc_glass()&&touched)
        veil(a,row,radius,ORANGE,pressed(a,id)?58u:24u);
    if(id)glass_icon_cover_set(a,row,tone>=0?ui_theme->tile_fill[tone]:PANEL2);
}

static void desktop_settings_row_fixed(App *a,Rect row,int id,int glyph,const char *label,
                                       const char *detail,bool enabled,bool chosen,int tone){
    int radius=tone>=0?16:12;
    int panes_before=gg_count;
    desktop_settings_tile(a,row,id,radius,tone);
    if(tone>=0&&!desktop_mobile_session&&ui_theme->material==MATERIAL_DAYLIGHT&&
       gg_mode&&gg_count==panes_before+1&&gg.panes[panes_before].kind==GG_INLAID_BUTTON)
        gg.panes[panes_before].kind=GG_DESKTOP_DAYLIGHT_TILE;
    /* A category's glyph as large as on the render 05, where it spans 2.5 times its name's capitals: 32 lp in a
       60 lp tile (the glyph fills about 80% of its box). */
    const int glyph_size=32;
    desktop_settings_group_icon(a,glyph,row.x+16,row.y+(row.h-glyph_size)/2,glyph_size,enabled?ORANGE:MUTED);
    Rect title={row.x+60,row.y,row.w-94,row.h};
    if(detail)title.h=34;
    /* A category tile's name is bold, as on the render 05 (desktop_text.h). */
    bool strong=desktop_text_strong_use(tone>=0);
    desktop_settings_label(a,title,DESKTOP_FONT_BODY,detail?1:2,enabled?TEXT:MUTED,tr(label));
    desktop_text_strong_use(strong);
    if(detail){
        Rect line={title.x,row.y+27,title.w,24};
        desktop_settings_label(a,line,DESKTOP_FONT_SECONDARY,1,MUTED,tr(detail));
    }
    desktop_settings_group_icon(a,chosen?ICON_CHECK:ICON_CHEVRON,row.x+row.w-30,row.y+(row.h-18)/2,18,
                                chosen?ORANGE:MUTED);
}

static bool desktop_setting_enabled(const DesktopSetting *item){
    return item->id==D_ROTATION?desktop_can_rotate():item->id==D_LOCK?desktop_state.locker:
        item->id==D_PANEL_KEYBOARD?desktop_system_keyboard_available():true;
}

static bool desktop_setting_selected(const App *a,const DesktopSetting *item,bool enabled){
    return (item->id>=A_NAV_MODE&&item->id<A_NAV_MODE+3&&a->nav_mode==(unsigned)(item->id-A_NAV_MODE))||
        (item->id==D_ROTATION&&enabled&&desktop_rotation_enabled());
}

/* What a PC row can do now. A row whose service is missing stays, muted, with the reason. */
static bool desktop_setting_available(const App *a,const DesktopSetting *item){
    switch(item->id){
    case A_QS_VOLUME: case D_SETTINGS_MUTE: return a->sound_available;
    case A_QS_BRIGHTNESS: return display_slider_ready(a);
    default: return desktop_setting_enabled(item);
    }
}

static const char *desktop_setting_reason(const App *a,const DesktopSetting *item){
    if(desktop_setting_available(a,item))return item->detail?item->detail:item->hint;
    switch(item->id){
    case A_QS_VOLUME: case D_SETTINGS_MUTE: return "Audio output unavailable";
    case A_QS_BRIGHTNESS: return "No adjustable backlight";
    case D_ROTATION: return "No orientation sensor";
    case D_LOCK: return "No screen locker in this session";
    case D_PANEL_KEYBOARD: return "No on-screen keyboard installed";
    default: return "Unavailable";
    }
}

/* A tile tone's own light: its ink brightened to full value, a little toward white. Over its tile it deepens the
 * colour without greying it (the ink itself is dark on light themes: laid over apricot it read as toast). */
static uint32_t desktop_settings_tone_light(int tone){
    uint32_t ink=tone>=0&&tone<6?ui_theme->tile_ink[tone]:ORANGE;
    unsigned r=ink>>16&255u,g=ink>>8&255u,b=ink&255u,top=MAX(r,MAX(g,b));
    if(!top)return ink;
    uint32_t bright=(r*255u/top)<<16|(g*255u/top)<<8|b*255u/top;
    return mix_rgb(bright,0xffffffu,40u);
}

/* Light around the body, never a line (2026-12-03, the owner): the chosen category glows in its
 * own tone. The halo fades within 8 lp, inside the column band's margin. */
static void desktop_settings_glow(App *a,Rect r,int radius,int tone){
    if(ui_effects==FX_OFF)return;
    uint32_t base=tone>=0&&tone<6?desktop_settings_tone_light(tone):ORANGE;
    uint32_t halo=fx_light()?mix_rgb(base,0xffffffu,90u):mix_rgb(base,0xffffffu,40u);
    fx_over(a,(Rect){r.x-10,r.y-10,r.w+20,r.h+20});
    canvas_drop_shadow(a->pixels,canvas_bounds(a),nx(r.x),nx(r.y),nx(r.x+r.w),nx(r.y+r.h),(float)radius*canvas_unit,
                       0,0,nx(8),halo,fx_light()?230u:170u);
}

static void desktop_settings_switch(App *a,Rect track,bool on,bool enabled){
    flat_fill(a,track,track.h/2,on&&enabled?ORANGE:LINE);
    int knob=track.h/2-3;
    vector_circle(a,on&&enabled?track.x+track.w-track.h/2:track.x+track.h/2,track.y+track.h/2,knob,knob,ui_theme->knob);
}

/* − track + of a 40 lp slider. The track is one control: a press or a drag sets the level
 * (desktop_settings_slider_pointer), and assistive clients see it as a slider. */
static Rect desktop_settings_slider_track(Rect hit){
    return (Rect){hit.x+10,hit.y+hit.h/2-3,MAX(1,hit.w-20),6};
}

static void desktop_settings_slider(App *a,Rect area,int track_action,int down_action,int up_action,int level,
                                    int low,int high,bool wraps,bool enabled,const char *name,const char *keys,int offset){
    char label[160];
    Rect minus={area.x,area.y,DESKTOP_CONTROL_LP,DESKTOP_CONTROL_LP};
    Rect plus={area.x+area.w-DESKTOP_CONTROL_LP,area.y,DESKTOP_CONTROL_LP,DESKTOP_CONTROL_LP};
    Rect hit={minus.x+minus.w+4,area.y,MAX(1,plus.x-4-(minus.x+minus.w+4)),DESKTOP_CONTROL_LP};
    if(desktop_settings.slider_action==track_action&&a->pointer_down)level=desktop_settings.slider_level;
    level=CLAMP(level,low,high);
    Rect track=desktop_settings_slider_track(hit);
    int knob=track.x+(int)((int64_t)track.w*(level-low)/MAX(1,high-low));
    flat_fill(a,track,3,LINE);
    if(enabled&&knob>track.x)flat_fill(a,(Rect){track.x,track.y,knob-track.x,track.h},3,ORANGE);
    if(enabled){
        vector_circle(a,knob,track.y+3,9,9,mix_rgb(LINE,TEXT,40u));
        vector_circle(a,knob,track.y+3,8,8,ui_theme->knob);
    }
    /* Tab reaches − and +; the track answers the pointer and assistive clients. */
    register_labeled_button(a,hit,track_action,enabled,0,tr(name));
    Rect sides[]={minus,plus};
    for(int up=0;up<2;up++){
        Rect key=sides[up];
        int id=up?up_action:down_action,cx=key.x+key.w/2,cy=key.y+key.h/2;
        bool usable=enabled&&(wraps||(up?level<high:level>low));
        desktop_settings_tile(a,key,id,12,-1);
        if(!mainline_material_draw_named(a,up?"plus":"minus",cx-11,cy-11,22,usable?TEXT:MUTED)){
            line(a,cx-7,cy,cx+7,cy,2,usable?TEXT:MUTED);
            if(up)line(a,cx,cy-7,cx,cy+7,2,usable?TEXT:MUTED);
        }
        snprintf(label,sizeof(label),"%s %s",tr(keys),up?"+":"−");
        desktop_settings_control(a,key,id,usable,label,offset);
    }
}

/* The page header: Back, the page's sign and its name. Back and Escape go one level up. */
static void desktop_settings_header(App *a,const char *title,int glyph){
    Rect pane=desktop_settings_frame(a).pane;
    Rect back={pane.x,pane.y,DESKTOP_CONTROL_LP,DESKTOP_CONTROL_LP};
    desktop_settings_tile(a,back,A_BACK,12,-1);
    desktop_settings_group_icon(a,ICON_BACK,back.x+9,back.y+9,22,ORANGE);
    desktop_settings_control(a,back,A_BACK,true,"Back",-1);
    int x=back.x+back.w+DESKTOP_GRID_GAP_LP;
    if(glyph){desktop_settings_group_icon(a,glyph,x,pane.y+9,22,ORANGE);x+=34;}
    desktop_settings_label(a,(Rect){x,pane.y,pane.x+pane.w-x,DESKTOP_CONTROL_LP},DESKTOP_FONT_TITLE,1,TEXT,tr(title));
}

static void desktop_settings_search_field(App *a,Rect search){
    bool searching=desktop_settings.query[0];
    Rect field=search;
    if(searching)field.w-=DESKTOP_CONTROL_LP+8;
    desktop_settings_tile(a,field,D_SETTINGS_SEARCH,12,-1);
    desktop_settings_group_icon(a,ICON_SEARCH,field.x+12,field.y+9,22,ORANGE);
    desktop_settings_label(a,(Rect){field.x+44,field.y,field.w-52,field.h},DESKTOP_FONT_BODY,1,
        searching?TEXT:MUTED,searching?desktop_settings.query:tr("Search settings"));
    desktop_settings_control(a,field,D_SETTINGS_SEARCH,true,"Search settings",-1);
    if(searching){
        Rect clear={field.x+field.w+8,field.y,DESKTOP_CONTROL_LP,field.h};
        desktop_settings_tile(a,clear,D_SETTINGS_CLEAR,12,-1);
        desktop_settings_group_icon(a,ICON_CLOSE,clear.x+9,clear.y+9,22,ORANGE);
        desktop_settings_control(a,clear,D_SETTINGS_CLEAR,true,"Clear search",-1);
    }
}

/* The category column, drawn in its own canvas band (layout_settings_window places it). */
static void desktop_settings_rail(App *a){
    const int x=DSETTINGS_RAIL_X,top=DSETTINGS_RAIL_CANVAS_Y+DSETTINGS_RAIL_PAD;
    bool previous=a->clip_active;
    a->clip_active=false;
    desktop_settings_search_field(a,(Rect){x,top,DSETTINGS_RAIL_W,DESKTOP_CONTROL_LP});
    int current=a->screen==TOOLS&&desktop_settings.query[0]?-1:desktop_settings_screen_group(a);
    for(int group=0;group<SETTINGS_GROUPS;group++){
        Rect row={x,top+DESKTOP_CONTROL_LP+DESKTOP_GRID_GAP_LP+group*DSETTINGS_RAIL_STEP,DSETTINGS_RAIL_W,DSETTINGS_RAIL_ROW};
        bool chosen=group==current;
        int id=D_SETTINGS_GROUP+group;
        if(chosen)desktop_settings_glow(a,row,14,group);
        desktop_settings_tile(a,row,id,14,group);
        /* The chosen category glows in its own tile's tone (2026-12-04, render review 13/17/22): the accent laid
           over apricot or mint read as a dirty beige or grey teal; the tone's own light keeps the colour clean, and
           on lavender it stays close to the accent's indigo, as on the renders 14/16. */
        if(chosen)veil(a,row,14,desktop_settings_tone_light(group),fx_light()?64u:52u);
        int glyph=group==SETTINGS_DISPLAY?ICON_SUN:settings_groups[group].icon;
        /* The column's glyphs follow the overview's (render 16): 26 lp in a 44 lp row. */
        const int glyph_size=26;
        desktop_settings_group_icon(a,glyph,row.x+12,row.y+(row.h-glyph_size)/2,glyph_size,ORANGE);
        desktop_settings_label(a,(Rect){row.x+50,row.y,row.w-(chosen?58:84),row.h},DESKTOP_FONT_BODY,1,TEXT,
                               tr(settings_groups[group].label));
        if(!chosen)desktop_settings_group_icon(a,ICON_CHEVRON,row.x+row.w-28,row.y+(row.h-18)/2,18,MUTED);
        desktop_settings_control(a,row,id,true,settings_groups[group].label,-1);
    }
    a->clip_active=previous;
}

/* The frame of every page in the split window: the column, the header, and the body to draw in. */
static Rect desktop_settings_page_begin(App *a,const char *title,int glyph){
    desktop_settings.focus_count=0;
    if(desktop_settings_split(a))desktop_settings_rail(a);
    desktop_settings_header(a,title,glyph);
    return desktop_settings_body(a);
}

/* Shadows and glows reach past a control. A page clips only its scroll edges, at the band's width. */
static void desktop_settings_clip(App *a,Rect body){
    DesktopSettingsFrame f=desktop_settings_frame(a);
    a->clip=(Rect){0,body.y,f.band_w,body.h};
    a->clip_active=true;
}

static void desktop_settings_scrollbar(App *a,Rect body,int64_t scroll,int64_t content){
    if(content<=body.h||body.h<=0)return;
    DesktopSettingsFrame f=desktop_settings_frame(a);
    int x=MIN(body.x+body.w+6,f.band_w-6);
    scroll_indicator(a,(Rect){x,body.y,3,body.h},scroll,content,ORANGE);
}

/* One row of a category or of the search: its sign, name and note, and its control on the right. */
static void desktop_settings_item(App *a,Rect row,const DesktopSetting *item,int tone,int offset,bool searching){
    bool enabled=desktop_setting_available(a,item);
    const char *note=searching?settings_groups[item->group].label:desktop_setting_reason(a,item);
    char amount[48]="";
    bool slider=item->kind==DSETTING_SLIDER;
    int level=0;
    if(item->id==A_QS_VOLUME)level=a->sound_volume;
    else if(item->id==A_QS_BRIGHTNESS)level=(int)display_shown_percent(a);
    if(slider&&enabled){
        if(desktop_settings.slider_action==item->id&&a->pointer_down)level=desktop_settings.slider_level;
        snprintf(amount,sizeof(amount),"%d%%",level);
        if(item->id==A_QS_VOLUME&&desktop_sound_muted())snprintf(amount,sizeof(amount),"%d%% · %s",level,tr("Muted"));
        note=amount;
    }
    bool visible=row.y+row.h>a->clip.y&&row.y<a->clip.y+a->clip.h;
    int control_w=slider?MIN(260,row.w*45/100):item->kind==DSETTING_TOGGLE?62:34;
    if(visible){
        desktop_settings_tile(a,row,slider?0:item->id,16,enabled?tone:-1);
        desktop_settings_group_icon(a,item->icon,row.x+16,row.y+(row.h-22)/2,22,enabled?ORANGE:MUTED);
        Rect title={row.x+52,row.y+8,row.w-64-control_w,22};
        if(!note||!*note)title=(Rect){row.x+52,row.y,row.w-64-control_w,row.h};
        desktop_settings_label(a,title,DESKTOP_FONT_BODY,1,enabled?TEXT:MUTED,tr(item->label));
        if(note&&*note)desktop_settings_label(a,(Rect){title.x,row.y+30,title.w,20},DESKTOP_FONT_SECONDARY,1,MUTED,
                                              note==amount?note:tr(note));
        if(item->kind==DSETTING_TOGGLE){
            bool on=item->id==D_ROTATION?desktop_rotation_enabled():item->id==D_SETTINGS_MUTE?desktop_sound_muted():false;
            desktop_settings_switch(a,(Rect){row.x+row.w-62,row.y+(row.h-24)/2,46,24},on,enabled);
        }else if(!slider)desktop_settings_group_icon(a,ICON_CHEVRON,row.x+row.w-30,row.y+(row.h-18)/2,18,
                                                    enabled?MUTED:LINE);
    }
    if(slider){
        Rect area={row.x+row.w-12-control_w,row.y+(row.h-DESKTOP_CONTROL_LP)/2,control_w,DESKTOP_CONTROL_LP};
        bool volume=item->id==A_QS_VOLUME;
        desktop_settings_slider(a,area,item->id,volume?D_SETTINGS_VOLUME_DOWN:D_SETTINGS_LIGHT_DOWN,
                                volume?D_SETTINGS_VOLUME_UP:D_SETTINGS_LIGHT_UP,level,volume?0:1,100,false,enabled,
                                item->label,item->label,offset+(row.h-DESKTOP_CONTROL_LP)/2);
    }else desktop_settings_control(a,row,item->id,enabled,item->label,offset);
}

/* The six categories as the reference grid: 288 x 60 lp tiles, two columns when they fit. */
static void desktop_settings_overview_grid(App *a,Rect view){
    int available=view.w-2*DESKTOP_CONTENT_MARGIN_LP;
    int columns=available>=SETTINGS_TWO_COLUMNS_LP?2:1;
    int gap=DESKTOP_GRID_GAP_LP,width=MIN(available,DESKTOP_SETTINGS_TILE_WIDTH_LP);
    int grid_width=columns*width+(columns-1)*gap,left=(view.w-grid_width)/2;
    int stride=DESKTOP_SETTINGS_TILE_HEIGHT_LP+gap,rows=(SETTINGS_GROUPS+columns-1)/columns;
    a->tools_content=MAX(1,rows*stride-gap+8);
    a->tools_scroll=MIN(a->tools_scroll,tools_max_scroll(a));
    for(int n=0;n<SETTINGS_GROUPS;n++){
        /* Three paired rows reproduce the reference's two columns. The
         * same reading order survives on a single narrow column. */
        int group=(n%2)*3+n/2;
        int offset=4+(n/columns)*stride;
        Rect row={left+(n%columns)*(width+gap),view.y+offset-(int)a->tools_scroll,width,DESKTOP_SETTINGS_TILE_HEIGHT_LP};
        int action=D_SETTINGS_GROUP+group,glyph=group==SETTINGS_DISPLAY?ICON_SUN:settings_groups[group].icon;
        if(row.y+row.h>view.y&&row.y<view.y+view.h)
            desktop_settings_row_fixed(a,row,action,glyph,settings_groups[group].label,NULL,true,false,group);
        desktop_settings_control(a,row,action,true,settings_groups[group].label,offset);
    }
}

/* ---- Wallpaper: the picture behind the desktop, the photo chosen in Files or the theme's own. */
static struct {
    bool custom, loaded;
    time_t mtime; off_t size;
    const Theme *theme;
    int w, h;
    uint8_t *rgba;
} desktop_wallpaper_thumb;

static void desktop_wallpaper_cover(const uint8_t *rgb,int iw,int ih,int w,int h,int radius){
    for(int y=0;y<h;y++)for(int x=0;x<w;x++){
        /* Cover: the shorter side fills the box, the longer one is cut evenly. */
        double scale=fmax((double)w/iw,(double)h/ih);
        int sx=CLAMP((int)((x-(w-iw*scale)/2)/scale),0,iw-1),sy=CLAMP((int)((y-(h-ih*scale)/2)/scale),0,ih-1);
        const uint8_t *in=rgb+((size_t)sy*iw+sx)*3;
        uint8_t *out=desktop_wallpaper_thumb.rgba+((size_t)y*w+x)*4;
        out[0]=in[0];out[1]=in[1];out[2]=in[2];
        int cx=x<radius?radius-x:x>=w-radius?x-(w-radius-1):0,cy=y<radius?radius-y:y>=h-radius?y-(h-radius-1):0;
        double d=sqrt((double)cx*cx+(double)cy*cy)-radius;
        out[3]=cx&&cy?(uint8_t)CLAMP((int)lround((.5-d)*255),0,255):255;
    }
}

static void desktop_wallpaper_load(int w,int h){
    char path[PATH_LEN];
    struct stat status;
    bool custom=desktop_independent_wallpaper()&&desktop_wallpaper_path(path,sizeof(path))&&stat(path,&status)==0;
    /* The chrome paints these themes' own pictures (desktop_chrome.py refresh_wallpaper). */
    bool themed=false;
    if(!custom&&(!strcmp(ui_theme->code,"daylight")||!strcmp(ui_theme->code,"aurora"))){
        const char *lib=getenv("MAINLINE_SHELL_LIBDIR");
        snprintf(path,sizeof(path),"%s/wallpaper-%s.png",lib?lib:"/usr/lib/mainline-shell",ui_theme->code);
        themed=stat(path,&status)==0;
    }
    if(desktop_wallpaper_thumb.loaded&&desktop_wallpaper_thumb.custom==custom&&desktop_wallpaper_thumb.w==w&&
       desktop_wallpaper_thumb.h==h&&(custom?desktop_wallpaper_thumb.mtime==status.st_mtime&&
       desktop_wallpaper_thumb.size==status.st_size:desktop_wallpaper_thumb.theme==ui_theme))return;
    free(desktop_wallpaper_thumb.rgba);
    memset(&desktop_wallpaper_thumb,0,sizeof(desktop_wallpaper_thumb));
    desktop_wallpaper_thumb.custom=custom;desktop_wallpaper_thumb.loaded=true;desktop_wallpaper_thumb.theme=ui_theme;
    desktop_wallpaper_thumb.w=w;desktop_wallpaper_thumb.h=h;
    if(custom){desktop_wallpaper_thumb.mtime=status.st_mtime;desktop_wallpaper_thumb.size=status.st_size;}
    if(w<=0||h<=0||!(desktop_wallpaper_thumb.rgba=malloc((size_t)w*h*4)))return;
    int radius=nx(14);
    if(custom||themed){
        int iw=0,ih=0,channels;
        gchar *data=NULL;gsize length=0;
        uint8_t *image=NULL;
        if(status.st_size>0&&status.st_size<64*1024*1024&&g_file_get_contents(path,&data,&length,NULL)&&length<INT_MAX)
            image=stbi_load_from_memory((const stbi_uc*)data,(int)length,&iw,&ih,&channels,3);
        g_free(data);
        if(image&&iw>0&&ih>0){desktop_wallpaper_cover(image,iw,ih,w,h,radius);stbi_image_free(image);return;}
        if(image)stbi_image_free(image);
    }
    const ThemeFile *file=NULL;
    for(unsigned n=0;n<theme_file_count;n++)if(&theme_files[n].theme==ui_theme)file=&theme_files[n];
    unsigned iw=0,ih=0;
    const uint8_t *preview=theme_preview_image(ui_theme,file,&iw,&ih);
    if(preview&&iw&&ih){desktop_wallpaper_cover(preview,(int)iw,(int)ih,w,h,radius);return;}
    free(desktop_wallpaper_thumb.rgba);desktop_wallpaper_thumb.rgba=NULL;
}

/* A photo chosen from Wallpaper in the Settings window brings the window back to that page. */
static bool desktop_settings_wallpaper_done(App *a){
    if(!desktop_own_glass_frame||g_strcmp0(desktop_window_page,"settings"))return false;
    screen(a,TOOLS);
    desktop_settings.group=SETTINGS_APPEARANCE;
    desktop_settings.subpage=DSETTINGS_SUB_WALLPAPER;
    desktop_settings.query[0]=0;
    a->tools_scroll=0;
    a->dirty=true;
    return true;
}

static void desktop_settings_wallpaper(App *a){
    Rect body=desktop_settings_page_begin(a,"Wallpaper",ICON_IMAGE);
    Rect view=desktop_settings_column(body,DSETTINGS_PAGE_W);
    const int gap=DESKTOP_GRID_GAP_LP;
    int picture_w=MIN(view.w-32,448),picture_h=picture_w*9/16;
    Rect card={view.x,body.y-(int)a->tools_scroll,view.w,picture_h+76};
    a->tools_content=card.h+gap+DESKTOP_CONTROL_LP+gap+48;
    a->tools_scroll=MIN(a->tools_scroll,tools_max_scroll(a));
    card.y=body.y-(int)a->tools_scroll;
    Rect previous=a->clip;bool clipped=a->clip_active;
    desktop_settings_clip(a,body);
    desktop_settings_tile(a,card,0,18,3);
    Rect picture={card.x+(card.w-picture_w)/2,card.y+16,picture_w,picture_h};
    desktop_wallpaper_load(nx(picture.x+picture.w)-nx(picture.x),nx(picture.y+picture.h)-nx(picture.y));
    if(desktop_wallpaper_thumb.rgba){
        fx_over(a,picture);
        canvas_rgba(a->pixels,canvas_bounds(a),nx(picture.x),nx(picture.y),desktop_wallpaper_thumb.rgba,
                    desktop_wallpaper_thumb.w,desktop_wallpaper_thumb.h);
    }else flat_fill(a,picture,14,BG);
    tile_outline(a,picture,14,1,0xffffffu,150);
    char caption[160];
    if(desktop_wallpaper_thumb.custom)copy(caption,sizeof(caption),tr("Your photo"));
    else snprintf(caption,sizeof(caption),"%s: %s",tr("Theme wallpaper"),ui_theme->name);
    desktop_settings_label(a,(Rect){card.x+16,picture.y+picture.h+12,card.w-32,26},DESKTOP_FONT_BODY,1,TEXT,caption);
    desktop_settings_label(a,(Rect){card.x+16,picture.y+picture.h+36,card.w-32,22},DESKTOP_FONT_SECONDARY,1,MUTED,
                           tr("Open a photo and choose Set as background"));
    int y=card.y+card.h+gap,w=MIN(220,(view.w-gap)/2);
    static const struct {int id;const char *label;int glyph;} keys[]={
        {D_SETTINGS_WALLPAPER,"Choose a photo",ICON_IMAGE},{D_SETTINGS_WALLPAPER_RESET,"Use theme wallpaper",ICON_ROTATE},
    };
    for(int n=0;n<2;n++){
        Rect key={view.x+n*(w+gap),y,w,DESKTOP_CONTROL_LP};
        bool usable=ui_free(a)&&(n==0||(desktop_independent_wallpaper()&&desktop_has_wallpaper()));
        if(key.y+key.h>a->clip.y&&key.y<a->clip.y+a->clip.h){
            desktop_settings_tile(a,key,keys[n].id,12,usable&&n==0?3:-1);
            if(usable&&n==0)veil(a,key,12,ORANGE,200);
            icon(a,keys[n].glyph,key.x+12,key.y+10,20,!usable?MUTED:n==0?ON_ORANGE:ORANGE);
            desktop_settings_label(a,(Rect){key.x+42,key.y,key.w-50,key.h},DESKTOP_FONT_BODY,1,
                                   !usable?MUTED:n==0?ON_ORANGE:TEXT,tr(keys[n].label));
        }
        desktop_settings_control(a,key,keys[n].id,usable,keys[n].label,key.y-body.y+(int)a->tools_scroll);
    }
    a->clip=previous;a->clip_active=clipped;
}

static void desktop_tools_fixed(App *a,const DesktopSetting *const *shown,int count,bool overview,bool searching){
    desktop_settings.focus_count=0;
    if(desktop_settings.subpage==DSETTINGS_SUB_WALLPAPER&&!searching){desktop_settings_wallpaper(a);return;}
    if(desktop_settings_overview(a)){
        Rect view=desktop_settings_viewport(a);
        int available=view.w-2*DESKTOP_CONTENT_MARGIN_LP;
        int field_width=MIN(available,2*DESKTOP_SETTINGS_TILE_WIDTH_LP+DESKTOP_GRID_GAP_LP);
        desktop_settings_search_field(a,(Rect){(view.w-field_width)/2,SETTINGS_SEARCH_Y,field_width,DESKTOP_CONTROL_LP});
        Rect previous=a->clip;bool clipped=a->clip_active;
        a->clip=(Rect){0,view.y,view.w,view.h};a->clip_active=true;
        if(overview)desktop_settings_overview_grid(a,view);
        else{
            Rect list={(view.w-field_width)/2,view.y+4,field_width,view.h};
            a->tools_content=MAX(1,count*DSETTINGS_ROW_STEP);
            a->tools_scroll=MIN(a->tools_scroll,tools_max_scroll(a));
            for(int n=0;n<count;n++){
                int offset=4+n*DSETTINGS_ROW_STEP;
                Rect row={list.x,view.y+offset-(int)a->tools_scroll,list.w,DSETTINGS_ROW_H};
                desktop_settings_item(a,row,shown[n],(shown[n]->group+n)%6,offset,true);
            }
            if(!count)desktop_settings_label(a,(Rect){list.x,view.y+8,list.w,32},DESKTOP_FONT_BODY,1,MUTED,
                                            tr("No settings found"));
        }
        a->clip=previous;a->clip_active=clipped;
        scroll_indicator(a,(Rect){view.w-8,view.y,3,view.h},a->tools_scroll,a->tools_content,ORANGE);
        if(desktop_settings.keyboard)render_keyboard(a);
        return;
    }
    int group=desktop_settings.group;
    Rect body=desktop_settings_page_begin(a,searching?"Search results":settings_groups[group].label,
                                          searching?ICON_SEARCH:group==SETTINGS_DISPLAY?ICON_SUN:settings_groups[group].icon);
    Rect list=desktop_settings_column(body,DSETTINGS_PAGE_W+80);
    a->tools_content=MAX(1,count*DSETTINGS_ROW_STEP);
    a->tools_scroll=MIN(a->tools_scroll,tools_max_scroll(a));
    Rect previous=a->clip;bool clipped=a->clip_active;
    desktop_settings_clip(a,body);
    for(int n=0;n<count;n++){
        int offset=n*DSETTINGS_ROW_STEP;
        Rect row={list.x,body.y+offset-(int)a->tools_scroll,list.w,DSETTINGS_ROW_H};
        desktop_settings_item(a,row,shown[n],(shown[n]->group+n)%6,offset,searching);
    }
    if(!count)desktop_settings_label(a,(Rect){list.x,body.y,list.w,32},DESKTOP_FONT_BODY,1,MUTED,tr("No settings found"));
    a->clip=previous;a->clip_active=clipped;
    desktop_settings_scrollbar(a,list,a->tools_scroll,a->tools_content);
    if(desktop_settings.keyboard)render_keyboard(a);
}

/* A list of choices with one chosen: Animations, Language and Terminal colors. The choice glows. */
static void desktop_settings_choice(App *a,Rect row,int id,const char *label,const char *note,bool chosen,int tone,
                                    int offset,bool raw){
    if(row.y+row.h>a->clip.y&&row.y<a->clip.y+a->clip.h){
        if(chosen)desktop_settings_glow(a,row,16,tone);
        desktop_settings_tile(a,row,id,16,chosen?tone:-1);
        Rect title={row.x+16,row.y+(note?8:0),row.w-72,note?22:row.h};
        raw_text(raw);desktop_settings_label(a,title,DESKTOP_FONT_BODY,1,TEXT,raw?label:tr(label));raw_text(false);
        if(note)desktop_settings_label(a,(Rect){title.x,row.y+30,title.w,20},DESKTOP_FONT_SECONDARY,1,MUTED,tr(note));
        int cx=row.x+row.w-30,cy=row.y+row.h/2;
        if(chosen){
            vector_circle(a,cx,cy,11,11,ORANGE);
            icon(a,ICON_CHECK,cx-7,cy-7,14,ON_ORANGE);
        }else vector_circle(a,cx,cy,10,2,MUTED);
    }
    desktop_settings_control(a,row,id,ui_free(a),label,offset);
}

static const char *const desktop_animation_notes[ANIMATION_COUNT]={
    "The page grows out of the tile, with its icon","The page grows while the one behind goes soft",
    "Pages slide sideways, without blur","Pages melt into each other, without blur",
    "The old page blurs away and the new one sharpens","Pages and windows change at once",
};

static void desktop_settings_choices_page(App *a){
    bool animations=a->screen==ANIMATIONS,language=a->screen==LANGUAGE;
    Rect body=desktop_settings_page_begin(a,animations?"Animations":language?"Language":"Terminal colors",
                                          animations?ICON_ANIMATION:language?ICON_LANGUAGE:ICON_TERM_COLORS);
    Rect list=desktop_settings_column(body,DSETTINGS_PAGE_W);
    int row_h=animations?DSETTINGS_ROW_H:language?DESKTOP_CONTROL_LP+8:DSETTINGS_ROW_H,step=row_h+8;
    int count=animations?(int)ANIMATION_COUNT:language?LANGUAGE_COUNT:TERMINAL_SCHEME_COUNT;
    int extra=0;
    if(!animations&&!language)for(unsigned n=0;n<theme_file_count;n++)if(theme_file_terminal(&theme_files[n]))extra++;
    a->page_content=(count+extra)*step+(animations||language?0:DESKTOP_CONTROL_LP+8);
    a->page_scroll=MIN(a->page_scroll,page_max_scroll(a));
    Rect previous=a->clip;bool clipped=a->clip_active;
    desktop_settings_clip(a,body);
    int y=body.y-(int)a->page_scroll;
    for(int n=0;n<count;n++,y+=step){
        Rect row={list.x,y,list.w,row_h};
        if(animations){
            static const char *const names[ANIMATION_COUNT]={"Zoom","Zoom with blur","Slide","Fade","Blur dissolve","Off"};
            desktop_settings_choice(a,row,A_ANIMATION_ITEM+n,names[n],desktop_animation_notes[n],(int)a->animation==n,
                                    (SETTINGS_APPEARANCE+n)%6,y-body.y+(int)a->page_scroll,false);
        }else if(language){
            desktop_settings_choice(a,row,A_LANGUAGE_ITEM+n,language_names[n],NULL,(int)ui_language==n,
                                    (SETTINGS_INPUT+n)%6,y-body.y+(int)a->page_scroll,true);
        }else{
            const TerminalScheme *t=&terminal_schemes[n];
            desktop_settings_choice(a,row,A_TERMINAL_THEME_ITEM+n,t->name,NULL,t==ui_terminal,(SETTINGS_APPEARANCE+n)%6,
                                    y-body.y+(int)a->page_scroll,false);
            const uint32_t *palette=t->follow_theme?ui_theme->terminal_palette:t->palette;
            static const uint32_t model[16]=TM_ANSI_PALETTE;
            if(!palette)palette=model;
            uint32_t bg=t->follow_theme?ui_theme->terminal_bg:t->bg;
            if(row.y+row.h>a->clip.y&&row.y<a->clip.y+a->clip.h){
                Rect sample={row.x+row.w-60-6*18-14,row.y+(row.h-24)/2,6*18+12,24};
                flat_fill(a,sample,12,bg);
                for(int c=0;c<6;c++)vector_circle(a,sample.x+15+c*18,sample.y+12,6,6,palette[c+1]);
            }
        }
    }
    if(!animations&&!language){
        for(unsigned n=0;n<theme_file_count;n++){
            const ThemeFile *f=&theme_files[n];
            if(!theme_file_terminal(f))continue;
            Rect row={list.x,y,list.w,row_h};
            desktop_settings_choice(a,row,A_TERMINAL_THEME_ITEM+TERMINAL_SCHEME_COUNT+(int)n,f->scheme.name,NULL,
                                    &f->scheme==ui_terminal,4,y-body.y+(int)a->page_scroll,true);
            y+=step;
        }
        Rect add={list.x,y,MIN(list.w,280),DESKTOP_CONTROL_LP};
        if(add.y+add.h>a->clip.y&&add.y<a->clip.y+a->clip.h){
            desktop_settings_tile(a,add,A_TERMINAL_ADD,12,-1);
            icon(a,ICON_DOWNLOAD,add.x+10,add.y+10,20,ORANGE);
            desktop_settings_label(a,(Rect){add.x+40,add.y,add.w-48,add.h},DESKTOP_FONT_BODY,1,TEXT,tr("Add colors from a file"));
        }
        desktop_settings_control(a,add,A_TERMINAL_ADD,ui_free(a),"Add colors from a file",y-body.y+(int)a->page_scroll);
    }
    a->clip=previous;a->clip_active=clipped;
    desktop_settings_scrollbar(a,list,a->page_scroll,a->page_content);
}

/* Join a network or name a theme: fields typed on the PC keyboard, no touch keyboard. */
static void desktop_settings_field(App *a,Rect field,int id,const char *title,const char *value,bool secret,bool active){
    desktop_settings_label(a,(Rect){field.x,field.y-24,field.w,20},DESKTOP_FONT_SECONDARY,1,MUTED,tr(title));
    if(active)desktop_settings_glow(a,field,12,4);
    desktop_settings_tile(a,field,id,12,active?4:-1);
    char shown[256];
    if(secret&&!a->secret_show){
        size_t n=MIN(g_utf8_strlen(value,-1),(glong)sizeof(shown)/3-1);
        for(size_t i=0;i<n;i++)memcpy(shown+i*3,"•",3);
        shown[n*3]=0;
    }else copy(shown,sizeof(shown),value);
    if(active&&strlen(shown)+2<sizeof(shown))append(shown,sizeof(shown),"|");
    raw_text(true);
    desktop_settings_label(a,(Rect){field.x+14,field.y,field.w-28,field.h},DESKTOP_FONT_BODY,1,TEXT,shown);
    raw_text(false);
    desktop_settings_control(a,field,id,true,title,-1);
}

static void desktop_settings_prompt(App *a){
    bool theme=a->fs_prompt_kind==J_THEME_NAME,naming=a->fs_prompt_kind==J_WIFI_SSID;
    Rect body=desktop_settings_page_begin(a,theme?"Theme name":"Join a network",theme?ICON_THEME:ICON_WIFI);
    Rect card=desktop_settings_column(body,480);
    card.h=theme?100:200;
    desktop_settings_tile(a,card,0,16,theme?3:0);
    Rect field={card.x+20,card.y+40,card.w-40,DESKTOP_CONTROL_LP};
    bool ready;
    const char *problem=NULL;
    if(theme){
        desktop_settings_field(a,field,A_TE_NAME,"Name",a->fs_prompt,false,true);
        ready=editor_name_valid(a->fs_prompt);
    }else{
        const char *name=naming?a->fs_prompt:a->wifi_edit_ssid,*secret=naming?a->wifi_edit_password:a->fs_prompt;
        if(a->wifi_edit_fixed){
            desktop_settings_label(a,(Rect){field.x,field.y-24,field.w,20},DESKTOP_FONT_SECONDARY,1,MUTED,tr("Network name"));
            raw_text(true);desktop_settings_label(a,field,DESKTOP_FONT_BODY,1,TEXT,name);raw_text(false);
        }else desktop_settings_field(a,field,A_WIFI_FIELD_SSID,"Network name",name,false,naming);
        Rect pass={field.x,field.y+80,field.w-DESKTOP_CONTROL_LP-8,DESKTOP_CONTROL_LP};
        desktop_settings_field(a,pass,A_WIFI_FIELD_PASS,"Password",secret,true,!naming);
        Rect show={pass.x+pass.w+8,pass.y,DESKTOP_CONTROL_LP,DESKTOP_CONTROL_LP};
        desktop_settings_tile(a,show,A_SECRET_SHOW,12,-1);
        icon(a,a->secret_show?ICON_LOCK:ICON_ZOOM,show.x+10,show.y+10,20,ORANGE);
        desktop_settings_control(a,show,A_SECRET_SHOW,true,a->secret_show?"Hide password":"Show password",-1);
        bool long_name=!a->wifi_edit_fixed&&strlen(name)>32,bad=!systems_wifi_password_ok(secret);
        problem=long_name?"A network name has at most 32 bytes.":bad&&!naming?"A Wi-Fi password has 8 to 63 characters.":NULL;
        ready=naming?a->fs_prompt[0]&&!long_name:!bad&&name[0]&&!long_name;
        desktop_settings_label(a,(Rect){field.x,pass.y+48,field.w,20},DESKTOP_FONT_SECONDARY,1,problem?RED:MUTED,
            tr(problem?problem:"Leave the password empty for an open network."));
    }
    int y=card.y+card.h+DESKTOP_GRID_GAP_LP,w=MIN(160,(card.w-8)/2);
    Rect cancel={card.x+card.w-2*w-8,y,w,DESKTOP_CONTROL_LP},next={card.x+card.w-w,y,w,DESKTOP_CONTROL_LP};
    desktop_settings_tile(a,cancel,A_BACK,12,-1);
    desktop_settings_label(a,(Rect){cancel.x+12,cancel.y,cancel.w-24,cancel.h},DESKTOP_FONT_BODY,1,TEXT,tr("Cancel"));
    desktop_settings_control(a,cancel,A_BACK,ui_free(a),"Cancel",-1);
    const char *go=theme?"Save":naming?"Next":"Connect";
    bool usable=ui_free(a)&&ready;
    desktop_settings_tile(a,next,A_FS_PROMPT_NEXT,12,usable?0:-1);
    if(usable)veil(a,next,12,ORANGE,190);
    desktop_settings_label(a,(Rect){next.x+12,next.y,next.w-24,next.h},DESKTOP_FONT_BODY,1,usable?ON_ORANGE:MUTED,tr(go));
    desktop_settings_control(a,next,A_FS_PROMPT_NEXT,usable,go,-1);
}

/* Open a shell panel without spawning a D-Bus command line client. */
#include <gio/gio.h>
typedef void (*DesktopPanelDone)(gboolean success,gpointer data);
typedef struct {
    char *panel;
    DesktopPanelDone done;
    gpointer data;
} DesktopPanelRequest;

static void desktop_settings_chrome_done(gboolean success,gpointer data){
    if(!success&&desktop_settings.app){
        toast(desktop_settings.app,(const char*)data);
        desktop_settings.app->dirty=true;
    }
}

static void desktop_settings_panel_finished(DesktopPanelRequest *request,gboolean success){
    request->done(success,request->data);
    g_free(request->panel);
    g_free(request);
}

static void desktop_settings_panel_reply(GObject *source,GAsyncResult *result,gpointer data){
    GVariant *reply=g_dbus_connection_call_finish(G_DBUS_CONNECTION(source),result,NULL);
    gboolean success=reply!=NULL;
    if(reply)g_variant_unref(reply);
    desktop_settings_panel_finished(data,success);
}

static void desktop_settings_panel_bus(GObject *source,GAsyncResult *result,gpointer data){
    (void)source;
    DesktopPanelRequest *request=data;
    GDBusConnection *bus=g_bus_get_finish(result,NULL);
    if(!bus){desktop_settings_panel_finished(request,FALSE);return;}
    g_dbus_connection_call(bus,"org.dodaskot.MainlineShell.Desktop",
        "/org/dodaskot/MainlineShell/Desktop","org.dodaskot.MainlineShell.Desktop1",
        "Open",g_variant_new("(s)",request->panel),NULL,G_DBUS_CALL_FLAGS_NONE,
        4000,NULL,desktop_settings_panel_reply,request);
    g_object_unref(bus);
}

static void desktop_settings_chrome_open(App *a,const char *panel,DesktopPanelDone done,gpointer data){
    desktop_settings.app=a;
    DesktopPanelRequest *request=g_new0(DesktopPanelRequest,1);
    request->panel=g_strdup(panel);
    request->done=done;
    request->data=data;
    g_bus_get(G_BUS_TYPE_SESSION,NULL,desktop_settings_panel_bus,request);
}

static void desktop_settings_chrome_panel(App *a,const char *panel,const char *unavailable){
    desktop_settings_chrome_open(a,panel,desktop_settings_chrome_done,(gpointer)unavailable);
}

/* Sound mixer: the chrome's own Audio panel, outputs and each application's volume (render 13), drawn in the
 * shell's glass. Only a session without that chrome falls back to the system's mixer, as before (2026-12-04,
 * render review 13: the row started the host's pavucontrol, an unstyled GTK window). */
static void desktop_settings_audio_done(gboolean success,gpointer data){
    (void)data;
    if(!success&&desktop_settings.app){
        (void)desktop_spawn(desktop_settings.app,"role","sound",NULL,NULL);
        desktop_settings.app->dirty=true;
    }
}

static void desktop_settings_sound_mixer(App *a){
    desktop_settings_chrome_open(a,"audio",desktop_settings_audio_done,NULL);
}

/* A press or a drag on an inline slider's track sets the level; the service hears it on release. */
static void desktop_controls_level(App *a,int action,int level,bool done);
static bool mobile_glass_set(App *a,int field,int value);
static bool desktop_settings_slider_action(int action){
    return action==A_QS_VOLUME||action==A_QS_BRIGHTNESS||(action>=D_GLASS_SLIDER&&action<D_GLASS_SLIDER+GLASS_SETTING_COUNT);
}

static bool desktop_settings_slider_pointer(App *a,bool down,int x,int y){
    (void)y;
    if(!a->pointer_down||!desktop_settings_window_fixed(a)||!desktop_settings_slider_action(a->pressed_action))return false;
    int action=a->pressed_action;
    Rect track=desktop_settings_slider_track(a->pressed_rect);
    double fraction=(double)CLAMP(x-track.x,0,track.w)/MAX(1,track.w);
    int low=0,high=100;
    if(action>=D_GLASS_SLIDER){
        int field=action-D_GLASS_SLIDER;
        low=glass_ranges[field].low;high=glass_ranges[field].high;
    }else if(action==A_QS_BRIGHTNESS)low=1;
    int level=low+(int)lround(fraction*(high-low));
    a->scroll_touch=false;a->scroll_surface=SCROLL_NONE;
    desktop_settings.slider_action=action;
    desktop_settings.slider_level=level;
    if(action>=D_GLASS_SLIDER)mobile_glass_set(a,action-D_GLASS_SLIDER,level);
    else desktop_controls_level(a,action,level,!down);
    if(!down){a->pressed_action=0;a->pointer_down=false;desktop_settings.slider_action=0;}
    a->dirty=true;
    return true;
}

/* ---- The window follows its content (2026-12-03, the owner: «in a small window the subpages make it
 * grow smoothly, with inertia, to fit the tiles shown»). A floating window sets its own size; a spring
 * without overshoot carries it there and back. Maximized, snapped, full-screen or hand-resized windows
 * keep the compositor's size; reduced motion (Animations: Off) jumps. */
static struct {
    bool active, user_sized, client_sized, primed, jump;
    int key, settle, configure_w, configure_h;
    unsigned frames, seen;
    double x, y, vx, vy, tx, ty;
    uint64_t last;
} desktop_settings_motion={.key=-2};

static void desktop_settings_motion_user_sized(void){desktop_settings_motion.user_sized=true;desktop_settings_motion.active=false;}
static bool desktop_settings_motion_busy(void){return desktop_settings_motion.active||desktop_settings_motion.settle>0;}

/* A floating window keeps a size it chose itself when the compositor repeats an older hint. */
static bool desktop_settings_motion_keeps(int width,int height,bool floating){
    if(width<=0||height<=0)return false;
    bool repeated=floating&&desktop_settings_motion.client_sized&&width==desktop_settings_motion.configure_w&&
                  height==desktop_settings_motion.configure_h;
    if(!repeated){
        desktop_settings_motion.configure_w=width;desktop_settings_motion.configure_h=height;
        desktop_settings_motion.client_sized=false;
    }
    return repeated;
}

static int desktop_settings_page_width(const App *a){
    switch(a->screen){
    case THEME: return 560;
    case THEME_EDITOR: return 680;
    case GLASS_SETTINGS: case DISPLAY_SETTINGS: case SYSTEM: return 620;
    case POWER: case POWER_MENU: case POWER_CONFIRM: return 480;
    case FILE_PROMPT: return 480;
    case TOOLS: return DSETTINGS_PAGE_W;
    default: return DSETTINGS_PAGE_W;
    }
}

static int desktop_settings_view_key(const App *a){
    if(!desktop_settings_window_fixed(a))return -1;
    if(desktop_settings_overview(a))return 0;
    return 1+a->screen*64+(a->screen==TOOLS?desktop_settings.group+8*desktop_settings.subpage:0);
}

/* The size the current view asks for, in logical pixels. */
static void desktop_settings_preferred(const App *a,int *width,int *height){
    if(desktop_settings_overview(a)){*width=DSETTINGS_OVERVIEW_W;*height=DSETTINGS_OVERVIEW_H;return;}
    int64_t content=a->screen==TOOLS?a->tools_content:a->page_content;
    if(content<=0)content=4*DSETTINGS_ROW_STEP;
    *width=DSETTINGS_PANE_X+2*DSETTINGS_PANE_GAP+desktop_settings_page_width(a);
    *height=(int)MIN((int64_t)4000,MAX((int64_t)DSETTINGS_SPLIT_MIN_H,DSETTINGS_BODY_Y+content+DESKTOP_CONTENT_MARGIN_LP+4));
}

static void desktop_settings_motion_frame(void){desktop_settings_motion.frames++;}

static bool desktop_settings_window_motion(App *a,int width,int height,int bound_w,int bound_h,bool blocked,
                                           int *next_w,int *next_h){
    if(!desktop_own_glass_frame||g_strcmp0(desktop_window_page,"settings"))return false;
    int key=desktop_settings_view_key(a);
    if(desktop_settings_motion.user_sized||blocked||key<0){
        desktop_settings_motion.active=false;desktop_settings_motion.settle=0;
        desktop_settings_motion.key=key;
        return false;
    }
    if(!desktop_settings_motion.primed){
        desktop_settings_motion.primed=true;desktop_settings_motion.key=key;
        if(key==0)return false;
        /* A window opened on a page (--desktop-page settings-displays) takes that page's size at once. */
        desktop_settings_motion.settle=1;desktop_settings_motion.jump=true;
        desktop_settings_motion.seen=desktop_settings_motion.frames;
        a->dirty=true;
        return false;
    }
    if(key!=desktop_settings_motion.key){
        /* Measure the new view once: its first frame knows how tall the page is. */
        desktop_settings_motion.key=key;
        desktop_settings_motion.settle=1;
        desktop_settings_motion.seen=desktop_settings_motion.frames;
        a->dirty=true;
        return false;
    }
    if(desktop_settings_motion.settle>0){
        if(desktop_settings_motion.frames==desktop_settings_motion.seen){a->dirty=true;return false;}
        desktop_settings_motion.settle=0;
        int w,h;
        desktop_settings_preferred(a,&w,&h);
        int max_w=bound_w>0?bound_w:width*2,max_h=bound_h>0?bound_h:height*2;
        w=CLAMP(w,360,MAX(360,max_w));h=CLAMP(h,340,MAX(340,max_h));
        if(w==width&&h==height)return false;
        if(!desktop_settings_motion.active){
            desktop_settings_motion.x=width;desktop_settings_motion.y=height;
            desktop_settings_motion.vx=desktop_settings_motion.vy=0;
        }
        desktop_settings_motion.tx=w;desktop_settings_motion.ty=h;
        desktop_settings_motion.last=a->now;
        desktop_settings_motion.active=true;
        if(a->animation==ANIM_OFF||desktop_settings_motion.jump){
            desktop_settings_motion.active=desktop_settings_motion.jump=false;
            *next_w=w;*next_h=h;desktop_settings_motion.client_sized=true;
            return true;
        }
    }
    if(!desktop_settings_motion.active){
        /* A page that fills in later (outputs, devices) may still ask for more room: grow, never shrink. */
        int w,h;
        desktop_settings_preferred(a,&w,&h);
        int max_h=bound_h>0?bound_h:height*2;
        h=MIN(h,MAX(340,max_h));
        if(desktop_settings_overview(a)||h<=height+4||width<DSETTINGS_SPLIT_MIN_W)return false;
        desktop_settings_motion.x=width;desktop_settings_motion.y=height;
        desktop_settings_motion.vx=desktop_settings_motion.vy=0;
        desktop_settings_motion.tx=width;desktop_settings_motion.ty=h;
        desktop_settings_motion.last=a->now;
        desktop_settings_motion.active=true;
        if(a->animation==ANIM_OFF){
            desktop_settings_motion.active=false;
            *next_w=width;*next_h=h;desktop_settings_motion.client_sized=true;
            return true;
        }
    }
    /* Critically damped: the window leaves gently, keeps its speed, and lands without a bounce. */
    double dt=fmin(.05,(double)(a->now-desktop_settings_motion.last)/1000.);
    desktop_settings_motion.last=a->now;
    const double omega=17.;
    double *pos[2]={&desktop_settings_motion.x,&desktop_settings_motion.y};
    double *vel[2]={&desktop_settings_motion.vx,&desktop_settings_motion.vy};
    double target[2]={desktop_settings_motion.tx,desktop_settings_motion.ty};
    bool resting=true;
    for(int axis=0;axis<2;axis++){
        double c1=*pos[axis]-target[axis],c2=*vel[axis]+omega*c1,e=exp(-omega*dt);
        *pos[axis]=target[axis]+(c1+c2*dt)*e;
        *vel[axis]=(c2-omega*(c1+c2*dt))*e;
        if(fabs(*pos[axis]-target[axis])>1.2||fabs(*vel[axis])>30.)resting=false;
    }
    int w=resting?(int)target[0]:(int)lround(desktop_settings_motion.x);
    int h=resting?(int)target[1]:(int)lround(desktop_settings_motion.y);
    if(resting)desktop_settings_motion.active=false;
    if(w==width&&h==height)return false;
    *next_w=w;*next_h=h;
    desktop_settings_motion.client_sized=true;
    return true;
}

/* A message of the window, inside its page band: the phone's toast lies outside the mapped bands. */
static void desktop_settings_toast(App *a){
    DesktopSettingsFrame f=desktop_settings_frame(a);
    DesktopText *layout=desktop_layout(tr(a->toast),DESKTOP_FONT_BODY,-1,1,0,false);
    int text_w=(int)lround((double)layout->measured/nx(100)*100);
    int w=MIN(f.band_w-32,text_w+64);
    Rect r={(f.band_w-w)/2,f.bottom-DESKTOP_CONTROL_LP-4,w,DESKTOP_CONTROL_LP};
    if(r.y<DSETTINGS_BODY_Y)return;
    a->clip_active=false;
    fx_over(a,r);
    canvas_drop_shadow(a->pixels,canvas_bounds(a),nx(r.x),nx(r.y),nx(r.x+r.w),nx(r.y+r.h),30.f,0,nx(2),nx(6),
                       ui_theme->shadow,fx_light()?70u:140u);
    flat_fill(a,r,20,TOAST_FILL);
    icon(a,a->toast_icon,r.x+14,r.y+9,22,ORANGE);
    desktop_settings_label(a,(Rect){r.x+44,r.y,r.w-56,r.h},DESKTOP_FONT_BODY,1,TOAST_TEXT,tr(a->toast));
}

static void desktop_display_fixed(App *a);
static void desktop_wifi_fixed(App *a);
static void desktop_bluetooth_fixed(App *a);
static void desktop_theme_editor_fixed(App *a);
static void desktop_tools(App *a);

/* --desktop-page settings-displays or settings-wallpaper: the chrome's desktop menu opens a page directly. */
static bool desktop_settings_deep_link(const char *page){
    if(!page)return false;
    if(!strcmp(page,"settings-displays"))desktop_settings.link="displays";
    else if(!strcmp(page,"settings-wallpaper"))desktop_settings.link="wallpaper";
    else return false;
    return true;
}

static void desktop_settings_follow_link(App *a){
    const char *link=desktop_settings.link;
    desktop_settings.link=NULL;
    if(!link||a->screen!=TOOLS)return;
    if(!strcmp(link,"displays")){
        desktop_settings.group=SETTINGS_DISPLAY;
        tap_action(a,A_DISPLAY);
    }else if(!strcmp(link,"wallpaper")){
        desktop_settings.group=SETTINGS_APPEARANCE;
        desktop_settings.subpage=DSETTINGS_SUB_WALLPAPER;
        a->dirty=true;
    }
}

/* Every page of the PC Settings window goes through here (render). */
static void render_desktop_settings_page(App *a){
    desktop_settings_motion_frame();
    switch(a->screen){
    case TOOLS: desktop_tools(a); break;
    case THEME: render_desktop_theme_fixed(a); break;
    case THEME_EDITOR: desktop_theme_editor_fixed(a); break;
    case GLASS_SETTINGS: render_desktop_glass_settings(a); break;
    case SYSTEM: desktop_system_render(a); break;
    case POWER: case POWER_MENU: case POWER_CONFIRM: desktop_power_render(a); break;
    case DISPLAY_SETTINGS: desktop_display_fixed(a); break;
    case WIFI: desktop_wifi_fixed(a); break;
    case BT_PAGE: desktop_bluetooth_fixed(a); break;
    case ANIMATIONS: case LANGUAGE: case TERMINAL_THEME: desktop_settings_choices_page(a); break;
    case FILE_PROMPT: desktop_settings_prompt(a); break;
    default: break;
    }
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
        bool pc=desktop_settings_fixed(a);
        for(size_t n=0;n<G_N_ELEMENTS(desktop_setting_items);n++){
            const DesktopSetting *item=&desktop_setting_items[n];
            if(item->scope==(pc?DSETTING_TOUCH:DSETTING_PC))continue;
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
        desktop_settings.subpage=DSETTINGS_SUB_NONE;
        if(desktop_settings.group<0)desktop_settings.overview_scroll=a->tools_scroll;
        desktop_settings.group=id-D_SETTINGS_GROUP;
        desktop_settings_changed(a);
        if(desktop_settings_fixed(a)||mobile_settings_fixed(a)){a->focus=-1;desktop_settings.focus_action=A_BACK;}
        return true;
    }
    if(id==A_BACK){
        if(desktop_settings.keyboard){desktop_settings.keyboard=false;a->dirty=true;return true;}
        if(desktop_settings.subpage&&!desktop_settings.query[0]){
            desktop_settings.subpage=DSETTINGS_SUB_NONE;
            desktop_settings_changed(a);
            if(desktop_settings_fixed(a)){a->focus=-1;desktop_settings.focus_action=D_SETTINGS_WALLPAPER_PAGE;}
            return true;
        }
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
        if(desktop_own_glass_frame&&desktop_independent_wallpaper()){
            /* The PC chooses the photo in its own Files window, opened in Pictures. */
            char *argv[]={"mainline-shell","--desktop-page","files","--wallpaper-pick",NULL};
            if(!g_spawn_async(NULL,argv,NULL,G_SPAWN_SEARCH_PATH,NULL,NULL,NULL,NULL))toast(a,"Files is unavailable");
            return true;
        }
        /* The Theme page is only the door to its photo picker here: it does not join the trail, so Back from the
           picker returns to the page Wallpaper was chosen on (2026-12-04, the owner: it went to Theme, a page not
           visited). */
        int depth=a->nav_depth;
        bool passed=false;
        for(int n=0;n<depth;n++)passed=passed||a->nav_trail[n]==THEME;
        screen(a,THEME);tap_action(a,A_THEME_PHOTO);
        if(!passed&&a->screen==FILE_VOLUMES&&a->nav_depth>=2&&a->nav_trail[a->nav_depth-2]==THEME){
            a->nav_trail[a->nav_depth-2]=FILE_VOLUMES;a->nav_depth--;
        }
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

static void desktop_controls_mute(App *a);
static void wifi_forget_edit(App *a);

/* Actions of the PC window that any of its pages can take: the column, the search, and the inline
 * controls of a category. A row that opens a page lights its category in the column. */
static bool desktop_settings_window_action(App *a,int id){
    if(!desktop_settings_window_fixed(a))return false;
    bool column=id==D_SETTINGS_SEARCH||id==D_SETTINGS_CLEAR||(id>=D_SETTINGS_GROUP&&id<D_SETTINGS_GROUP+SETTINGS_GROUPS);
    if(column&&a->screen!=TOOLS){
        if(desktop_settings_prompt_page(a)){
            if(a->fs_prompt_kind==J_THEME_NAME){memset(a->fs_prompt,0,sizeof(a->fs_prompt));a->prompt_cursor=0;a->fs_prompt_kind=0;}
            else wifi_forget_edit(a);
        }
        a->page_scroll=0;
        screen(a,TOOLS);
        if(id>=D_SETTINGS_GROUP&&id<D_SETTINGS_GROUP+SETTINGS_GROUPS&&desktop_settings.query[0]){
            desktop_settings.query[0]=0;
            desktop_settings_changed(a);
        }
        return desktop_settings_action(a,id);
    }
    if(column&&id>=D_SETTINGS_GROUP&&desktop_settings.group>=0&&desktop_settings.query[0]){
        desktop_settings.query[0]=0;
        desktop_settings_changed(a);
    }
    if(column&&id>=D_SETTINGS_GROUP&&desktop_settings.group>=0){
        /* The column switches categories in place; Back still leads to the overview. */
        int64_t kept=desktop_settings.overview_scroll;
        bool done=desktop_settings_action(a,id);
        desktop_settings.overview_scroll=kept;
        return done;
    }
    if(id==A_QS_WIFI&&a->screen==WIFI){desktop_shade_tap(a,A_QS_WIFI);return true;}
    if(a->screen!=TOOLS)return false;
    switch(id){
    case D_SETTINGS_VOLUME_DOWN: case D_SETTINGS_VOLUME_UP:
        desktop_controls_level(a,A_QS_VOLUME,a->sound_volume+(id==D_SETTINGS_VOLUME_UP?5:-5),true);
        return true;
    case D_SETTINGS_LIGHT_DOWN: case D_SETTINGS_LIGHT_UP:
        desktop_controls_level(a,A_QS_BRIGHTNESS,(int)display_shown_percent(a)+(id==D_SETTINGS_LIGHT_UP?5:-5),true);
        return true;
    case D_SETTINGS_MUTE: desktop_controls_mute(a); return true;
    case D_SETTINGS_SHORTCUTS:
        desktop_settings_chrome_panel(a,"bindings","Keyboard shortcuts open from the panel in this session");
        return true;
    case D_SETTINGS_WALLPAPER_PAGE:
        if(desktop_settings.group<0)desktop_settings.overview_scroll=a->tools_scroll;
        desktop_settings.group=SETTINGS_APPEARANCE;
        desktop_settings.subpage=DSETTINGS_SUB_WALLPAPER;
        desktop_settings.query[0]=0;
        desktop_settings_changed(a);
        a->focus=-1;desktop_settings.focus_action=A_BACK;
        return true;
    case A_QS_VOLUME: case A_QS_BRIGHTNESS: return true;
    default: break;
    }
    for(size_t n=0;n<G_N_ELEMENTS(desktop_setting_items);n++){
        const DesktopSetting *item=&desktop_setting_items[n];
        if(item->id==id&&item->scope!=DSETTING_TOUCH&&item->kind==DSETTING_PAGE){
            if(desktop_settings.group<0)desktop_settings.overview_scroll=a->tools_scroll;
            desktop_settings.group=item->group;
            break;
        }
    }
    return false;
}

#endif

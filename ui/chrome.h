/* SPDX-License-Identifier: MIT
 * Per-output Wayland desktop chrome, sharing the Recovery renderer and desktop protocol.
 */
#ifndef MAINLINE_CHROME_H
#define MAINLINE_CHROME_H
#include "chrome_i18n.h"
#include "dock_width.h"
#define tr(text) chrome_tr(text)

enum { CHROME_WORKSPACE=56000, CHROME_ITEM=56100 };
enum { CHROME_ITEMS=DESKTOP_CLIENT_WINDOWS+32, CHROME_TOP_GAP=4, CHROME_DOCK_GAP=DESKTOP_DOCK_BOTTOM_MARGIN_LP,
       CHROME_ITEM_H=56, CHROME_DOCK_PAD=6, CHROME_ICON=26, CHROME_FULLSCREEN_EDGE=12 };
typedef enum { CHROME_DOCK_FULLSCREEN, CHROME_DOCK_ALWAYS, CHROME_DOCK_GESTURE } ChromeDockMode;

typedef struct {
    char key[APP_ID_LEN],name[192],icon[PATH_LEN],page[24];
    int glyph;                  /* a shell page's own symbol (ICON_*), 0 for a desktop entry */
    int tone;                   /* the tile's tint, as the GTK dock's DOCK_TINTS */
    uint32_t window;            /* the most recent window of the application on this output, 0: none */
    bool running,focused,pinned,launchable;
} ChromeItem;

static struct {
    char output[64];
    ShellWlSurface *top,*dock,*wall,*shadow,*raised;
    int width,height,item_width,top_height,handle_height,hold_ms,motion_ms;
    ChromeDockMode dock_mode;
    bool gesture,keyboard,fullscreen;
    double dots,dock_mm,overview_mm;
    char clock_format[16];
    int modules[3][9],module_count[3];
    int scroll;
    DockWidth dock_width;
    uint32_t focused_window;
    unsigned group_windows[CHROME_ITEMS];
    int window_items[DESKTOP_CLIENT_WINDOWS];
    ChromeItem items[CHROME_ITEMS];
    int item_count;
    unsigned revision;          /* desktop_client.revision drawn */
    struct timespec pins_seen;
    uint64_t pins_checked;
    int workspaces[16],workspace_windows[16],workspace_count,active_workspace;
} chrome;

static bool chrome_dock_fullscreen_hidden(void){
    return chrome.dock_mode==CHROME_DOCK_FULLSCREEN&&chrome.fullscreen;
}

static bool chrome_dock_gesture_mode(void){
    return chrome.dock_mode==CHROME_DOCK_GESTURE||chrome_dock_fullscreen_hidden();
}

static int chrome_dock_edge_height(void){
    return chrome_dock_fullscreen_hidden()?CHROME_FULLSCREEN_EDGE:chrome.handle_height;
}

/* The shell's pages, as the GTK chrome's BUILTINS. */
/* tones: 0 sky, 1 apricot, 2 mint, 3 lavender, 4 aqua, 5 rose (theme.h tile_fill) */
static const struct { const char *key,*label,*page,*app_id; int glyph,tone; } chrome_builtins[]={
    {"home","Home","home","org.dodaskot.MainlineShell",ICON_OVERVIEW,0},
    {"apps","Apps",NULL,"org.dodaskot.MainlineShell.Apps",ICON_LAYERS,3},
    {"files","Files","files","org.dodaskot.MainlineShell.Files",A_FILES,2},
    {"browser","Browser","browser","org.dodaskot.MainlineShell.Browser",ICON_BROWSER,4},
    {"terminal","Terminal","terminal","org.dodaskot.MainlineShell.Terminal",ICON_TERMINAL,3},
    {"player","Player","player","org.dodaskot.MainlineShell.Player",ICON_PLAY_OUTLINE,5},
    {"settings","Settings","settings","org.dodaskot.MainlineShell.Settings",ICON_TUNE,3},
};
static int chrome_builtin(const char *key){
    for(unsigned n=0;n<G_N_ELEMENTS(chrome_builtins);n++)
        if(!g_ascii_strcasecmp(key,chrome_builtins[n].key)||!g_ascii_strcasecmp(key,chrome_builtins[n].app_id))return (int)n;
    return -1;
}

static ChromeItem *chrome_item(const char *app_id){
    int builtin=chrome_builtin(app_id);
    char id[APP_ID_LEN]="",name[192]="",icon[PATH_LEN]="";
    const char *key=builtin>=0?chrome_builtins[builtin].key:app_id;
    if(builtin<0){
        (void)icon_theme_app(app_id,nx(CHROME_ICON)*2,id,sizeof(id),name,sizeof(name),icon,sizeof(icon));
        if(id[0])key=id;
    }
    for(int n=0;n<chrome.item_count;n++)if(!strcmp(chrome.items[n].key,key))return &chrome.items[n];
    if(chrome.item_count>=CHROME_ITEMS)return NULL;
    ChromeItem *item=&chrome.items[chrome.item_count++];
    memset(item,0,sizeof(*item));
    copy(item->key,sizeof(item->key),key);
    item->launchable=builtin>=0||id[0];
    if(builtin>=0){
        static const char *const uk[]={"Дім","Програми","Файли","Браузер","Термінал","Плеєр","Налаштування"};
        copy(item->name,sizeof(item->name),ui_language==1?uk[builtin]:tr(chrome_builtins[builtin].label));
        item->glyph=chrome_builtins[builtin].glyph;item->tone=chrome_builtins[builtin].tone;
        if(chrome_builtins[builtin].page)copy(item->page,sizeof(item->page),chrome_builtins[builtin].page);
    }else{
        copy(item->name,sizeof(item->name),name[0]?name:app_id);
        copy(item->icon,sizeof(item->icon),icon);
    }
    return item;
}

/* desktop.json's pins, as Profiles.pins() keeps them (DEFAULT_PINS without the file). */
static void chrome_read_pins(char pins[][APP_ID_LEN],int *count,int capacity){
    *count=0;
    char path[PATH_LEN];
    const char *config=g_get_user_config_dir();
    char *data=NULL;
    if(snprintf(path,sizeof(path),"%s/mainline-shell/desktop.json",config)<(int)sizeof(path))data=desktop_read_json(path);
    JsonToken *tokens=data?calloc(4096,sizeof(*tokens)):NULL;
    Json j;
    int list=-1;
    if(data&&tokens&&json_parse(&j,data,tokens,4096)>0)list=json_get(&j,0,"pins");
    if(list>=0&&j.tokens[list].type==J_ARRAY){
        for(int i=list+1;i<j.count&&j.tokens[i].start<j.tokens[list].end&&*count<capacity;i=json_next(&j,i)){
            if(j.tokens[i].type!=J_STRING)continue;
            int length=MIN(j.tokens[i].end-j.tokens[i].start,APP_ID_LEN-1);
            memcpy(pins[*count],j.text+j.tokens[i].start,(size_t)length);pins[*count][length]=0;
            bool seen=false;
            for(int k=0;k<*count&&!seen;k++)seen=!strcmp(pins[k],pins[*count]);
            if(!seen&&pins[*count][0])(*count)++;
        }
    }else{
        static const char *const defaults[]={"files","browser","terminal","player","settings"};
        for(unsigned n=0;n<G_N_ELEMENTS(defaults)&&*count<capacity;n++)copy(pins[(*count)++],APP_ID_LEN,defaults[n]);
    }
    free(tokens);free(data);
}

/* Pinned applications first, then the running ones not pinned, as the GTK dock orders them. */
static void chrome_collect(void){
    chrome.item_count=0;
    memset(chrome.group_windows,0,sizeof(chrome.group_windows));
    for(unsigned n=0;n<G_N_ELEMENTS(chrome.window_items);n++)chrome.window_items[n]=-1;
    chrome_item("home");chrome_item("apps");
    char pins[CHROME_ITEMS][APP_ID_LEN];int count;
    chrome_read_pins(pins,&count,CHROME_ITEMS);
    for(int n=0;n<count;n++){
        bool builtin=chrome_builtin(pins[n])>=0;
        if(!builtin){
            char id[APP_ID_LEN],path[PATH_LEN];
            (void)icon_theme_app(pins[n],nx(CHROME_ICON)*2,id,sizeof(id),NULL,0,path,sizeof(path));
            if(!id[0])continue;
        }
        ChromeItem *item=chrome_item(pins[n]);
        if(item)item->pinned=true;
    }
    const DesktopClientSnapshot *now=&desktop_client.now;
    for(int n=0;n<now->output_count;n++){
        const DesktopClientOutput *o=&now->outputs[n];
        if(!strcmp(o->name,chrome.output)){chrome.width=o->width;chrome.height=o->height;break;}
    }
    chrome.fullscreen=false;
    bool found_front=false;
    /* windows come newest first: the first of an application is the one a click brings back */
    for(int n=0;n<now->window_count;n++){
        const DesktopClientWindow *window=&now->windows[n];
        if(window->output[0]&&strcmp(window->output,chrome.output))continue;
        if(!found_front&&window->output[0]&&window->workspace_active&&
           !(window->state&MAINLINE_DESKTOP_V1_WINDOW_STATE_MINIMIZED)){
            chrome.fullscreen=(window->state&MAINLINE_DESKTOP_V1_WINDOW_STATE_FULLSCREEN)!=0;
            found_front=true;
        }
        if(!window->app_id[0])continue;
        ChromeItem *item=chrome_item(window->app_id);
        if(!item)continue;
        chrome.window_items[n]=(int)(item-chrome.items);
        if(!item->window)item->window=window->id;
        item->running=true;
        chrome.group_windows[item-chrome.items]++;
        if(window->state&MAINLINE_DESKTOP_V1_WINDOW_STATE_FOCUSED)item->focused=true;
    }
    chrome.gesture=chrome_dock_gesture_mode();
    chrome.workspace_count=0;chrome.active_workspace=0;
    for(int n=0;n<now->workspace_count&&chrome.workspace_count<(int)G_N_ELEMENTS(chrome.workspaces);n++){
        const DesktopClientWorkspace *s=&now->workspaces[n];
        if(strcmp(s->output,chrome.output))continue;
        /* the first three and the active one, as the GTK panel keeps a portrait output usable */
        if(s->number>3&&!s->active)continue;
        chrome.workspace_windows[chrome.workspace_count]=(int)s->window_count;
        chrome.workspaces[chrome.workspace_count++]=(int)s->number;
        if(s->active)chrome.active_workspace=(int)s->number;
    }
}

/* A label centred in BOX through Pango at the canvas density. */
static void chrome_label(App *a,Rect box,int font,uint32_t color,const char *s){
    int step=font==DESKTOP_FONT_SECONDARY?16:font==DESKTOP_FONT_TITLE?21:18;
    DesktopText *layout=desktop_layout(s,font,box.w,1,nx(step),true);
    desktop_paint_layout(a,nx(box.x),nx(box.y+(box.h-step)/2),color,layout);
}

static void chrome_ipc_tick(void);
static void chrome_send_packet(const char *packet);
static bool chrome_popup_shown(const char *kind);
static void chrome_popup_open(const char *kind);
static void chrome_popup_close(void);
static void chrome_ipc_action(const char *action,const char *value);
static GString *chrome_json_append(GString *out,const char *value);
static char chrome_context_key[APP_ID_LEN];
static uint32_t chrome_context_window;
static int chrome_anchor_x=-1,chrome_anchor_y=-1;

#include "chrome_top.h"
#include "chrome_dock.h"
#include "chrome_desktop_items.h"
#include "chrome_wallpaper.h"
static void chrome_profile(const Json *j,int profile);
#include "chrome_popups.h"

/* The pointer or touch remains on the handle throughout the lift. The overview
   may paint its live cards early, but only the released gesture grants them input. */
static void chrome_dock_overview(bool show,bool commit){
    if(!show){
        if(chrome_contact.overview_preview&&chrome_kind("overview"))chrome_popup_destroy();
        chrome_contact.overview_preview=false;return;
    }
    if(!chrome_contact.overview_preview||!chrome_kind("overview"))chrome_popup_open("overview");
    if(!cp.surface||!chrome_kind("overview"))return;
    chrome_contact.overview_preview=!commit;
    shell_wl_surface_set_input(cp.surface,NULL,commit?-1:0);
    shell_wl_surface_set_keyboard(cp.surface,commit?SHELL_WL_KEYBOARD_EXCLUSIVE:SHELL_WL_KEYBOARD_NONE);
}

static int chrome_update_dock_width(void){
    int w=chrome_dock_layout(0).width;
    int h=chrome.gesture?chrome_dock_edge_height():CHROME_DOCK_HEIGHT;
    App *a=shell_wl.app;
    int target=chrome.gesture?MIN(144,chrome.width):w;
    unsigned duration=chrome.gesture||a->animation==ANIM_OFF?0:(unsigned)chrome.motion_ms;
    int width=CLAMP(dock_width_step(&chrome.dock_width,target,duration,a->now),1,MAX(1,chrome.width-24));
    shell_wl_surface_set_size(chrome.dock,width,h);
    chrome.dock->animating=chrome.dock_width.active;
    if(chrome.shadow)shell_wl_surface_set_size(chrome.shadow,width+36,14);
    return width;
}

static void chrome_update_sizes(void){
    int w=chrome_dock_layout(0).width;
    int current=chrome_update_dock_width();
    shell_wl_surface_set_size(chrome.top,0,chrome.top_height);
    shell_wl_surface_set_exclusive_zone(chrome.top,chrome.top_height);
    /* Dock and edge handle both float over the full work area. */
    shell_wl_surface_set_exclusive_zone(chrome.dock,-1);
    shell_wl_surface_set_margin(chrome.dock,0,0,chrome.gesture?0:CHROME_DOCK_GAP,0);
    if(!chrome.keyboard)shell_wl_surface_set_keyboard(chrome.dock,chrome.gesture?SHELL_WL_KEYBOARD_NONE:SHELL_WL_KEYBOARD_ON_DEMAND);
    if(chrome.raised&&!chrome_contact.preview&&!chrome_morph.began){
        shell_wl_surface_set_size(chrome.raised,w,CHROME_DOCK_HEIGHT);
        Rect input={0,0,w,CHROME_DOCK_HEIGHT};shell_wl_surface_set_input(chrome.raised,&input,1);
    }
    bool shadow=!chrome.gesture&&ui_effects!=FX_OFF;
    if(shadow&&!chrome.shadow){
        ShellWlSurfaceSpec spec={.role=SHELL_WL_LAYER,.name="mainline-dock-shadow",.title=tr("Dock shadow"),.output=chrome.output,
            .layer=SHELL_WL_LAYER_TOP,.anchor=SHELL_WL_ANCHOR_BOTTOM,.width=current+36,.height=14,.exclusive_zone=-1,
            .margin={0,0,CHROME_DOCK_HEIGHT+CHROME_DOCK_GAP,0},
            .ops=&chrome_shadow_ops};
        chrome.shadow=shell_wl_surface_create(&spec);
        shell_wl_surface_set_input(chrome.shadow,NULL,0);
    }else if(!shadow&&chrome.shadow){shell_wl_surface_destroy(chrome.shadow);chrome.shadow=NULL;}
    shell_wl_surface_damage(chrome.top);shell_wl_surface_damage(chrome.dock);shell_wl_surface_damage(chrome.raised);
}
static double chrome_number(const Json *j,int object,const char *key,double def,double low,double high){
    int token=json_get(j,object,key);char *end=NULL;
    if(token<0||j->tokens[token].type!=J_PRIMITIVE)return def;
    double value=g_ascii_strtod(j->text+j->tokens[token].start,&end);
    return end==j->text+j->tokens[token].end&&isfinite(value)&&value>=low&&value<=high?value:def;
}
static void chrome_profile_defaults(void){
    chrome.item_width=64;chrome.top_height=42;chrome.handle_height=26;chrome.hold_ms=450;
    chrome.dots=96./25.4;chrome.dock_mm=10.;chrome.overview_mm=24.;chrome.motion_ms=180;
    copy(chrome.clock_format,sizeof(chrome.clock_format),"24h-date");
    static const int defaults[3][CT_COUNT]={{CT_CLOCK},{CT_WORKSPACES,CT_POWER},{CT_WIFI,CT_BT,CT_VOLUME,CT_BATTERY,CT_NOTICES,CT_QUICK}};
    memcpy(chrome.modules,defaults,sizeof(defaults));
    chrome.module_count[0]=1;chrome.module_count[1]=2;chrome.module_count[2]=6;
}
static void chrome_profile(const Json *j,int profile){
    if(!control_object(j,profile))return;
    bool was_gesture=chrome.gesture;
    chrome_profile_defaults();
    chrome.top_height=(int)chrome_number(j,profile,"height",42,32,80);
    chrome.handle_height=(int)chrome_number(j,profile,"handle",26,20,52);
    chrome.hold_ms=(int)chrome_number(j,profile,"hold_ms",450,100,1000);
    chrome.motion_ms=(int)chrome_number(j,profile,"motion_ms",180,0,450);
    chrome.dock_mm=chrome_number(j,profile,"dock_mm",10,5,30);
    chrome.overview_mm=MAX(chrome.dock_mm+4,chrome_number(j,profile,"overview_mm",24,10,70));
    double dots=chrome_number(j,profile,"px_per_mm",0,0,20);
    if(dots>0)chrome.dots=dots;
    char value[32]="";
    jstring(j,profile,"time",value,sizeof(value));if(value[0])copy(chrome.clock_format,sizeof(chrome.clock_format),value);
    jstring(j,profile,"density",value,sizeof(value));chrome.item_width=!strcmp(value,"compact")?48:!strcmp(value,"large")?72:64;
    value[0]=0;
    jstring(j,profile,"dock_mode",value,sizeof(value));
    chrome.dock_mode=!strcmp(value,"gesture")?CHROME_DOCK_GESTURE:
                    !strcmp(value,"always")?CHROME_DOCK_ALWAYS:CHROME_DOCK_FULLSCREEN;
    chrome.gesture=chrome_dock_gesture_mode();
    const char *zones[]={"left","center","right"};
    for(int z=0;z<3;z++){
        int list=json_get(j,profile,zones[z]);
        if(list<0||j->tokens[list].type!=J_ARRAY)continue;
        chrome.module_count[z]=0;
        for(int i=list+1;i<j->count&&j->tokens[i].start<j->tokens[list].end&&chrome.module_count[z]<CT_COUNT;i=json_next(j,i)){
            value[0]=0;json_string(j,i,value,sizeof(value));
            for(int m=0;m<CT_COUNT;m++)if(!strcmp(value,chrome_modules[m].id)){chrome.modules[z][chrome.module_count[z]++]=m;break;}
        }
    }
    if(was_gesture!=chrome.gesture)chrome_dock_close();
    if(chrome.top)chrome_update_sizes();
}
static void chrome_tick(App *a){
    static unsigned effects=UINT_MAX;
    chrome_ipc_tick();
    chrome_dock_motion(a);
    if(chrome.dock_width.active)chrome_update_dock_width();
    chrome_dock_tip_tick(a,cp.surface!=NULL);
    chrome_wallpaper_check(a);
    desktop_items_tick(a);
    bool resources_on_desktop=desktop_item_find("widget:resources")!=NULL;
    bool home_visible=cp.surface&&chrome_kind("home");
    if(resources_on_desktop||home_visible){
        const char *node=surface_glass.gpu.started&&ui_effects==FX_MAX?gg_render_node(&surface_glass.gpu):NULL;
        if(native_home_resources_update(a,node)){
            if(resources_on_desktop)shell_wl_surface_damage(chrome.wall);
            if(home_visible)shell_wl_surface_damage(cp.surface);
        }
    }
    if(chrome_contact.down&&chrome_contact.still&&chrome_contact.preview)
        chrome_dock_preview(chrome_hold_progress(a->now));
    bool changed=desktop_client.revision!=chrome.revision;
    if(a->now>=chrome.pins_checked+1000){
        chrome.pins_checked=a->now;
        char path[PATH_LEN];struct stat st;struct timespec modified={0};
        if(snprintf(path,sizeof(path),"%s/mainline-shell/desktop.json",g_get_user_config_dir())<(int)sizeof(path)&&stat(path,&st)==0)
            modified=st.st_mtim;
        if(modified.tv_sec!=chrome.pins_seen.tv_sec||modified.tv_nsec!=chrome.pins_seen.tv_nsec){
            chrome.pins_seen=modified;changed=true;
        }
    }
    if(!changed&&effects==ui_effects)return;
    effects=ui_effects;chrome.revision=desktop_client.revision;
    int workspace=chrome.active_workspace;
    bool full=chrome.fullscreen,was_gesture=chrome.gesture;
    chrome_collect();
    if((workspace&&workspace!=chrome.active_workspace)||(!full&&chrome.fullscreen))chrome_popup_close();
    else if(was_gesture!=chrome.gesture)chrome_dock_close();
    for(int i=0;i<chrome.item_count;i++)if(chrome.items[i].focused&&chrome.items[i].window!=chrome.focused_window){
        chrome.focused_window=chrome.items[i].window;chrome_reveal(i);break;
    }
    chrome_update_sizes();
}
static bool chrome_start(App *a,const char *output){
    chrome_profile_defaults();
    copy(chrome.output,sizeof(chrome.output),output);
    chrome.width=1024;chrome.height=768;chrome_collect();chrome.revision=desktop_client.revision;
    ShellWlSurfaceSpec wall={.role=SHELL_WL_LAYER,.name="mainline-wallpaper",.title=tr("Wallpaper"),.output=output,
        .layer=SHELL_WL_LAYER_BACKGROUND,.anchor=SHELL_WL_ANCHOR_TOP|SHELL_WL_ANCHOR_BOTTOM|SHELL_WL_ANCHOR_LEFT|SHELL_WL_ANCHOR_RIGHT,
        .exclusive_zone=-1,.opaque=true,.exit_on_close=true,.ops=&chrome_wall_ops};
    ShellWlSurfaceSpec top={.role=SHELL_WL_LAYER,.name="mainline-topbar",.title=tr("Top panel"),.output=output,.layer=SHELL_WL_LAYER_TOP,
        .anchor=SHELL_WL_ANCHOR_TOP|SHELL_WL_ANCHOR_LEFT|SHELL_WL_ANCHOR_RIGHT,.height=chrome.top_height,
        .exclusive_zone=chrome.top_height,.margin={CHROME_TOP_GAP,CHROME_TOP_GAP,0,CHROME_TOP_GAP},.exit_on_close=true,.ops=&chrome_top_ops};
    ShellWlSurfaceSpec dock={.role=SHELL_WL_LAYER,.name="mainline-handle",.title=tr("Dock"),.output=output,.layer=SHELL_WL_LAYER_TOP,
        .anchor=SHELL_WL_ANCHOR_BOTTOM,.width=chrome_dock_layout(0).width,.height=CHROME_DOCK_HEIGHT,.exclusive_zone=-1,
        .margin={0,0,CHROME_DOCK_GAP,0},.keyboard=SHELL_WL_KEYBOARD_ON_DEMAND,.exit_on_close=true,.ops=&chrome_dock_ops};
    /* On a cold GPU the first panel can take appreciably longer than the wallpaper.
       Submit both controls before exposing the opaque desktop for the first time. */
    chrome.top=shell_wl_surface_create(&top);
    chrome.dock=shell_wl_surface_create(&dock);
    chrome.wall=shell_wl_surface_create(&wall);
    if(!chrome.top||!chrome.dock||!chrome.wall)return false;
    chrome_update_sizes();chrome_wallpaper_check(a);
    return true;
}
static void chrome_stop(App *a){
    (void)a;chrome_dock_tip_hide();chrome_popup_shutdown();chrome_wallpaper_reset();
}
static const ShellWlMode chrome_mode={
    "--chrome","OUTPUT","desktop chrome for a Wayland output",
    chrome_start,chrome_tick,chrome_stop,"Mainline Shell panel — %s",SHELL_WL_BIND_DESKTOP|SHELL_WL_BIND_OVERVIEW
};
#undef tr
#endif

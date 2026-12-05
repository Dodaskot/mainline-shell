/* SPDX-License-Identifier: MIT
 * mainline-shell --chrome OUTPUT: the desktop's panel and dock of one output as the renderer's own layer surfaces
 * (wayland_surface.h), the working example of the GTK-free chrome. Direction A grows it into chrome_top.h,
 * chrome_dock.h and the popups; the GTK chrome (shell/session/desktop_chrome.py) still runs the session.
 *
 *   mainline-topbar   TOP, anchored top/left/right, margin 4, exclusive zone = its height: the clock (left) and
 *                     the output's workspaces from mainline_desktop_v1 (centre; a click selects one)
 *   mainline-handle   TOP, anchored bottom, margin 10, exclusive zone = its height: the pinned applications of
 *                     desktop.json and the running windows of this output; a click focuses an application's
 *                     window or starts it (a desktop entry through GIO, a shell page as mainline-shell itself)
 *
 * Both are drawn with the Settings tiles' material (desktop_settings_tile: Minimal, Balanced, Maximum) on the body of
 * the renderer's windows (shell_wl_surface_glass_body); the compositor's frost finds them by namespace
 * (compositor/scene-glass.h). Data come only from Wayland (mainline_desktop_v1), GIO and the user's files.
 */
#ifndef MAINLINE_CHROME_H
#define MAINLINE_CHROME_H

enum { CHROME_WORKSPACE=56000, CHROME_ITEM=56100 };
enum { CHROME_ITEMS=24, CHROME_TOP_HEIGHT=42, CHROME_TOP_GAP=4, CHROME_DOCK_GAP=10,
       CHROME_ITEM_W=64, CHROME_ITEM_H=56, CHROME_DOCK_PAD=6, CHROME_ICON=26 };

typedef struct {
    char key[APP_ID_LEN],name[192],icon[PATH_LEN],page[24];
    int glyph;                  /* a shell page's own symbol (ICON_*), 0 for a desktop entry */
    int tone;                   /* the tile's tint, as the GTK dock's DOCK_TINTS */
    uint32_t window;            /* the most recent window of the application on this output, 0: none */
    bool running,focused,pinned;
} ChromeItem;

static struct {
    char output[64];
    ShellWlSurface *top,*dock;
    ChromeItem items[CHROME_ITEMS];
    int item_count;
    unsigned revision;          /* desktop_client.revision drawn */
    struct timespec pins_seen;
    uint64_t pins_checked;
    int workspaces[16],workspace_windows[16],workspace_count,active_workspace;
} chrome;

/* The shell's pages, as the GTK chrome's BUILTINS. */
/* tones: 0 sky, 1 apricot, 2 mint, 3 lavender, 4 aqua, 5 rose (theme.h tile_fill) */
static const struct { const char *key,*label,*page,*app_id; int glyph,tone; } chrome_builtins[]={
    {"files","Files","files","org.dodaskot.MainlineShell.Files",A_FILES,2},
    {"browser","Browser","browser","org.dodaskot.MainlineShell.Browser",ICON_BROWSER,4},
    {"terminal","Terminal",NULL,"org.dodaskot.MainlineShell.Terminal",ICON_TERMINAL,3},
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
    if(builtin>=0){
        copy(item->name,sizeof(item->name),tr(chrome_builtins[builtin].label));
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
    char pins[CHROME_ITEMS][APP_ID_LEN];int count;
    chrome_read_pins(pins,&count,CHROME_ITEMS);
    for(int n=0;n<count;n++){
        bool builtin=chrome_builtin(pins[n])>=0;
        if(!builtin){
            char path[PATH_LEN];
            if(!icon_theme_app(pins[n],nx(CHROME_ICON)*2,NULL,0,NULL,0,path,sizeof(path))&&!g_str_has_suffix(pins[n],".desktop"))continue;
        }
        ChromeItem *item=chrome_item(pins[n]);
        if(item)item->pinned=true;
    }
    const DesktopClientSnapshot *now=&desktop_client.now;
    /* windows come newest first: the first of an application is the one a click brings back */
    for(int n=0;n<now->window_count;n++){
        const DesktopClientWindow *window=&now->windows[n];
        if(window->output[0]&&strcmp(window->output,chrome.output))continue;
        if(!window->app_id[0]||!strcmp(window->app_id,"org.dodaskot.MainlineShell"))continue;
        ChromeItem *item=chrome_item(window->app_id);
        if(!item)continue;
        if(!item->window)item->window=window->id;
        item->running=true;
        if(window->state&MAINLINE_DESKTOP_V1_WINDOW_STATE_FOCUSED)item->focused=true;
    }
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

static int chrome_dock_width(void){
    return CHROME_DOCK_PAD+MAX(1,chrome.item_count)*(CHROME_ITEM_W+CHROME_DOCK_PAD);
}

/* A label centred in BOX through Pango at the canvas density. */
static void chrome_label(App *a,Rect box,int font,uint32_t color,const char *s){
    int step=font==DESKTOP_FONT_SECONDARY?16:font==DESKTOP_FONT_TITLE?21:18;
    DesktopText *layout=desktop_layout(s,font,box.w,1,nx(step),true);
    desktop_paint_layout(a,nx(box.x),nx(box.y+(box.h-step)/2),color,layout);
}

/* ---- the top panel ---- */
static void chrome_top_render(ShellWlSurface *s,App *a){
    int width=s->width,height=s->height;
    /* left: the clock (one strip); centre: the workspaces (one strip, centred on the panel) */
    /* as the GTK panel's 24h-date: 15:21 · Sat, 5 Dec (the locale's names, through GLib) */
    char clock[128]="";
    GDateTime *time_now=g_date_time_new_now_local();
    char *formatted=time_now?g_date_time_format(time_now,"%H:%M · %a, %-d %b"):NULL;
    copy(clock,sizeof(clock),formatted?formatted:"");
    g_free(formatted);if(time_now)g_date_time_unref(time_now);
    DesktopText *measure=desktop_layout(clock,DESKTOP_FONT_BODY,-1,1,0,false);
    int clock_w=MIN(CW-16,canvas_units_ceil(measure->measured)+56);
    Rect left=shell_wl_surface_strip(s,0,0,MIN(width,clock_w),height);
    if(left.w){
        icon(a,ICON_LAYERS,left.x+16,left.y+(height-22)/2,22,ORANGE);
        desktop_settings_label(a,(Rect){left.x+46,left.y,left.w-46,height},DESKTOP_FONT_BODY,1,TEXT,clock);
    }
    if(chrome.workspace_count){
        int button=40,gap=6,span=chrome.workspace_count*(button+gap)-gap;
        int x=MAX(clock_w,(width-span)/2);
        Rect centre=shell_wl_surface_strip(s,x,0,MIN(span,width-x),height);
        for(int n=0;centre.w&&n<chrome.workspace_count;n++){
            Rect key={centre.x+n*(button+gap),centre.y+(height-34)/2,button,34};
            int id=CHROME_WORKSPACE+chrome.workspaces[n];
            bool active=chrome.workspaces[n]==chrome.active_workspace;
            desktop_settings_tile(a,key,id,17,active?3:-1);
            char number[16],name[96];
            snprintf(number,sizeof(number),"%d",chrome.workspaces[n]);
            /* the GTK panel's accessible name, word for word (desktop_chrome.py workspace_label) */
            snprintf(name,sizeof(name),"Workspace %d · Windows %d%s",chrome.workspaces[n],chrome.workspace_windows[n],
                     active?" · Active":"");
            chrome_label(a,key,DESKTOP_FONT_BODY,TEXT,number);
            register_labeled_button(a,key,id,true,0,name);
        }
    }
}
static void chrome_top_finish(ShellWlSurface *s,App *a,ShellWlBuffer *buffer,const ShellRasterGrid *grid){
    (void)a;shell_wl_surface_glass_body(s,buffer,grid,CHROME_TOP_HEIGHT/2);
}
static bool chrome_top_action(ShellWlSurface *s,App *a,int action){
    (void)s;(void)a;
    if(action>CHROME_WORKSPACE&&action<CHROME_WORKSPACE+100)
        return desktop_client_select_workspace(chrome.output,(uint32_t)(action-CHROME_WORKSPACE));
    return false;
}

/* ---- the dock ---- */
static void chrome_dock_render(ShellWlSurface *s,App *a){
    int height=s->height,per_strip=(CW-CHROME_DOCK_PAD)/(CHROME_ITEM_W+CHROME_DOCK_PAD);
    for(int first=0;first<chrome.item_count;first+=per_strip){
        int count=MIN(per_strip,chrome.item_count-first);
        int x=first*(CHROME_ITEM_W+CHROME_DOCK_PAD);
        int w=count*(CHROME_ITEM_W+CHROME_DOCK_PAD)+CHROME_DOCK_PAD;
        Rect strip=shell_wl_surface_strip(s,x,0,w,height);
        if(!strip.w)break;
        for(int k=0;k<count;k++){
            const ChromeItem *item=&chrome.items[first+k];
            Rect key={strip.x+CHROME_DOCK_PAD+k*(CHROME_ITEM_W+CHROME_DOCK_PAD),strip.y+(height-CHROME_ITEM_H)/2,CHROME_ITEM_W,CHROME_ITEM_H};
            int id=CHROME_ITEM+first+k;
            desktop_settings_tile(a,key,id,16,item->tone);
            int ix=key.x+(key.w-CHROME_ICON)/2,iy=key.y+6;
            if(item->glyph)icon(a,item->glyph,ix,iy,CHROME_ICON,ORANGE);
            else if(!item->icon[0]||!icon_raster_draw(a,ix,iy,CHROME_ICON,item->icon))icon(a,ICON_WINDOWS,ix,iy,CHROME_ICON,ORANGE);
            raw_text(!item->glyph);
            chrome_label(a,(Rect){key.x+2,key.y+32,key.w-4,18},DESKTOP_FONT_SECONDARY,TEXT,item->name);
            raw_text(false);
            if(item->running){
                int mark=item->focused?16:5;
                Bounds b=canvas_bounds(a);
                canvas_rounded(a->pixels,b,nx(key.x+(key.w-mark)/2),nx(key.y+key.h-4),nx(key.x+(key.w+mark)/2),nx(key.y+key.h-1),
                               canvas_unit*1.5f,item->focused?ORANGE:TEXT,item->focused?ORANGE:TEXT,item->focused?255u:150u);
            }
            register_labeled_button(a,key,id,true,0,item->name);
        }
    }
}
static void chrome_dock_finish(ShellWlSurface *s,App *a,ShellWlBuffer *buffer,const ShellRasterGrid *grid){
    (void)a;shell_wl_surface_glass_body(s,buffer,grid,26);
}
static bool chrome_dock_action(ShellWlSurface *s,App *a,int action){
    (void)s;(void)a;
    int index=action-CHROME_ITEM;
    if(index<0||index>=chrome.item_count)return false;
    ChromeItem *item=&chrome.items[index];
    if(item->window)return desktop_client_manage(item->window,MAINLINE_DESKTOP_V1_WINDOW_ACTION_FOCUS,chrome.output);
    if(item->page[0]){
        /* the shell's own page: this executable again (nothing else is run) */
        static char self[PATH_MAX];
        ssize_t length=readlink("/proc/self/exe",self,sizeof(self)-1);
        if(length>0){
            self[length]=0;
            char *argv[]={self,"--desktop-page",item->page,NULL};
            GError *error=NULL;
            if(!g_spawn_async(NULL,argv,NULL,G_SPAWN_STDIN_FROM_DEV_NULL,NULL,NULL,NULL,&error))g_clear_error(&error);
        }
        return true;
    }
    char desktop[APP_ID_LEN+16];
    snprintf(desktop,sizeof(desktop),"%s%s",item->key,g_str_has_suffix(item->key,".desktop")?"":".desktop");
    GDesktopAppInfo *info=g_desktop_app_info_new(desktop);
    if(!info)return false;
    bool launched=g_app_info_launch(G_APP_INFO(info),NULL,NULL,NULL);
    g_object_unref(info);
    return launched;
}

static void chrome_relayout(App *a){
    (void)a;
    chrome_collect();
    if(chrome.dock)shell_wl_surface_set_size(chrome.dock,chrome_dock_width(),CHROME_DOCK_PAD*2+CHROME_ITEM_H);
    shell_wl_surface_damage(chrome.top);
    shell_wl_surface_damage(chrome.dock);
}
static void chrome_tick(App *a){
    bool changed=desktop_client.revision!=chrome.revision;
    if(a->now>=chrome.pins_checked+1000){
        chrome.pins_checked=a->now;
        char path[PATH_LEN];struct stat st;
        if(snprintf(path,sizeof(path),"%s/mainline-shell/desktop.json",g_get_user_config_dir())<(int)sizeof(path)&&
           stat(path,&st)==0&&(st.st_mtim.tv_sec!=chrome.pins_seen.tv_sec||st.st_mtim.tv_nsec!=chrome.pins_seen.tv_nsec)){
            chrome.pins_seen=st.st_mtim;changed=true;
        }
    }
    if(!changed)return;
    chrome.revision=desktop_client.revision;
    chrome_relayout(a);
}

static const ShellWlSurfaceOps chrome_top_ops={.render=chrome_top_render,.finish=chrome_top_finish,.action=chrome_top_action};
static const ShellWlSurfaceOps chrome_dock_ops={.render=chrome_dock_render,.finish=chrome_dock_finish,.action=chrome_dock_action};

static bool chrome_start(App *a,const char *output){
    copy(chrome.output,sizeof(chrome.output),output);
    if(!desktop_client.proxy)fprintf(stderr,"mainline-shell: chrome: mainline_desktop_v1 unavailable, no workspaces or windows\n");
    chrome_collect();
    chrome.revision=desktop_client.revision;
    char top_title[160],dock_title[160];
    snprintf(top_title,sizeof(top_title),"%s",tr("Top panel"));
    snprintf(dock_title,sizeof(dock_title),"%s",tr("Dock"));
    ShellWlSurfaceSpec top={
        .role=SHELL_WL_LAYER,.name="mainline-topbar",.title=top_title,.output=output,.layer=SHELL_WL_LAYER_TOP,
        .anchor=SHELL_WL_ANCHOR_TOP|SHELL_WL_ANCHOR_LEFT|SHELL_WL_ANCHOR_RIGHT,.height=CHROME_TOP_HEIGHT,
        .exclusive_zone=CHROME_TOP_HEIGHT,.margin={CHROME_TOP_GAP,CHROME_TOP_GAP,0,CHROME_TOP_GAP},
        .keyboard=SHELL_WL_KEYBOARD_NONE,.exit_on_close=true,.ops=&chrome_top_ops,
    };
    ShellWlSurfaceSpec dock={
        .role=SHELL_WL_LAYER,.name="mainline-handle",.title=dock_title,.output=output,.layer=SHELL_WL_LAYER_TOP,
        .anchor=SHELL_WL_ANCHOR_BOTTOM,.width=chrome_dock_width(),.height=CHROME_DOCK_PAD*2+CHROME_ITEM_H,
        .exclusive_zone=CHROME_DOCK_PAD*2+CHROME_ITEM_H,.margin={0,0,CHROME_DOCK_GAP,0},
        .keyboard=SHELL_WL_KEYBOARD_ON_DEMAND,.exit_on_close=true,.ops=&chrome_dock_ops,
    };
    chrome.top=shell_wl_surface_create(&top);
    chrome.dock=chrome.top?shell_wl_surface_create(&dock):NULL;
    (void)a;
    return chrome.top&&chrome.dock;
}

static const ShellWlMode chrome_mode={
    "--chrome","OUTPUT","the desktop panel and dock of one output (example of the GTK-free chrome)",
    chrome_start,chrome_tick,NULL,"Mainline Shell panel — %s",SHELL_WL_BIND_DESKTOP|SHELL_WL_BIND_OVERVIEW,
};
#endif

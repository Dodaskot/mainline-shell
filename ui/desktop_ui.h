/* SPDX-License-Identifier: MIT
 * User-session policy for the shared Mainline Recovery renderer.
 * Included after the existing UI helpers; no recovery service is started here.
 */
#ifndef MAINLINE_DESKTOP_UI_H
#define MAINLINE_DESKTOP_UI_H

enum { D_APPS=49000,D_TASKS,D_SETTINGS,D_REFRESH,D_PREVIOUS,D_NEXT,D_BROWSER,
       D_MEDIA,D_NETWORK,D_BLUETOOTH,D_SOUND,D_LOCK,D_HOME,D_SYSTEM_SETTINGS,
       D_SEARCH,D_CLEAR_SEARCH,D_HOME_FIND,D_EDIT_PINS,D_PIN=49100,D_BUILTIN=49120,D_APP=50000,D_ACTIVATE=51000,D_CLOSE=52000 };
#include <glib.h>
#include "icon_theme.h"
#include "icon_raster.h"

#define WINDOW_ROW_STEP 124
#define WINDOW_ACTION_CAPACITY 64
#define WINDOW_SCROLL_RAIL_X 694
#define WINDOW_SCROLL_RAIL_WIDTH 14
#define DESKTOP_ICON_PX 72
#define APP_BATCH 24
#define APP_GRID_COLS 3
#define APP_GRID_STEP 174
#define APP_VISIBLE 96
#define APP_ID_LEN 512

static int home_touch_target_lp=DESKTOP_CONTROL_LP;

static const struct { const char *label; int icon, action; } home_apps[] = {
    {"Files", A_FILES, D_OPEN_FILES},
    {"Browser", ICON_BROWSER, D_BROWSER},
    {"Terminal", ICON_TERMINAL, A_TERMINAL},
    {"Player", ICON_PLAY, D_MEDIA},
};
#define HOME_PIN_COUNT (sizeof(home_apps)/sizeof(*home_apps))
typedef struct {
    char id[APP_ID_LEN],name[192],description[256];
    bool has_icon;
    char icon_path[PATH_LEN];   /* the theme's file (desktop.py); rastered here at the device's pixels */
} DesktopApp;

/* An application's picture at LOGICAL_SIZE: rastered from its file at nx(LOGICAL_SIZE) pixels (icon_raster.h), never
   stretched from a fixed bitmap. Under Maximum's GPU glass it is its tile's symbol and lies under the glass. */
static void desktop_app_icon(App *a,int x,int y,int logical_size,const DesktopApp *entry){
    if(!icon_raster_draw(a,x,y,logical_size,entry->icon_path))return;
    glass_art_under(a,(Rect){x,y,logical_size,logical_size},false);
}

typedef struct {
    bool loaded;
    int number, count;
    DesktopApp entries[APP_BATCH];
} DesktopAppBatch;
static struct {
    DesktopAppBatch catalog[3];
    DesktopApp *visible_apps[APP_VISIBLE];
    int total,matched,view;
    char query[192];
    char focused_app[APP_ID_LEN];
    int focused_builtin;
    bool search_keyboard,catalog_pending,catalog_failed,edit_pins;
    unsigned pins[HOME_PIN_COUNT], selected_pin;
    uint64_t catalog_due;
    uint32_t task_ids[WINDOW_ACTION_CAPACITY];
    pid_t pid;bool catalog_job,hide_after,locker,system_keyboard,config_failed;
    uint64_t checked_at,save_at,job_started;
    struct timespec app_lens_seen;
    bool app_lens_pending;
    char config_path[PATH_LEN],result_path[PATH_LEN],os_name[192],last_config[1024];
} desktop_state = {.pins = {0, 1, 2, 3}};

static int desktop_selected_tab(const App *a) {
    if (a->qs.visible) return TAB_TOOLS;
    if (a->screen == HOME && desktop_state.view == 1) return TAB_SYSTEMS;
    if (a->screen == HOME && desktop_state.view == 2) return TAB_FILES;
    return TAB_OVERVIEW;
}

/* GLib expands locale variants and respects LANGUAGE, LC_ALL, LC_MESSAGES and LANG. */
static unsigned desktop_session_language(void){
    const gchar *const *names=g_get_language_names();
    for(;*names;names++){
        if(!strcmp(*names,"C")||!strcmp(*names,"POSIX"))return 0;
        for(unsigned n=0;n<LANGUAGE_COUNT;n++)if(!strcmp(*names,language_codes[n]))return n;
    }
    return 0;
}
static char*desktop_read_json(const char*path){
    int fd=open(path,O_RDONLY|O_NOFOLLOW|O_CLOEXEC);if(fd<0)return NULL;
    struct stat st;if(fstat(fd,&st)<0||!S_ISREG(st.st_mode)||st.st_uid!=getuid()||st.st_size<0||st.st_size>JSON_LIMIT){close(fd);return NULL;}
    char*data=calloc((size_t)st.st_size+1,1);if(!data){close(fd);return NULL;}
    size_t done=0;while(done<(size_t)st.st_size){ssize_t n=read(fd,data+done,(size_t)st.st_size-done);if(n<0&&errno==EINTR)continue;if(n<=0){free(data);close(fd);return NULL;}done+=(size_t)n;}
    close(fd);return data;
}
static void desktop_load_pins(const Json *json) {
    int array = json_get(json, 0, "pins");
    if (array < 0 || json->tokens[array].type != J_ARRAY) return;
    unsigned order[HOME_PIN_COUNT], seen = 0;
    for (unsigned slot = 0; slot < HOME_PIN_COUNT; ++slot) {
        int item = array + 1 + (int)slot;
        if (item >= json->count || json->tokens[item].end >= json->tokens[array].end) return;
        unsigned pin = json_uint(json, item, HOME_PIN_COUNT);
        if (pin >= HOME_PIN_COUNT || (seen & (1u << pin))) return;
        seen |= 1u << pin;
        order[slot] = pin;
    }
    memcpy(desktop_state.pins, order, sizeof(order));
}

static int desktop_config_app_lens(const Json *j){
    char name[GG_ICON_NAME];
    jstring(j,0,"app_icon_shape",name,sizeof(name));
    int shape=app_lens_shape(name);
    return shape>=0?shape:APP_LENS_CONTINUOUS;
}

static void desktop_refresh_app_lens(App *a){
    if(desktop_state.app_lens_pending)return;
    struct stat st;
    if(stat(desktop_state.config_path,&st)<0)return;
    struct timespec seen=desktop_state.app_lens_seen;
    if(st.st_mtim.tv_sec==seen.tv_sec&&st.st_mtim.tv_nsec==seen.tv_nsec)return;
    char *data=desktop_read_json(desktop_state.config_path);
    if(!data)return;
    JsonToken tokens[160];Json j;
    if(json_parse(&j,data,tokens,160)>0){
        int shape=desktop_config_app_lens(&j);
        desktop_state.app_lens_seen=st.st_mtim;
        if(shape!=mainline_app_lens_shape){
            mainline_app_lens_shape=shape;
            a->dirty=true;
        }
    }
    free(data);
}

static void desktop_prefs_load(App*a){
    char*data=desktop_read_json(desktop_state.config_path);if(!data)return;
    JsonToken tokens[160];Json j;if(json_parse(&j,data,tokens,160)>0){
        desktop_load_pins(&j);
        char theme[64];jstring(&j,0,"theme",theme,sizeof(theme));if(theme[0])(void)theme_select(a,theme);
        unsigned value=(unsigned)json_uint(&j,json_get(&j,0,"effects"),ui_effects);if(value<FX_COUNT)ui_effects=value;
        value=(unsigned)json_uint(&j,json_get(&j,0,"language"),ui_language);if(value<LANGUAGE_COUNT)ui_language=value;
        char terminal[64];jstring(&j,0,"terminal_scheme",terminal,sizeof(terminal));if(terminal[0])(void)terminal_select(terminal);
        value=(unsigned)json_uint(&j,json_get(&j,0,"navigation"),a->nav_mode);if(value<=NAV_OFF)a->nav_mode=(int)value;
        value=(unsigned)json_uint(&j,json_get(&j,0,"animation"),a->animation);if(value<ANIMATION_COUNT){a->animation=value;a->animate=value!=ANIM_OFF&&a->tr.from&&a->tr.to;}
        static const char*keys[]={"glass_light","glass_height","glass_power"};
        for(int k=0;k<MAINLINE_GLASS_LIGHT_CONTROLS;k++)glass_setting_set(k,(int)json_uint(&j,json_get(&j,0,keys[k]),glass_setting(k)));
        glass_mirror_wanted=json_bool(&j,json_get(&j,0,"glass_mirror"),1);
        glass_refraction_wanted=json_bool(&j,json_get(&j,0,"glass_refraction"),1);
        mainline_app_lens_shape=desktop_config_app_lens(&j);
        a->glass_gpu=json_bool(&j,json_get(&j,0,"glass_gpu"),true);
        a->glass_motion=json_bool(&j,json_get(&j,0,"glass_motion"),true);
    }free(data);
}
static bool desktop_independent_wallpaper(void){
    const char *desktop=getenv("MAINLINE_SHELL_DESKTOP"),*profile=getenv("MAINLINE_SHELL_SESSION_PROFILE");
    return desktop&&!strcmp(desktop,"1")&&!desktop_mobile_session&&(!profile||strcmp(profile,"mobile"));
}
static bool desktop_wallpaper_path(char *path,size_t size){
    const char *settings=desktop_state.config_path,*separator=strrchr(settings,'/');
    if(!separator)return false;
    int length=snprintf(path,size,"%.*s/wallpaper.png",(int)(separator-settings),settings);
    return length>=0&&(size_t)length<size;
}
static bool desktop_has_wallpaper(void){
    char path[PATH_LEN];
    struct stat status;
    return desktop_wallpaper_path(path,sizeof(path))&&lstat(path,&status)==0;
}
static bool desktop_reset_wallpaper(void){
    char path[PATH_LEN];
    return desktop_wallpaper_path(path,sizeof(path))&&(unlink(path)==0||errno==ENOENT);
}
static bool desktop_save_wallpaper(const uint32_t *frame,int width,int height){
    char path[PATH_LEN],temporary[PATH_LEN];
    if(!desktop_wallpaper_path(path,sizeof(path))||
       snprintf(temporary,sizeof(temporary),"%s.%ld.%llu.tmp",path,(long)getpid(),
                (unsigned long long)milliseconds())>=(int)sizeof(temporary))return false;
    if(!write_png(temporary,frame,width,height))return false;
    bool saved=chmod(temporary,0600)==0&&rename(temporary,path)==0;
    if(!saved)unlink(temporary);
    return saved;
}
/* Keep only the selected wallpaper for the system locker. A compositor
 * screenshot could contain documents, notifications or other private windows. */
static void desktop_lock_wallpaper(App *a){
    static char last_theme[64];
    static unsigned last_generation;
    if(!a->workdir[0]||(!strcmp(last_theme,ui_theme->code)&&last_generation==theme_files_generation))return;
    copy(last_theme,sizeof(last_theme),ui_theme->code);
    last_generation=theme_files_generation;
    char path[PATH_LEN],temporary[PATH_LEN];
    if(snprintf(path,sizeof(path),"%s/lock-wallpaper.png",a->workdir)>=(int)sizeof(path))return;
    if(!ui_theme->backdrop||!a->backdrop){unlink(path);return;}
    if(snprintf(temporary,sizeof(temporary),"%s.%ld",path,(long)getpid())>=(int)sizeof(temporary))return;
    /* Sample the same softened wallpaper surface and tint as the Recovery lockscreen. */
    enum { W=270, H=600 };
    uint32_t *frame=malloc(W*H*sizeof(*frame));
    if(!frame){unlink(path);return;}
    for(int y=0;y<H;y++)for(int x=0;x<W;x++)
        frame[y*W+x]=canvas_blend(a->backdrop[(size_t)(y*NH/H)*NW+x*NW/W],BG,120);
    bool ok=write_png(temporary,frame,W,H)&&chmod(temporary,0600)==0&&rename(temporary,path)==0;
    free(frame);
    if(!ok){unlink(temporary);unlink(path);}
}
static void desktop_prefs_save(App*a){
    if(!desktop_state.config_path[0])return;
    desktop_refresh_app_lens(a);
    desktop_lock_wallpaper(a);
    /* Compare only the local preferences. A shape changed by another window
       needs a repaint but must not trigger a write of older local settings. */
    char data[1024];int length=snprintf(data,sizeof(data),
        "{\"schema\":\"mainline.shell.settings.v1\",\"theme\":\"%s\",\"effects\":%u,\"language\":%u,\"navigation\":%d,\"animation\":%u,\"terminal_scheme\":\"%s\",\"glass_light\":%d,\"glass_height\":%d,\"glass_power\":%d,\"glass_mirror\":%s,\"glass_refraction\":%s,\"glass_motion\":%s,\"glass_gpu\":%s,\"notification_palette\":[%u,%u,%u],\"lock_palette\":[%u,%u,%u,%u,%u],\"pins\":[%u,%u,%u,%u]",
        ui_theme->code,ui_effects,ui_language,a->nav_mode,(unsigned)a->animation,ui_terminal->code,glass_setting(0),glass_setting(1),glass_setting(2),glass_mirror_wanted?"true":"false",glass_refraction_wanted?"true":"false",a->glass_motion?"true":"false",a->glass_gpu?"true":"false",ui_theme->panel,ui_theme->text,ui_theme->grad_top,ui_theme->bg,ui_theme->panel,ui_theme->text,ui_theme->accent,ui_theme->on_accent,
        desktop_state.pins[0],desktop_state.pins[1],desktop_state.pins[2],desktop_state.pins[3]);
    if(length<0||(size_t)length>=sizeof(data)||
       (!desktop_state.app_lens_pending&&!strcmp(data,desktop_state.last_config)))return;
    char temporary[PATH_LEN],lock_path[PATH_LEN];
    if(snprintf(temporary,sizeof(temporary),"%s.%ld.tmp",desktop_state.config_path,(long)getpid())>=(int)sizeof(temporary)||
       snprintf(lock_path,sizeof(lock_path),"%s.lock",desktop_state.config_path)>=(int)sizeof(lock_path))return;
    int guard=open(lock_path,O_RDWR|O_CREAT|O_NOFOLLOW|O_CLOEXEC,0600);
    if(guard<0){
        if(!desktop_state.config_failed){toast(a,"Settings could not be saved");desktop_state.config_failed=true;}
        return;
    }
    if(flock(guard,LOCK_EX|LOCK_NB)<0){close(guard);return;}
    desktop_refresh_app_lens(a);
    int suffix=snprintf(data+length,sizeof(data)-(size_t)length,
                        ",\"app_icon_shape\":\"%s\"}\n",app_lens_ids[mainline_app_lens_shape]);
    if(suffix<0||(size_t)suffix>=sizeof(data)-(size_t)length){close(guard);return;}
    size_t total=(size_t)(length+suffix);
    int fd=open(temporary,O_WRONLY|O_CREAT|O_EXCL|O_NOFOLLOW|O_CLOEXEC,0600);bool ok=fd>=0;
    if(fd>=0){size_t done=0;while(done<total){ssize_t n=write(fd,data+done,total-done);if(n<0&&errno==EINTR)continue;if(n<=0){ok=false;break;}done+=(size_t)n;}if(fsync(fd)<0)ok=false;if(close(fd)<0)ok=false;}
    if(ok)ok=rename(temporary,desktop_state.config_path)==0;
    close(guard);
    if(!ok){unlink(temporary);if(!desktop_state.config_failed){toast(a,"Settings could not be saved");desktop_state.config_failed=true;}}
    else{
        data[length]=0;
        copy(desktop_state.last_config,sizeof(desktop_state.last_config),data);
        desktop_state.app_lens_pending=false;
        desktop_state.config_failed=false;
        if(desktop_mobile_session)wayland_mobile_preferences_changed();
    }
}
static bool desktop_spawn(App*a,const char*operation,const char*value,const char*extra1,const char*extra2){
    if(desktop_state.pid){toast(a,"Please wait");return false;}
    if(!desktop_helper_path[0]){toast(a,"Desktop services are unavailable");return false;}
    if(snprintf(desktop_state.result_path,sizeof(desktop_state.result_path),"%s/desktop-%ld.json",a->workdir,(long)getpid())>=(int)sizeof(desktop_state.result_path))return false;
    unlink(desktop_state.result_path);
    pid_t pid=fork();if(pid<0){toast(a,"Could not start desktop service");return false;}
    if(pid==0){
        (void)close_range(3,~0u,0);unsetenv("A22X_RECOVERY_LOCK_FD");unsetenv("A22X_RECOVERY_LOCK_SHARED");unsetenv("A22X_LOCK_WAIT_UNTIL");
        int null=open("/dev/null",O_RDWR);if(null>=0){dup2(null,0);dup2(null,1);if(null>2)close(null);}
        char*args[12]={a->python,"-B",desktop_helper_path,"--output",desktop_state.result_path,(char*)operation,NULL};
        int n=6;if(!strcmp(operation,"catalog"))args[n++]="--icons";if(value)args[n++]=(char*)value;if(extra1)args[n++]=(char*)extra1;if(extra2)args[n++]=(char*)extra2;args[n]=NULL;
        execv(a->python,args);_exit(127);
    }
    desktop_state.pid=pid;desktop_state.catalog_job=!strcmp(operation,"catalog");desktop_state.job_started=milliseconds();
    desktop_state.hide_after=!strcmp(operation,"launch")||!strcmp(operation,"role")||!strcmp(operation,"open-file")||!strcmp(operation,"open-browser");a->dirty=true;return true;
}
static DesktopAppBatch *desktop_batch(int page) {
    return &desktop_state.catalog[(unsigned)page %
                                   (sizeof(desktop_state.catalog)/sizeof(*desktop_state.catalog))];
}

static bool desktop_has_batch(int page) {
    DesktopAppBatch *batch=desktop_batch(page);
    return batch->loaded && batch->number==page;
}

static void desktop_apps_clear_focus(void) {
    desktop_state.focused_app[0] = 0;
    desktop_state.focused_builtin = 0;
}

static void desktop_request_catalog(App *a,unsigned delay_ms){
    desktop_state.catalog_pending=true;
    desktop_state.catalog_failed=false;
    desktop_state.catalog_due=milliseconds()+delay_ms;
    desktop_state.matched=0;
    a->app_list_scroll=0;
    desktop_apps_clear_focus();
    for (unsigned i=0;i<sizeof(desktop_state.catalog)/sizeof(*desktop_state.catalog);++i)
        desktop_state.catalog[i].loaded=false;
    memset(desktop_state.visible_apps,0,sizeof(desktop_state.visible_apps));
    if(a->pressed_action>=D_APP&&a->pressed_action<D_APP+APP_VISIBLE)cancel_pointer(a);
    a->button_count=0;
    a->focus=-1;
    a->dirty=true;
}
static void desktop_start_catalog(App *a, int page_number){
    char query[sizeof(desktop_state.query)+8],page[40],limit[32];
    snprintf(query,sizeof(query),"--query=%s",desktop_state.query);
    snprintf(page,sizeof(page),"--page=%d",page_number);
    snprintf(limit,sizeof(limit),"--limit=%d",APP_BATCH);
    desktop_state.catalog_pending=false;
    desktop_state.catalog_failed=!desktop_spawn(a,"catalog",query,page,limit);
}
static void desktop_catalog_accept(App*a,const Json*j){
    if(desktop_state.catalog_pending)return;
    int page=(int)json_uint(j,json_get(j,0,"page"),0);
    if(page<0)return;
    DesktopAppBatch *batch=desktop_batch(page);
    if(a->pressed_action>=D_APP&&a->pressed_action<D_APP+APP_VISIBLE)cancel_pointer(a);
    batch->number=page;batch->loaded=true;batch->count=0;
    int list=json_get(j,0,"apps");
    if(list>=0&&j->tokens[list].type==J_ARRAY)for(int i=list+1;i<j->count&&j->tokens[i].start<j->tokens[list].end&&batch->count<APP_BATCH;i=json_next(j,i)){
        DesktopApp*app=&batch->entries[batch->count];memset(app,0,sizeof(*app));
        jstring(j,i,"id",app->id,sizeof(app->id));jstring(j,i,"name",app->name,sizeof(app->name));jstring(j,i,"description",app->description,sizeof(app->description));
        jstring(j,i,"icon_path",app->icon_path,sizeof(app->icon_path));
        app->has_icon=app->icon_path[0]=='/'&&icon_raster(app->icon_path,nx(48))!=NULL;
        if(app->id[0]&&app->name[0])batch->count++;
    }
    jstring(j,0,"os",desktop_state.os_name,sizeof(desktop_state.os_name));
    int capabilities=json_get(j,0,"capabilities");
    desktop_state.locker=json_bool(j,json_get(j,capabilities,"external_locker"),0);
    desktop_state.system_keyboard=json_bool(j,json_get(j,capabilities,"system_keyboard"),false);
    desktop_state.total=(int)json_uint(j,json_get(j,0,"total"),batch->count);
    desktop_state.matched=(int)json_uint(j,json_get(j,0,"matched"),batch->count);
    a->dirty=true;
}

static int desktop_builtin_apps(int indexes[HOME_PIN_COUNT]) {
    int count=0;
    for(unsigned n=0;n<HOME_PIN_COUNT;++n)
        if(!desktop_state.query[0] ||
           g_str_match_string(desktop_state.query, tr(home_apps[n].label), TRUE))
            indexes[count++]=(int)n;
    return count;
}

static void mobile_apps_catalog_geometry(App *a,int *columns,int *step,int *locals);
static int desktop_home_width(void);
static void desktop_apps_draw_fixed(App *a);

static bool desktop_apps_fixed(const App *a){
    return desktop_own_glass_frame&&g_strcmp0(desktop_window_page,"home")==0&&
        desktop_apps_visible(a)&&!a->locked&&!a->mu.output_sheet&&!a->bt.pairing_kind;
}

enum {
    DESKTOP_APPS_STEP_LP=DESKTOP_HOME_CARD_HEIGHT_LP+DESKTOP_GRID_GAP_LP,
    DESKTOP_APPS_KEYBOARD_ROW_LP=36,
    DESKTOP_APPS_KEYBOARD_HEIGHT_LP=216,
};

static int desktop_apps_columns(void){
    const int room=desktop_home_width()-2*DESKTOP_CONTENT_MARGIN_LP;
    return MAX(1,(room+DESKTOP_GRID_GAP_LP)/(DESKTOP_HOME_CARD_WIDTH_LP+DESKTOP_GRID_GAP_LP));
}

static int desktop_apps_bottom(void){
    return MIN(desktop_file_output_height,CH)-DESKTOP_CONTENT_MARGIN_LP;
}

static Rect desktop_apps_viewport(const App *a) {
    if(mobile_home_fixed(a))return mobile_home_viewport(a);
    if(desktop_apps_fixed(a)){
        const int top=DESKTOP_CAPTION_LP+2*DESKTOP_GRID_GAP_LP+home_touch_target_lp;
        int bottom=desktop_apps_bottom();
        if(desktop_state.search_keyboard)bottom-=DESKTOP_APPS_KEYBOARD_HEIGHT_LP+DESKTOP_GRID_GAP_LP;
        return (Rect){0,top,desktop_home_width(),MAX(0,bottom-top)};
    }
    int bottom=desktop_state.search_keyboard?820:shell_bottom(a);
    return (Rect){28,340,664,bottom-340};
}

static Rect desktop_windows_viewport(const App *a) {
    if(mobile_home_fixed(a))return mobile_home_viewport(a);
    const int top = 260;
    return (Rect){28, top, 676, shell_bottom(a) - top - 12};
}

static int desktop_apps_needed(App *a) {
    if (!desktop_apps_visible(a) || desktop_state.matched <= 0) return -1;
    int builtins[HOME_PIN_COUNT];
    int count=desktop_builtin_apps(builtins),columns=APP_GRID_COLS,step=APP_GRID_STEP;
    if(mobile_home_fixed(a))mobile_apps_catalog_geometry(a,&columns,&step,&count);
    else if(desktop_apps_fixed(a)){
        columns=desktop_apps_columns();
        step=DESKTOP_APPS_STEP_LP;
    }
    int first=(int)(a->app_list_scroll/step)*columns-count;
    int stop=(int)((a->app_list_scroll+desktop_apps_viewport(a).h)/step+1)*columns-count;
    int last_page=(desktop_state.matched-1)/APP_BATCH;
    int end=(stop>0?stop:0)/APP_BATCH;
    if(end<last_page)++end;
    if(end>last_page)end=last_page;
    for(int page=(first>0?first:0)/APP_BATCH;page<=end;++page)
        if(!desktop_has_batch(page))return page;
    return -1;
}

static bool desktop_config_parent(char*path){
    if(!path[0]||path[0]!='/')return false;
    size_t length=strlen(path);
    for(size_t n=1;n<=length;n++)if(path[n]=='/'||path[n]==0){
        char saved=path[n];path[n]=0;struct stat st;
        if(lstat(path,&st)<0){if(errno!=ENOENT||mkdir(path,0700)<0){path[n]=saved;return false;}if(lstat(path,&st)<0){path[n]=saved;return false;}}
        bool valid=S_ISDIR(st.st_mode);if(n==length)valid=valid&&st.st_uid==getuid()&&!(st.st_mode&0022);
        path[n]=saved;if(!valid)return false;
    }return true;
}
/* The user's settings and themes, without the catalog: what a renderer mode without a page needs. */
static bool desktop_initialize_settings(App*a){
    const char*base=getenv("XDG_CONFIG_HOME"),*user_home=getenv("HOME");char directory[PATH_LEN],parent[PATH_LEN];
    if(base&&base[0]=='/'){if(snprintf(parent,sizeof(parent),"%s",base)>=(int)sizeof(parent))return false;}
    else{if(!user_home||user_home[0]!='/')return false;if(snprintf(parent,sizeof(parent),"%s/.config",user_home)>=(int)sizeof(parent))return false;}
    if(!desktop_config_parent(parent))return false;
    if(snprintf(directory,sizeof(directory),"%s/mainline-shell",parent)>=(int)sizeof(directory))return false;
    if(!private_workdir(directory))return false;
    if(snprintf(desktop_state.config_path,sizeof(desktop_state.config_path),"%s/settings.json",directory)>=(int)sizeof(desktop_state.config_path))return false;
    copy(desktop_state.os_name,sizeof(desktop_state.os_name),"Linux");
    a->device=false;a->allow_power=false;a->locked=false;
    a->bt.known=true;a->bt.available=false;a->sound_available=false;
    a->battery[0]=0; /* Battery detection is optional and must come from the host, never sample data. */
    if(snprintf(desktop_theme_dir,sizeof(desktop_theme_dir),"%s/themes",directory)>=(int)sizeof(desktop_theme_dir))return false;
    theme_folders[0]=NULL;theme_folders[1]=desktop_theme_dir;theme_files_scan();
    desktop_prefs_load(a);desktop_state.save_at=milliseconds();
    return true;
}
static bool desktop_initialize(App*a){
    if(!desktop_initialize_settings(a))return false;
    desktop_start_catalog(a,0);return true;
}
#include "desktop_display.h"

static void desktop_tick(App*a){
    desktop_display_tick(a);
    if(desktop_state.pid){
        int status=0;pid_t done=waitpid(desktop_state.pid,&status,WNOHANG);
        if(done==desktop_state.pid){
            desktop_state.pid=0;char*data=desktop_read_json(desktop_state.result_path);bool success=false;
            JsonToken*tokens=calloc(32768,sizeof(*tokens));Json j;
            if(data&&tokens&&json_parse(&j,data,tokens,32768)>0){
                success=WIFEXITED(status)&&WEXITSTATUS(status)==0&&json_bool(&j,json_get(&j,0,"ok"),0);
                if(success&&desktop_state.catalog_job)desktop_catalog_accept(a,&j);
                if(!success){char message[384];jstring(&j,json_get(&j,0,"error"),"message",message,sizeof(message));toast(a,message[0]?message:"Desktop operation failed");}
            }else toast(a,"Desktop service did not return a result");
            if(desktop_state.catalog_job&&!desktop_state.catalog_pending)desktop_state.catalog_failed=!success;
            free(tokens);free(data);unlink(desktop_state.result_path);
            if(success&&desktop_state.hide_after)wayland_home_hide();
            a->dirty=true;
        }else if(done<0&&errno==ECHILD){desktop_state.pid=0;toast(a,"Desktop operation could not be verified");}
        else if(a->now>desktop_state.job_started+20000u){kill(desktop_state.pid,SIGTERM);desktop_state.job_started=a->now;toast(a,"Desktop service timed out");}
    }
    if(!desktop_state.pid){
        if(desktop_state.catalog_pending&&a->now>=desktop_state.catalog_due)desktop_start_catalog(a,0);
        else if(!desktop_state.catalog_pending&&!desktop_state.catalog_failed){
            int page=desktop_apps_needed(a);
            if(page>=0)desktop_start_catalog(a,page);
        }
    }
    if(a->now-desktop_state.save_at>500){desktop_state.save_at=a->now;desktop_prefs_save(a);}
}
static bool desktop_system_keyboard_available(void){
    return desktop_state.system_keyboard&&(!desktop_mobile_session||wayland_mobile_keyboard_available());
}
static bool desktop_wait_child(pid_t pid,unsigned milliseconds_limit){
    uint64_t deadline=milliseconds()+milliseconds_limit;
    for(;;){int status;pid_t done=waitpid(pid,&status,WNOHANG);
        if(done==pid||(done<0&&errno==ECHILD))return true;
        if(done<0&&errno!=EINTR)return false;
        if(milliseconds()>=deadline)return false;
        (void)poll(NULL,0,20);
    }
}
static void desktop_stop_child(pid_t pid){
    if(pid<=0||desktop_wait_child(pid,0))return;
    (void)kill(pid,SIGTERM);
    if(!desktop_wait_child(pid,2000)){(void)kill(pid,SIGKILL);(void)desktop_wait_child(pid,1000);}
}
static void desktop_shutdown(App*a){
    display_worker_close();
    if(desktop_display.pid)(void)desktop_wait_child(desktop_display.pid,6000);
    desktop_prefs_save(a);
    if(desktop_state.pid){desktop_stop_child(desktop_state.pid);desktop_state.pid=0;}
    /* A Start reply may still be in the job pipe, so drain it before looking up
       the session receipt. Files receive SIGTERM first to remove staged output. */
    bool terminal_used=a->terminal_known||a->terminal_session[0]||(a->job.pid&&terminal_job(a->job.kind));
    a->queued_action=0;a->terminal_paused=true;
    uint64_t deadline=milliseconds()+8000;
    while(a->job.pid&&milliseconds()<deadline){a->now=milliseconds();poll_job(a);if(a->job.pid)(void)poll(NULL,0,20);}
    if(a->job.pid){
        if(!a->job.reaped)(void)kill(a->job.pid,SIGTERM);
        deadline=milliseconds()+2000;
        while(a->job.pid&&milliseconds()<deadline){a->now=milliseconds();poll_job(a);if(a->job.pid)(void)poll(NULL,0,20);}
        if(a->job.pid&&!a->job.reaped)desktop_stop_child(a->job.pid);
    }
    desktop_file_discard_clipboard();
    if(terminal_used){
        pid_t pid=fork();
        if(pid==0){
            (void)close_range(3,~0u,0);int null=open("/dev/null",O_RDWR);
            if(null>=0){dup2(null,0);dup2(null,1);if(null>2)close(null);}
            char*args[]={a->python,"-B",a->terminal_helper,"--mode","desktop","shutdown",NULL};
            execv(a->python,args);_exit(127);
        }
        if(pid>0&&!desktop_wait_child(pid,8000))desktop_stop_child(pid);
    }
}
static void desktop_title(App*a,const char*title,const char*subtitle){
    status_row(a);
    text(a,28,112,3,TEXT,title);if(subtitle&&subtitle[0]){raw_text(true);ellipsis(a,30,192,660,0,MUTED,subtitle);raw_text(false);}
}
/* The shared material takes printed icons under the glass; titles are drawn after closing it. */
static void desktop_tile_surface(App *a,Rect box,int radius,int action){
    glass_inlay=glass_theme_profile()!=0;
    surface(a,box,radius,PANEL,action);
}
static void desktop_tile(App*a,Rect box,const char*title,const char*note,int glyph,int id){
    desktop_tile_surface(a,box,28,id);
    icon_chip(a,(Rect){box.x+20,box.y+18,60,60},24,ICON_FILL);
    DesktopApp *entry = id>=D_APP && id<D_APP+APP_VISIBLE ? desktop_state.visible_apps[id-D_APP] : NULL;
    if(entry && entry->has_icon){
        fx_over(a,(Rect){box.x+26,box.y+24,48,48});
        bool previous_symbols=optical_symbols;
        optical_symbols=true;
        const uint8_t *rgba=icon_raster(entry->icon_path,nx(48));
        if(rgba)canvas_rgba(a->pixels,canvas_bounds(a),nx(box.x+26),nx(box.y+24),rgba,nx(48),nx(48));
        optical_symbols=previous_symbols;
    }else icon(a,glyph,box.x+32,box.y+30,36,ORANGE);
    glass_close_inlay(a,box,(Rect){box.x+20,box.y+18,60,60});
    /* GIO already localized desktop entry names and descriptions. */
    raw_text(entry!=NULL);ellipsis(a,box.x+20,box.y+96,box.w-40,1,TEXT,title);if(note&&note[0])ellipsis(a,box.x+20,box.y+143,box.w-40,0,MUTED,note);raw_text(false);
    register_labeled_button(a,box,id,true,0,entry?title:tr(title));button_glyph(a,id,glyph);
}
static bool desktop_apps_visible(const App *a){
    return desktop_mode&&a->screen==HOME&&desktop_state.view==1&&!a->qs.visible;
}

static bool desktop_windows_visible(const App *a) {
    return desktop_mode&&a->screen==HOME&&desktop_state.view==2;
}

static bool desktop_apps_has_focus(void) {
    return desktop_state.focused_app[0] || desktop_state.focused_builtin;
}

static bool desktop_apps_matches_focus(int action) {
    if (action >= D_APP && action < D_APP + APP_VISIBLE) {
        const DesktopApp *entry = desktop_state.visible_apps[action - D_APP];
        return entry && !strcmp(entry->id, desktop_state.focused_app);
    }
    return action && action == desktop_state.focused_builtin;
}

static void desktop_apps_remember_focus(const App *a, int index) {
    if ((!desktop_mobile_session&&!desktop_apps_fixed(a)) || !desktop_apps_visible(a)) return;
    desktop_apps_clear_focus();
    if (index < 0 || index >= a->button_count) return;
    int action = a->buttons[index].action;
    if (action >= D_APP && action < D_APP + APP_VISIBLE) {
        const DesktopApp *entry = desktop_state.visible_apps[action - D_APP];
        if (entry) copy(desktop_state.focused_app, sizeof(desktop_state.focused_app), entry->id);
    } else if (action >= D_BUILTIN && action < D_BUILTIN + (int)HOME_PIN_COUNT) {
        desktop_state.focused_builtin = action;
    }
}

static void desktop_apps_restore_focus(App *a) {
    if (!desktop_apps_has_focus()) return;
    /* A tile's action identifies a slot in this frame, so resolve the saved
     * application against the buttons after rebuilding the visible grid. */
    a->focus = -1;
    for (int i = 0; i < a->button_count; ++i) {
        if (a->buttons[i].enabled && desktop_apps_matches_focus(a->buttons[i].action)) {
            a->focus = i;
            break;
        }
    }
}

static void desktop_search_append(App *a,uint32_t cp){
    char encoded[5];
    size_t length=strlen(desktop_state.query),size=utf8_encode(cp,encoded);
    if(cp<32||cp==127||!size||length+size>=sizeof(desktop_state.query))return;
    memcpy(desktop_state.query+length,encoded,size+1);
    desktop_request_catalog(a,120);
}
static void desktop_app_list(App *a){
    bool keyboard=desktop_state.search_keyboard;
    desktop_title(a,"Applications",NULL);
    Rect search={28,232,desktop_state.query[0]?544:664,84};
    desktop_tile_surface(a,search,24,D_SEARCH);
    icon(a,ICON_SEARCH,50,254,36,ORANGE);
    glass_close_inlay(a,search,(Rect){50,254,36,36});
    raw_text(desktop_state.query[0]!=0);
    ellipsis(a,104,255,search.w-96,1,desktop_state.query[0]?TEXT:MUTED,
             desktop_state.query[0]?desktop_state.query:"Search applications");
    raw_text(false);
    register_labeled_button(a,search,D_SEARCH,true,0,tr("Search applications"));
    if(desktop_state.query[0])button(a,(Rect){584,232,108,84},"Clear",D_CLEAR_SEARCH,true,false,0);

    int builtins[HOME_PIN_COUNT],local=desktop_builtin_apps(builtins);
    int count=local+desktop_state.matched;
    a->home_content=((count+APP_GRID_COLS-1)/APP_GRID_COLS)*APP_GRID_STEP;
    Rect viewport=desktop_apps_viewport(a);
    int64_t limit=home_max_scroll(a);
    if (a->app_list_scroll>limit)a->app_list_scroll=limit;
    memset(desktop_state.visible_apps,0,sizeof(desktop_state.visible_apps));
    int first=(int)(a->app_list_scroll/APP_GRID_STEP)*APP_GRID_COLS;
    int slots=0;
    a->clip_active=true;a->clip=viewport;
    for(int index=first;index<count;++index){
        int y=viewport.y+(index/APP_GRID_COLS)*APP_GRID_STEP-(int)a->app_list_scroll;
        if(y>=viewport.y+viewport.h)break;
        Rect tile={28+(index%APP_GRID_COLS)*224,y,216,158};
        if(index<local){
            int app=builtins[index];
            desktop_tile(a,tile,home_apps[app].label,NULL,home_apps[app].icon,D_BUILTIN+app);
        }else{
            int app=index-local;
            DesktopAppBatch *batch=desktop_batch(app/APP_BATCH);
            if(!desktop_has_batch(app/APP_BATCH)||app%APP_BATCH>=batch->count)continue;
            if(slots==APP_VISIBLE)break;
            DesktopApp *entry=&batch->entries[app%APP_BATCH];
            desktop_state.visible_apps[slots]=entry;
            desktop_tile(a,tile,entry->name,NULL,A_OS,D_APP+slots);
            ++slots;
        }
    }
    a->clip_active=false;
    if(desktop_state.catalog_failed)
        button(a,(Rect){28,viewport.y+viewport.h-82,664,74},"Refresh",D_REFRESH,true,false,0);
    else if(!count){
        bool pending=desktop_state.catalog_pending||(desktop_state.pid&&desktop_state.catalog_job);
        centered(a,(Rect){28,428,664,84},1,MUTED,pending?"Loading applications...":"No matching applications");
    }
    if(keyboard)render_keyboard(a);
    desktop_apps_restore_focus(a);
}
static void desktop_continue_row(App *a, int y, const char *title, const char *note, int glyph, int action) {
    Rect box = {28,y,664,98};
    desktop_tile_surface(a, box, 24, action);
    icon(a, glyph, box.x+20, y+24, 48, ORANGE);
    glass_close_inlay(a, box, (Rect){box.x+20,y+24,48,48});
    raw_text(true);
    ellipsis(a, 108, y+(note && *note ? 14 : 32), 494, 1, TEXT, title);
    if (note && *note) ellipsis(a, 108, y+55, 494, 0, MUTED, note);
    raw_text(false);
    icon(a, ICON_CHEVRON, 634, y+32, 32, MUTED);
    register_labeled_button(a, box, action, true, 0, action == D_RESUME_FILES ? tr("Resume Files") : title);
}

static void desktop_home_media(App *a, int y) {
    Rect box = {28,y,664,100};
    desktop_tile_surface(a, box, 26, A_QS_MEDIA_OPEN);
    icon(a, ICON_MUSIC, 48, y+27, 44, ORANGE);
    glass_close_inlay(a, box, (Rect){48,y+27,44,44});
    raw_text(true);
    ellipsis(a, 114, y+35, 392, 1, TEXT, a->media.title);
    raw_text(false);
    register_labeled_button(a, (Rect){28,y,482,100}, A_QS_MEDIA_OPEN,
                            desktop_media_allowed(a, A_QS_MEDIA_OPEN), 0, a->media.title);
    qs_media_transport(a, 516, y+14, ICON_PAUSE, A_QS_MEDIA_PLAY, desktop_media_allowed(a, A_QS_MEDIA_PLAY));
    qs_media_transport(a, 600, y+14, ICON_NEXT, A_QS_MEDIA_NEXT, desktop_media_allowed(a, A_QS_MEDIA_NEXT));
}

static const char *desktop_file_resume_name(void);
static void desktop_file_hide(App *a);

static void desktop_window_list(App *a) {
    bool available = wayland_has_window_management();
    desktop_title(a, "Running applications",
                  tr(available?"Select a window to return to it":"Window management is unavailable in this session"));
    int count = available ? wayland_window_count() : 0;
    Rect view = desktop_windows_viewport(a);
    a->home_content = (int64_t)count * WINDOW_ROW_STEP;
    a->home_scroll = MIN(a->home_scroll, home_max_scroll(a));
    if (!count) {
        if (available)
            centered(a, (Rect){28, view.y+40, 664, 96}, 1, MUTED, "No application windows");
        return;
    }

    int first = (int)(a->home_scroll / WINDOW_ROW_STEP);
    a->clip_active = true;
    a->clip = view;
    for (int index = first; index < count; ++index) {
        int y = view.y + index * WINDOW_ROW_STEP - (int)a->home_scroll;
        if (y >= view.y + view.h) break;
        int slot = index - first;
        int activate = D_ACTIVATE + slot, close = D_CLOSE + slot;
        const char *title = wayland_window_title(index);
        desktop_state.task_ids[slot] = wayland_window_id(index);
        Rect row = {28, y, 664, 112}, mark = {48, y+35, 40, 40};
        desktop_tile_surface(a, row, 24, activate);
        icon(a, ICON_WINDOWS, mark.x, mark.y, mark.w, ORANGE);
        glass_close_inlay(a, row, mark);
        raw_text(true);
        ellipsis(a, 108, y+22, 468, 1, TEXT, title);
        ellipsis(a, 108, y+66, 468, 0, MUTED, wayland_window_app_id(index));
        raw_text(false);
        register_labeled_button(a, (Rect){28, y, 544, 112}, activate, true, 0, title);
        Rect close_button = {584, y+14, 88, 84};
        desktop_tile_surface(a, close_button, 21, close);
        icon(a, ICON_CLOSE, close_button.x+26, close_button.y+24, 36, TEXT);
        glass_close_inlay(a, close_button, (Rect){close_button.x+26, close_button.y+24, 36, 36});
        char label[320];
        snprintf(label, sizeof(label), "%s: %s", tr("Close"), title);
        register_labeled_button(a, close_button, close, true, 0, label);
    }
    a->clip_active = false;
    scroll_indicator(a, (Rect){WINDOW_SCROLL_RAIL_X+4, view.y, 5, view.h},
                     a->home_scroll, a->home_content, ORANGE);
}

typedef struct {
    const char *files;
    bool terminal, visible;
    int recent[2], recent_count, favorites_y;
} DesktopHomeRows;

/* Leave a private gutter between the two landscape Home columns for their
 * penumbras. 48 layout points cover the 72-pixel CPU and shorter GPU support.
 * The full gutter also preserves the phase of the native 8-pixel dither. */
enum { HOME_COLUMN_PAINT_PAD = 48, HOME_COLUMN_GUTTER = 2 * HOME_COLUMN_PAINT_PAD };

static DesktopHomeRows desktop_home_rows(const App *a){
    DesktopHomeRows rows={
        .files=desktop_file_resume_name(),
        .terminal=terminal_session_open(a)||shell_terminal_alive(),
    };
    rows.visible=rows.files||rows.terminal||
                 (wayland_has_window_management()&&wayland_window_count()>0);
    if(rows.visible)rows.recent_count=wayland_recent_windows(rows.recent,2-(rows.files!=NULL)-rows.terminal);
    int count=(rows.files!=NULL)+rows.terminal+rows.recent_count;
    rows.favorites_y=MAX(404,216+(rows.visible?52:0)+112*count);
    return rows;
}

static void desktop_home_draw_fixed(App *a);
static void render_mobile_home(App *a);

static void desktop_home(App*a){
    if(mobile_home_fixed(a)){render_mobile_home(a);return;}
    if(mobile_notices_history_fixed(a)){notices_render(a);return;}
    if(desktop_state.view==2){desktop_window_list(a);return;}
    if(desktop_home_fixed(a)){desktop_home_draw_fixed(a);return;}
    a->home_scroll=0;
    if(desktop_state.view!=1)a->home_content=0;
    if(desktop_state.view==4){notices_render(a);return;}
    if(desktop_state.view==1){
        if(desktop_apps_fixed(a))desktop_apps_draw_fixed(a);
        else desktop_app_list(a);
        return;
    }
    status_row(a);
    char clock[24], date[128];
    clock_text(a, clock, sizeof(clock), date, sizeof(date));
    raw_text(true);
    ellipsis(a, 30, 106, 548, 1, TEXT, date);
    raw_text(false);
    Rect gear = {610,84,82,76};
    surface(a, gear, 26, PANEL, D_SETTINGS);
    icon(a, ICON_GEAR, gear.x+22, gear.y+19, 38, ORANGE);
    register_labeled_button(a, gear, D_SETTINGS, true, 0, tr("Settings"));

    DesktopHomeRows rows=desktop_home_rows(a);
    int y = 216;
    if (rows.visible) {
        text(a, 30, y, 1, TEXT, "Continue");
        y += 52;
        if (rows.files) {
            desktop_continue_row(a, y, tr("Files"), rows.files, A_FILES, D_RESUME_FILES);
            y += 112;
        }
        if (rows.terminal) {
            desktop_continue_row(a, y, tr("Terminal"), NULL, ICON_TERMINAL, A_TERMINAL);
            y += 112;
        }
        for (int n = 0; n < rows.recent_count; ++n) {
            int index = rows.recent[n];
            desktop_state.task_ids[n] = wayland_window_id(index);
            desktop_continue_row(a, y, wayland_window_title(index), wayland_window_app_id(index),
                                 ICON_WINDOWS, D_ACTIVATE+n);
            y += 112;
        }
    }

    y=rows.favorites_y+(a->painting_home_gutter?HOME_COLUMN_GUTTER:0);
    text(a, 30, y+17, 1, TEXT, "Favorites");
    button(a, (Rect){486,y,206,74}, desktop_state.edit_pins ? "Done" : "Edit favorites",
           D_EDIT_PINS, true, false, 0);
    int tiles = y + 86;
    for (unsigned slot = 0; slot < HOME_PIN_COUNT; ++slot) {
        unsigned app = desktop_state.pins[slot];
        Rect box = {28+(int)(slot%2)*340,tiles+(int)(slot/2)*188,324,168};
        desktop_tile(a, box, home_apps[app].label, NULL, home_apps[app].icon, D_PIN+(int)slot);
        if (desktop_state.edit_pins && desktop_state.selected_pin == slot+1)
            icon(a, ICON_CHECK, box.x+box.w-58, box.y+18, 38, ORANGE);
    }

    int field_y = shell_bottom(a) - 96;
    if (a->media.playing) desktop_home_media(a, field_y-112);
    Rect field = {28,field_y,664,80};
    desktop_tile_surface(a, field, 30, D_HOME_FIND);
    icon(a, ICON_SEARCH, 51, field.y+21, 38, ORANGE);
    glass_close_inlay(a, field, (Rect){51,field.y+21,38,38});
    text(a, 112, field.y+27, 0, TEXT, "Search applications");
    register_labeled_button(a, field, D_HOME_FIND, true, 0, tr("Search applications"));

}
#include "desktop_settings.h"
#include "desktop_theme.h"
#include "desktop_glass_settings.h"
#include "native_home_resources.h"

typedef struct { int action, top, height; } HomeControl;
static HomeControl home_controls[24];
static unsigned home_control_count;
static int home_focus_action;
static bool desktop_home_fixed(const App *a){
    return desktop_own_glass_frame&&desktop_window_page&&!strcmp(desktop_window_page,"home")&&
        a->screen==HOME&&desktop_state.view==0&&!a->locked&&!a->qs.visible&&
        !a->mu.output_sheet&&!a->bt.pairing_kind;
}

static int desktop_home_width(void){
    return MIN(desktop_file_output_width,CW);
}

static int desktop_home_caption_controls(void){
    return desktop_home_width()-DESKTOP_CONTENT_MARGIN_LP-3*home_touch_target_lp-8;
}

static Rect desktop_home_search(void){
    const int width=desktop_home_width(),pad=DESKTOP_CONTENT_MARGIN_LP;
    return (Rect){pad,MIN(desktop_file_output_height,CH)-home_touch_target_lp-pad,
                  width-2*pad,home_touch_target_lp};
}

static Rect desktop_home_viewport(const App *a){
    (void)a;
    return (Rect){0,DESKTOP_CAPTION_LP,desktop_home_width(),
                  MAX(0,desktop_home_search().y-DESKTOP_GRID_GAP_LP-DESKTOP_CAPTION_LP)};
}

static void desktop_home_control(App *a,Rect box,int id,const char *label,int top){
    if(home_control_count<G_N_ELEMENTS(home_controls))
        home_controls[home_control_count++]=(HomeControl){id,top,box.h};
    int before=a->button_count;
    register_labeled_button(a,box,id,true,0,label);
    if(a->button_count>before&&home_focus_action==id){
        a->focus=before;
        home_focus_action=0;
    }
}

static void desktop_home_step_focus(App *a,int step){
    if(!home_control_count)return;
    int current=a->focus>=0&&a->focus<a->button_count?a->buttons[a->focus].action:0;
    unsigned n=0;
    while(n<home_control_count&&home_controls[n].action!=current)n++;
    if(n==home_control_count)n=step>0?0:home_control_count-1;
    else n=(n+home_control_count+step)%home_control_count;
    HomeControl next=home_controls[n];
    int64_t offset=a->home_scroll;
    if(next.top>=0){
        const int room=desktop_home_viewport(a).h;
        if(next.top<offset)offset=next.top;
        else if(next.top+next.height>offset+room)offset=next.top+next.height-room;
    }
    cancel_pointer(a);
    home_scroll_to(a,offset);
    home_focus_action=next.action;
}

static void desktop_home_continue_fixed(App *a,Rect box,int id,int glyph,const char *title,const char *detail,int top){
    desktop_settings_tile(a,box,id,12,-1);
    if(!desktop_fixed_queue_symbol(a,glyph,box.x+10,box.y+(box.h-22)/2,22,ORANGE))
        icon(a,glyph,box.x+10,box.y+(box.h-22)/2,22,ORANGE);
    desktop_settings_group_icon(a,ICON_CHEVRON,box.x+box.w-27,box.y+(box.h-16)/2,16,MUTED);
    Rect title_box={box.x+42,box.y,box.w-75,detail?box.h/2+4:box.h};
    desktop_settings_label(a,title_box,DESKTOP_FONT_BODY,1,TEXT,title);
    if(detail){
        Rect desc={title_box.x,box.y+box.h/2,title_box.w,box.h/2};
        desktop_settings_label(a,desc,DESKTOP_FONT_SECONDARY,1,MUTED,detail);
    }
    desktop_home_control(a,box,id,id==D_RESUME_FILES?tr("Resume Files"):title,top);
}

/* A window's own glyph in Continue: the shell's applications by their app id, anything else a window. */
static int desktop_window_glyph(const char *app){
    static const struct { const char *id; int glyph; } own[]={
        {"org.dodaskot.MainlineShell.Files",A_FILES},{"org.dodaskot.MainlineShell.Browser",ICON_BROWSER},
        {"org.dodaskot.MainlineShell.Player",ICON_PLAY_OUTLINE},{"org.dodaskot.MainlineShell.Settings",ICON_TUNE},
        {"org.dodaskot.MainlineShell.Terminal",ICON_TERMINAL}};
    for(size_t n=0;app&&n<G_N_ELEMENTS(own);n++)if(!strcmp(app,own[n].id))return own[n].glyph;
    return ICON_WINDOWS;
}

/* The line under a window's title: the shell's own windows say whose they are instead of a reverse-DNS id. */
static const char *desktop_window_detail(const char *app){
    return app&&g_str_has_prefix(app,"org.dodaskot.MainlineShell")?"Mainline Shell":app;
}

static void desktop_home_card_icon(App *a,int glyph,int x,int y,int size,uint32_t c){
    if(glyph==ICON_PLAY)glyph=ICON_PLAY_OUTLINE;
    if(!desktop_fixed_queue_symbol(a,glyph,x,y,size,c))icon(a,glyph,x,y,size,c);
}

static void desktop_home_draw_fixed(App *a){
    const int pad=DESKTOP_CONTENT_MARGIN_LP,gap=DESKTOP_GRID_GAP_LP;
    const int row_height=home_touch_target_lp, width=desktop_home_width()-2*pad;
    const int columns=CLAMP((width+gap)/(DESKTOP_HOME_CARD_WIDTH_LP+gap),1,4);
    const int card_rows=(HOME_PIN_COUNT+columns-1)/columns;
    const int grid_width=columns*(DESKTOP_HOME_CARD_WIDTH_LP+gap)-gap;
    const int grid_left=(desktop_home_width()-grid_width)/2;
    DesktopHomeRows rows=desktop_home_rows(a);
    int continue_count=(rows.files!=NULL)+rows.terminal+rows.recent_count;
    int continue_height=continue_count?32+continue_count*(row_height+8):0;
    int resource_height=native_home_resource_height(width);
    Rect viewport=desktop_home_viewport(a);
    a->home_content=16+51+continue_height+row_height+gap+
        card_rows*(DESKTOP_HOME_CARD_HEIGHT_LP+gap)+resource_height+gap;
    a->home_scroll=MIN(a->home_scroll,home_max_scroll(a));
    int y=viewport.y+16-(int)a->home_scroll;
    home_control_count=0;
    a->clip_active=true;
    a->clip=viewport;
    char clock[24],date[128];
    clock_text(a,clock,sizeof(clock),date,sizeof(date));
    desktop_settings_label(a,(Rect){pad,y,width,25},DESKTOP_FONT_TITLE,1,TEXT,date);
    if(g_strcmp0(getenv("MAINLINE_SHELL_SESSION"),"1")==0){
        flat_fill(a,(Rect){pad,y+34,7,7},4,ORANGE);
        desktop_settings_label(a,(Rect){pad+15,y+25,width-15,24},DESKTOP_FONT_SECONDARY,1,MUTED,
                               tr("Current user session"));
    }
    y+=51;
    if(continue_count){
        desktop_settings_label(a,(Rect){pad,y,width,27},DESKTOP_FONT_TITLE,1,TEXT,tr("Continue"));
        y+=32;
        if(rows.files){
            desktop_home_continue_fixed(a,(Rect){pad,y,width,row_height},D_RESUME_FILES,A_FILES,
                                        tr("Files"),rows.files,y-viewport.y+(int)a->home_scroll);
            y+=row_height+8;
        }
        if(rows.terminal){
            desktop_home_continue_fixed(a,(Rect){pad,y,width,row_height},A_TERMINAL,ICON_TERMINAL,
                                        tr("Terminal"),NULL,y-viewport.y+(int)a->home_scroll);
            y+=row_height+8;
        }
        for(int n=0;n<rows.recent_count;n++){
            int index=rows.recent[n];
            desktop_state.task_ids[n]=wayland_window_id(index);
            const char *app=wayland_window_app_id(index);
            desktop_home_continue_fixed(a,(Rect){pad,y,width,row_height},D_ACTIVATE+n,desktop_window_glyph(app),
                                        wayland_window_title(index),desktop_window_detail(app),
                                        y-viewport.y+(int)a->home_scroll);
            y+=row_height+8;
        }
    }
    const int edit_width=MIN(154,width/2);
    desktop_settings_label(a,(Rect){pad,y,width-edit_width-gap,row_height},DESKTOP_FONT_TITLE,1,TEXT,tr("Favorites"));
    Rect edit={pad+width-edit_width,y,edit_width,row_height};
    const char *edit_label=tr(desktop_state.edit_pins?"Done":"Edit favorites");
    desktop_settings_tile(a,edit,D_EDIT_PINS,12,-1);
    desktop_settings_label(a,(Rect){edit.x+10,edit.y,edit.w-20,edit.h},DESKTOP_FONT_BODY,2,TEXT,edit_label);
    desktop_home_control(a,edit,D_EDIT_PINS,edit_label,y-viewport.y+(int)a->home_scroll);
    y+=row_height+gap;
    static const int tones[]={1,2,3,4};
    for(unsigned slot=0;slot<HOME_PIN_COUNT;slot++){
        unsigned app=desktop_state.pins[slot];
        int x=grid_left+(int)(slot%columns)*(DESKTOP_HOME_CARD_WIDTH_LP+gap);
        int top=y+(int)(slot/columns)*(DESKTOP_HOME_CARD_HEIGHT_LP+gap);
        Rect card={x,top,DESKTOP_HOME_CARD_WIDTH_LP,DESKTOP_HOME_CARD_HEIGHT_LP};
        int id=D_PIN+(int)slot;
        desktop_settings_tile(a,card,id,22,tones[app]);
        mainline_app_lens(a,(Rect){card.x+16,card.y+21,36,36},mainline_app_lens_shape);
        desktop_home_card_icon(a,home_apps[app].icon,card.x+22,card.y+27,24,ORANGE);
        const char *name=tr(home_apps[app].label);
        desktop_settings_label(a,(Rect){card.x+22,card.y+58,card.w-44,48},DESKTOP_FONT_TITLE,2,TEXT,name);
        if(desktop_state.edit_pins&&desktop_state.selected_pin==slot+1)
            desktop_settings_group_icon(a,ICON_CHECK,card.x+card.w-38,card.y+15,22,ORANGE);
        desktop_home_control(a,card,id,name,top-viewport.y+(int)a->home_scroll);
    }
    native_home_draw_resources(a,(Rect){pad,y+card_rows*(DESKTOP_HOME_CARD_HEIGHT_LP+gap),width,resource_height});
    a->clip_active=false;
    scroll_indicator(a,(Rect){viewport.w-9,viewport.y+4,3,MAX(0,viewport.h-8)},
                     a->home_scroll,a->home_content,ORANGE);
    Rect field=desktop_home_search();
    desktop_settings_tile(a,field,D_HOME_FIND,12,-1);
    desktop_settings_group_icon(a,ICON_SEARCH,field.x+10,field.y+(field.h-22)/2,22,ORANGE);
    desktop_settings_label(a,(Rect){field.x+42,field.y,field.w-52,field.h},DESKTOP_FONT_BODY,1,MUTED,tr("Search applications"));
    desktop_home_control(a,field,D_HOME_FIND,tr("Search applications"),-1);
}

static void desktop_app_lens_button(App *a,Rect hit,Rect lens,int id,const char *name){
    int index=a->button_count;
    register_labeled_button(a,hit,id,true,0,name);
    if(index<a->button_count&&mainline_app_lens_shape!=APP_LENS_SYMBOL){
        a->buttons[index].focus_box=lens;
        a->buttons[index].focus_shape=(unsigned)mainline_app_lens_shape+1u;
    }
}

#include "mobile_home.h"

static void desktop_apps_button(App *a,Rect box,int id,int glyph,const char *label){
    desktop_settings_tile(a,box,id,12,-1);
    desktop_home_card_icon(a,glyph,box.x+(box.w-22)/2,box.y+(box.h-22)/2,22,ORANGE);
    register_labeled_button(a,box,id,true,0,tr(label));
}

static void desktop_apps_card(App *a,Rect card,int id,int glyph,
                              const char *name,const DesktopApp *entry){
    const int size=36,x=card.x+(card.w-size)/2,y=card.y+24;
    Rect lens={card.x+(card.w-56)/2,card.y+14,56,56};
    ml_optical_hit=card;
    mainline_app_lens(a,lens,mainline_app_lens_shape);
    if(entry&&entry->has_icon){
        if(!desktop_fixed_queue_image(a,glyph,x,y,size,ORANGE,entry->icon_path))desktop_app_icon(a,x,y,size,entry);
    }
    else desktop_home_card_icon(a,glyph,x,y,size,ORANGE);
    ml_optical_hit=(Rect){0};
    desktop_fixed_label(a,(Rect){card.x+12,card.y+67,card.w-24,48},DESKTOP_FONT_TITLE,2,20,true,TEXT,name);
    desktop_app_lens_button(a,card,lens,id,name);
    button_glyph(a,id,glyph);
}

static void desktop_apps_draw_fixed(App *a){
    const int margin=DESKTOP_CONTENT_MARGIN_LP,gap=DESKTOP_GRID_GAP_LP,control=home_touch_target_lp;
    const int width=desktop_home_width(),top=DESKTOP_CAPTION_LP+gap,spacing=8;
    const bool queried=desktop_state.query[0];
    Rect back={margin,top,control,control};
    Rect reload={width-margin-control,top,control,control};
    Rect clear={reload.x-spacing-control,top,control,control};
    int start=back.x+control+spacing, end=(queried?clear.x:reload.x)-spacing;
    Rect search={start,top,end-start,control};
    desktop_apps_button(a,back,A_BACK,ICON_BACK,"Back");
    desktop_settings_tile(a,search,D_SEARCH,14,-1);
    desktop_settings_group_icon(a,ICON_SEARCH,search.x+10,search.y+(control-22)/2,22,ORANGE);
    if(search.w>46)
        desktop_settings_label(a,(Rect){search.x+40,search.y,search.w-46,search.h},DESKTOP_FONT_BODY,1,
            queried?TEXT:MUTED,queried?desktop_state.query:tr("Search applications"));
    register_labeled_button(a,search,D_SEARCH,true,0,tr("Search applications"));
    if(queried)desktop_apps_button(a,clear,D_CLEAR_SEARCH,ICON_CLOSE,"Clear");
    desktop_apps_button(a,reload,D_REFRESH,ICON_ROTATE,"Refresh");

    Rect view=desktop_apps_viewport(a);
    int columns=desktop_apps_columns(),step=DESKTOP_APPS_STEP_LP;
    int stride=DESKTOP_HOME_CARD_WIDTH_LP+gap,left=(width-columns*stride+gap)/2;
    int builtins[HOME_PIN_COUNT],local=desktop_builtin_apps(builtins),count=local+desktop_state.matched;
    a->home_content=((count+columns-1)/columns)*step;
    a->app_list_scroll=MIN(a->app_list_scroll,home_max_scroll(a));
    memset(desktop_state.visible_apps,0,sizeof(desktop_state.visible_apps));
    int first=(int)(a->app_list_scroll/step)*columns,slots=0;
    a->clip=view;
    a->clip_active=true;
    for(int index=first;index<count;++index){
        int y=view.y+(index/columns)*step-(int)a->app_list_scroll;
        if(y>=view.y+view.h)break;
        Rect card={left+(index%columns)*stride,y,DESKTOP_HOME_CARD_WIDTH_LP,DESKTOP_HOME_CARD_HEIGHT_LP};
        if(index<local){
            const int app=builtins[index];
            desktop_apps_card(a,card,D_BUILTIN+app,home_apps[app].icon,tr(home_apps[app].label),NULL);
        }else{
            int app=index-local;
            DesktopAppBatch *batch=desktop_batch(app/APP_BATCH);
            if(!desktop_has_batch(app/APP_BATCH)||app%APP_BATCH>=batch->count)continue;
            if(slots==APP_VISIBLE)break;
            DesktopApp *entry=&batch->entries[app%APP_BATCH];
            desktop_state.visible_apps[slots]=entry;
            desktop_apps_card(a,card,D_APP+slots,A_OS,entry->name,entry);
            ++slots;
        }
    }
    if(desktop_state.catalog_failed||!count){
        bool pending=desktop_state.catalog_pending||(desktop_state.pid&&desktop_state.catalog_job);
        const char *message=desktop_state.catalog_failed?"Could not start desktop service":
            pending?"Loading applications...":"No matching applications";
        desktop_settings_label(a,(Rect){margin,view.y,width-2*margin,control},DESKTOP_FONT_BODY,1,MUTED,tr(message));
    }
    a->clip_active=false;
    if(desktop_state.search_keyboard){
        Rect panel={margin,desktop_apps_bottom()-DESKTOP_APPS_KEYBOARD_HEIGHT_LP,
                    width-2*margin,DESKTOP_APPS_KEYBOARD_HEIGHT_LP};
        mobile_draw_keyboard(a,panel,DESKTOP_APPS_KEYBOARD_ROW_LP);
    }
    desktop_apps_restore_focus(a);
}

#include "mobile_browser.h"
#include "mobile_browser_leaves.h"
#include "mobile_theme.h"
#include "mobile_media.h"
#include "mobile_photo.h"
#include "mobile_settings.h"
#include "mobile_glass_settings.h"
#include "mobile_animations.h"
static int desktop_view_from;  /* Home's view the window overview was opened over */
static void desktop_show(App*a,int view){
    desktop_view_from=view==2&&a->screen==HOME&&!a->qs.visible?(desktop_state.view==2?desktop_view_from:desktop_state.view):0;
    desktop_file_hide(a);
    desktop_state.search_keyboard=false;
    desktop_state.edit_pins=false;desktop_state.selected_pin=0;
    desktop_state.view=view;a->qs.visible=false;a->home_scroll=0;cancel_pointer(a);screen(a,HOME);a->shell.tab=desktop_selected_tab(a);a->dirty=true;
}
#include "desktop_files.h"
#include "mobile_text.h"
#include "mobile_text_dialog.h"
#include "mobile_bluetooth_pairing.h"
#include "mobile_link_info.h"
#include "mobile_pip.h"
static const char *desktop_caption_artwork(int glyph)
{
    switch(glyph){
    case FILE_INK_CAPTION_MIN: return "gtk-caption-minimize";
    case FILE_INK_CAPTION_MAX: return "gtk-caption-maximize";
    case FILE_INK_CAPTION_RESTORE: return "gtk-caption-restore";
    case FILE_INK_CAPTION_CLOSE: return "gtk-caption-close";
    default: return NULL;
    }
}

static int desktop_caption_glyph(int action)
{
    if(action==D_CAPTION_CLOSE)return FILE_INK_CAPTION_CLOSE;
    if(action==D_CAPTION_MIN)return FILE_INK_CAPTION_MIN;
    return desktop_caption_maximized?FILE_INK_CAPTION_RESTORE:FILE_INK_CAPTION_MAX;
}

static bool desktop_caption_record(App *a,Rect key,Rect mark,int glyph)
{
    Rect saved=ml_optical_hit;
    ml_optical_hit=key;
    bool drawn=mainline_record_glass_icon(a,desktop_caption_artwork(glyph),mark,255);
    ml_optical_hit=saved;
    return drawn;
}

static void desktop_caption_icon(App *a, Rect button, int action, int size, uint32_t c)
{
    int x=button.x+(button.w-size)/2,y=button.y+(button.h-size)/2;
    const char *name=desktop_caption_artwork(desktop_caption_glyph(action));
    if(mainline_material_draw_named(a,name,x,y,size,c))return;
    uint32_t transmitted=glass_icon_cover_tint(a,(Rect){x,y,size,size});
    if(transmitted&&!glass_max_gpu())c=mix_rgb(c,transmitted,ui_effects==FX_MAX?42u:26u);
    switch (action) {
    case D_CAPTION_MIN:
        ICON_PATH(24,10,24,28);
        ICON_PATH(16,22,24,30,32,22);
        ICON_PATH(12,39,36,39);
        break;
    case D_CAPTION_MAX:
        if (desktop_caption_maximized) {
            ICON_PATH(10,10,20,20);
            ICON_PATH(12,20,20,20,20,12);
            ICON_PATH(38,38,28,28);
            ICON_PATH(36,28,28,28,28,36);
        } else {
            ICON_PATH(28,10,38,10,38,20);
            ICON_PATH(38,10,28,20);
            ICON_PATH(20,38,10,38,10,28);
            ICON_PATH(10,38,20,28);
        }
        break;
    case D_CAPTION_CLOSE:
        ICON_PATH(13,13,35,35);
        ICON_PATH(35,13,13,35);
        break;
    }
}

static void desktop_home_caption_icon(App *a,int x,int y,int size,uint32_t c){
    if(mainline_material_draw_named(a,"home-grid-caption",x,y,size,c))return;
    ICON_PATH(5,5,19,5,19,19,5,19,5,5);
    ICON_PATH(29,5,43,5,43,19,29,19,29,5);
    ICON_PATH(5,29,19,29,19,43,5,43,5,29);
    ICON_PATH(29,29,43,29,43,43,29,43,29,29);
}

/* Use a narrow bevel on the caption keys. Preserve their pigment through the frame's tint. */
static bool desktop_caption_key(App *a,Rect key,int radius){
    if(!desktop_pc_glass())return false;
    bool light=fx_light(),over=desktop_pointer_over(a,key);uint32_t white=0xffffffu;
    uint32_t top=light?mix_rgb(PANEL2,white,170u):mix_rgb(PANEL2,white,44u),bottom=light?mix_rgb(PANEL2,white,90u):mix_rgb(PANEL2,white,16u);
    /* hovered, the key takes a breath of the accent and glows in it, as the dock's tiles do */
    if(over){top=mix_rgb(top,ORANGE,light?22u:40u);bottom=mix_rgb(bottom,ORANGE,light?44u:64u);}
    desktop_pane_shade(a,key,radius,top,bottom,light?208u:194u,over?ORANGE:0u,true);
    desktop_solid_pane(key,radius);
    return true;
}

static void desktop_fixed_caption(App *a,const char *title,int glyph,int controls,bool home){
    const char *labels[]={"Minimize",desktop_caption_maximized?"Restore size":"Maximize","Close window"};
    /* The renders' display title (01/05): the name about 1.3 times the body, its glyph about 1.6 times the name's
       capitals (28 lp). */
    const int glyph_size=28,icon_top=(DESKTOP_CAPTION_LP-glyph_size)/2;
    bool settings=desktop_settings_window_fixed(a);
    bool fixed=home||settings||desktop_apps_fixed(a)||desktop_browser_fixed(a)||desktop_text_fixed(a)||
        desktop_photo_viewer(a)||desktop_player_view(a)||(shell_terminal_window()&&shell_terminal_fixed(a));
    if(home){
        if(!desktop_fixed_queue_symbol(a,FIXED_HOME_CAPTION,DESKTOP_CONTENT_MARGIN_LP,icon_top,glyph_size,ORANGE))
            desktop_home_caption_icon(a,DESKTOP_CONTENT_MARGIN_LP,icon_top,glyph_size,ORANGE);
    }
    else if(settings)desktop_settings_group_icon(a,glyph,DESKTOP_CONTENT_MARGIN_LP,icon_top,glyph_size,ORANGE);
    else if(fixed)desktop_home_card_icon(a,glyph,DESKTOP_CONTENT_MARGIN_LP,icon_top,glyph_size,ORANGE);
    else icon(a,glyph,DESKTOP_CONTENT_MARGIN_LP,icon_top,glyph_size,ORANGE);
    /* The wide Browser's toolbar begins in the caption (DESKTOP_BROWSER_TITLE_END): a name too long for that room
       keeps the title size rather than run under Home or end in an ellipsis. */
    int room=(desktop_browser_fixed(a)&&!desktop_browser_compact()?DESKTOP_BROWSER_TITLE_END-4:controls-8)-56;
    int font=desktop_text_measure(tr(title),DESKTOP_FONT_CAPTION)<=room?DESKTOP_FONT_CAPTION:DESKTOP_FONT_TITLE;
    desktop_settings_label(a,(Rect){56,0,controls-64,DESKTOP_CAPTION_LP},font,1,TEXT,tr(title));
    const int size=home||desktop_apps_fixed(a)?home_touch_target_lp:DESKTOP_CONTROL_LP;
    for(int n=0;n<3;n++){
        int id=D_CAPTION_MIN+n;
        Rect key={controls+n*(size+4),(DESKTOP_CAPTION_LP-size)/2,size,size};
        uint32_t ink=TEXT;
        if(id==D_CAPTION_CLOSE&&(pressed(a,id)||(a->mouse_shown&&inside(key,a->mouse_x,a->mouse_y)))){
            ink=desktop_close_glow(a,key,12,pressed(a,id));
            if(desktop_pc_glass())desktop_solid_pane(key,12);
        }
        else if(!desktop_caption_key(a,key,12))desktop_settings_tile(a,key,id,12,-1);
        const int symbol=desktop_caption_glyph(id);
        Rect mark={key.x+(key.w-22)/2,key.y+(key.h-22)/2,22,22};
        if(!desktop_caption_record(a,key,mark,symbol)&&
           (!fixed||!desktop_fixed_queue_symbol(a,symbol,mark.x,mark.y,mark.w,ink)))
            desktop_caption_icon(a,key,id,22,ink);
        if(home)desktop_home_control(a,key,id,tr(labels[n]),-1);
        else if(settings)
            desktop_settings_control(a,key,id,true,labels[n],-1);
        else if(desktop_browser_start_scrolls(a))desktop_browser_register(a,key,id,true,tr(labels[n]),-1);
        else register_labeled_button(a,key,id,true,0,tr(labels[n]));
    }
}

static void desktop_caption(App *a)
{
    /* Settings keeps its name and its two sliders on every page; the page names itself in the pane. */
    if(desktop_settings_window_fixed(a)){
        desktop_fixed_caption(a,"Settings",ICON_TUNE,desktop_settings_caption_controls(),false);
        return;
    }
    if(desktop_home_fixed(a)){
        desktop_fixed_caption(a,"Home",ICON_HOME,desktop_home_caption_controls(),true);
        return;
    }
    if(desktop_apps_fixed(a)){
        desktop_fixed_caption(a,"Applications",ICON_LAYERS,desktop_home_caption_controls(),false);
        return;
    }
    if(desktop_browser_fixed(a)){
        desktop_fixed_caption(a,"Browser",ICON_BROWSER,desktop_browser_caption_controls(),false);
        return;
    }
    if(shell_terminal_fixed(a)){
        desktop_fixed_caption(a,"Terminal",ICON_TERMINAL,st_caption_controls(),false);
        return;
    }
    const char *title = !strcmp(desktop_window_page, "files") ? "Files" :
        !strcmp(desktop_window_page, "browser") ? "Browser" :
        !strcmp(desktop_window_page, "player") ? "Player" :
        !strcmp(desktop_window_page, "home") ? "Home" : "Settings";
    int title_icon = !strcmp(desktop_window_page, "files") ? A_FILES :
        !strcmp(desktop_window_page, "browser") ? ICON_BROWSER :
        !strcmp(desktop_window_page, "player") ? ICON_PLAY :
        !strcmp(desktop_window_page, "home") ? ICON_HOME : ICON_TUNE;
    const char *labels[] = {"Minimize", desktop_caption_maximized ? "Restore size" : "Maximize", "Close window"};
    const char *hint = NULL;
    shell_glass(a, (Rect){8,4,CW-16,desktop_files_own_frame?DESKTOP_FILES_CAPTION_CANVAS-4:82}, 24);
    /* The renders' display title (01): the name about 1.3 times the places' labels (font 2 against their 1), its
       glyph about 1.6 times the name's capitals. */
    if(!desktop_file_queue_ink(a,(Rect){26,21,46,46},title_icon,ORANGE))
        icon(a,title_icon,26,21,46,ORANGE);
    bool strong = desktop_text_strong_use(true);  /* the window's name is bold, as on the renders (desktop_text.h) */
    if(!desktop_file_queue_label(a,(Rect){86,20,180,font_line[2]},2,TEXT,title,"caption-title",false))
        text(a,86,20,2,TEXT,title);
    desktop_text_strong_use(strong);
    for (int n = 0; n < 3; n++) {
        int action = D_CAPTION_MIN + n;
        Rect key = desktop_files_own_frame ? (Rect){CW-230+72*n,10,70,70} : (Rect){CW-230+72*n,13,64,62};
        bool hover = a->mouse_shown && inside(key, a->mouse_x, a->mouse_y);
        bool down = pressed(a, action);
        bool close = action == D_CAPTION_CLOSE;
        uint32_t ink = TEXT;
        if (close && (hover || down)) {
            ink = desktop_close_glow(a, key, 18, down);
            if (desktop_pc_glass()) desktop_solid_pane(key, 18);
        } else if (!desktop_caption_key(a, key, 18)) {
            if ((hover || down) && desktop_pc_glass())
                desktop_pane_glow(a, key, 18, mix_rgb(ui_theme->accent, 0xffffffu, 120u), down);
            shell_glass(a, key, 18);
            if ((hover || down) && !desktop_pc_glass())
                veil(a, key, 18, ORANGE, down ? 94u : 52u);
            else if (hover || down)
                veil(a, key, 18, 0xffffffu, down ? 30u : 60u);
        }
        if (ui_effects != FX_OFF && !desktop_pc_glass())
            veil(a, (Rect){key.x+13,key.y+4,key.w-26,3}, 2, 0xffffffu, fx_light() ? 128u : 77u);
        const int glyph=desktop_caption_glyph(action);
        const Rect symbol={key.x+(key.w-34)/2,key.y+(key.h-34)/2,34,34};
        if(!desktop_caption_record(a,key,symbol,glyph)&&!desktop_file_queue_ink(a,symbol,glyph,ink))
            desktop_caption_icon(a,key,action,34,ink);
        register_labeled_button(a, key, action, true, 0, tr(labels[n]));
        if (hover && !a->mouse_down) hint = labels[n];
    }
    if (hint) {
        /* Wide Files samples the caption and its toolbar from separate canvas bands. */
        int y = desktop_file_has_sidebar(a) ? 108 : 85;
        Rect tooltip = {CW-255,y,227,40};
        shell_glass(a, tooltip, 13);
        centered(a, tooltip, 0, TEXT, hint);
    }
}
static bool desktop_action(App*a,int id){
    if(desktop_window_page&&desktop_caption_action(a,id))return true;
    if(shell_terminal_action(a,id))return true;
    if(desktop_mobile_session&&mobile_dock_action(a,id))return true;
    /* Home, Apps and the overview asked from the bar under an external application: the shell comes forward. */
    if(mobile_dock_alone&&((id>=A_TAB&&id<A_TAB+TAB_COUNT)||id==A_NAV_HOME||id==A_NAV_TERMINAL||id==D_HOME||
                           id==D_APPS||id==D_TASKS||id==D_DOCK_PANEL))wayland_mobile_raise();
    if(id==D_DOCK_PANEL){if(a->qs.visible)qs_close(a);else qs_open(a,true);return true;}
    if(id==D_TRASH_RESTORE){
        if(a->screen==FILE_BROWSER&&ui_free(a)&&a->fs_restore_batch[0]){
            FileRequest q=file_request(a,J_FS_TRASH_RESTORE);
            copy(q.sha256,sizeof(q.sha256),a->fs_restore_batch);start_files_request(a,&q);
        }
        return true;
    }
    if(id==A_FS_SEL_DELETE&&(!a->fs_can_trash||a->screen!=FILE_BROWSER||!a->fs_select))return true;
    if(id==D_SUSPEND){desktop_suspend(a);return true;}
    if(id==D_ROTATION){desktop_rotation_switch(a);return true;}
    if(mobile_text_action(a,id)||mobile_text_dialog_action(a,id))return true;
    if(id==A_BACK&&mobile_files_back_out(a))return true;
    if(id==D_COPY_TEXT||id==D_PASTE_TEXT){clipboard_start(a,id==D_PASTE_TEXT);return true;}
    if(id>=A_NAV_MODE&&id<A_NAV_MODE+3){a->nav_mode=(unsigned)(id-A_NAV_MODE);a->dirty=true;return true;}
    if(!desktop_mode)return false;
    if(id>=D_APP_LENS&&id<D_APP_LENS+APP_LENS_COUNT){
        mainline_app_lens_shape=id-D_APP_LENS;
        desktop_state.app_lens_pending=true;
        desktop_prefs_save(a);
        a->dirty=true;
        return true;
    }
    if(desktop_settings_window_action(a,id))return true;
    if(desktop_file_action(a,id)||desktop_settings_action(a,id)||desktop_display_action(a,id)||notices_action(a,id)||
       desktop_radio_action(a,id)||desktop_power_action(a,id)||desktop_system_action(a,id))return true;
    if(id==A_TAB+TAB_OVERVIEW||id==A_NAV_HOME||id==D_HOME){desktop_show(a,0);return true;}
    if(id==D_APPS||id==A_TAB+TAB_SYSTEMS){desktop_show(a,1);return true;}
    if((id==A_NAV_TERMINAL||id==A_TAB+TAB_FILES)&&mobile_overview_reveal_open(a))return true;  /* the phone's rise */
    if(id==D_TASKS||id==A_NAV_TERMINAL||id==A_TAB+TAB_FILES){desktop_show(a,2);return true;}
    if(id==A_TAB+TAB_TOOLS){if(a->qs.visible)qs_close(a);else qs_open(a,true);return true;}
    if(id==D_PANEL_CONTROLS||id==D_PANEL_NOTICES){
        if(mobile_panel_fixed(a)&&desktop_panel_notices!=(id==D_PANEL_NOTICES))mobile_panel_scroll_reset();
        desktop_panel_notices=id==D_PANEL_NOTICES;
        qs_settle(a,(float)qs_compact_height(a));return true;
    }
    if(id==D_PANEL_KEYBOARD){
        if(!desktop_system_keyboard_available())return true;
        if(desktop_mobile_session?wayland_mobile_keyboard_toggle():
           desktop_spawn(a,"keyboard-toggle",NULL,NULL,NULL)){
            qs_close(a);
        }
        return true;
    }
    if(id==D_SETTINGS||id==A_TOOLS||id==A_QS_GEAR){desktop_settings_open(a);return true;}
    if(id==D_OPEN_FILES||id==D_RESUME_FILES){desktop_file_open(a,id==D_RESUME_FILES);return true;}
    if(id==A_FILES){a->qs.visible=false;if(a->fs_dirty||a->fs_new_file){screen(a,FILE_EDIT);return true;}action_run(a,A_FILES);return true;}
    if (id == D_HOME_FIND) {
        desktop_show(a, 1);
        desktop_state.search_keyboard = !desktop_apps_fixed(a)||home_touch_target_lp==DESKTOP_TOUCH_TARGET_LP;
        return true;
    }
    if (id == D_EDIT_PINS) {
        desktop_state.edit_pins = !desktop_state.edit_pins;
        desktop_state.selected_pin = 0;
        a->dirty = true;
        return true;
    }
    if (id >= D_PIN && id < D_PIN+(int)HOME_PIN_COUNT) {
        unsigned slot = (unsigned)(id-D_PIN);
        if (!desktop_state.edit_pins) {
            tap_action(a, home_apps[desktop_state.pins[slot]].action);
            return true;
        }
        if (desktop_state.selected_pin) {
            unsigned other = desktop_state.selected_pin - 1;
            unsigned moved = desktop_state.pins[other];
            desktop_state.pins[other] = desktop_state.pins[slot];
            desktop_state.pins[slot] = moved;
            desktop_state.selected_pin = 0;
        } else {
            desktop_state.selected_pin = slot + 1;
        }
        a->dirty = true;
        return true;
    }
    if(desktop_apps_visible(a)){
        if(id==D_SEARCH){
            desktop_state.search_keyboard=(!desktop_apps_fixed(a)||home_touch_target_lp==DESKTOP_TOUCH_TARGET_LP)&&
                !desktop_state.search_keyboard;
            desktop_apps_clear_focus();
            a->focus=-1;
            a->dirty=true;
            return true;
        }
        if(id==D_CLEAR_SEARCH){desktop_state.query[0]=0;desktop_request_catalog(a,0);return true;}
        if(id==D_REFRESH){desktop_request_catalog(a,0);return true;}
        if(id>=D_BUILTIN && id<D_BUILTIN+(int)HOME_PIN_COUNT){
            if (desktop_apps_has_focus() && !desktop_apps_matches_focus(id)) {
                desktop_apps_clear_focus();
                a->focus = -1;
            }
            tap_action(a,home_apps[id-D_BUILTIN].action);
            return true;
        }
        if(id==A_BACK&&desktop_state.search_keyboard){desktop_state.search_keyboard=false;a->dirty=true;return true;}
        if(id==A_KB_BACKSPACE){
            size_t length=strlen(desktop_state.query);
            if(length){desktop_state.query[utf8_previous(desktop_state.query,length)]=0;desktop_request_catalog(a,120);}
            return true;
        }
        if(desktop_state.search_keyboard){
            if(id>=A_KB_KEY&&id<A_KB_KEY+a->keyboard_count){desktop_search_append(a,a->keyboard_keys[id-A_KB_KEY]);return true;}
            switch(id){
            case A_KB_SPACE:desktop_search_append(a,' ');return true;
            case A_KB_ENTER:desktop_state.search_keyboard=false;a->dirty=true;return true;
            case A_KB_SHIFT:a->kb_shift=!a->kb_shift;a->dirty=true;return true;
            case A_KB_LANG:a->kb_uk=!a->kb_uk;a->dirty=true;return true;
            case A_KB_SYMBOLS:a->kb_symbols=!a->kb_symbols;a->dirty=true;return true;
            }
        }
    }
    if(id>=D_APP&&id<D_APP+APP_VISIBLE){
        DesktopApp *entry=desktop_state.visible_apps[id-D_APP];
        if(desktop_apps_visible(a)&&entry){
            if (desktop_apps_has_focus() && !desktop_apps_matches_focus(id)) {
                desktop_apps_clear_focus();
                a->focus = -1;
            }
            (void)desktop_spawn(a,"launch",entry->id,NULL,NULL);
        }
        return true;
    }
    if(id>=D_ACTIVATE&&id<D_ACTIVATE+WINDOW_ACTION_CAPACITY){if(!wayland_window_activate_id(desktop_state.task_ids[id-D_ACTIVATE]))toast(a,"This window is no longer available");return true;}
    if(id>=D_CLOSE&&id<D_CLOSE+WINDOW_ACTION_CAPACITY){if(!wayland_window_close_id(desktop_state.task_ids[id-D_CLOSE]))toast(a,"This window is no longer available");a->dirty=true;return true;}
    if(id==MOBILE_OVERVIEW_CLEAR){mobile_overview_clear(a);return true;}
    if(id==A_PLAYER||id==D_MEDIA){a->qs.visible=false;a->page_scroll=0;screen(a,PLAYER);return true;}
    if(id==A_PL_OUTPUT){(void)desktop_spawn(a,"role","sound",NULL,NULL);return true;}
    if((id>=A_PL_TAB && id<=A_PL_CLOSE_PIP)||(id>=A_PL_ITEM && id<A_PL_ITEM+MEDIA_QUEUE_MAX)||
       (id>=A_PL_REMOVE && id<A_PL_REMOVE+MEDIA_QUEUE_MAX)||id==A_PH_TAB||id==A_FS_PLAY||id==A_FS_ENQUEUE)return false;
    if(id==D_BROWSER||id==A_BROWSER||id==A_QS_BROWSER||id==A_HOME_CATALOG){
        a->qs.visible=false;a->page_scroll=0;screen(a,WEB_BROWSER);return true;
    }
    if(a->screen==WEB_BROWSER){
        if(id==D_SYSTEM_BROWSER){
            a->web_menu=false;
            if(web_blank(a->web_url))(void)desktop_spawn(a,"role","browser",NULL,NULL);
            else (void)desktop_spawn(a,"open-browser","--",a->web_url,NULL);
            return true;
        }
        if(id==A_WEB_OPEN_FILES||id==A_WEB_FILE_SHOW)return desktop_download_open(a,NULL);
        if(id==A_WEB_FILE_OPEN&&a->web_file_sheet>=0&&a->web_file_sheet<a->web_file_count)
            return desktop_download_open(a,a->web_files[a->web_file_sheet].name);
        if(id==A_WEB_CLEAR_DATA&&a->web_fd<0&&!web_open_page(a)){toast(a,"Web engine unavailable");return true;}
        if(id>=A_WEB_TOP_SITE&&id<A_WEB_TOP_SITE+MOBILE_BROWSER_TOP_SITES){
            /* A most visited site of the phone's start page, as a shortcut is followed. */
            int site=id-A_WEB_TOP_SITE;
            if(mobile_browser_fixed(a)&&web_ntp(a)&&site<mobile_browser_top.count){
                a->web_mode=0;a->web_menu=false;web_navigate(a,mobile_browser_top.sites[site].url);
            }
            return true;
        }
        if(id!=A_WEB_CATALOG&&id!=A_WEB_SHORTCUT+4&&id!=A_WEB_FLOAT&&web_action(a,id))return true;
    }
    /* The PC's sound mixer is the chrome's Audio panel; the phone keeps its own output sheet. */
    if(id==D_SOUND&&!desktop_mobile_session){a->qs.visible=false;desktop_settings_sound_mixer(a);return true;}
    const char*role=id==A_QS_MEDIA_OPEN?"media":(id==D_SOUND||id==A_QS_SOUND?"sound":(id==D_SYSTEM_SETTINGS?"settings":NULL));
    if(role){a->qs.visible=false;(void)desktop_spawn(a,"role",role,NULL,NULL);return true;}
    if(id==D_LOCK){(void)desktop_spawn(a,"lock",NULL,NULL,NULL);return true;}
    if(id==A_FS_MOUNT_RO||id==A_FS_MOUNT_RW||id==A_FS_UNMOUNT){
        FileVolume*v=current_volume(a);
        if(v&&!strcmp(v->mount_owner,"udisks2")&&
           (id==A_FS_UNMOUNT?v->mounted:(!v->mounted&&v->mountable&&(id==A_FS_MOUNT_RO||v->write_supported))))return false;
        toast(a,"Select a removable volume with this access mode");return true;
    }
    if(id==D_THEME_APPLY&&desktop_theme_fixed(a)){
        if(*a->desktop_theme_choice){
            char previous[sizeof(a->previous_desktop_theme)];
            copy(previous,sizeof(previous),ui_theme->code);
            if(theme_select(a,a->desktop_theme_choice)){
                copy(a->previous_desktop_theme,sizeof(a->previous_desktop_theme),previous);
                settings_changed(a);
            }
            a->desktop_theme_choice[0]=0;
            a->dirty=true;
        }
        return true;
    }
    if(id==D_THEME_UNDO&&a->screen==THEME){
        a->desktop_theme_choice[0]=0;
        if(a->previous_desktop_theme[0]) {
            if(theme_select(a,a->previous_desktop_theme))settings_changed(a);
            a->previous_desktop_theme[0]=0;
            a->dirty=true;
        }
        return true;
    }
    if(id==A_QS_TERMINAL){a->qs.visible=false;action_run(a,A_TERMINAL);return true;}
    if(id==A_BACK&&a->screen==HOME&&desktop_state.view){
        /* the overview risen over Apps sinks back to Apps: Back returns where it was opened from */
        int from=desktop_state.view==2&&desktop_view_from==1?1:0;
        desktop_show(a,from);return true;
    }
    if(id==A_GLASS_GPU){
        if(desktop_gpu_available()){
            a->glass_gpu=!gg.ready;
            desktop_gpu_apply(a);
            desktop_prefs_save(a);
        }
        return true;
    }
    if(id==A_GLASS_MOTION){
        if(desktop_motion_present()){a->glass_motion=!a->glass_motion;a->dirty=true;}
        return true;
    }
    if(id==A_GLASS_RESET)return false;
    if(id>=A_FS_ENTRY&&id<A_FS_ENTRY+a->file_count){
        if(a->fs_select)return false;
        FileEntry*e=&a->files[id-A_FS_ENTRY];
        if(!strcmp(e->type,"symlink")){tap_action(a,A_FS_ENTRY_MENU+id-A_FS_ENTRY);return true;}
        return false;
    }
    if((id>=A_PH_ITEM&&id<A_PH_ITEM+PHOTO_ITEMS)||(id>=A_PH_REMOVE&&id<A_PH_REMOVE+PHOTO_ITEMS))return false;
    if((id>=A_FS_VOLUME_ITEM&&id<A_FS_VOLUME_ITEM+MAX_VOLUMES)||(id>=A_FS_ENTRY_MENU&&id<A_FS_ENTRY_MENU+FILE_BATCH)||(id>=A_KB_KEY&&id<A_KB_KEY+128))return false;
    if((id>=A_THEME_REMOVE&&id<A_THEME_REMOVE+THEME_FILE_MAX)||(id>=A_TE_COLOR&&id<A_TE_COLOR+EDITOR_ROLES)||(id>=A_THEME_ITEM&&id<A_THEME_ITEM+THEME_COUNT+THEME_FILE_MAX)||(id>=A_LANGUAGE_ITEM&&id<A_LANGUAGE_ITEM+LANGUAGE_COUNT)||
       (id>=A_TERMINAL_THEME_ITEM&&id<A_TERMINAL_THEME_ITEM+TERMINAL_SCHEME_COUNT+THEME_FILE_MAX)||(id>=A_ANIMATION_ITEM&&id<A_ANIMATION_ITEM+ANIMATION_COUNT)||
       (id>=A_NAV_MODE&&id<A_NAV_MODE+3)||(id>=A_EFFECTS&&id<A_EFFECTS+FX_COUNT)||
       (id>=A_GLASS_DOWN&&id<A_GLASS_DOWN+GLASS_SETTING_COUNT)||(id>=A_GLASS_UP&&id<A_GLASS_UP+GLASS_SETTING_COUNT))return false;
    if (id == A_FS_RUN_SCRIPT && desktop_mobile_session &&
        g_strcmp0(getenv("MAINLINE_SHELL_ANDROID_PREVIEW"), "1") != 0) return false;
    switch(id){
    case A_BACK:case A_DONE:case A_NAV_BACK:case A_MENU_CLOSE:case A_FILES:case A_TERMINAL:
    case D_THEME_CREATE:case A_THEME_EDIT:case A_THEME_ADD:case A_THEME_RESTORE:case A_TERMINAL_ADD:case A_THEME_USE:case A_THEME_CANCEL_PICK:
    case A_THEME_PHOTO:case A_TE_NAME:case A_TE_COLORS_TAB:case A_TE_TILES_TAB:case A_TE_LAYOUT:case A_TE_PAGE:case D_THEME_PREVIOUS:case A_TE_SAVE:
    case A_PH_TAP:case A_PH_BACK:case A_PH_PREV:case A_PH_NEXT:case A_PH_ROTATE:case A_PH_INFO:
    case A_PH_QUEUE:case A_PH_FULL:case A_PH_ZOOM:case A_PH_SLIDE:case A_PH_VIEW:case A_PH_BACKGROUND:
    case A_PH_ZOOM_IN:case A_PH_ZOOM_OUT:case A_PH_EXPAND:case A_PL_DESKTOP_QUEUE:
    case A_PL_PIP_RETURN:case A_PL_PIP_RESIZE:
    case A_THEME:case A_HOME_THEME:case A_GLASS:case A_GLASS_MIRROR:case A_GLASS_REFRACTION:case A_ANIMATIONS:case A_LANGUAGE:case A_TERMINAL_THEME:
    case A_FS_PREV:case A_FS_NEXT:case A_FS_OPEN:case A_FS_UP:case A_FS_VOLUME:case A_FS_REFRESH:
    case A_FS_READ:case A_FS_EDIT:case A_FS_NEW_FILE:case A_FS_MKDIR:case A_FS_RENAME:case A_FS_COPY:case A_FS_DELETE:case A_FS_PROMPT_NEXT:case A_FS_CONFIRM:
    case A_FS_SAVE_AS:case A_FS_SAVE:case A_FS_CANCEL_EDIT:case A_FS_DISCARD:case A_FS_DEST_NEXT:case A_FS_CONFIRM_PREV:case A_FS_CONFIRM_NEXT:
    case A_FS_CARET:case A_FS_LEFT:case A_FS_RIGHT:case A_FS_UP_LINE:case A_FS_DOWN_LINE:case A_FS_PAGE_UP:case A_FS_PAGE_DOWN:
    case A_FS_CHMOD:case A_FS_CHOWN:case A_FS_RESOLVE:case A_FS_FOLLOW:
    case A_FS_SEL_DELETE:case A_FS_SEL_CANCEL:case A_FS_SEL_ALL:case A_FS_SEL_ARCHIVE:case A_FS_EXTRACT:case A_FS_ARCHIVE_KINDS:
    case A_FS_QUERY:case A_FS_FILTER_TYPE:case A_FS_FILTER_DATE:case A_FS_FILTER_SORT:case A_FS_FILTER_RESET:
    case A_KB_SHIFT:case A_KB_LANG:case A_KB_SYMBOLS:case A_KB_BACKSPACE:case A_KB_SPACE:case A_KB_ENTER:
    case A_TERM_REFRESH:case A_TERM_START:case A_TERM_CLOSE:case A_TERM_LIVE:case A_TERM_TAB:case A_TERM_ESCAPE:case A_TERM_INTERRUPT:case A_TERM_EOF:case A_TERM_LEFT:case A_TERM_UP:case A_TERM_DOWN:case A_TERM_RIGHT:
    case A_JOB_OPEN:case A_JOB_COLLAPSE:case A_JOB_DETAILS:return false;
    default:toast(a,"This function is not available in the desktop session");return true;
    }
}
#endif

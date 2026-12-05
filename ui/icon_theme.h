/* SPDX-License-Identifier: MIT
 * The freedesktop icon theme lookup (Icon Theme Specification 0.13) without GTK: index.theme, Inherits, hicolor,
 * Fixed / Scalable / Threshold directories, sizes and scales, then /usr/share/pixmaps. shell/launcher_icons.py is
 * the same algorithm for the Python helpers; the tests check both against one fixture theme.
 *
 *   icon_theme_lookup(name, size, scale, path, path_size)  the file of icon NAME for SIZE x SCALE device pixels
 *   icon_theme_name()                                      the user's theme: MAINLINE_ICON_THEME, GSettings
 *                                                          org.gnome.desktop.interface icon-theme, gtk-3.0/settings.ini,
 *                                                          else hicolor (files and dconf are read, nothing is run)
 *   icon_theme_app_icon(app_id, path, path_size)            the icon of a desktop entry or a window's app_id (GIO)
 */
#ifndef MAINLINE_ICON_THEME_H
#define MAINLINE_ICON_THEME_H
#include <gio/gio.h>
#include <gio/gdesktopappinfo.h>

enum { ICON_THEME_FIXED, ICON_THEME_SCALABLE, ICON_THEME_THRESHOLD };
typedef struct { char *path; int size,scale,min,max,threshold,type; } IconThemeDir;
typedef struct { char *name; IconThemeDir *dirs; int count; char **parents; } IconTheme;
static IconTheme icon_themes[16];
static int icon_theme_count;
static char **icon_theme_bases;  /* $HOME/.icons, $XDG_DATA_HOME/icons, $XDG_DATA_DIRS/icons */

static char **icon_theme_base_dirs(void){
    if(icon_theme_bases)return icon_theme_bases;
    GPtrArray *list=g_ptr_array_new();
    const char *home=g_get_home_dir();
    if(home)g_ptr_array_add(list,g_build_filename(home,".icons",NULL));
    g_ptr_array_add(list,g_build_filename(g_get_user_data_dir(),"icons",NULL));
    for(const char *const *dir=g_get_system_data_dirs();*dir;dir++)g_ptr_array_add(list,g_build_filename(*dir,"icons",NULL));
    g_ptr_array_add(list,NULL);
    icon_theme_bases=(char **)g_ptr_array_free(list,FALSE);
    return icon_theme_bases;
}

static bool icon_theme_file(const char *path){
    struct stat st;
    return stat(path,&st)==0&&S_ISREG(st.st_mode)&&st.st_size>0&&st.st_size<=8*1024*1024;
}

static const IconTheme *icon_theme_load(const char *name){
    if(!name||!*name||strchr(name,'/'))return NULL;
    for(int n=0;n<icon_theme_count;n++)if(!strcmp(icon_themes[n].name,name))return icon_themes[n].dirs||icon_themes[n].parents?&icon_themes[n]:NULL;
    if(icon_theme_count>=(int)G_N_ELEMENTS(icon_themes))return NULL;
    IconTheme *theme=&icon_themes[icon_theme_count++];
    *theme=(IconTheme){.name=g_strdup(name)};
    GKeyFile *index=g_key_file_new();
    g_key_file_set_list_separator(index,',');  /* the spec's lists (Directories, Inherits) are comma-separated */
    bool found=false;
    for(char **base=icon_theme_base_dirs();*base&&!found;base++){
        char *path=g_build_filename(*base,name,"index.theme",NULL);
        found=g_key_file_load_from_file(index,path,G_KEY_FILE_NONE,NULL);
        g_free(path);
    }
    if(!found){g_key_file_free(index);return NULL;}
    theme->parents=g_key_file_get_string_list(index,"Icon Theme","Inherits",NULL,NULL);
    for(int pass=0;pass<2;pass++){
        gsize count=0;
        char **dirs=g_key_file_get_string_list(index,"Icon Theme",pass?"ScaledDirectories":"Directories",&count,NULL);
        for(gsize i=0;dirs&&i<count;i++){
            const char *group=dirs[i];
            if(!g_key_file_has_group(index,group))continue;
            bool seen=false;
            for(int k=0;k<theme->count&&!seen;k++)seen=!strcmp(theme->dirs[k].path,group);
            if(seen)continue;
            int size=g_key_file_get_integer(index,group,"Size",NULL);
            if(size<=0)continue;
            IconThemeDir d={.path=g_strdup(group),.size=size,.scale=1,.min=size,.max=size,.threshold=2,.type=ICON_THEME_THRESHOLD};
            GError *error=NULL;int value=g_key_file_get_integer(index,group,"Scale",&error);if(!error&&value>0)d.scale=value;g_clear_error(&error);
            value=g_key_file_get_integer(index,group,"MinSize",&error);if(!error)d.min=value;g_clear_error(&error);
            value=g_key_file_get_integer(index,group,"MaxSize",&error);if(!error)d.max=value;g_clear_error(&error);
            value=g_key_file_get_integer(index,group,"Threshold",&error);if(!error)d.threshold=value;g_clear_error(&error);
            char *type=g_key_file_get_string(index,group,"Type",NULL);
            if(type){d.type=!strcmp(type,"Fixed")?ICON_THEME_FIXED:!strcmp(type,"Scalable")?ICON_THEME_SCALABLE:ICON_THEME_THRESHOLD;g_free(type);}
            theme->dirs=g_renew(IconThemeDir,theme->dirs,theme->count+1);
            theme->dirs[theme->count++]=d;
        }
        g_strfreev(dirs);
    }
    g_key_file_free(index);
    return theme;
}

static bool icon_theme_matches(const IconThemeDir *d,int size,int scale){
    if(d->scale!=scale)return false;
    if(d->type==ICON_THEME_FIXED)return d->size==size;
    if(d->type==ICON_THEME_SCALABLE)return d->min<=size&&size<=d->max;
    return d->size-d->threshold<=size&&size<=d->size+d->threshold;
}
static int icon_theme_distance(const IconThemeDir *d,int size,int scale){
    int want=size*scale;
    if(d->type==ICON_THEME_FIXED)return abs(d->size*d->scale-want);
    if(d->type==ICON_THEME_SCALABLE){
        if(want<d->min*d->scale)return d->min*d->scale-want;
        if(want>d->max*d->scale)return want-d->max*d->scale;
        return 0;
    }
    if(want<(d->size-d->threshold)*d->scale)return d->min*d->scale-want;
    if(want>(d->size+d->threshold)*d->scale)return want-d->max*d->scale;
    return 0;
}

static const char *const icon_theme_extensions[]={"png","svg","xpm"};
static bool icon_theme_in(const IconTheme *theme,const char *name,int size,int scale,char *out,size_t out_size){
    char path[PATH_MAX];
    for(int k=0;k<theme->count;k++){
        if(!icon_theme_matches(&theme->dirs[k],size,scale))continue;
        for(char **base=icon_theme_base_dirs();*base;base++)
            for(unsigned e=0;e<G_N_ELEMENTS(icon_theme_extensions);e++){
                if(snprintf(path,sizeof(path),"%s/%s/%s/%s.%s",*base,theme->name,theme->dirs[k].path,name,icon_theme_extensions[e])>=(int)sizeof(path))continue;
                if(icon_theme_file(path)){copy(out,out_size,path);return true;}
            }
    }
    int best=INT_MAX;
    for(int k=0;k<theme->count;k++){
        int distance=icon_theme_distance(&theme->dirs[k],size,scale);
        if(distance>=best)continue;
        for(char **base=icon_theme_base_dirs();*base&&distance<best;base++)
            for(unsigned e=0;e<G_N_ELEMENTS(icon_theme_extensions)&&distance<best;e++){
                if(snprintf(path,sizeof(path),"%s/%s/%s/%s.%s",*base,theme->name,theme->dirs[k].path,name,icon_theme_extensions[e])>=(int)sizeof(path))continue;
                if(icon_theme_file(path)){copy(out,out_size,path);best=distance;}
            }
    }
    return best!=INT_MAX;
}
static bool icon_theme_helper(const char *theme_name,const char *name,int size,int scale,char *out,size_t out_size,int depth){
    const IconTheme *theme=depth<12?icon_theme_load(theme_name):NULL;
    if(!theme)return false;
    if(icon_theme_in(theme,name,size,scale,out,out_size))return true;
    for(char **parent=theme->parents;parent&&*parent;parent++)
        if(icon_theme_helper(g_strstrip(*parent),name,size,scale,out,out_size,depth+1))return true;
    return false;
}

static const char *icon_theme_name(void){
    static char name[128];
    if(name[0])return name;
    const char *forced=getenv("MAINLINE_ICON_THEME");
    if(forced&&*forced&&!strchr(forced,'/')){copy(name,sizeof(name),forced);return name;}
    GSettingsSchemaSource *source=g_settings_schema_source_get_default();
    GSettingsSchema *schema=source?g_settings_schema_source_lookup(source,"org.gnome.desktop.interface",TRUE):NULL;
    if(schema&&g_settings_schema_has_key(schema,"icon-theme")){
        GSettings *settings=g_settings_new("org.gnome.desktop.interface");
        char *value=g_settings_get_string(settings,"icon-theme");
        if(value&&*value&&!strchr(value,'/'))copy(name,sizeof(name),value);
        g_free(value);g_object_unref(settings);
    }
    if(schema)g_settings_schema_unref(schema);
    if(!name[0]){
        char *path=g_build_filename(g_get_user_config_dir(),"gtk-3.0","settings.ini",NULL);
        GKeyFile *ini=g_key_file_new();
        if(g_key_file_load_from_file(ini,path,G_KEY_FILE_NONE,NULL)){
            char *value=g_key_file_get_string(ini,"Settings","gtk-icon-theme-name",NULL);
            if(value&&*value&&!strchr(value,'/'))copy(name,sizeof(name),g_strstrip(value));
            g_free(value);
        }
        g_key_file_free(ini);g_free(path);
    }
    if(!name[0])copy(name,sizeof(name),"hicolor");
    return name;
}

/* Answers already found, so a surface redrawn for a new window list does not walk the themes again. */
enum { ICON_THEME_ANSWERS=128 };
static struct { char name[208]; int size,scale; char path[PATH_MAX]; bool found; } icon_theme_answers[ICON_THEME_ANSWERS];
static unsigned icon_theme_answer_next;

static bool icon_theme_search(const char *name,int size,int scale,char *out,size_t out_size);
/* The file of icon NAME (a theme name, or an absolute path) for SIZE x SCALE device pixels. */
static bool icon_theme_lookup(const char *name,int size,int scale,char *out,size_t out_size){
    if(!name||!*name||size<=0||strlen(name)>=sizeof(icon_theme_answers[0].name))return false;
    for(unsigned n=0;n<ICON_THEME_ANSWERS;n++)
        if(icon_theme_answers[n].size==size&&icon_theme_answers[n].scale==scale&&!strcmp(icon_theme_answers[n].name,name)){
            if(icon_theme_answers[n].found)copy(out,out_size,icon_theme_answers[n].path);
            return icon_theme_answers[n].found;
        }
    char path[PATH_MAX]="";
    bool found=icon_theme_search(name,size,scale,path,sizeof(path));
    unsigned slot=icon_theme_answer_next++%ICON_THEME_ANSWERS;
    copy(icon_theme_answers[slot].name,sizeof(icon_theme_answers[slot].name),name);
    icon_theme_answers[slot].size=size;icon_theme_answers[slot].scale=scale;icon_theme_answers[slot].found=found;
    copy(icon_theme_answers[slot].path,sizeof(icon_theme_answers[slot].path),path);
    if(found)copy(out,out_size,path);
    return found;
}
static bool icon_theme_search(const char *name,int size,int scale,char *out,size_t out_size){
    if(name[0]=='/'){if(!icon_theme_file(name))return false;copy(out,out_size,name);return true;}
    if(strchr(name,'/')||strlen(name)>200)return false;
    scale=MAX(1,scale);
    if(icon_theme_helper(icon_theme_name(),name,size,scale,out,out_size,0))return true;
    if(icon_theme_helper("hicolor",name,size,scale,out,out_size,0))return true;
    char path[PATH_MAX];
    for(const char *const *dir=g_get_system_data_dirs();*dir;dir++)
        for(unsigned e=0;e<G_N_ELEMENTS(icon_theme_extensions);e++){
            if(snprintf(path,sizeof(path),"%s/pixmaps/%s.%s",*dir,name,icon_theme_extensions[e])>=(int)sizeof(path))continue;
            if(icon_theme_file(path)){copy(out,out_size,path);return true;}
        }
    return false;
}

/* A GIcon's file: a file icon's path, or the first of a themed icon's names the theme has. */
static bool icon_theme_gicon(GIcon *icon,int size,char *out,size_t out_size){
    if(!icon)return false;
    if(G_IS_FILE_ICON(icon)){
        char *path=g_file_get_path(g_file_icon_get_file(G_FILE_ICON(icon)));
        bool found=path&&icon_theme_lookup(path,size,1,out,out_size);
        g_free(path);return found;
    }
    if(G_IS_THEMED_ICON(icon))
        for(const char *const *names=g_themed_icon_get_names(G_THEMED_ICON(icon));names&&*names;names++)
            if(icon_theme_lookup(*names,size,1,out,out_size))return true;
    return false;
}

/* The desktop entry of a window's app_id or a desktop ID (with or without .desktop): its ID, name and icon file.
   As desktop.py window_icons: the entry with that ID, StartupWMClass or last component, else the app_id as an
   icon name, else application-x-executable. */
static bool icon_theme_app_search(const char *app_id,int size,char *id,size_t id_size,char *name,size_t name_size,char *icon,size_t icon_size);
/* Desktop entries of the windows seen: the full scan of the entries runs once for an app_id. */
enum { ICON_THEME_APPS=64 };
static struct { char app_id[192],id[256],name[192],icon[PATH_MAX]; int size; bool used; } icon_theme_apps[ICON_THEME_APPS];
static unsigned icon_theme_app_next;
static __attribute__((unused)) bool icon_theme_app(const char *app_id,int size,char *id,size_t id_size,char *name,size_t name_size,char *icon,size_t icon_size){
    if(!app_id||strlen(app_id)>=sizeof(icon_theme_apps[0].app_id))
        return icon_theme_app_search(app_id,size,id,id_size,name,name_size,icon,icon_size);
    for(unsigned n=0;n<ICON_THEME_APPS;n++){
        if(!icon_theme_apps[n].used||icon_theme_apps[n].size!=size||strcmp(icon_theme_apps[n].app_id,app_id))continue;
        if(id)copy(id,id_size,icon_theme_apps[n].id);
        if(name)copy(name,name_size,icon_theme_apps[n].name);
        copy(icon,icon_size,icon_theme_apps[n].icon);
        return icon[0]!=0;
    }
    unsigned slot=icon_theme_app_next++%ICON_THEME_APPS;
    bool found=icon_theme_app_search(app_id,size,icon_theme_apps[slot].id,sizeof(icon_theme_apps[slot].id),
                                     icon_theme_apps[slot].name,sizeof(icon_theme_apps[slot].name),
                                     icon_theme_apps[slot].icon,sizeof(icon_theme_apps[slot].icon));
    copy(icon_theme_apps[slot].app_id,sizeof(icon_theme_apps[slot].app_id),app_id);
    icon_theme_apps[slot].size=size;icon_theme_apps[slot].used=true;
    if(id)copy(id,id_size,icon_theme_apps[slot].id);
    if(name)copy(name,name_size,icon_theme_apps[slot].name);
    copy(icon,icon_size,icon_theme_apps[slot].icon);
    return found;
}
static bool icon_theme_app_search(const char *app_id,int size,char *id,size_t id_size,char *name,size_t name_size,char *icon,size_t icon_size){
    if(id)id[0]=0;
    if(name)name[0]=0;
    icon[0]=0;
    if(!app_id||!*app_id)return false;
    GDesktopAppInfo *info=NULL;
    char desktop[256];
    snprintf(desktop,sizeof(desktop),"%s%s",app_id,g_str_has_suffix(app_id,".desktop")?"":".desktop");
    info=g_desktop_app_info_new(desktop);
    if(!info){
        char *folded=g_utf8_casefold(app_id,-1);
        const char *dot=strrchr(folded,'.');
        GList *all=g_app_info_get_all();
        for(GList *item=all;item&&!info;item=item->next){
            GDesktopAppInfo *each=item->data;
            const char *wm=g_desktop_app_info_get_startup_wm_class(each);
            const char *each_id=g_app_info_get_id(G_APP_INFO(each));
            char *stem=each_id?g_utf8_casefold(each_id,-1):NULL;
            if(stem&&g_str_has_suffix(stem,".desktop"))stem[strlen(stem)-8]=0;
            char *wm_folded=wm?g_utf8_casefold(wm,-1):NULL;
            const char *stem_last=stem?strrchr(stem,'.'):NULL;
            if((stem&&!strcmp(stem,folded))||(wm_folded&&!strcmp(wm_folded,folded))||
               (stem_last&&!strcmp(stem_last+1,folded))||(dot&&stem&&!strcmp(stem,dot+1)))
                info=g_object_ref(each);
            g_free(stem);g_free(wm_folded);
        }
        g_list_free_full(all,g_object_unref);
        g_free(folded);
    }
    if(info){
        if(id)copy(id,id_size,g_app_info_get_id(G_APP_INFO(info)));
        if(name)copy(name,name_size,g_app_info_get_display_name(G_APP_INFO(info)));
        (void)icon_theme_gicon(g_app_info_get_icon(G_APP_INFO(info)),size,icon,icon_size);
        g_object_unref(info);
    }
    if(!icon[0])(void)icon_theme_lookup(app_id,size,1,icon,icon_size);
    if(!icon[0])(void)icon_theme_lookup("application-x-executable",size,1,icon,icon_size);
    return icon[0]!=0;
}
#endif

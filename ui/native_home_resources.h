/* SPDX-License-Identifier: MIT */
#ifndef MAINLINE_NATIVE_HOME_RESOURCES_H
#define MAINLINE_NATIVE_HOME_RESOURCES_H
#include <sys/statvfs.h>

enum { HOME_RESOURCE_HEIGHT=106,HOME_RESOURCE_MIN_COLUMNS=320,HOME_RESOURCE_ROW_HEIGHT=22 };
enum HomeUpdatesState { HOME_UPDATES_UNCHECKED,HOME_UPDATES_READY,HOME_UPDATES_ERROR,HOME_UPDATES_UNSUPPORTED };
typedef struct {
    HomeStats stats;
    char device[128],render_node[32];
    bool storage_known,gpu_known,termux;
    uint64_t disk_free;
    int gpu,updates;
    enum HomeUpdatesState update_state;
} HomeResources;

static HomeResources home_resources,home_resources_pending;
static GMutex home_resources_mutex;
static bool home_resources_running,home_resources_updated;
static uint64_t home_resources_next,home_updates_next;

static bool native_storage_space(const char *path,uint64_t *available)
{
    struct statvfs result;
    if(!path||!*path||statvfs(path,&result)||!result.f_frsize||
       !result.f_blocks||result.f_blocks>UINT64_MAX/result.f_frsize||
       result.f_bavail>result.f_blocks)return false;
    *available=(uint64_t)result.f_bavail*result.f_frsize;
    return true;
}

static bool native_home_read_line(const char *path,char *text,size_t size)
{
    FILE *file=fopen(path,"re");
    if(!file)return false;
    bool read=fgets(text,(int)size,file)!=NULL;
    fclose(file);
    if(!read||!g_utf8_validate(text,-1,NULL)){*text=0;return false;}
    return *g_strstrip(text)!=0;
}

static int native_home_gpu_percent(const char *node)
{
    const char *number=g_str_has_prefix(node,"renderD")?node+7:
                       g_str_has_prefix(node,"card")?node+4:"";
    if(!*number)return -1;
    for(const char *digit=number;*digit;digit++)if(!g_ascii_isdigit(*digit))return -1;
    char path[128];
    snprintf(path,sizeof(path),"/sys/class/drm/%s/device/gpu_busy_percent",node);
    long usage=sysfs_number(path,-1);
    return usage>=0&&usage<=100?(int)usage:-1;
}

static enum HomeUpdatesState native_home_read_updates(int *count)
{
    char *path=g_build_filename(g_get_user_cache_dir(),"mainline-shell","system-updates.json",NULL);
    FILE *file=fopen(path,"re");
    g_free(path);
    if(!file)return HOME_UPDATES_UNCHECKED;
    char source[1024],status[24];
    size_t bytes=fread(source,1,sizeof(source)-1,file);
    bool complete=feof(file)&&!ferror(file);
    fclose(file);
    if(!complete)return HOME_UPDATES_UNCHECKED;
    source[bytes]=0;
    Json json;
    JsonToken tokens[40];
    if(json_parse(&json,source,tokens,G_N_ELEMENTS(tokens))<=0||
       json_string(&json,json_get(&json,0,"state"),status,sizeof(status))<=0)
        return HOME_UPDATES_UNCHECKED;
    if(!strcmp(status,"unsupported"))return HOME_UPDATES_UNSUPPORTED;
    if(!strcmp(status,"error"))return HOME_UPDATES_ERROR;
    if(strcmp(status,"ready"))return HOME_UPDATES_UNCHECKED;
    int token=json_get(&json,0,"count");
    uint64_t reading=json_uint(&json,token,UINT64_MAX);
    if(reading>INT_MAX)return HOME_UPDATES_UNCHECKED;
    *count=(int)reading;
    return HOME_UPDATES_READY;
}

static gpointer native_home_resource_worker(gpointer payload)
{
    HomeResources *next=payload;
    home_stats_read(&next->stats);
    if(!next->device[0]&&
       !native_home_read_line("/sys/firmware/devicetree/base/model",next->device,sizeof(next->device)))
        native_home_read_line("/sys/devices/virtual/dmi/id/product_name",next->device,sizeof(next->device));
    next->gpu=native_home_gpu_percent(next->render_node);
    next->gpu_known=next->gpu>=0;
    next->storage_known=native_storage_space(g_get_home_dir(),&next->disk_free);
    next->update_state=native_home_read_updates(&next->updates);
    g_mutex_lock(&home_resources_mutex);
    home_resources_pending=*next;
    home_resources_updated=true;
    home_resources_running=false;
    g_mutex_unlock(&home_resources_mutex);
    g_free(next);
    return NULL;
}

static void native_home_refresh_updates(const App *a)
{
    if(a->now<home_updates_next)return;
    home_updates_next=a->now+120000;
    const char *lib=getenv("MAINLINE_SHELL_LIBDIR");
    if(!lib||!*lib)lib="/usr/lib/mainline-shell";
    char *helper=g_build_filename(lib,"desktop_system_updates.py",NULL);
    if(g_file_test(helper,G_FILE_TEST_IS_REGULAR)){
        char *args[]={(char *)a->python,"-B",helper,"--refresh",NULL};
        g_spawn_async(NULL,args,NULL,G_SPAWN_SEARCH_PATH|G_SPAWN_STDOUT_TO_DEV_NULL|G_SPAWN_STDERR_TO_DEV_NULL,
                      NULL,NULL,NULL,NULL);
    }
    g_free(helper);
}

static bool native_home_resources_update(App *a,const char *render_node)
{
    native_home_refresh_updates(a);
    bool changed=false;
    g_mutex_lock(&home_resources_mutex);
    if(home_resources_updated){
        const HomeResources *old=&home_resources,*new=&home_resources_pending;
        changed=old->stats.cpu_known!=new->stats.cpu_known||old->stats.cpu_percent!=new->stats.cpu_percent||
            old->stats.mem_known!=new->stats.mem_known||old->stats.mem_avail_kb/65536!=new->stats.mem_avail_kb/65536||
            old->stats.mem_total_kb!=new->stats.mem_total_kb||old->gpu_known!=new->gpu_known||old->gpu!=new->gpu||
            old->storage_known!=new->storage_known||old->disk_free/(1u<<26)!=new->disk_free/(1u<<26)||
            old->update_state!=new->update_state||old->updates!=new->updates||old->termux!=new->termux||
            strcmp(old->device,new->device);
        home_resources=home_resources_pending;
        home_resources_updated=false;
        if(changed){
            if(getenv("MAINLINE_SHELL_PROFILE"))
                fprintf(stderr,"shell-profile resources cpu=%d ram_used_kib=%" PRIu64 " ram_total_kib=%" PRIu64
                        " gpu_node=%s gpu=%d disk_free=%" PRIu64 " updates_state=%d updates=%d\n",
                        new->stats.cpu_known?new->stats.cpu_percent:-1,
                        new->stats.mem_known?new->stats.mem_total_kb-new->stats.mem_avail_kb:0,
                        new->stats.mem_known?new->stats.mem_total_kb:0,
                        new->render_node[0]?new->render_node:"unavailable",new->gpu_known?new->gpu:-1,
                        new->storage_known?new->disk_free:0,new->update_state,
                        new->update_state==HOME_UPDATES_READY?new->updates:-1);
        }
    }
    if(home_resources_running||a->now<home_resources_next){
        g_mutex_unlock(&home_resources_mutex);
        return changed;
    }
    HomeResources *next=g_memdup2(&home_resources,sizeof(*next));
    next->termux=getenv("TERMUX_VERSION")||g_strcmp0(getenv("MAINLINE_SHELL_ANDROID_PREVIEW"),"1")==0;
    snprintf(next->render_node,sizeof(next->render_node),"%.*s",(int)sizeof(next->render_node)-1,
             render_node?render_node:"");
    home_resources_next=a->now+2000;
    GThread *thread=g_thread_try_new("home-resources",native_home_resource_worker,next,NULL);
    home_resources_running=thread!=NULL;
    g_mutex_unlock(&home_resources_mutex);
    if(thread)g_thread_unref(thread);
    else g_free(next);
    return changed;
}

static void native_home_resources_tick(App *a)
{
    const char *node=gg.ready&&gg.sh&&a->glass_gpu&&ui_effects==FX_MAX?gg.sh->render_node:NULL;
    if(native_home_resources_update(a,node))a->dirty=true;
}

static int native_home_resource_height(int width)
{
    return HOME_RESOURCE_HEIGHT+(width<HOME_RESOURCE_MIN_COLUMNS?HOME_RESOURCE_ROW_HEIGHT:0);
}

static void native_home_draw_resources(App *a,Rect card)
{
    const HomeResources *data=&home_resources;
    const char *unknown=tr("Unavailable");
    char cpu[12],gpu[12],ram[36],free_space[40],updates[20];
    char used[16],total[16];
    snprintf(cpu,sizeof(cpu),"%d%%",data->stats.cpu_percent);
    snprintf(gpu,sizeof(gpu),"%d%%",data->gpu);
    if(data->stats.mem_known){
        human_bytes((data->stats.mem_total_kb-data->stats.mem_avail_kb)*1024,used,sizeof(used));
        human_bytes(data->stats.mem_total_kb*1024,total,sizeof(total));
        snprintf(ram,sizeof(ram),"%s / %s",used,total);
    }
    if(data->storage_known)human_bytes(data->disk_free,free_space,sizeof(free_space));
    snprintf(updates,sizeof(updates),"%d",data->updates);
    const char *update_value=data->update_state==HOME_UPDATES_READY?updates:
        data->update_state==HOME_UPDATES_ERROR?tr("Failed"):
        data->update_state==HOME_UPDATES_UNSUPPORTED?unknown:tr("Not checked yet.");
    desktop_settings_tile(a,card,0,16,-1);
    int pad=12,width=card.w-2*pad;
    const char *model=data->device[0]?data->device:tr("System information");
    if(data->termux)model="Termux:X11 · Linux";
    desktop_settings_label(a,(Rect){card.x+pad,card.y+6,width,24},DESKTOP_FONT_BODY,1,TEXT,model);
    const char *labels[]={"CPU","GPU",tr("RAM"),tr("Free space"),tr("Updates")};
    const char *values[]={data->stats.cpu_known?cpu:unknown,data->gpu_known?gpu:unknown,
                         data->stats.mem_known?ram:unknown,data->storage_known?free_space:unknown,update_value};
    for(int i=0;i<5;i++){
        bool span=card.w<HOME_RESOURCE_MIN_COLUMNS&&i>=2;
        int left=card.x+pad+(span?0:(i%2)*(width/2+4));
        int row=span?i-1:i/2;
        char line[100];
        snprintf(line,sizeof(line),"%s  %s",labels[i],values[i]);
        desktop_settings_label(a,(Rect){left,card.y+32+row*HOME_RESOURCE_ROW_HEIGHT,
                                       span?width:width/2-4,HOME_RESOURCE_ROW_HEIGHT},
                               DESKTOP_FONT_SECONDARY,1,TEXT,line);
    }
}
#endif

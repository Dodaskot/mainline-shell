/* SPDX-License-Identifier: MIT
 * The renderer's own client of mainline_desktop_v1 (compositor/mainline-desktop-v1.xml): outputs, windows and
 * workspaces straight from the compositor of the same user, without the mainline-desktop-control process.
 *
 *   desktop_client.ready             a first snapshot has arrived
 *   desktop_client.outputs/windows/workspaces, their counts: the last complete snapshot
 *   desktop_client.revision          grows with every snapshot; a surface compares it to know when to redraw
 *   desktop_client_select_workspace(output, number), desktop_client_window(id, action, output)
 *
 * Snapshots: get_state answers with output, window, window_workspace and workspace events and done; the
 * compositor's changed asks for a new one. A snapshot is collected aside and replaces the last only at done.
 */
#ifndef MAINLINE_DESKTOP_PROTOCOL_CLIENT_H
#define MAINLINE_DESKTOP_PROTOCOL_CLIENT_H
#include "mainline-desktop-v1-client-protocol.h"

#define DESKTOP_CLIENT_OUTPUTS 8
#define DESKTOP_CLIENT_WINDOWS 64
#define DESKTOP_CLIENT_WORKSPACES 64

typedef struct {
    char name[64];
    int x,y,width,height;
    double scale;
    bool active,focused;
} DesktopClientOutput;
typedef struct {
    uint32_t id,state,workspace;
    int pid,x,y,width,height;
    bool workspace_active;
    char title[256],app_id[192],output[64];
} DesktopClientWindow;
typedef struct {
    char output[64];
    uint32_t number,window_count;
    bool active;
} DesktopClientWorkspace;
typedef struct {
    DesktopClientOutput outputs[DESKTOP_CLIENT_OUTPUTS];
    DesktopClientWindow windows[DESKTOP_CLIENT_WINDOWS];
    DesktopClientWorkspace workspaces[DESKTOP_CLIENT_WORKSPACES];
    int output_count,window_count,workspace_count;
} DesktopClientSnapshot;

static struct {
    struct mainline_desktop_v1 *proxy;
    uint32_t global,version;
    bool last_success;
    bool wanted,ready,pending,again;  /* again: a change came while a snapshot was being collected */
    unsigned revision;
    DesktopClientSnapshot now,next;
} desktop_client;

static void desktop_client_output(void *data,struct mainline_desktop_v1 *proxy,const char *name,const char *make,
        const char *model,const char *serial,int32_t x,int32_t y,int32_t width,int32_t height,int32_t physical_width,
        int32_t physical_height,int32_t refresh,wl_fixed_t scale,uint32_t transform,uint32_t active,uint32_t focused){
    (void)data;(void)proxy;(void)make;(void)model;(void)serial;(void)physical_width;(void)physical_height;(void)refresh;(void)transform;
    DesktopClientSnapshot *n=&desktop_client.next;
    if(n->output_count>=DESKTOP_CLIENT_OUTPUTS)return;
    DesktopClientOutput *o=&n->outputs[n->output_count++];
    copy(o->name,sizeof(o->name),name?name:"");
    o->x=x;o->y=y;o->width=width;o->height=height;o->scale=wl_fixed_to_double(scale);o->active=active;o->focused=focused;
}
static void desktop_client_window(void *data,struct mainline_desktop_v1 *proxy,uint32_t id,int32_t pid,const char *title,
        const char *app_id,const char *output,uint32_t state,int32_t x,int32_t y,int32_t width,int32_t height){
    (void)data;(void)proxy;
    DesktopClientSnapshot *n=&desktop_client.next;
    if(n->window_count>=DESKTOP_CLIENT_WINDOWS)return;
    DesktopClientWindow *w=&n->windows[n->window_count++];
    *w=(DesktopClientWindow){.id=id,.state=state,.pid=pid,.x=x,.y=y,.width=width,.height=height};
    copy(w->title,sizeof(w->title),title?title:"");copy(w->app_id,sizeof(w->app_id),app_id?app_id:"");
    copy(w->output,sizeof(w->output),output?output:"");
}
static void desktop_client_done(void *data,struct mainline_desktop_v1 *proxy){
    (void)data;(void)proxy;
    desktop_client.now=desktop_client.next;
    memset(&desktop_client.next,0,sizeof(desktop_client.next));
    desktop_client.ready=true;desktop_client.pending=false;desktop_client.revision++;
    if(desktop_client.again){
        desktop_client.again=false;desktop_client.pending=true;mainline_desktop_v1_get_state(proxy);
    }
}
static void desktop_client_changed(void *data,struct mainline_desktop_v1 *proxy){
    (void)data;
    if(desktop_client.pending){desktop_client.again=true;return;}
    memset(&desktop_client.next,0,sizeof(desktop_client.next));
    desktop_client.pending=true;mainline_desktop_v1_get_state(proxy);
}
static void desktop_client_result(void *data,struct mainline_desktop_v1 *proxy,uint32_t success){
    (void)data;(void)proxy;desktop_client.last_success=success!=0;
}
static void desktop_client_shortcut(void *data,struct mainline_desktop_v1 *proxy,const char *output,const char *action){
    (void)data;(void)proxy;(void)output;(void)action;
}
static void desktop_client_bindings(void *data,struct mainline_desktop_v1 *proxy,uint32_t success,const char *error){
    (void)data;(void)proxy;(void)success;(void)error;
}
static void desktop_client_workspace(void *data,struct mainline_desktop_v1 *proxy,const char *output,uint32_t number,
        uint32_t active,uint32_t window_count){
    (void)data;(void)proxy;
    DesktopClientSnapshot *n=&desktop_client.next;
    if(n->workspace_count>=DESKTOP_CLIENT_WORKSPACES)return;
    DesktopClientWorkspace *s=&n->workspaces[n->workspace_count++];
    copy(s->output,sizeof(s->output),output?output:"");s->number=number;s->active=active;s->window_count=window_count;
}
static void desktop_client_window_workspace(void *data,struct mainline_desktop_v1 *proxy,uint32_t id,uint32_t number,uint32_t active){
    (void)data;(void)proxy;
    DesktopClientSnapshot *n=&desktop_client.next;
    for(int i=n->window_count-1;i>=0;i--)
        if(n->windows[i].id==id){n->windows[i].workspace=number;n->windows[i].workspace_active=active;break;}
}
static void desktop_client_window_menu(void *data,struct mainline_desktop_v1 *proxy,const char *output,uint32_t id,int32_t x,int32_t y){
    (void)data;(void)proxy;(void)output;(void)id;(void)x;(void)y;
}
static const struct mainline_desktop_v1_listener desktop_client_listener={
    .output=desktop_client_output,.window=desktop_client_window,.done=desktop_client_done,.changed=desktop_client_changed,
    .result=desktop_client_result,.shortcut=desktop_client_shortcut,.bindings_result=desktop_client_bindings,
    .workspace=desktop_client_workspace,.window_workspace=desktop_client_window_workspace,.window_menu=desktop_client_window_menu,
};

/* From the registry: bind when the renderer's mode asked for it. */
static bool desktop_client_global(struct wl_registry *registry,uint32_t name,const char *interface,uint32_t version){
    if(!desktop_client.wanted||desktop_client.proxy||strcmp(interface,mainline_desktop_v1_interface.name))return false;
    desktop_client.version=MIN(version,(uint32_t)mainline_desktop_v1_interface.version);
    desktop_client.proxy=wl_registry_bind(registry,name,&mainline_desktop_v1_interface,desktop_client.version);
    desktop_client.global=name;
    mainline_desktop_v1_add_listener(desktop_client.proxy,&desktop_client_listener,NULL);
    desktop_client.pending=true;mainline_desktop_v1_get_state(desktop_client.proxy);
    return true;
}
static void desktop_client_global_remove(uint32_t name){
    if(!desktop_client.proxy||name!=desktop_client.global)return;
    mainline_desktop_v1_destroy(desktop_client.proxy);
    desktop_client.proxy=NULL;desktop_client.global=0;desktop_client.ready=false;desktop_client.revision++;
}
static void desktop_client_close(void){
    if(desktop_client.proxy)mainline_desktop_v1_destroy(desktop_client.proxy);
    desktop_client.proxy=NULL;
}
static __attribute__((unused)) bool desktop_client_select_workspace(const char *output,uint32_t number){
    if(!desktop_client.proxy||desktop_client.version<3)return false;
    mainline_desktop_v1_select_workspace(desktop_client.proxy,output,number);
    return true;
}
static __attribute__((unused)) bool desktop_client_manage(uint32_t id,uint32_t action,const char *output){
    if(!desktop_client.proxy)return false;
    mainline_desktop_v1_manage_window(desktop_client.proxy,id,action,output?output:"");
    return true;
}
#endif

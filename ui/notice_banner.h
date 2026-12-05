/* SPDX-License-Identifier: MIT
 * Native notification card. The Gio daemon owns notification lifetime and
 * actions; this renderer receives one immutable notification via a private fd.
 */
#ifndef MAINLINE_NOTICE_BANNER_H
#define MAINLINE_NOTICE_BANNER_H

enum { BANNER_CLOSE=57100,BANNER_ACTION,BANNER_APP,BANNER_SUMMARY,BANNER_BODY };
static struct { int fd; DesktopNotice row; } banner={.fd=-1};

static void banner_label(App *a,Rect r,int id,int font,int lines,uint32_t color,const char *label){
    if(!label[0])return;
    mobile_home_label(a,r,font,lines,color,label,false);
    register_labeled_button(a,r,id,false,0,label);
}
static void banner_render(ShellWlSurface *s,App *a){
    Rect card=shell_wl_surface_strip(s,0,0,s->width,s->height);
    if(!card.w)return;
    const DesktopNotice *row=&banner.row;
    if(ui_effects==FX_OFF)flat_fill(a,card,18,PANEL);
    else glass_surface(a,card,18,false);
    int x=card.x+12,y=card.y+6,w=card.w-24;
    icon(a,ICON_INFO,x,y+12,MOBILE_ICON_LP,ORANGE);
    banner_label(a,(Rect){x+34,y,w-80,40},BANNER_APP,MOBILE_FONT_BODY,1,TEXT,row->app);
    mobile_home_button(a,(Rect){x+w-40,y,40,40},BANNER_CLOSE,ICON_CLOSE,tr("Dismiss notification"),true);
    /* Match the history card's fonts and palette; retain the full summary
       and body in AT-SPI even when the compact card elides their display. */
    y+=44;
    banner_label(a,(Rect){x,y,w,42},BANNER_SUMMARY,MOBILE_FONT_BODY,2,TEXT,row->summary);
    y+=42;
    if(row->body[0]){
        banner_label(a,(Rect){x,y,w,42},BANNER_BODY,MOBILE_FONT_SECONDARY,2,MUTED,row->body);
        y+=46;
    }
    if(row->action_count)mobile_notice_key(a,(Rect){x,y+4,w,42},BANNER_ACTION,row->actions[0],2,true);
}
static int banner_role(ShellWlSurface *s,int index){
    int id=s->buttons[index].action;
    return id>=BANNER_APP&&id<=BANNER_BODY?SHELL_WL_ROLE_LABEL:SHELL_WL_ROLE_BUTTON;
}
static bool banner_action(ShellWlSurface *s,App *a,int action){
    (void)a;
    const char *packet=action==BANNER_CLOSE?"dismiss":action==BANNER_ACTION?"action":NULL;
    if(!packet)return false;
    if(send(banner.fd,packet,strlen(packet),MSG_NOSIGNAL|MSG_DONTWAIT)<0)s->closed=true;
    return true;
}
static void banner_tick(ShellWlSurface *s,App *a){
    (void)a;
    char byte;
    ssize_t n=recv(banner.fd,&byte,1,MSG_DONTWAIT);
    if(n==0||(n<0&&errno!=EAGAIN&&errno!=EWOULDBLOCK&&errno!=EINTR))s->closed=true;
}
static void banner_finish(ShellWlSurface *s,App *a,ShellWlBuffer *buffer,const ShellRasterGrid *grid){
    (void)s;(void)a;
    uint32_t scale=(uint32_t)((uint64_t)buffer->width*SHELL_SCALE_DENOMINATOR/(uint64_t)MAX(1,grid->surface_width));
    /* A transient notification can sit over high-contrast content (clock,
     * editor, browser). Keep the Recovery optical rim and tinted body,
     * but use a stronger backing for its message. Preserve antialiased
     * corner coverage; do not turn the notification into a square plate. */
    shell_wl_desktop_frame(buffer,scale,false,true,false,18);
    const char *scene_glass=getenv("MAINLINE_SCENE_GLASS");
    if(ui_theme->material==MATERIAL_DAYLIGHT&&ui_effects!=FX_OFF&&!fx_aero()&&
       !(scene_glass&&!strcmp(scene_glass,"0"))){
        for(size_t i=0,n=(size_t)buffer->width*buffer->height;i<n;i++)
            buffer->pixels[i]=shell_wl_frame_coverage(buffer->pixels[i],248u);
    }
}
static const ShellWlSurfaceOps banner_ops={
    .render=banner_render,.finish=banner_finish,.action=banner_action,.tick=banner_tick,.accessible_role=banner_role,
};
static bool banners_start(App *a,const char *argument){
    (void)a;
    char *end=NULL;
    long fd=argument?strtol(argument,&end,10):-1;
    if(fd<3||fd>INT_MAX||!end||*end)return false;
    int type=0;socklen_t length=sizeof(type);
    if(getsockopt((int)fd,SOL_SOCKET,SO_TYPE,&type,&length)<0||type!=SOCK_SEQPACKET)return false;
    banner.fd=(int)fd;
    char packet[8192];
    ssize_t n=recv(banner.fd,packet,sizeof(packet)-1,MSG_DONTWAIT|MSG_TRUNC);
    if(n<=0||n>=(ssize_t)sizeof(packet))return false;
    packet[n]=0;
    JsonToken tokens[320];Json j;
    if(json_parse(&j,packet,tokens,320)<1)return false;
    DesktopNotice *row=&banner.row;
    jstring(&j,0,"app",row->app,sizeof(row->app));
    jstring(&j,0,"summary",row->summary,sizeof(row->summary));
    jstring(&j,0,"body",row->body,sizeof(row->body));
    int actions=json_get(&j,0,"actions");
    if(actions>=0&&j.tokens[actions].type==J_ARRAY){
        int k=actions+1;
        if(k+2<j.count&&j.tokens[k].start<j.tokens[actions].end&&
           j.tokens[k].type==J_ARRAY&&j.tokens[k+2].type==J_STRING&&
           j.tokens[k+2].start<j.tokens[k].end){
            json_string(&j,k+2,row->actions[0],sizeof(row->actions[0]));
            row->action_count=1;
        }
    }
    bool mobile=!g_strcmp0(getenv("MAINLINE_SHELL_SESSION_PROFILE"),"mobile");
    int width=420;
    const DesktopClientOutput *chosen=NULL;
    for(int i=0;i<desktop_client.now.output_count;i++){
        const DesktopClientOutput *o=&desktop_client.now.outputs[i];
        if(o->active&&o->width>0&&(!chosen||o->focused))chosen=o;
    }
    if(chosen)width=CLAMP(chosen->width-24,160,420);
    else for(int i=0;i<MS_WL_OUTPUTS;i++){
        ShellWlOutput *o=&shell_wl.outputs[i];
        if(o->handle&&o->width>0&&o->height>0){
            width=CLAMP((o->transform&1?o->height:o->width)/MAX(1,o->scale)-24,160,420);
            break;
        }
    }
    ShellWlSurfaceSpec spec={
        .role=SHELL_WL_LAYER,.name="mainline-notification-banner",.title="Notification banner",
        .output=chosen?chosen->name:NULL,.layer=SHELL_WL_LAYER_OVERLAY,.anchor=SHELL_WL_ANCHOR_TOP|(mobile?0:SHELL_WL_ANCHOR_RIGHT),
        .width=width,.height=102+(row->body[0]?46:0)+(row->action_count?48:0),
        .margin={10,mobile?0:8,0,0},.exclusive_zone=mobile?-1:0,
        .keyboard=SHELL_WL_KEYBOARD_NONE,.exit_on_close=true,.ops=&banner_ops,
    };
    return shell_wl_surface_create(&spec)!=NULL;
}
static void banners_stop(App *a){(void)a;if(banner.fd>=0)close(banner.fd);}
static const ShellWlMode banners_mode={
    "--banners","FD","native notification banner",banners_start,NULL,banners_stop,"Mainline Shell notifications",SHELL_WL_BIND_DESKTOP,
};
#endif

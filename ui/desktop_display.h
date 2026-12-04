/* SPDX-License-Identifier: MIT */
/* The worker owns an unconfirmed scale until Keep, timeout, or socket EOF. */
#ifndef MAINLINE_DESKTOP_DISPLAY_H
#define MAINLINE_DESKTOP_DISPLAY_H

enum { D_DISPLAY_PREV=52620, D_DISPLAY_NEXT, D_DISPLAY_SMALLER, D_DISPLAY_LARGER,
       D_DISPLAY_KEEP, D_DISPLAY_REVERT, D_DISPLAY_PREV_MODE, D_DISPLAY_NEXT_MODE,
       D_DISPLAY_APPLY_MODE, D_DISPLAY_PREFERRED };
static struct {
    int fd;
    pid_t pid;
    bool start, busy, can_mode, can_prefer, preferred;
    unsigned count, index, output, scale, seconds, mode_count;
    char name[128],model[192],mode[96],choice[96],mode_current[64],mode_pick[64],logical[80],notice[256],description[1024];
} desktop_display={.fd=-1};

static void display_worker_close(void){
    if(desktop_display.fd>=0)close(desktop_display.fd);
    desktop_display.fd=-1;
    desktop_display.busy=false;
}
static void display_worker_start(App *a){
    const char *lib=getenv("MAINLINE_SHELL_LIBDIR");
    char path[PATH_LEN];
    if(snprintf(path,sizeof(path),"%s/display_settings.py",lib?lib:"/usr/lib/mainline-shell")>=(int)sizeof(path))return;
    int pair[2];
    if(socketpair(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC,0,pair)<0)return;
    pid_t pid=fork();
    if(pid==0){
        if(dup2(pair[1],STDIN_FILENO)<0)_exit(126);
        (void)close_range(3,~0u,0);
        execl(a->python,a->python,"-B",path,"--socket",(char*)NULL);
        _exit(127);
    }
    close(pair[1]);
    if(pid<0){close(pair[0]);return;}
    desktop_display.fd=pair[0];desktop_display.pid=pid;
}
static void desktop_display_tick(App *a){
    if(a->screen!=DISPLAY_SETTINGS){display_worker_close();desktop_display.start=false;}
    if(desktop_display.pid&&waitpid(desktop_display.pid,NULL,WNOHANG)==desktop_display.pid)
        desktop_display.pid=0;
    if(a->screen!=DISPLAY_SETTINGS)return;
    if(desktop_display.start&&!desktop_display.pid){
        desktop_display.start=false;
        display_worker_start(a);
        if(desktop_display.fd<0){copy(desktop_display.notice,sizeof(desktop_display.notice),"Display service unavailable");a->dirty=true;}
    }
    if(desktop_display.fd<0)return;
    char bytes[4096];
    ssize_t n=recv(desktop_display.fd,bytes,sizeof(bytes)-1,MSG_DONTWAIT|MSG_TRUNC);
    if(n<0&&(errno==EAGAIN||errno==EINTR))return;
    desktop_display.busy=false;a->dirty=true;
    if(n<=0||n>=(ssize_t)sizeof(bytes)){
        desktop_display.count=desktop_display.seconds=0;display_worker_close();
        copy(desktop_display.notice,sizeof(desktop_display.notice),"Display service disconnected");return;
    }
    bytes[n]=0;
    Json j;JsonToken tokens[64];if(json_parse(&j,bytes,tokens,sizeof(tokens)/sizeof(tokens[0]))<=0)return;
    desktop_display.count=json_uint(&j,json_get(&j,0,"count"),0);
    desktop_display.index=json_uint(&j,json_get(&j,0,"index"),0);
    desktop_display.output=json_uint(&j,json_get(&j,0,"id"),0);
    desktop_display.scale=json_uint(&j,json_get(&j,0,"scale_units"),0);
    desktop_display.seconds=json_uint(&j,json_get(&j,0,"seconds"),0);
    desktop_display.mode_count=json_uint(&j,json_get(&j,0,"mode_count"),0);
    desktop_display.can_mode=json_bool(&j,json_get(&j,0,"can_mode"),false);
    desktop_display.can_prefer=json_bool(&j,json_get(&j,0,"can_prefer"),false);
    desktop_display.preferred=json_bool(&j,json_get(&j,0,"preferred"),false);
    jstring(&j,0,"mode_current",desktop_display.mode_current,sizeof(desktop_display.mode_current));
    jstring(&j,0,"mode_pick",desktop_display.mode_pick,sizeof(desktop_display.mode_pick));
    jstring(&j,0,"choice",desktop_display.choice,sizeof(desktop_display.choice));
    jstring(&j,0,"name",desktop_display.name,sizeof(desktop_display.name));
    jstring(&j,0,"model",desktop_display.model,sizeof(desktop_display.model));
    jstring(&j,0,"mode",desktop_display.mode,sizeof(desktop_display.mode));
    jstring(&j,0,"logical",desktop_display.logical,sizeof(desktop_display.logical));
    jstring(&j,0,"notice",desktop_display.notice,sizeof(desktop_display.notice));
    if(desktop_display.count)
        snprintf(desktop_display.description,sizeof(desktop_display.description),"%s %u/%u. %s %s. %s. %s %s. %s %.2f%%. %s",
                 tr("Output"),desktop_display.index,desktop_display.count,desktop_display.name,desktop_display.model,
                 desktop_display.mode,tr("Logical size"),desktop_display.logical,tr("Scale"),desktop_display.scale/100.,desktop_display.notice);
    if(desktop_display.count&&desktop_display.choice[0]){
        append(desktop_display.description,sizeof(desktop_display.description),"  ");
        append(desktop_display.description,sizeof(desktop_display.description),desktop_display.choice);
    }
    if(!desktop_display.count)copy(desktop_display.description,sizeof(desktop_display.description),desktop_display.notice);
}
static bool desktop_display_action(App *a,int id){
    if(id==A_DISPLAY){
        if(a->screen!=DISPLAY_SETTINGS){
            desktop_display.count=desktop_display.seconds=0;
            desktop_display.notice[0]=desktop_display.description[0]=0;
            a->page_scroll=0;
            desktop_display.start=true;screen(a,DISPLAY_SETTINGS);
        }
        return true;
    }
    if(a->screen!=DISPLAY_SETTINGS)return false;
    if(id==A_BACK){display_worker_close();screen(a,TOOLS);return true;}
    static const char *commands[]={"prev","next","smaller","larger","keep","revert","prev-mode","next-mode","set-mode","preferred"};
    if(id<D_DISPLAY_PREV||id>D_DISPLAY_PREFERRED)return false;
    if(desktop_display.busy||desktop_display.fd<0)return true;
    char request[192];
    int n=snprintf(request,sizeof(request),"%s %u %u %s %s",commands[id-D_DISPLAY_PREV],desktop_display.output,
                   desktop_display.scale,desktop_display.mode_current,desktop_display.mode_pick);
    if(send(desktop_display.fd,request,n,MSG_NOSIGNAL|MSG_DONTWAIT)==n)desktop_display.busy=true;
    a->dirty=true;return true;
}
#include "mobile_display.h"

/* Displays of the PC Settings window (reference 17), drawn by desktop_settings.h's frame. The worker
 * reports one output at a time; its real modes and scale steps are the only choices shown. */
static Rect desktop_settings_page_begin(App *a,const char *title,int glyph);
static Rect desktop_settings_column(Rect body,int width);
static int desktop_settings_page_width(const App *a);
static void desktop_settings_clip(App *a,Rect body);
static void desktop_settings_scrollbar(App *a,Rect body,int64_t scroll,int64_t content);
static void desktop_settings_tile(App *a,Rect row,int id,int radius,int tone);
static void desktop_settings_label(App *a,Rect box,int font,int lines,uint32_t color,const char *s);
static void desktop_settings_glow(App *a,Rect r,int radius,int tone);

static void desktop_display_key(App *a,Rect key,int id,int glyph,const char *name,bool usable,int offset){
    if(key.y+key.h>a->clip.y&&key.y<a->clip.y+a->clip.h){
        desktop_settings_tile(a,key,id,12,-1);
        int cx=key.x+key.w/2,cy=key.y+key.h/2;
        if(glyph==ICON_BACK)icon(a,ICON_BACK,key.x+9,key.y+9,22,usable?ORANGE:MUTED);
        else if(glyph==ICON_CHEVRON)icon(a,ICON_CHEVRON,key.x+11,key.y+11,18,usable?ORANGE:MUTED);
        else if(!mainline_material_draw_named(a,glyph>0?"plus":"minus",cx-11,cy-11,22,usable?TEXT:MUTED)){
            line(a,cx-7,cy,cx+7,cy,2,usable?TEXT:MUTED);if(glyph>0)line(a,cx,cy-7,cx,cy+7,2,usable?TEXT:MUTED);}
    }
    desktop_settings_control(a,key,id,usable,name,offset);
}

/* A setting row: its name on the left, the reading and its stepper on the right. */
static void desktop_display_row(App *a,Rect row,int tone,int glyph,const char *label,const char *value,
                                int down,int up,const char *down_name,const char *up_name,bool usable,bool arrows,int offset,
                                bool can_down,bool can_up){
    if(row.y+row.h>a->clip.y&&row.y<a->clip.y+a->clip.h){
        desktop_settings_tile(a,row,0,16,tone);
        icon(a,glyph,row.x+14,row.y+(row.h-22)/2,22,ORANGE);
        int label_w=MIN(200,row.w*36/100);
        desktop_settings_label(a,(Rect){row.x+48,row.y,label_w-40,row.h},DESKTOP_FONT_BODY,1,TEXT,tr(label));
        Rect field={row.x+label_w+12+(down?DESKTOP_CONTROL_LP+6:0),row.y+(row.h-DESKTOP_CONTROL_LP)/2,
                    row.w-label_w-24-(down?2*(DESKTOP_CONTROL_LP+6):0),DESKTOP_CONTROL_LP};
        desktop_settings_tile(a,field,0,12,-1);
        raw_text(true);
        desktop_settings_label(a,(Rect){field.x+14,field.y,field.w-28,field.h},DESKTOP_FONT_BODY,1,TEXT,value);
        raw_text(false);
    }
    if(!down)return;
    int y=row.y+(row.h-DESKTOP_CONTROL_LP)/2,label_w=MIN(200,row.w*36/100);
    desktop_display_key(a,(Rect){row.x+label_w+12,y,DESKTOP_CONTROL_LP,DESKTOP_CONTROL_LP},down,arrows?ICON_BACK:0,
                        down_name,usable&&can_down,offset);
    desktop_display_key(a,(Rect){row.x+row.w-12-DESKTOP_CONTROL_LP,y,DESKTOP_CONTROL_LP,DESKTOP_CONTROL_LP},up,
                        arrows?ICON_CHEVRON:1,up_name,usable&&can_up,offset);
}

static void desktop_display_button(App *a,Rect r,int id,const char *label,bool usable,bool accent,int offset){
    if(r.y+r.h>a->clip.y&&r.y<a->clip.y+a->clip.h){
        desktop_settings_tile(a,r,id,12,usable&&accent?3:-1);
        if(usable&&accent)veil(a,r,12,ORANGE,200);
        DesktopText *layout=desktop_layout(tr(label),DESKTOP_FONT_BODY,-1,1,0,false);
        int text_w=(int)lround((double)layout->measured/nx(100)*100);
        int inset=MAX(12,(r.w-text_w)/2);
        desktop_settings_label(a,(Rect){r.x+inset,r.y,r.w-inset-8,r.h},DESKTOP_FONT_BODY,1,
                               !usable?MUTED:accent?ON_ORANGE:TEXT,tr(label));
    }
    desktop_settings_control(a,r,id,usable,label,offset);
}

static void desktop_display_fixed(App *a){
    Rect body=desktop_settings_page_begin(a,"Displays",ICON_MONITOR);
    Rect view=desktop_settings_column(body,desktop_settings_page_width(a));
    const int gap=DESKTOP_GRID_GAP_LP,row_h=56,step=row_h+8;
    bool ready=!desktop_display.busy&&!desktop_display.seconds;
    char s[192];
    Rect previous=a->clip;bool clipped=a->clip_active;
    desktop_settings_clip(a,body);
    int origin=view.y-(int)a->page_scroll,y=origin;
    if(!desktop_display.count){
        Rect card={view.x,y,view.w,96};
        desktop_settings_tile(a,card,0,16,1);
        icon(a,ICON_MONITOR,card.x+14,card.y+16,22,ORANGE);
        desktop_settings_label(a,(Rect){card.x+48,card.y+6,card.w-60,34},DESKTOP_FONT_TITLE,1,TEXT,
                               tr(desktop_display.notice[0]?"Display unavailable":"Reading active displays…"));
        if(desktop_display.notice[0])
            desktop_settings_label(a,(Rect){card.x+48,card.y+40,card.w-60,44},DESKTOP_FONT_SECONDARY,2,MUTED,
                                   tr(desktop_display.notice));
        a->page_content=96;
        a->clip=previous;a->clip_active=clipped;
        return;
    }
    /* The output: name and model, with the outputs on either side when there are several. */
    Rect output={view.x,y,view.w,64};
    if(output.y+output.h>a->clip.y){
        desktop_settings_glow(a,output,16,3);
        desktop_settings_tile(a,output,0,16,3);
        icon(a,ICON_MONITOR,output.x+14,output.y+21,22,ORANGE);
        int text_x=output.x+48,text_w=output.w-60-(desktop_display.count>1?2*(DESKTOP_CONTROL_LP+6):0);
        raw_text(true);
        desktop_settings_label(a,(Rect){text_x,output.y+8,text_w,26},DESKTOP_FONT_BODY,1,TEXT,desktop_display.name);
        raw_text(false);
        snprintf(s,sizeof(s),"%s %u / %u%s%s",tr("Output"),desktop_display.index,desktop_display.count,
                 desktop_display.model[0]?"  ·  ":"",desktop_display.model);
        raw_text(true);
        desktop_settings_label(a,(Rect){text_x,output.y+34,text_w,22},DESKTOP_FONT_SECONDARY,1,MUTED,s);
        raw_text(false);
    }
    if(desktop_display.count>1){
        int ky=output.y+(output.h-DESKTOP_CONTROL_LP)/2;
        desktop_display_key(a,(Rect){output.x+output.w-2*DESKTOP_CONTROL_LP-18,ky,DESKTOP_CONTROL_LP,DESKTOP_CONTROL_LP},
                            D_DISPLAY_PREV,ICON_BACK,"Previous output",ready,y-origin);
        desktop_display_key(a,(Rect){output.x+output.w-DESKTOP_CONTROL_LP-12,ky,DESKTOP_CONTROL_LP,DESKTOP_CONTROL_LP},
                            D_DISPLAY_NEXT,ICON_CHEVRON,"Next output",ready,y-origin);
    }
    y+=output.h+gap;
    bool modes=desktop_display.mode_count>0;
    if(modes){
        snprintf(s,sizeof(s),"%s%s%s",desktop_display.choice,desktop_display.preferred?"  ·  ":"",desktop_display.preferred?tr("preferred"):"");
        desktop_display_row(a,(Rect){view.x,y,view.w,row_h},0,ICON_MONITOR,"Resolution",s,
                            D_DISPLAY_PREV_MODE,D_DISPLAY_NEXT_MODE,"Previous mode","Next mode",
                            ready&&desktop_display.can_mode&&desktop_display.mode_count>1,true,y-origin,true,true);
    }else desktop_display_row(a,(Rect){view.x,y,view.w,row_h},0,ICON_MONITOR,"Resolution",
                              desktop_display.mode,0,0,NULL,NULL,false,false,y-origin,false,false);
    y+=step;
    snprintf(s,sizeof(s),"%.0f%%",desktop_display.scale/100.);
    if(desktop_display.scale%100)snprintf(s,sizeof(s),"%.2f%%",desktop_display.scale/100.);
    desktop_display_row(a,(Rect){view.x,y,view.w,row_h},2,ICON_ZOOM,"Scale",s,D_DISPLAY_SMALLER,D_DISPLAY_LARGER,
                        "Smaller scale","Larger scale",ready,false,y-origin,desktop_display.scale>5000,desktop_display.scale<40000);
    y+=step;
    desktop_display_row(a,(Rect){view.x,y,view.w,row_h},4,ICON_EXPAND,"Logical size",desktop_display.logical,
                        0,0,NULL,NULL,false,false,y-origin,false,false);
    y+=step;
    if(desktop_display.seconds){
        Rect card={view.x,y,view.w,96};
        if(card.y+card.h>a->clip.y&&card.y<a->clip.y+a->clip.h){
            desktop_settings_tile(a,card,0,16,5);
            icon(a,ICON_INFO,card.x+14,card.y+16,22,ORANGE);
            desktop_settings_label(a,(Rect){card.x+48,card.y+6,card.w-250,30},DESKTOP_FONT_TITLE,1,TEXT,tr("Keep these settings?"));
            snprintf(s,sizeof(s),"%s %u s",tr("Reverting in"),desktop_display.seconds);
            desktop_settings_label(a,(Rect){card.x+48,card.y+36,card.w-250,24},DESKTOP_FONT_SECONDARY,1,MUTED,s);
        }
        int w=MIN(140,(view.w-60)/3);
        Rect keep={card.x+card.w-2*w-20,card.y+card.h-DESKTOP_CONTROL_LP-12,w,DESKTOP_CONTROL_LP};
        desktop_display_button(a,keep,D_DISPLAY_KEEP,"Keep change",!desktop_display.busy,true,y-origin);
        keep.x+=w+8;
        desktop_display_button(a,keep,D_DISPLAY_REVERT,"Revert",!desktop_display.busy,false,y-origin);
        y+=card.h+gap;
    }else if(desktop_display.notice[0]){
        desktop_settings_label(a,(Rect){view.x+6,y,view.w-12,40},DESKTOP_FONT_SECONDARY,2,MUTED,tr(desktop_display.notice));
        y+=44;
    }
    if(modes){
        int w=MIN(200,(view.w-gap)/2);
        bool pick=ready&&desktop_display.can_mode&&strcmp(desktop_display.mode_pick,desktop_display.mode_current);
        desktop_display_button(a,(Rect){view.x,y,w,DESKTOP_CONTROL_LP},D_DISPLAY_APPLY_MODE,"Apply mode",
                               ready&&desktop_display.can_mode,pick,y-origin);
        desktop_display_button(a,(Rect){view.x+w+gap,y,w,DESKTOP_CONTROL_LP},D_DISPLAY_PREFERRED,"Use preferred mode",
                               ready&&desktop_display.can_prefer,false,y-origin);
        y+=DESKTOP_CONTROL_LP+gap;
    }else{
        desktop_settings_label(a,(Rect){view.x+6,y,view.w-12,40},DESKTOP_FONT_SECONDARY,2,MUTED,
                               tr("This compositor does not advertise switchable modes."));
        y+=44;
    }
    a->page_content=y-origin;
    a->page_scroll=MIN(a->page_scroll,page_max_scroll(a));
    a->clip=previous;a->clip_active=clipped;
    desktop_settings_scrollbar(a,view,a->page_scroll,a->page_content);
}
static void desktop_display_render(App *a){
    if(mobile_display_fixed(a)){render_mobile_display(a);return;}
    heading(a,"Display settings",NULL,true);
    if(!desktop_display.count){
        text(a,36,314,1,TEXT,desktop_display.notice[0]?"Display unavailable":"Reading active displays…");
        if(desktop_display.notice[0])wrapped(a,36,394,640,0,MUTED,desktop_display.notice,3);
        return;
    }
    char s[192];
    snprintf(s,sizeof(s),"%s %u / %u",tr("Output"),desktop_display.index,desktop_display.count);
    text(a,36,246,0,MUTED,s);
    raw_text(true);ellipsis(a,36,300,648,2,TEXT,desktop_display.name);
    ellipsis(a,36,386,648,1,MUTED,desktop_display.model);raw_text(false);
    bool ready=!desktop_display.busy&&!desktop_display.seconds;
    if(desktop_display.count>1){
        button(a,(Rect){28,462,320,74},"Previous output",D_DISPLAY_PREV,ready,false,0);
        button(a,(Rect){372,462,320,74},"Next output",D_DISPLAY_NEXT,ready,false,0);
    }
    text(a,36,562,0,MUTED,"Current resolution");text(a,36,612,1,TEXT,desktop_display.mode);
    snprintf(s,sizeof(s),"%s  %s",tr("Logical size"),desktop_display.logical);
    text(a,36,679,0,MUTED,s);
    if(desktop_display.mode_count){
        text(a,36,753,0,MUTED,desktop_display.preferred?"Supported mode · preferred":"Supported mode");
        text(a,36,807,1,TEXT,desktop_display.choice);
        button(a,(Rect){28,878,210,74},"Previous mode",D_DISPLAY_PREV_MODE,ready&&desktop_display.can_mode&&desktop_display.mode_count>1,false,0);
        button(a,(Rect){256,878,210,74},"Next mode",D_DISPLAY_NEXT_MODE,ready&&desktop_display.can_mode&&desktop_display.mode_count>1,false,0);
        button(a,(Rect){482,878,210,74},"Apply mode",D_DISPLAY_APPLY_MODE,ready&&desktop_display.can_mode,false,0);
        button(a,(Rect){28,966,664,72},"Use preferred mode",D_DISPLAY_PREFERRED,ready&&desktop_display.can_prefer,false,0);
    }else wrapped(a,36,780,648,1,MUTED,"This compositor does not advertise switchable modes.",3);
    snprintf(s,sizeof(s),"%s  %.2f%%",tr("Scale"),desktop_display.scale/100.);
    text(a,36,1060,1,TEXT,s);
    button(a,(Rect){28,1138,320,76},"Smaller scale",D_DISPLAY_SMALLER,ready&&desktop_display.scale>5000,false,0);
    button(a,(Rect){372,1138,320,76},"Larger scale",D_DISPLAY_LARGER,ready&&desktop_display.scale<40000,false,0);
    if(desktop_display.seconds){
        snprintf(s,sizeof(s),"%s %u s",tr("Reverting in"),desktop_display.seconds);
        text(a,36,1240,1,TEXT,s);
        button(a,(Rect){28,1310,320,78},"Revert",D_DISPLAY_REVERT,!desktop_display.busy,false,0);
        button(a,(Rect){372,1310,320,78},"Keep change",D_DISPLAY_KEEP,!desktop_display.busy,false,0);
    }else if(desktop_display.notice[0])wrapped(a,36,1240,648,0,MUTED,desktop_display.notice,3);
}
#endif

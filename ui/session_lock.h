/* SPDX-License-Identifier: MIT */
/* The compositor owns the locked state. Only a successful PAM exchange may
 * issue unlock_and_destroy; closing a window, signal, crash or I/O error cannot. */
#ifndef MAINLINE_SESSION_LOCK_CLIENT_H
#define MAINLINE_SESSION_LOCK_CLIENT_H
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <pwd.h>

/* Kept until direction B replaces the banner placeholder. */
static __attribute__((unused)) void placeholder_card(App *a,Rect card,const char *title,const char *note,int close_action){
    desktop_settings_tile(a,(Rect){card.x+12,card.y+12,card.w-24,card.h-24},0,22,-1);
    desktop_settings_label(a,(Rect){card.x+32,card.y+20,card.w-120,30},DESKTOP_FONT_TITLE,1,TEXT,title);
    desktop_settings_label(a,(Rect){card.x+32,card.y+52,card.w-120,card.h-72},DESKTOP_FONT_SECONDARY,2,MUTED,note);
    Rect close={card.x+card.w-72,card.y+(card.h-44)/2,44,44};
    desktop_settings_tile(a,close,close_action,22,-1);
    icon(a,ICON_CLOSE,close.x+11,close.y+11,22,ORANGE);
    register_labeled_button(a,close,close_action,true,0,tr("Close"));
}


enum { LK_OPEN=76000, LK_SUBMIT, LK_BACK, LK_ERASE, LK_KEYBOARD, LK_SHIFT, LK_LANG, LK_SYMBOLS, LK_CHAR=77000 };
typedef struct {
    struct ext_session_lock_v1 *protocol;
    bool accepted,finished,opened,keyboard,shift,uk,symbols,prompt,echo,success,terminal,notice_error;
    bool ready_reported;
    int fd;
    pid_t pid;
    char secret[1024],message[1024],notice[1024];
    uint64_t retry_at;
    double down_y;
    bool dragging;
} SessionLock;
static SessionLock sl={.fd=-1,.pid=-1};
/* The agent is another process/mode. Share only the renderer and input;
 * the polkit session and the compositor lock are never interchangeable. */
static bool lock_agent_mode,lock_agent_select;
static char lock_agent_message[1024],lock_agent_identity[160];
static void (*lock_agent_submit)(void),(*lock_agent_cancel)(void),(*lock_agent_next)(void);
enum { LK_IDENTITY=76020 };


static void lock_damage_all(void){
    for(int n=0;n<MS_WL_SURFACES;n++)if(shell_wl.surfaces[n]&&(shell_wl.surfaces[n]->spec.role==SHELL_WL_SESSION_LOCK||lock_agent_mode))
        shell_wl_surface_damage(shell_wl.surfaces[n]);
}
static void lock_clear(void){explicit_bzero(sl.secret,sizeof(sl.secret));}
static void lock_child_close(void){
    if(sl.fd>=0){close(sl.fd);sl.fd=-1;}
    if(sl.pid>0){kill(sl.pid,SIGKILL);while(waitpid(sl.pid,NULL,0)<0&&errno==EINTR){}sl.pid=-1;}
    sl.prompt=sl.success=sl.terminal=false;
    lock_clear();
}
static void lock_failure(const char *message){
    lock_child_close();
    copy(sl.notice,sizeof(sl.notice),message);
    sl.notice_error=true;
    sl.retry_at=milliseconds()+1000;
    lock_damage_all();
}
static bool lock_auth_begin(void){
    if(sl.pid>0||milliseconds()<sl.retry_at)return false;
    char path[PATH_MAX];
    ssize_t len=readlink("/proc/self/exe",path,sizeof(path)-1);
    if(len<=0||len>=(ssize_t)sizeof(path)-1){lock_failure("Authentication unavailable");return false;}
    path[len]=0;
    char *slash=strrchr(path,'/');
    if(!slash||(size_t)(slash-path)+sizeof("/mainline-shell-unlock")>sizeof(path)){
        lock_failure("Authentication unavailable");return false;
    }
    memcpy(slash,"/mainline-shell-unlock",sizeof("/mainline-shell-unlock"));
    int pair[2];
    if(socketpair(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC,0,pair)<0){lock_failure("Authentication unavailable");return false;}
    pid_t pid=fork();
    if(pid==0){
        close(pair[0]);
        if(pair[1]!=3){if(dup2(pair[1],3)<0)_exit(126);close(pair[1]);}
        else if(fcntl(3,F_SETFD,0)<0)_exit(126);
        int null=open("/dev/null",O_RDWR);
        if(null<0)_exit(126);
        for(int fd=0;fd<3;fd++)if(dup2(null,fd)<0)_exit(126);
        if(null>3)close(null);
        /* Do not inherit Wayland, logind or other live session descriptors. */
        if(close_range(4,~0U,0)<0)_exit(126);
        execl(path,path,(char*)NULL);
        _exit(127);
    }
    close(pair[1]);
    if(pid<0){close(pair[0]);lock_failure("Authentication unavailable");return false;}
    sl.fd=pair[0];sl.pid=pid;
    sl.prompt=sl.success=sl.terminal=false;sl.echo=false;
    copy(sl.message,sizeof(sl.message),"Enter password");
    if(fcntl(sl.fd,F_SETFL,O_NONBLOCK)<0){lock_failure("Authentication unavailable");return false;}
    lock_damage_all();return true;
}
static void session_lock_submit(void){
    if(!sl.prompt||sl.fd<0)return;
    char packet[sizeof(sl.secret)+1];
    size_t n=strlen(sl.secret);
    packet[0]='R';memcpy(packet+1,sl.secret,n);
    ssize_t sent=send(sl.fd,packet,n+1,MSG_NOSIGNAL);
    explicit_bzero(packet,sizeof(packet));lock_clear();
    sl.prompt=false;sl.notice[0]=0;
    if(sent!=(ssize_t)(n+1))lock_failure("Authentication unavailable");
    lock_damage_all();
}
static void lock_authenticated(void){
    if(!sl.accepted||!sl.protocol)return;
    ext_session_lock_v1_unlock_and_destroy(sl.protocol);sl.protocol=NULL;
    /* A lost connection before this roundtrip is not an unlock fallback. */
    if(wl_display_roundtrip(shell_wl.display)<0)fprintf(stderr,"mainline-shell: unlock acknowledgement lost\n");
    shell_wl.closed=true;
}
static void lock_auth_poll(void){
    if(sl.fd<0||sl.pid<=0)return;
    char packet[1025];
    for(;;){
        ssize_t n=recv(sl.fd,packet,sizeof(packet)-1,MSG_TRUNC|MSG_DONTWAIT);
        if(n<0&&(errno==EAGAIN||errno==EWOULDBLOCK||errno==EINTR))break;
        if(!n)break;
        if(n<0||n>1024||sl.terminal){lock_failure("Authentication unavailable");return;}
        packet[n]=0;
        if(packet[0]=='S'||packet[0]=='F'){
            if(n!=1){lock_failure("Authentication unavailable");return;}
            sl.terminal=true;sl.success=packet[0]=='S';sl.prompt=false;
        }else if(packet[0]=='P'||packet[0]=='Q'||packet[0]=='I'||packet[0]=='E'){
            char *valid=g_utf8_make_valid(packet+1,n-1);
            if(packet[0]=='P'||packet[0]=='Q'){
                lock_clear();sl.echo=packet[0]=='Q';sl.prompt=true;
                copy(sl.message,sizeof(sl.message),valid);
            }else {copy(sl.notice,sizeof(sl.notice),valid);sl.notice_error=packet[0]=='E';}
            g_free(valid);
        }else{lock_failure("Authentication unavailable");return;}
        lock_damage_all();
    }
    int status=0;
    pid_t exited=waitpid(sl.pid,&status,WNOHANG);
    if(exited==0)return;
    if(exited>0&&!sl.terminal){
        ssize_t tail=recv(sl.fd,packet,sizeof(packet),MSG_TRUNC|MSG_DONTWAIT);
        if(tail==1&&(packet[0]=='S'||packet[0]=='F')){sl.terminal=true;sl.success=packet[0]=='S';}
    }
    sl.pid=-1;close(sl.fd);sl.fd=-1;lock_clear();sl.prompt=false;
    if(exited>0&&WIFEXITED(status)&&WEXITSTATUS(status)==0&&sl.terminal&&sl.success){
        lock_authenticated();return;
    }
    sl.success=sl.terminal=false;sl.retry_at=milliseconds()+1000;
    copy(sl.notice,sizeof(sl.notice),"Authentication failed. Try again.");sl.notice_error=true;
    lock_damage_all();
}
static void lock_append(const char *text){
    if(lock_agent_select||!sl.prompt||!text||!*text||!g_utf8_validate(text,-1,NULL))return;
    for(const char *p=text;*p;p=g_utf8_next_char(p))if(g_unichar_iscntrl(g_utf8_get_char(p)))return;
    size_t n=strlen(sl.secret),m=strlen(text);
    if(n+m<sizeof(sl.secret)){memcpy(sl.secret+n,text,m+1);lock_damage_all();}
}
static void lock_erase(void){
    size_t n=strlen(sl.secret);
    if(n){char *p=g_utf8_find_prev_char(sl.secret,sl.secret+n);if(p)explicit_bzero(p,n-(size_t)(p-sl.secret));lock_damage_all();}
}
static void session_lock_open(void){
    if(!sl.accepted)return;
    sl.opened=true;
    if(sl.pid<=0)lock_auth_begin();
    lock_damage_all();
}
static void lock_cover(void){
    lock_child_close();sl.opened=false;sl.notice[0]=0;lock_damage_all();
}

/* Recovery's theme backdrop, sampled at the output's own resolution; no
 * desktop frame is captured. This also covers the margins of a wide output. */
static uint32_t lock_background(const App *a,int x,int y,int w,int h){
    if(!a->backdrop||!ui_theme->backdrop)return BG;
    ShellRasterSample col=layout_sample(x,0,NW,w,0,NW-1);
    ShellRasterSample row=layout_sample(y,0,NH,h,0,NH-1);
    const uint32_t *p=a->backdrop+(size_t)row.low*NW,*q=a->backdrop+(size_t)row.high*NW;
    return layout_lerp(layout_lerp(p[col.low],p[col.high],col.weight),layout_lerp(q[col.low],q[col.high],col.weight),row.weight);
}
static void lock_fill_strip(ShellWlSurface *s,App *a,Rect r,int x,int y){
    for(int j=0;j<nx(r.h);j++){
        uint32_t *p=a->pixels+(size_t)(nx(r.y)+j)*NW+nx(r.x);
        for(int i=0;i<nx(r.w);i++)p[i]=lock_background(a,nx(x)+i,nx(y)+j,nx(s->width),nx(s->height));
    }
}
static void lock_finish(ShellWlSurface *s,App *a,ShellWlBuffer *b,const ShellRasterGrid *grid){
    Rect r=s->layout.count?layout_raster_box(grid,s->layout.groups[0].destination):(Rect){0};
    for(int y=0;y<b->height;y++){
        uint32_t *p=b->pixels+(size_t)y*b->width;
        int left=y>=r.y&&y<r.y+r.h?CLAMP(r.x,0,b->width):b->width;
        int right=y>=r.y&&y<r.y+r.h?CLAMP(r.x+r.w,0,b->width):b->width;
        for(int x=0;x<left;x++)p[x]=lock_background(a,x,y,b->width,b->height);
        for(int x=right;x<b->width;x++)p[x]=lock_background(a,x,y,b->width,b->height);
    }
}
/* Shape the clock at the current canvas density rather than enlarge the
 * Recovery's 1.5x bitmap glyphs. All other controls use its native widgets. */
static void lock_large_text(App *a,Rect r,int size,uint32_t color,const char *label){
    if(r.w<=0||r.h<=0)return;
    cairo_surface_t *mask=cairo_image_surface_create(CAIRO_FORMAT_A8,nx(r.w),nx(r.h));
    cairo_t *cr=cairo_create(mask);PangoLayout *l=pango_cairo_create_layout(cr);
    PangoFontDescription *font=pango_font_description_new();
    pango_font_description_set_family(font,"Mainline Luma, Sans");
    pango_font_description_set_weight(font,PANGO_WEIGHT_LIGHT);
    pango_font_description_set_absolute_size(font,nx(size)*PANGO_SCALE);
    pango_layout_set_font_description(l,font);pango_layout_set_text(l,label,-1);
    int w,h;pango_layout_get_pixel_size(l,&w,&h);
    cairo_move_to(cr,(nx(r.w)-w)/2.0,(nx(r.h)-h)/2.0);
    cairo_set_source_rgba(cr,1,1,1,1);pango_cairo_show_layout(cr,l);cairo_surface_flush(mask);
    unsigned char *data=cairo_image_surface_get_data(mask);
    if(data){int stride=cairo_image_surface_get_stride(mask);
        for(int y=0;y<nx(r.h);y++)canvas_text_mask(a->pixels,canvas_bounds(a),nx(r.x),nx(r.y)+y,nx(r.w),1,data+(size_t)y*stride,color);}
    pango_font_description_free(font);g_object_unref(l);cairo_destroy(cr);cairo_surface_destroy(mask);
}
static void lock_label(App *a,Rect r,int font,uint32_t color,const char *label){
    raw_text(true);centered(a,r,font,color,label);raw_text(false);
}
static void lock_btn(App *a,Rect r,const char *label,int action,bool enabled,bool accent){
    button(a,r,label,action,enabled,accent,0);
    if(a->button_count>0)copy(a->accessible_labels[a->button_count-1],sizeof(a->accessible_labels[0]),tr(label));
}
static void lock_round(App *a,int x,int y,int radius,int cp,const char *name,int action,bool enabled){
    Rect r={x-radius,y-radius,2*radius,2*radius};
    if(cp>0)veil(a,r,radius,pressed(a,action)?ORANGE:PANEL2,235);
    else if(pressed(a,action))veil(a,r,radius,ORANGE,120);
    if(cp>0){char label[5];utf8_encode((uint32_t)cp,label);lock_large_text(a,r,MAX(14,radius),TEXT,label);}
    else if(action==LK_ERASE)icon(a,ICON_ERASE,x-radius/2,y-radius/2,radius,TEXT);
    else if(action==LK_KEYBOARD)icon(a,ICON_KEYBOARD,x-radius/2,y-radius/2,radius,TEXT);
    else lock_label(a,r,0,TEXT,name);
    register_labeled_button(a,r,action,enabled,0,name);
}
static void lock_keyboard_draw(App *a,Rect r,int y,int row_h){
    const char *rows[4];keyboard_layout_rows(rows,sl.symbols,sl.uk,false);
    for(int row=0;row<4;row++){
        int n=(int)g_utf8_strlen(rows[row],-1),gap=4;
        int w=(r.w-24-gap*(n-1))/MAX(n,1),x=r.x+(r.w-n*w-(n-1)*gap)/2;
        for(const char *p=rows[row];*p;p=g_utf8_next_char(p),x+=w+gap){
            uint32_t cp=g_utf8_get_char(p);if(sl.shift)cp=uppercase_cp(cp);
            char label[5];utf8_encode(cp,label);
            lock_btn(a,(Rect){x,y+row*row_h,w,row_h-5},label,LK_CHAR+(int)cp,sl.prompt,false);
        }
    }
    int w=(r.w-24)/6;
    int actions[]={LK_SHIFT,LK_LANG,LK_SYMBOLS,LK_CHAR+' ',LK_ERASE,LK_KEYBOARD};
    const char *labels[]={sl.shift?"ABC":"Shift",sl.uk?"UK":"EN",sl.symbols?"abc":"#+=","Space","Erase","123"};
    for(int i=0;i<6;i++)lock_btn(a,(Rect){r.x+12+i*w,y+4*row_h,w-3,row_h-5},labels[i],actions[i],sl.prompt,false);
}
static void lock_render(ShellWlSurface *s,App *a){
    bool compact=sl.opened&&!sl.keyboard&&!lock_agent_mode&&s->width>=s->height;
    int w=MIN(s->width,compact?440:660),h=MIN(s->height,MIN(compact?310:1450,canvas_units(NH)-32));
    int x=(s->width-w)/2,y=(s->height-h)/2;
    Rect r=shell_wl_surface_strip(s,x,y,w,h);
    if(!r.w||!r.h)return;
    lock_fill_strip(s,a,r,x,y);
    int cy=r.y,mid=r.x+w/2;
    if(compact)surface(a,r,24,PANEL,0);
    if(!sl.opened){
        char now[16],date[96];clock_text(a,now,sizeof(now),date,sizeof(date));
        int size=MIN(112,MIN(w/4,h/5)),top=cy+h/7;
        icon(a,ICON_LOCK,mid-20,top,40,TEXT);
        lock_large_text(a,(Rect){r.x,top+44,w,size+28},size,TEXT,now);
        lock_label(a,(Rect){r.x+8,top+size+76,w-16,38},0,TEXT,date);
        int yy=cy+h-100;
        vector_line(a,mid-16,yy+14,mid,yy,3,TEXT);vector_line(a,mid,yy,mid+16,yy+14,3,TEXT);
        Rect swipe={r.x+MAX(8,(w-280)/2),yy+28,MIN(280,w-16),52};
        lock_label(a,swipe,0,TEXT,tr("Swipe up to unlock"));
        register_labeled_button(a,swipe,LK_OPEN,true,0,tr("Swipe up to unlock"));
        return;
    }
    int margin=12, title=cy+(h>750?58:8);
    lock_label(a,(Rect){r.x+margin,title,w-2*margin,48},1,TEXT,tr(lock_agent_mode?"Authentication required":"Enter password"));
    if(lock_agent_mode){
        lock_label(a,(Rect){r.x+margin,title+48,w-2*margin,34},0,TEXT,lock_agent_message);
        title+=35;
        if(lock_agent_select)lock_btn(a,(Rect){r.x+margin,title+48,w-2*margin,42},lock_agent_identity,LK_IDENTITY,true,false);
        else lock_label(a,(Rect){r.x+margin,title+48,w-2*margin,34},0,MUTED,lock_agent_identity);
        title+=49;
    }
    lock_label(a,(Rect){r.x+margin,title+48,w-2*margin,34},0,MUTED,sl.message[0]?sl.message:tr("Enter password"));
    int dot_y=title+115;
    Rect field={r.x+margin,dot_y-27,w-2*margin,54};
    surface(a,field,27,PANEL2,0);
    if(sl.echo)lock_label(a,(Rect){r.x+margin,dot_y-16,w-2*margin,34},0,TEXT,sl.secret);
    else (void)secret_dots(a,sl.secret,mid,dot_y,MIN(22,MAX(8,(w-32)/16)),6,16,false);
    if(sl.notice[0])lock_label(a,(Rect){r.x+margin,dot_y+30,w-2*margin,34},0,sl.notice_error?RED:MUTED,tr(sl.notice));
    int bottom=cy+h-58, keypad=dot_y+75,available=bottom-keypad-8;
    if(compact){
        lock_btn(a,(Rect){r.x+margin,keypad,w-2*margin,38},"Keyboard",LK_KEYBOARD,sl.prompt,false);
    }else if(available<55){
        /* Small modes must not place keys over the submit button. */
    }else if(lock_agent_select){
        lock_label(a,(Rect){r.x+margin,keypad,w-2*margin,48},0,TEXT,tr("Select an account to authenticate"));
    }else if(sl.keyboard||h<420){
        int row_h=MAX(10,MIN(54,available/5));
        lock_keyboard_draw(a,r,keypad,row_h);
    }else{
        int pitch=MIN((w-32)/3,available/4),radius=MAX(8,pitch*42/100);
        int py=keypad+(available-4*pitch)/2+pitch/2;
        if(ui_theme->shadow_strength)for(int n=0;n<10;n++){
            int col=n<9?n%3:1,row=n<9?n/3:3;
            canvas_disc_shadow(a->pixels,canvas_bounds(a),nx(mid+(col-1)*pitch),nx(py+row*pitch),
                (float)radius*canvas_unit,PAD_SHADOW_SPREAD,PAD_SHADOW_DROP,ui_theme->shadow,ui_theme->shadow_strength/2);
        }
        for(int n=0;n<12;n++){
            int xx=mid+(n%3-1)*pitch,yy=py+n/3*pitch;
            if(n==9){lock_round(a,xx,yy,radius,0,"Keyboard",LK_KEYBOARD,sl.prompt);continue;}
            if(n==11){lock_round(a,xx,yy,radius,0,"Backspace",LK_ERASE,sl.prompt);continue;}
            int digit=n==10?0:n+1;char label[2]={(char)('0'+digit),0};
            lock_round(a,xx,yy,radius,'0'+digit,label,LK_CHAR+'0'+digit,sl.prompt);
        }
    }
    int half=(w-30)/2;
    lock_btn(a,(Rect){r.x+12,bottom,half,48},lock_agent_mode?"Cancel":"Back",LK_BACK,true,false);
    lock_btn(a,(Rect){r.x+18+half,bottom,half,48},lock_agent_mode?"Authenticate":"Unlock",LK_SUBMIT,sl.prompt||lock_agent_select,true);
}
static bool lock_action(ShellWlSurface *s,App *a,int action){
    (void)s;(void)a;
    if(action==LK_OPEN)session_lock_open();
    else if(action==LK_BACK){if(lock_agent_mode)lock_agent_cancel();else lock_cover();}
    else if(action==LK_SUBMIT){if(lock_agent_mode)lock_agent_submit();else session_lock_submit();}
    else if(action==LK_IDENTITY&&lock_agent_mode&&lock_agent_select)lock_agent_next();
    else if(action==LK_ERASE)lock_erase();
    else if(action==LK_KEYBOARD)sl.keyboard=!sl.keyboard;
    else if(action==LK_SHIFT)sl.shift=!sl.shift;
    else if(action==LK_LANG)sl.uk=!sl.uk;
    else if(action==LK_SYMBOLS)sl.symbols=!sl.symbols;
    else if(action>=LK_CHAR&&action<=LK_CHAR+0x10ffff){char text[5];utf8_encode((uint32_t)(action-LK_CHAR),text);lock_append(text);}
    else return false;
    lock_damage_all();return true;
}
static bool lock_key(ShellWlSurface *s,App *a,uint32_t key,xkb_keysym_t symbol,bool pressed){
    (void)a;
    if(!pressed)return true;
    if(!sl.opened){
        if(symbol==XKB_KEY_Tab||symbol==XKB_KEY_ISO_Left_Tab)return false;
        session_lock_open();return true;
    }
    if(symbol==XKB_KEY_Escape){if(lock_agent_mode)lock_agent_cancel();else lock_cover();return true;}
    if(symbol==XKB_KEY_Return||symbol==XKB_KEY_KP_Enter){
        if(s->focus>=0)return false;
        if(lock_agent_mode)lock_agent_submit();else session_lock_submit();return true;
    }
    if(symbol==XKB_KEY_BackSpace){lock_erase();return true;}
    if(symbol==XKB_KEY_Tab||symbol==XKB_KEY_ISO_Left_Tab||symbol==XKB_KEY_Left||symbol==XKB_KEY_Right||
       symbol==XKB_KEY_Up||symbol==XKB_KEY_Down)return false;
    if(s->focus>=0&&symbol==XKB_KEY_space)return false;
    char text[64]={0};
    if(shell_wl.keys&&xkb_state_key_get_utf8(shell_wl.keys,key+8,text,sizeof(text))>0){s->focus=-1;lock_append(text);}
    return true;
}
static bool lock_pointer(ShellWlSurface *s,App *a,ShellWlPointerEvent event,double x,double y,uint32_t button){
    (void)s;(void)a;(void)x;
    if(sl.opened|| (button&&button!=BTN_LEFT))return false;
    if(event==SHELL_WL_PRESS){sl.down_y=y;sl.dragging=true;}
    if(event==SHELL_WL_CANCEL||event==SHELL_WL_LEAVE)sl.dragging=false;
    if(event==SHELL_WL_RELEASE&&sl.dragging){
        sl.dragging=false;if(sl.down_y-y>32){session_lock_open();return true;}
    }
    return false;
}
static const ShellWlSurfaceOps lock_ops={.render=lock_render,.finish=lock_finish,.action=lock_action,.key=lock_key,.pointer=lock_pointer};
static void lock_accepted(void *data,struct ext_session_lock_v1 *lock){
    (void)data;(void)lock;
    if(prctl(PR_SET_DUMPABLE,0,0,0,0)){shell_wl.closed=true;return;}
    sl.accepted=true;
    const char *env=getenv("MAINLINE_LOCK_READY_FD");
    if(env){char *end=NULL;long fd=strtol(env,&end,10);
        if(end&&!*end&&fd>=3&&fd<=INT_MAX){char ready='L';ssize_t n=write((int)fd,&ready,1);(void)n;close((int)fd);}
        unsetenv("MAINLINE_LOCK_READY_FD");
    }
    sl.ready_reported=true;lock_damage_all();
}
static void lock_finished(void *data,struct ext_session_lock_v1 *lock){
    (void)data;
    if(sl.accepted){/* compositor ended the lock; never issue an unlock as a fallback */sl.finished=true;shell_wl.closed=true;}
    else{ext_session_lock_v1_destroy(lock);sl.protocol=NULL;sl.finished=true;shell_wl.closed=true;}
}
static const struct ext_session_lock_v1_listener lock_listener={.locked=lock_accepted,.finished=lock_finished};
static void lock_outputs(void){
    for(int i=0;i<MS_WL_SURFACES;i++){
        ShellWlSurface *s=shell_wl.surfaces[i];
        if(!s||s->spec.role!=SHELL_WL_SESSION_LOCK)continue;
        bool found=false;for(int n=0;n<MS_WL_OUTPUTS;n++)if(shell_wl.outputs[n].handle&&shell_wl.outputs[n].name==s->output_global)found=true;
        if(!found)shell_wl_surface_destroy(s);
    }
    for(int n=0;n<MS_WL_OUTPUTS;n++){
        const ShellWlOutput *o=&shell_wl.outputs[n];if(!o->handle||!o->connector[0])continue;
        bool found=false;for(int i=0;i<MS_WL_SURFACES;i++)if(shell_wl.surfaces[i]&&shell_wl.surfaces[i]->output_global==o->name)found=true;
        if(found)continue;
        ShellWlSurfaceSpec spec={.role=SHELL_WL_SESSION_LOCK,.lock=sl.protocol,.name="mainline-lock",
            .title="Session lock",.output=o->connector,.opaque=true,.ops=&lock_ops};
        if(!shell_wl_surface_create(&spec))fprintf(stderr,"mainline-shell: lock output unavailable\n");
    }
}
static bool lock_start(App *a,const char *argument){
    (void)a;(void)argument;
    struct rlimit zero={0,0};
    if(setrlimit(RLIMIT_CORE,&zero))return false;
    signal(SIGPIPE,SIG_IGN);
    if(!shell_wl.session_lock_manager)return false;
    sl.protocol=ext_session_lock_manager_v1_lock(shell_wl.session_lock_manager);
    if(!sl.protocol)return false;
    ext_session_lock_v1_add_listener(sl.protocol,&lock_listener,NULL);
    lock_outputs();
    return true;
}
static void lock_tick(App *a){
    (void)a;
    if(!sl.protocol||sl.finished)return;
    lock_outputs();lock_auth_poll();
    if(sl.opened&&!sl.prompt&&sl.pid<=0&&milliseconds()>=sl.retry_at&&!shell_wl.closed)lock_auth_begin();
}
static void lock_stop(App *a){
    (void)a;lock_child_close();
    /* The protocol requires disconnect (not destroy or unlock) if a locked
       client is shutting down without a successful conversation. */
    if(sl.protocol&&!sl.accepted&&!sl.finished)ext_session_lock_v1_destroy(sl.protocol);
    sl.protocol=NULL;
}
static const ShellWlMode lock_mode={"--lock",NULL,"secure session lock via ext-session-lock and PAM",lock_start,lock_tick,lock_stop,"Mainline Shell lock",SHELL_WL_BIND_SESSION_LOCK};
#endif

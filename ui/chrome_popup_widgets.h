/* SPDX-License-Identifier: MIT
 * The controls are drawn into one strip at the output's canvas density. Each
 * command has a stable identity across asynchronous service snapshots. */
typedef struct {
    int id,role,level;
    char command[32],value[512],description[256];
    Rect box;
} ChromeControl;
typedef struct {
    ShellWlSurface *surface;
    const char *kind,*title;
    ChromeControl controls[MS_WL_SURFACE_BUTTONS];
    int count,scroll,extent,drag;
    char query[256],confirm[24],feedback[320];
    bool search,closing;
    unsigned window_request_revision,window_snapshots;
    uint64_t motion_start;
    double opacity,motion_from;
} ChromePopup;
static ChromePopup cp;
static struct {App *app;Rect strip,view;int y;} sheet;

static GString *chrome_json_append(GString *out,const char *s){
    g_string_append_c(out,'"');
    for(const unsigned char *c=(const unsigned char *)s;*c;c++){
        if(*c=='"'||*c=='\\')g_string_append_c(out,'\\');
        if(*c<32)g_string_append_printf(out,"\\u%04x",*c);
        else g_string_append_c(out,*c);
    }
    return g_string_append_c(out,'"');
}

static void chrome_send_packet(const char *packet){
    if(chrome_ipc_fd>=0&&send(chrome_ipc_fd,packet,strlen(packet),MSG_NOSIGNAL|MSG_DONTWAIT)<0)
        copy(cp.feedback,sizeof(cp.feedback),tr("Session service unavailable"));
}
static void chrome_ipc_action(const char *action,const char *value){
    GString *msg=g_string_new("{\"op\":\"action\",\"action\":");
    chrome_json_append(msg,action);
    g_string_append(msg,",\"value\":");
    chrome_json_append(msg,value?value:"");
    chrome_send_packet(g_string_append_c(msg,'}')->str);
    g_string_free(msg,TRUE);
}
static bool chrome_kind(const char *kind){return cp.kind&&!strcmp(cp.kind,kind);}
static bool chrome_popup_shown(const char *kind){return chrome_kind(kind)&&!cp.closing;}
static ChromeControl *chrome_find_control(int id){
    for(int n=0;n<cp.count;n++)if(cp.controls[n].id==id)return &cp.controls[n];
    return NULL;
}
static ChromeControl *chrome_control(Rect box,const char *command,const char *value,int role,int level){
    if(cp.count==MS_WL_SURFACE_BUTTONS)return NULL;
    ChromeControl *c=&cp.controls[cp.count++];
    copy(c->command,sizeof(c->command),command);copy(c->value,sizeof(c->value),value);
    c->id=60000+(int)((g_str_hash(command)*33u+g_str_hash(value))&0x3fffffffu);
    c->description[0]=0;c->box=box;c->role=role;c->level=level;
    return c;
}
static void chrome_control_tile(Rect box,const char *label,const char *name,const char *detail,int glyph,int tint,
                                const char *command,const char *value,int role,int level,bool enabled){
    App *a=sheet.app;
    ChromeControl *c=chrome_control(box,command,value,role,level);
    if(!c)return;
    if(detail)copy(c->description,sizeof(c->description),detail);
    desktop_settings_tile(a,box,c->id,14,tint);
    int lead=12;
    if(glyph){
        uint32_t ink=enabled?ORANGE:MUTED;
        const char *asset=glyph==D_NOTIFICATIONS?"gtk-notifications":glyph==NOTICE_DND?"gtk-moon":NULL;
        if(!asset||!mainline_material_draw_named(a,asset,box.x+12,box.y+(box.h-23)/2,23,ink))
            icon(a,glyph==D_NOTIFICATIONS?ICON_INFO:glyph==NOTICE_DND?ICON_MUTE:glyph,box.x+12,box.y+(box.h-23)/2,23,ink);
        lead+=32;
    }
    Rect words={box.x+lead,box.y,MAX(1,box.w-lead-10),box.h};
    if(level>=0){
        char number[16];snprintf(number,sizeof(number),"%d%%",level);
        desktop_settings_label(a,(Rect){words.x,box.y+2,words.w-60,27},DESKTOP_FONT_BODY,1,TEXT,label);
        desktop_settings_label(a,(Rect){box.x+box.w-52,box.y+2,48,27},DESKTOP_FONT_BODY,1,TEXT,number);
        int x=box.x+18,y=box.y+box.h-17,w=box.w-36;
        rounded(a,(Rect){x,y,w,4},2,LINE);
        if(level>0)rounded(a,(Rect){x,y,MAX(1,w*level/100),4},2,ORANGE);
        rounded(a,(Rect){x+w*level/100-6,y-4,12,12},6,ORANGE);
    }else if(detail&&*detail){
        desktop_settings_label(a,(Rect){words.x,box.y+3,words.w,25},DESKTOP_FONT_BODY,1,TEXT,label);
        desktop_settings_label(a,(Rect){words.x,box.y+25,words.w,23},DESKTOP_FONT_SECONDARY,1,MUTED,detail);
    }else desktop_settings_label(a,words,DESKTOP_FONT_BODY,1,enabled?TEXT:MUTED,label);
    register_labeled_button(a,box,c->id,enabled,0,name);
}
static Rect chrome_next_row(int height){
    Rect box={sheet.view.x,sheet.y-cp.scroll,sheet.view.w,height};
    sheet.y+=height+6;
    return box;
}
static bool chrome_row_visible(Rect box){
    return box.y<sheet.view.y+sheet.view.h&&box.y+box.h>sheet.view.y;
}
static void chrome_row_named(const char *label,const char *name,const char *detail,int glyph,int tint,
                            const char *command,const char *value,int role,int level,bool enabled){
    Rect box=chrome_next_row(level>=0?56:detail&&*detail?52:40);
    if(chrome_row_visible(box))
        chrome_control_tile(box,label,name,detail,glyph,tint,command,value,role,level,enabled);
}
static void chrome_row(const char *label,const char *detail,int glyph,int tint,const char *cmd,const char *value,bool enabled){
    chrome_row_named(tr(label),tr(label),detail,glyph,tint,cmd,value,SHELL_WL_ROLE_BUTTON,-1,enabled);
}
static void chrome_link(const char *label,int glyph,const char *kind){
    chrome_row(label,NULL,glyph,3,"open",kind,true);
}
static void chrome_note(const char *text){
    Rect box=chrome_next_row(36);
    if(!chrome_row_visible(box))return;
    desktop_settings_label(sheet.app,box,DESKTOP_FONT_SECONDARY,2,MUTED,text);
    ChromeControl *c=chrome_control(box,"label",text,SHELL_WL_ROLE_LABEL,-1);
    if(c)register_labeled_button(sheet.app,box,c->id,false,0,text);
}
static void chrome_pair(const char *left,const char *left_cmd,const char *left_value,bool left_on,
                        const char *right,const char *right_cmd,const char *right_value,bool right_on){
    Rect box=chrome_next_row(40);
    if(!chrome_row_visible(box))return;
    int half=(box.w-6)/2;
    chrome_control_tile((Rect){box.x,box.y,half,box.h},tr(left),tr(left),NULL,0,3,left_cmd,left_value,SHELL_WL_ROLE_BUTTON,-1,left_on);
    chrome_control_tile((Rect){box.x+half+6,box.y,box.w-half-6,box.h},tr(right),tr(right),NULL,0,4,right_cmd,right_value,SHELL_WL_ROLE_BUTTON,-1,right_on);
}

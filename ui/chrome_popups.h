/* SPDX-License-Identifier: MIT
 * A popup exists only while open. Its protocol, input and accessible tree
 * belong to the output's renderer, just like its top bar and dock. */
#include "chrome_popup_widgets.h"
#include "chrome_overview.h"
#include "chrome_launcher.h"
#include "chrome_editor.h"
#include "chrome_bindings.h"
#include "chrome_quick.h"
#include "chrome_menus.h"

static const struct {
    const char *kind,*title; int width,height,glyph;bool bottom;
} chrome_sheets[]={
    {"quick","Quick settings",432,530,ICON_TUNE,false},{"wifi","Wi-Fi",432,474,ICON_WIFI,false},
    {"bluetooth","Bluetooth",432,474,ICON_BLUETOOTH,false},{"audio","Audio",432,460,ICON_SPEAKER,false},
    {"notifications","Notifications",460,608,D_NOTIFICATIONS,false},{"power","Power",400,450,A_POWER,false},
    {"home","Home",704,540,ICON_HOME,true},{"launcher","Applications",710,462,ICON_LAYERS,true},
    {"overview","Window overview",710,460,ICON_WINDOWS,true},
    {"updates","Updates",416,498,ICON_ROTATE,false},{"editor","Configure panel",620,630,ICON_TUNE,false},
    {"bindings","Keyboard shortcuts",650,658,ICON_KEYBOARD,false},{"desktop-menu","Desktop",310,536,ICON_HOME,false},
    {"desktop-item-menu","Desktop item",276,184,ICON_HOME,false},{"widgets-menu","Desktop widgets",310,440,ICON_OVERVIEW,false},
    {"panel-menu","Top panel",320,534,ICON_TUNE,false},{"dock-menu","Dock",310,410,ICON_LAYERS,false},
    {"window-menu","Window actions",276,182,ICON_WINDOWS,false}};
static int chrome_sheet_index(const char *kind){
    for(unsigned i=0;i<G_N_ELEMENTS(chrome_sheets);i++)if(!strcmp(kind,chrome_sheets[i].kind))return (int)i;
    return -1;
}
static void chrome_scroll(int step){
    cp.scroll=CLAMP(cp.scroll+step,0,cp.extent);shell_wl_surface_damage(cp.surface);
}
static void chrome_home_popup(App *a){
    static const char *const keys[]={"files","browser","terminal","player"};
    static const int tones[]={2,4,3,5};
    char time[32],date[128];
    clock_text(a,time,sizeof(time),date,sizeof(date));
    Rect clock=chrome_next_row(70);
    desktop_settings_tile(a,clock,0,16,3);
    desktop_settings_label(a,(Rect){clock.x+16,clock.y+3,clock.w-78,40},DESKTOP_FONT_CAPTION,1,TEXT,time);
    desktop_settings_label(a,(Rect){clock.x+16,clock.y+43,clock.w-78,22},DESKTOP_FONT_BODY,1,MUTED,date);
    Rect settings={clock.x+clock.w-51,clock.y+15,40,40};
    chrome_control_tile(settings,"",tr("Settings"),NULL,ICON_TUNE,-1,"launch","settings",SHELL_WL_ROLE_BUTTON,-1,true);

    chrome_row("Search applications",NULL,ICON_SEARCH,-1,"open","launcher",true);
    Rect heading=chrome_next_row(42);
    Rect edit={heading.x+heading.w-154,heading.y,154,heading.h};
    const char *edit_label=tr(desktop_state.edit_pins?"Done":"Edit favorites");
    desktop_settings_label(a,(Rect){heading.x,heading.y,heading.w-164,heading.h},DESKTOP_FONT_TITLE,1,TEXT,tr("Favorites"));
    chrome_control_tile(edit,edit_label,edit_label,NULL,ICON_TUNE,-1,"home-edit","",SHELL_WL_ROLE_BUTTON,-1,true);
    int columns=sheet.view.w>=540?4:2;
    for(unsigned i=0;i<HOME_PIN_COUNT;i+=(unsigned)columns){
        Rect row=chrome_next_row(54);
        int width=(row.w-8*(columns-1))/columns;
        for(int column=0;column<columns;column++){
            unsigned slot=i+(unsigned)column,app=desktop_state.pins[slot];
            Rect key={row.x+(width+8)*column,row.y,width,row.h};
            const char *label=tr(home_apps[app].label);
            char index[8];snprintf(index,sizeof(index),"%u",slot);
            int tone=desktop_state.selected_pin==slot+1?3:tones[app];
            chrome_control_tile(key,label,label,NULL,home_apps[app].icon,tone,
                                desktop_state.edit_pins?"home-move":"launch",
                                desktop_state.edit_pins?index:keys[app],SHELL_WL_ROLE_BUTTON,-1,true);
        }
    }
    native_home_draw_resources(a,chrome_next_row(HOME_RESOURCE_HEIGHT));
    bool recent=false;
    int count=0;
    for(int n=0;n<desktop_client.now.window_count&&count<2;n++){
        const DesktopClientWindow *window=&desktop_client.now.windows[n];
        if(strcmp(window->output,chrome.output)||!window->workspace_active||!window->title[0])continue;
        if(!recent){
            Rect row=chrome_next_row(32);
            desktop_settings_label(a,row,DESKTOP_FONT_TITLE,1,TEXT,tr("Continue"));
            recent=true;
        }
        char command[40];
        snprintf(command,sizeof(command),"%u %u",window->id,MAINLINE_DESKTOP_V1_WINDOW_ACTION_FOCUS);
        chrome_row_named(window->title,window->title,NULL,desktop_window_glyph(window->app_id),-1,
                         "window",command,SHELL_WL_ROLE_BUTTON,-1,true);
        count++;
    }
}
static void chrome_popup_render(ShellWlSurface *s,App *a){
    if(chrome_kind("overview")){chrome_overview_render(s,a);return;}
    int focus=s->focus>=0&&s->focus<s->button_count?s->buttons[s->focus].action:0;
    int pressed_id=s->pressed>=0&&s->pressed<s->button_count?s->buttons[s->pressed].action:0;
    int old_scroll=cp.scroll;
    /* One column never stretches beyond the canvas. The popup is negotiated in lp. */
    int w=MIN(s->width,CW),h=MIN(s->height,canvas_units(NH)-2*SHELL_WL_STRIP_GAP);
    sheet.strip=shell_wl_surface_strip(s,0,0,w,h);sheet.app=a;
    if(!sheet.strip.w)return;
    int y=sheet.strip.y;
    cp.count=0;
    int idx=chrome_sheet_index(cp.kind);
    bool context=g_str_has_suffix(cp.kind,"-menu")||chrome_kind("home");
    if(!context){
        icon(a,chrome_sheets[idx].glyph,16,y+15,24,ORANGE);
        desktop_settings_label(a,(Rect){52,y+4,w-(chrome_kind("quick")?200:124),46},DESKTOP_FONT_TITLE,1,TEXT,s->title);
    }
    if(chrome_kind("quick")){
        chrome_control_tile((Rect){w-146,y+7,40,36},"",tr("Power"),NULL,A_POWER,3,"open","power",SHELL_WL_ROLE_BUTTON,-1,true);
        chrome_control_tile((Rect){w-100,y+7,40,36},"",tr("Settings"),NULL,ICON_GEAR,4,"launch","settings",SHELL_WL_ROLE_BUTTON,-1,true);
    }
    if(chrome_kind("wifi")||chrome_kind("bluetooth")||chrome_kind("audio")){
        chrome_control_tile((Rect){w-100,y+7,40,36},"",tr("Quick settings"),NULL,ICON_BACK,3,"open","quick",SHELL_WL_ROLE_BUTTON,-1,true);
    }
    bool dismiss_outside=chrome_kind("launcher")||chrome_kind("quick")||chrome_kind("notifications");
    if(!context&&!dismiss_outside){
        chrome_control_tile((Rect){w-54,y+7,40,36},"",tr("Close"),NULL,ICON_CLOSE,1,"close","",SHELL_WL_ROLE_BUTTON,-1,true);
    }
    int start=context?8:54,frame=start+11;
    sheet.view=(Rect){12,y+start,w-24,h-frame-(cp.feedback[0]?34:0)};
    sheet.y=sheet.view.y;
    a->clip=sheet.view;a->clip_active=true;
    if(chrome_kind("quick"))chrome_quick();
    else if(chrome_kind("wifi"))chrome_wifi();
    else if(chrome_kind("bluetooth"))chrome_bluetooth();
    else if(chrome_kind("audio"))chrome_audio_sheet();
    else if(chrome_kind("notifications"))chrome_notice_sheet();
    else if(chrome_kind("home"))chrome_home_popup(a);
    else if(chrome_kind("launcher"))chrome_launcher_render();
    else if(chrome_kind("power"))chrome_power_sheet();
    else if(chrome_kind("editor"))chrome_editor_render();
    else if(chrome_kind("bindings"))chrome_bindings_render();
    else if(chrome_kind("updates"))chrome_updates_render();
    else chrome_menu_render();
    a->clip_active=false;
    int top=chrome.fullscreen?0:chrome.top_height+4;
    int bottom=chrome_dock_extent();
    int cap=MAX(1,MIN(chrome_sheets[idx].height,chrome.height-top-bottom-16));
    int want=CLAMP(sheet.y-sheet.view.y+frame+(cp.feedback[0]?34:0),MIN(context?60:118,cap),cap);
    if(s->spec.height!=want)shell_wl_surface_set_size(s,s->spec.width,want);
    cp.extent=MAX(0,sheet.y-sheet.view.y-sheet.view.h);
    cp.scroll=MIN(cp.scroll,cp.extent);
    if(cp.extent)scroll_indicator(a,(Rect){w-7,sheet.view.y,3,sheet.view.h},cp.scroll,cp.extent+sheet.view.h,ORANGE);
    if(cp.feedback[0])desktop_settings_label(a,(Rect){12,y+h-40,w-24,34},DESKTOP_FONT_SECONDARY,2,TEXT,cp.feedback);
    if(chrome_kind("launcher"))focus=chrome_launcher_restore_focus(focus);
    int next=-1,pressed_index=-1;
    for(int i=0;i<a->button_count;i++){
        int id=a->buttons[i].action;ChromeControl *c=chrome_find_control(id);
        if(id==focus)next=i;
        if(id==pressed_id)pressed_index=i;
        if(!focus&&c&&((chrome_kind("launcher")&&!strcmp(c->command,"search"))||
                        (chrome_kind("window-menu")&&!strcmp(c->command,"window")&&next<0)))next=i;
    }
    s->focus=next;s->pressed=pressed_index;
    if(old_scroll!=cp.scroll)s->dirty=true;
}
static void chrome_popup_finish(ShellWlSurface *s,App *a,ShellWlBuffer *b,const ShellRasterGrid *grid){
    shell_wl_surface_glass_body(s,b,grid,22);
    if(!chrome.motion_ms||a->animation==ANIM_OFF)cp.opacity=cp.closing?0.:1.;
    else{
        uint64_t now=milliseconds();
        if(!cp.motion_start)cp.motion_start=now;
        double delta=(double)(now-cp.motion_start)/chrome.motion_ms;
        cp.opacity=CLAMP(cp.motion_from+(cp.closing?-delta:delta),0.,1.);
    }
    if(cp.opacity>=1.)return;
    /* Wayland ARGB buffers contain premultiplied colour. Scale all four channels. */
    unsigned alpha=(unsigned)lround(256.*cp.opacity);
    for(size_t i=0;i<(size_t)b->width*b->height;i++){
        uint32_t pixel=b->pixels[i];
        uint32_t rb=(((pixel&0x00ff00ffu)*alpha)>>8)&0x00ff00ffu;
        uint32_t ag=(((pixel>>8&0x00ff00ffu)*alpha)&0xff00ff00u);
        b->pixels[i]=ag|rb;
    }
}
static bool chrome_popup_action(ShellWlSurface *s,App *a,int id){
    if(chrome_kind("overview"))return chrome_overview_action(s,a,id);
    ChromeControl *c=chrome_find_control(id);if(!c)return false;
    ChromeControl active=*c;const char *cmd=active.command,*v=active.value;
    if(!strcmp(cmd,"open")){
        if(!strcmp(v,"widgets-menu")){
            chrome_anchor_x=desktop_items.add_x;
            chrome_anchor_y=desktop_items.add_y;
        }
        chrome_popup_open(v);
    }
    else if(!strcmp(cmd,"desktop-add")||!strcmp(cmd,"desktop-remove")){
        desktop_item_change(cmd,v,desktop_items.add_x,desktop_items.add_y);
        chrome_popup_close();
    }else if(!strcmp(cmd,"desktop-place")){
        copy(desktop_items.moving,sizeof(desktop_items.moving),v);
        chrome_popup_close();
    }
    else if(!strcmp(cmd,"workspace-list"))cp.confirm[0]=cp.confirm[0]?0:'1';
    else if(!strcmp(cmd,"workspace")){
        desktop_client_select_workspace(chrome.output,(uint32_t)strtoul(v,NULL,10));chrome_popup_close();
    }
    else if(!strcmp(cmd,"close"))chrome_popup_close();
    else if(!strcmp(cmd,"search")||!strcmp(cmd,"filter"))cp.search=true;
    else if(!strcmp(cmd,"home-edit"))desktop_action(a,D_EDIT_PINS);
    else if(!strcmp(cmd,"home-move")){
        unsigned slot=(unsigned)strtoul(v,NULL,10);
        if(desktop_state.edit_pins&&slot<HOME_PIN_COUNT){
            desktop_action(a,D_PIN+(int)slot);
            desktop_prefs_save(a);
        }
    }
    else if(!strcmp(cmd,"launch")||!strcmp(cmd,"power")||!strcmp(cmd,"pin")||!strcmp(cmd,"unpin")||!strcmp(cmd,"system-update")){
        chrome_ipc_action(cmd,v);chrome_popup_close();
    }else if(!strcmp(cmd,"save-layout")||!strcmp(cmd,"update"))chrome_ipc_action(cmd,v);
    else if(!strcmp(cmd,"window")){
        unsigned window,action;
        if(sscanf(v,"%u %u",&window,&action)==2&&chrome_named_window(window))desktop_client_manage(window,action,chrome.output);
        chrome_popup_close();
    }else if(!strcmp(cmd,"group-close")){
        int builtin=chrome_builtin(v);
        for(int i=0;i<desktop_client.now.window_count;i++){
            const DesktopClientWindow *w=&desktop_client.now.windows[i];
            if(!strcmp(w->output,chrome.output)&&(builtin>=0?chrome_builtin(w->app_id)==builtin:!g_ascii_strcasecmp(w->app_id,v)))
                desktop_client_manage(w->id,MAINLINE_DESKTOP_V1_WINDOW_ACTION_CLOSE,chrome.output);
        }
        chrome_popup_close();
    }else if(!chrome_launcher_action(cmd,v)&&!chrome_editor_action(cmd,v)&&
             !chrome_bindings_action(cmd,v)&&!chrome_quick_action(cmd,v))return false;
    shell_wl_surface_damage(cp.surface);return true;
}
static int chrome_popup_role(ShellWlSurface *s,int index){
    if(chrome_kind("overview"))return chrome_overview_role(s,index);
    ChromeControl *c=chrome_find_control(s->buttons[index].action);return c?c->role:SHELL_WL_ROLE_BUTTON;
}
static const char *chrome_popup_description(ShellWlSurface *s,int id){
    (void)s;ChromeControl *c=chrome_find_control(id);return c?c->description:"";
}
static bool chrome_popup_selected(ShellWlSurface *s,int id){
    (void)s;ChromeControl *c=chrome_find_control(id);
    return c&&chrome_kind("launcher")&&chrome_launcher_selected(c->command,c->value);
}
static int chrome_popup_level(ShellWlSurface *s,int id){
    (void)s;ChromeControl *c=chrome_find_control(id);return c?c->level:0;
}
static bool chrome_popup_level_set(ShellWlSurface *s,int id,int value){
    ChromeControl *c=chrome_find_control(id);
    if(!c||strcmp(c->command,"level"))return false;
    c->level=CLAMP(value,0,100);
    if(!strcmp(c->value,"volume")||!strcmp(c->value,"brightness"))
        desktop_controls_level(shell_wl.app,!strcmp(c->value,"volume")?A_QS_VOLUME:A_QS_BRIGHTNESS,c->level,true);
    else{
        char request[600];snprintf(request,sizeof(request),"%s %d",c->value,c->level);controls_send(shell_wl.app,request);
    }
    shell_wl_surface_damage(s);return true;
}
static const char *chrome_popup_text(ShellWlSurface *s,int id){
    (void)s;ChromeControl *c=chrome_find_control(id);
    if(!c)return NULL;
    if(!strcmp(c->command,"search")||!strcmp(c->command,"filter"))return cp.query;
    if(chrome_kind("bindings")&&!strcmp(c->command,"kbd-field"))return chrome_bindings_text();
    return "";  /* Credentials are never exposed through the accessibility bridge. */
}
static bool chrome_popup_text_set(ShellWlSurface *s,int id,const char *value){
    ChromeControl *c=chrome_find_control(id);
    if(!c||!value||!g_utf8_validate(value,-1,NULL))return false;
    if(!strcmp(c->command,"kbd-field")&&chrome_kind("bindings"))return chrome_bindings_replace(value);
    char *dest;size_t size;
    if(!strcmp(c->command,"search")||!strcmp(c->command,"filter")){dest=cp.query;size=sizeof(cp.query);}
    else if(!strcmp(c->command,"secret")){dest=chrome_wifi_secret;size=sizeof(chrome_wifi_secret);}
    else return false;
    if(strlen(value)>=size)return false;
    copy(dest,size,value);if(dest==cp.query)cp.scroll=0;cp.search=true;shell_wl_surface_damage(s);return true;
}
static bool chrome_popup_pointer(ShellWlSurface *s,App *a,ShellWlPointerEvent ev,double x,double y,uint32_t button){
    if(chrome_kind("overview"))return chrome_overview_pointer(s,a,ev,x,y,button);
    if(ev==SHELL_WL_AXIS){chrome_scroll(x>0?70:-70);return true;}
    if(ev==SHELL_WL_CANCEL){cp.drag=0;return false;}
    int i=shell_wl_surface_hit(s,x,y);
    ChromeControl *c=i>=0&&s->buttons[i].enabled?chrome_find_control(s->buttons[i].action):NULL;
    if(ev==SHELL_WL_PRESS&&button==BTN_RIGHT&&c&&chrome_kind("launcher"))
        return chrome_launcher_context(c->command,c->value);
    if(ev==SHELL_WL_PRESS&&(button==0||button==BTN_LEFT)&&c&&c->level>=0)cp.drag=c->id;
    if(cp.drag&&ev==SHELL_WL_RELEASE){
        c=chrome_find_control(cp.drag);cp.drag=0;
        if(c)chrome_popup_level_set(s,c->id,(int)lround(100.*(x-c->box.x-18)/MAX(1,c->box.w-36)));
        return true;
    }
    return cp.drag!=0;
}
static bool chrome_popup_key(ShellWlSurface *s,App *a,uint32_t key,xkb_keysym_t sym,bool down){
    if(chrome_kind("overview")&&chrome_overview_key(s,a,key,sym,down))return true;
    if(!down)return false;
    if(chrome_kind("launcher")&&chrome_launcher_key(s,sym))return true;
    if(chrome_kind("bindings")&&chrome_bindings_key(sym))return true;
    if(sym==XKB_KEY_Escape){chrome_popup_close();return true;}
    if(sym==XKB_KEY_Page_Up||sym==XKB_KEY_Page_Down){chrome_scroll((sym==XKB_KEY_Page_Up?-1:1)*MAX(48,s->height-140));return true;}
    ChromeControl *c=s->focus>=0&&s->focus<s->button_count?chrome_find_control(s->buttons[s->focus].action):NULL;
    if(c&&c->level>=0&&(sym==XKB_KEY_Right||sym==XKB_KEY_Left))
        return chrome_popup_level_set(s,c->id,c->level+(sym==XKB_KEY_Right?5:-5));
    if(c&&chrome_kind("launcher")&&(sym==XKB_KEY_Menu||(sym==XKB_KEY_F10&&(a->hw_mods&HW_SHIFT))))
        return chrome_launcher_context(c->command,c->value);
    bool secret=chrome_kind("wifi")&&chrome_wifi_target[0];
    if(!secret&&!chrome_kind("launcher")&&!(chrome_kind("bluetooth")&&cp.search))return false;
    if(sym==XKB_KEY_Tab||sym==XKB_KEY_ISO_Left_Tab){cp.search=false;return false;}
    if((sym==XKB_KEY_Return||sym==XKB_KEY_KP_Enter)&&(cp.search||(c&&!strcmp(c->command,"search")))){
        if(secret)return chrome_quick_action("join",chrome_wifi_target);
        if(chrome_kind("launcher"))chrome_launcher_submit();
        return true;
    }
    if(a->hw_mods&(HW_CTRL|HW_ALT))return false;
    char *buf=secret?chrome_wifi_secret:cp.query;
    size_t size=secret?sizeof(chrome_wifi_secret):sizeof(cp.query);
    size_t len=strlen(buf);
    if(sym==XKB_KEY_BackSpace){
        char *prev=g_utf8_find_prev_char(buf,buf+len);if(prev)*prev=0;
    }else{
        gunichar ch=xkb_keysym_to_utf32(sym);
        if(!ch||!g_unichar_isprint(ch)||(!cp.search&&ch==' '))return false;
        char encoded[8];int bytes=g_unichar_to_utf8(ch,encoded);
        if(len+(size_t)bytes<size){memcpy(buf+len,encoded,(size_t)bytes);buf[len+bytes]=0;}
    }
    cp.search=true;if(!secret)cp.scroll=0;return true;
}
static void chrome_popup_reset(void);
static void chrome_popup_tick(ShellWlSurface *s,App *a){
    if(cp.closing&&(!chrome.motion_ms||a->animation==ANIM_OFF||milliseconds()-cp.motion_start>=chrome.motion_ms*cp.motion_from)){
        chrome_popup_reset();shell_wl_surface_destroy(s);return;
    }
    if(cp.closing||cp.opacity<1.)shell_wl_surface_damage(s);
    if(chrome_kind("overview"))chrome_overview_tick(s,a);
    else if(chrome_kind("window-menu")){
        if(chrome_named_window(chrome_context_window))cp.window_snapshots=0;
        else if(!desktop_client.proxy||desktop_client.revision-cp.window_request_revision>=cp.window_snapshots)
            chrome_popup_close();
    }
}
static void chrome_popup_reset(void){
    chrome_send_packet("{\"op\":\"popup-closed\"}");
    if(chrome_kind("overview"))chrome_overview_reset();
    if(chrome_kind("bindings"))chrome_bindings_close();
    if(chrome_kind("editor")&&editor.dirty){chrome_editor_preview(&editor.saved);editor.dirty=false;}
    chrome_clear_secret();chrome_audio.visible=false;launcher.pin[0]=0;
    if(shell_wl.app){shell_wl.app->screen=HOME;desktop_state.view=0;shell_wl.app->qs.visible=false;}
    memset(&cp,0,sizeof(cp));
}
static void chrome_popup_closed(ShellWlSurface *s,App *a){
    (void)a;if(cp.surface==s)chrome_popup_reset();
}
static const ShellWlSurfaceOps chrome_popup_ops={
    .render=chrome_popup_render,.finish=chrome_popup_finish,.action=chrome_popup_action,
    .pointer=chrome_popup_pointer,.key=chrome_popup_key,.tick=chrome_popup_tick,.closed=chrome_popup_closed,
    .accessible_role=chrome_popup_role,.accessible_text=chrome_popup_text,.set_text=chrome_popup_text_set,
    .get_level=chrome_popup_level,.set_level=chrome_popup_level_set,.description=chrome_popup_description,.selected=chrome_popup_selected};
static void chrome_popup_destroy(void){
    if(cp.surface){
        ShellWlSurface *old=cp.surface;chrome_popup_reset();shell_wl_surface_destroy(old);
    }
    chrome_dock_close();
}
static void chrome_popup_close(void){
    if(!cp.surface||!chrome.motion_ms||shell_wl.app->animation==ANIM_OFF){chrome_popup_destroy();return;}
    if(cp.closing)return;
    cp.closing=true;cp.motion_from=cp.opacity;cp.motion_start=milliseconds();
    shell_wl_surface_set_input(cp.surface,NULL,0);
    shell_wl_surface_set_keyboard(cp.surface,SHELL_WL_KEYBOARD_NONE);
    shell_wl_surface_damage(cp.surface);
}
static void chrome_popup_open(const char *kind){
    if(chrome_kind(kind)&&cp.closing&&!strstr(kind,"-menu")){
        if(chrome_kind("overview")){chrome_overview_reset();cp.surface->focus=-1;}
        cp.closing=false;cp.motion_from=cp.opacity;cp.motion_start=milliseconds();
        shell_wl_surface_set_input(cp.surface,NULL,-1);
        shell_wl_surface_set_keyboard(cp.surface,SHELL_WL_KEYBOARD_EXCLUSIVE);
        shell_wl_surface_damage(cp.surface);return;
    }
    if(!strcmp(kind,"dock")){
        if(cp.surface)chrome_popup_destroy();
        chrome_dock_open();return;
    }
    int i=chrome_sheet_index(kind);if(i<0)return;
    if(chrome_kind(kind)&&!strstr(kind,"-menu"))return;
    chrome_popup_destroy();
    cp.kind=chrome_sheets[i].kind;cp.title=chrome_sheets[i].title;
    cp.search=chrome_kind("launcher");
    App *a=shell_wl.app;a->screen=chrome_kind("wifi")?WIFI:chrome_kind("bluetooth")?BT_PAGE:HOME;
    a->qs.visible=chrome_kind("quick");desktop_state.view=chrome_kind("notifications")?4:0;
    if(chrome_kind("home")){desktop_state.edit_pins=false;desktop_state.selected_pin=0;}
    chrome_audio.visible=chrome_kind("audio");controls.read_at=0;
    char name[64],title[128];snprintf(name,sizeof(name),"mainline-%s",kind);copy(title,sizeof(title),tr(cp.title));
    if(chrome_kind("overview"))copy(title,sizeof(title),overview_string("Window overview","Огляд вікон"));
    if(chrome_kind("window-menu"))copy(title,sizeof(title),overview_string("Window actions","Дії з вікном"));
    if(chrome_kind("dock-menu"))for(int k=0;k<chrome.item_count;k++)if(!strcmp(chrome.items[k].key,chrome_context_key))
        snprintf(title,sizeof(title),"%s actions",chrome.items[k].name);
    int top=chrome.fullscreen?0:chrome.top_height+4;
    int bottom=chrome_dock_extent();
    int w=MAX(1,MIN(chrome_sheets[i].width,chrome.width-24)),h=MAX(1,MIN(chrome_sheets[i].height,chrome.height-top-bottom-16));
    bool power_anchor=chrome_kind("power")&&chrome_anchor_x>=0;
    bool anchored=(strstr(kind,"-menu")||power_anchor)&&chrome_anchor_x>=0;
    uint32_t anchor=anchored?SHELL_WL_ANCHOR_TOP|SHELL_WL_ANCHOR_LEFT:chrome_sheets[i].bottom?SHELL_WL_ANCHOR_BOTTOM:SHELL_WL_ANCHOR_TOP|SHELL_WL_ANCHOR_RIGHT;
    ShellWlSurfaceSpec spec={.role=SHELL_WL_LAYER,.name=name,.title=title,.output=chrome.output,
        .layer=SHELL_WL_LAYER_OVERLAY,.anchor=anchor,.exclusive_zone=-1,.width=w,.height=h,
        .keyboard=SHELL_WL_KEYBOARD_EXCLUSIVE,.ops=&chrome_popup_ops};
    if(anchored){
        spec.margin[0]=CLAMP(chrome_anchor_y,top+8,MAX(top+8,chrome.height-bottom-h-8));
        spec.margin[3]=CLAMP(chrome_anchor_x-(power_anchor?w/2:0),8,MAX(8,chrome.width-w-8));
    }else if(chrome_sheets[i].bottom)spec.margin[2]=bottom+8;
    else{spec.margin[0]=top+8;spec.margin[1]=8;}
    chrome_anchor_x=chrome_anchor_y=-1;
    cp.surface=shell_wl_surface_create(&spec);
    if(!cp.surface){chrome_popup_reset();return;}
    if(chrome_kind("window-menu")&&desktop_client.proxy&&!chrome_named_window(chrome_context_window)){
        /* The coordinator and the renderer use separate Wayland connections.
         * A freshly mapped window's Open packet can arrive before its state.
         * An older outstanding snapshot must finish before the fresh request. */
        cp.window_request_revision=desktop_client.revision;
        cp.window_snapshots=desktop_client.pending?2:1;
        desktop_client_changed(NULL,desktop_client.proxy);
    }
    if(chrome_kind("bindings"))chrome_bindings_begin();
    if(chrome_kind("editor")){editor.draft=editor.saved;editor.tab=editor.choice=0;editor.all=editor.dirty=false;}
    chrome_send_packet("{\"op\":\"popup-opened\"}");
}
static void chrome_ipc_tick(void){
    static bool initialized;
    App *a=shell_wl.app;
    if(!initialized){
        initialized=true;
        const char *value=g_getenv("MAINLINE_CHROME_FD");char *end=NULL;
        long fd=value?strtol(value,&end,10):-1;
        if(value&&end!=value&&!*end&&fd>=3&&fd<=INT_MAX){
            int type=0;socklen_t size=sizeof(type);
            if(!getsockopt((int)fd,SOL_SOCKET,SO_TYPE,&type,&size)&&type==SOCK_SEQPACKET){
                chrome_ipc_fd=(int)fd;fcntl(chrome_ipc_fd,F_SETFD,FD_CLOEXEC);
                controls_start(a,true);notices.session=true;
            }
        }
    }
    for(int n=0;chrome_ipc_fd>=0&&n<16;n++){
        static char buf[131072];static JsonToken tokens[4096];
        ssize_t got=recv(chrome_ipc_fd,buf,sizeof(buf)-1,MSG_DONTWAIT|MSG_TRUNC);
        if(got<0&&errno==EINTR)continue;
        if(got<0&&(errno==EAGAIN||errno==EWOULDBLOCK))break;
        if(got<=0){shell_wl.closed=true;break;}
        if((size_t)got>=sizeof(buf))continue;
        buf[got]=0;Json j;if(json_parse(&j,buf,tokens,G_N_ELEMENTS(tokens))<1)continue;
        char op[32];jstring(&j,0,"op",op,sizeof(op));
        if(!strcmp(op,"open")){
            char kind[32];jstring(&j,0,"kind",kind,sizeof(kind));
            if(chrome_kind(kind)&&!cp.closing&&json_bool(&j,json_get(&j,0,"toggle"),false))chrome_popup_close();
            else if(cp.closing||!chrome_kind(kind)||!strcmp(kind,"window-menu")){
                if(!strcmp(kind,"window-menu")){
                    chrome_context_window=(uint32_t)json_uint(&j,json_get(&j,0,"id"),0);
                    for(int i=0;i<desktop_client.now.output_count;i++){
                        const DesktopClientOutput *o=&desktop_client.now.outputs[i];if(strcmp(o->name,chrome.output))continue;
                        int x=json_get(&j,0,"x"),y=json_get(&j,0,"y");
                        if(x>=0&&y>=0){chrome_anchor_x=atoi(j.text+j.tokens[x].start)-o->x;chrome_anchor_y=atoi(j.text+j.tokens[y].start)-o->y;}break;
                    }
                }
                chrome_popup_open(kind);
            }
        }else if(!strcmp(op,"dismiss"))chrome_popup_close();
        else if(!strcmp(op,"profile"))chrome_editor_accept(&j);
        else if(!strcmp(op,"desktop-items"))desktop_items_accept(&j);
        else if(!strcmp(op,"bindings")&&chrome_kind("bindings"))chrome_bindings_accept(&j,json_get(&j,0,"config"));
        else if(!strcmp(op,"updates"))chrome_updates_accept(&j);
        else if(!strcmp(op,"apps-changed"))chrome_launcher_invalidate();
        else if(!strcmp(op,"error"))jstring(&j,0,"message",cp.feedback,sizeof(cp.feedback));
        shell_wl_surface_damage(cp.surface);
    }
    if(chrome_ipc_fd<0)return;
    controls_tick(a);notices_tick(a);
    static unsigned rev;
    if(rev!=desktop_client.revision){rev=desktop_client.revision;shell_wl_surface_damage(cp.surface);}
    if(a->dirty){a->dirty=false;shell_wl_surface_damage(chrome.top);shell_wl_surface_damage(cp.surface);}
}
static void chrome_popup_shutdown(void){
    chrome_popup_destroy();notices_disconnect();controls_stop();
    if(chrome_ipc_fd>=0){close(chrome_ipc_fd);chrome_ipc_fd=-1;}
}

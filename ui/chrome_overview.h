/* SPDX-License-Identifier: MIT
 * The compositor places live client buffers in the renderer's preview wells.
 * Slots are expressed in layer-local logical coordinates, independent of the
 * device density used for the surrounding Recovery tiles and Pango labels. */
#ifndef MAINLINE_CHROME_OVERVIEW_H
#define MAINLINE_CHROME_OVERVIEW_H

enum OverviewCommand {
    OV_ALL, OV_DISMISS, OV_FOCUS, OV_MINIMIZE, OV_MAXIMIZE, OV_CLOSE,
    OV_LEFT, OV_RIGHT, OV_UNSNAP, OV_WORKSPACES, OV_OUTPUTS, OV_WORKSPACE,
    OV_OUTPUT, OV_BACK, OV_PREVIOUS, OV_NEXT, OV_ACTIONS, OV_FEEDBACK
};

typedef struct {
    enum OverviewCommand command;
    uint32_t window;
    char target[64];
} OverviewControl;

static struct {
    struct mainline_overview_view_v1 *view;
    struct wl_callback *snap_reply;
    ShellWlSurface *surface;
    OverviewControl controls[MS_WL_SURFACE_BUTTONS], focus_after;
    int count, first, page_size, windows;
    enum OverviewCommand menu;
    uint32_t menu_window;
    unsigned revision;
    bool all, restore_focus, rejected;
} chrome_overview;

static void chrome_overview_reset(void){
    if(chrome_overview.view)mainline_overview_view_v1_destroy(chrome_overview.view);
    if(chrome_overview.snap_reply)wl_callback_destroy(chrome_overview.snap_reply);
    memset(&chrome_overview,0,sizeof(chrome_overview));
}

static const DesktopClientWindow *overview_find_window(uint32_t id){
    const DesktopClientSnapshot *now=&desktop_client.now;
    for(int i=0;i<now->window_count;i++)
        if(now->windows[i].id==id)return &now->windows[i];
    return NULL;
}

static const char *overview_string(const char *en,const char *uk){
    return ui_language==1?uk:tr(en);
}

/* Keep the Wayland window id, not an index into an asynchronously refreshed snapshot. */
static int overview_control(App *a,Rect box,enum OverviewCommand command,uint32_t id,
                            const char *target,const char *name,bool enabled){
    if(chrome_overview.count>=(int)G_N_ELEMENTS(chrome_overview.controls))return 0;
    int action=58000+chrome_overview.count;
    OverviewControl *item=&chrome_overview.controls[chrome_overview.count++];
    *item=(OverviewControl){.command=command,.window=id};
    if(target)copy(item->target,sizeof(item->target),target);
    register_labeled_button(a,box,action,enabled,0,name);
    return action;
}

static OverviewControl *overview_from_action(int action){
    int index=action-58000;
    return index>=0&&index<chrome_overview.count?&chrome_overview.controls[index]:NULL;
}

static void overview_button(App *a,Rect box,enum OverviewCommand command,uint32_t id,const char *target,
                            const char *name,const char *label,int glyph,int tone){
    int action=overview_control(a,box,command,id,target,name,true);
    desktop_settings_tile(a,box,action,MIN(12,box.h/2),tone);
    if(glyph){
        int size=MIN(18,MIN(box.h,box.w)-4);
        if(size>0){
            int x=box.x+(box.w-size)/2,y=box.y+(box.h-size)/2;
            if(glyph<0){
                if(!mainline_material_draw_named(a,"minus",x,y,size,TEXT))
                    rounded(a,(Rect){x+2,y+size/2-1,size-4,2},1,TEXT);
            }else icon(a,glyph,x,y,size,TEXT);
        }
    }else{
        chrome_label(a,(Rect){box.x+4,box.y,MAX(1,box.w-8),box.h},DESKTOP_FONT_BODY,TEXT,label);
    }
}

static bool overview_hidden(const DesktopClientWindow *w){
    return (w->state&MAINLINE_DESKTOP_V1_WINDOW_STATE_MINIMIZED)!=0;
}
static bool overview_can_snap(const DesktopClientWindow *w){
    return desktop_client.version>=4&&w->workspace_active&&!overview_hidden(w);
}

static void overview_window_name(char *name,size_t length,enum OverviewCommand cmd,
                                 const DesktopClientWindow *w,bool menu){
    bool maximized=(w->state&MAINLINE_DESKTOP_V1_WINDOW_STATE_MAXIMIZED)!=0;
    const char *verb;
    switch(cmd){
        case OV_FOCUS: verb=menu?overview_string("Activate","Активувати"):
            overview_hidden(w)?overview_string("Restore","Відновити"):overview_string("Focus","Перейти до");break;
        case OV_CLOSE:verb=overview_string("Close","Закрити");break;
        case OV_MINIMIZE:verb=overview_string("Minimize","Згорнути");break;
        case OV_MAXIMIZE:verb=maximized?overview_string(menu?"Restore size":"Restore size of","Відновити розмір"):
            overview_string("Maximize","Розгорнути");break;
        case OV_LEFT:verb=overview_string("Snap left","Прикріпити ліворуч");break;
        case OV_RIGHT:verb=overview_string("Snap right","Прикріпити праворуч");break;
        case OV_UNSNAP:verb=overview_string("Restore floating size of","Повернути вільний розмір");break;
        default:verb="";break;
    }
    if(menu)copy(name,length,verb);
    else snprintf(name,length,ui_language==1?"%s «%s»":"%s %s",verb,w->title);
}

static int overview_window_actions(const DesktopClientWindow *w,enum OverviewCommand actions[8]){
    int n=0;
    actions[n++]=OV_FOCUS;
    if(!overview_hidden(w)){
        actions[n++]=OV_MINIMIZE;
        if(!(w->state&MAINLINE_DESKTOP_V1_WINDOW_STATE_FULLSCREEN))actions[n++]=OV_MAXIMIZE;
    }
    actions[n++]=OV_CLOSE;
    if(overview_can_snap(w)){
        actions[n++]=OV_LEFT;actions[n++]=OV_RIGHT;
        if(w->state&(MAINLINE_DESKTOP_V1_WINDOW_STATE_SNAP_LEFT|MAINLINE_DESKTOP_V1_WINDOW_STATE_SNAP_RIGHT))
            actions[n++]=OV_UNSNAP;
    }
    return n;
}

static void overview_card(App *a,Rect card,int origin_x,int origin_y,const DesktopClientWindow *w){
    bool active=(w->state&MAINLINE_DESKTOP_V1_WINDOW_STATE_FOCUSED)!=0;
    desktop_settings_tile(a,card,0,17,active?0:3);
    enum OverviewCommand actions[8];
    int n=overview_window_actions(w,actions);
    char name[384],detail[160];
    overview_window_name(name,sizeof(name),OV_FOCUS,w,false);
    overview_control(a,card,OV_FOCUS,w->id,NULL,name,true);
    int end=card.x+card.w-7,top=card.y+6;
    for(int i=1;i<n;i++){
        enum OverviewCommand cmd=actions[i];
        if(cmd!=OV_MINIMIZE&&cmd!=OV_MAXIMIZE&&cmd!=OV_CLOSE)continue;
        end-=28;
        overview_window_name(name,sizeof(name),cmd,w,false);
        int glyph=cmd==OV_CLOSE?ICON_CLOSE:cmd==OV_MAXIMIZE?ICON_EXPAND:-1;
        overview_button(a,(Rect){end,top,26,26},cmd,w->id,NULL,name,NULL,glyph,cmd==OV_CLOSE?5:-1);
        end-=2;
    }
    Rect title={card.x+10,top,MAX(1,end-card.x-12),26};
    raw_text(true);desktop_settings_label(a,title,DESKTOP_FONT_BODY,1,TEXT,w->title);raw_text(false);
    int x=card.x+7,foot=card.y+card.h-34;
    Rect well={x,top+31,MAX(1,card.w-14),MIN(120,MAX(1,foot-top-34))};
    rounded(a,well,9,PANEL);
    if(chrome_overview.view){
        mainline_overview_view_v1_set_slot(chrome_overview.view,w->id,
            well.x-origin_x,well.y-origin_y,well.w,well.h);
    }else icon(a,ICON_WINDOWS,well.x+well.w/2-12,well.y+well.h/2-12,24,MUTED);
    end=card.x+card.w-7;
    for(int i=n-1;i>=0;i--){
        enum OverviewCommand cmd=actions[i];
        if(cmd!=OV_LEFT&&cmd!=OV_RIGHT&&cmd!=OV_UNSNAP)continue;
        end-=26;
        int glyph=cmd==OV_LEFT?ICON_BACK:cmd==OV_RIGHT?ICON_CHEVRON:ICON_WINDOWS;
        overview_window_name(name,sizeof(name),cmd,w,false);
        overview_button(a,(Rect){end,foot,24,24},cmd,w->id,NULL,name,NULL,glyph,-1);
        end-=2;
    }
    if(desktop_client.now.output_count>1){
        end-=26;
        overview_button(a,(Rect){end,foot,24,24},OV_OUTPUTS,w->id,NULL,
            overview_string("Move to display","Перенести на екран"),NULL,ICON_DISPLAY,-1);
        end-=2;
    }
    if(desktop_client.version>=3){
        end-=26;
        overview_button(a,(Rect){end,foot,24,24},OV_WORKSPACES,w->id,NULL,
            overview_string("Move to workspace","Перенести на робочий стіл"),NULL,ICON_OVERVIEW,-1);
    }
    snprintf(detail,sizeof(detail),"%s%s%s %u%s%s",chrome_overview.all?w->output:"",
             chrome_overview.all?" · ":"",overview_string("Workspace","Робочий стіл"),w->workspace,
             overview_hidden(w)?" · ":"",overview_hidden(w)?overview_string("Minimized","Згорнуто"):"");
    desktop_settings_label(a,(Rect){x+2,foot,MAX(1,end-x-4),24},DESKTOP_FONT_SECONDARY,1,MUTED,detail);
}

static void overview_menu(App *a,Rect body,const DesktopClientWindow *w){
    int y=body.y+53;
    enum OverviewCommand actions[8];
    int n=overview_window_actions(w,actions);
    if(chrome_overview.menu==OV_ACTIONS){
        for(int i=0;i<n;i++){
            char label[112];
            overview_window_name(label,sizeof(label),actions[i],w,true);
            overview_button(a,(Rect){body.x+12,y,body.w-24,32},actions[i],w->id,NULL,label,label,0,-1);
            y+=37;
        }
    }else if(chrome_overview.menu==OV_OUTPUTS){
        for(int i=0;i<desktop_client.now.output_count;i++){
            const DesktopClientOutput *out=&desktop_client.now.outputs[i];
            if(!out->active||!strcmp(out->name,w->output))continue;
            overview_button(a,(Rect){body.x+12,y,body.w-24,32},OV_OUTPUT,w->id,out->name,out->name,out->name,0,-1);
            y+=37;
        }
    }else{
        for(int i=0;i<desktop_client.now.workspace_count;i++){
            const DesktopClientWorkspace *ws=&desktop_client.now.workspaces[i];
            if(strcmp(ws->output,w->output)||ws->number==w->workspace)continue;
            char number[24],label[64];
            snprintf(number,sizeof(number),"%u",ws->number);
            snprintf(label,sizeof(label),"%s %u",overview_string("Workspace","Робочий стіл"),ws->number);
            /* The compositor can provide more destinations than fit in one column. */
            int columns=MAX(1,(body.w-24)/136);
            int k=y-body.y-53;
            Rect box={body.x+12+(k%columns)*((body.w-24)/columns),body.y+53+(k/columns)*37,(body.w-24)/columns-3,32};
            overview_button(a,box,OV_WORKSPACE,w->id,number,label,label,0,-1);
            y++;
        }
    }
}

static void chrome_overview_render(ShellWlSurface *s,App *a){
    int width=s->width,height=s->height;
    if(width<100||height<48)return;
    bool fresh=chrome_overview.surface!=s;
    chrome_overview.surface=s;
    if(shell_wl.overview&&!chrome_overview.view)
        chrome_overview.view=mainline_overview_v1_get_view(shell_wl.overview,s->surface);
    OverviewControl prior={.command=OV_ALL};
    if(chrome_overview.restore_focus)prior=chrome_overview.focus_after;
    else if(s->focus>=0&&s->focus<s->button_count){
        OverviewControl *previous=overview_from_action(s->buttons[s->focus].action);
        if(previous)prior=*previous;
    }
    bool preserve=fresh||s->focus>=0||chrome_overview.restore_focus;
    chrome_overview.restore_focus=false;
    chrome_overview.count=0;
    const DesktopClientWindow *menu_win=overview_find_window(chrome_overview.menu_window);
    bool menu=chrome_overview.menu&&menu_win;
    if(!menu)chrome_overview.menu=0;
    const char *all=overview_string("All displays","Усі екрани"),*back=overview_string("Back","Назад");
    int tools_w=MIN(177,width-20);
    Rect tools=shell_wl_surface_strip(s,width-tools_w,0,tools_w,50);
    Rect title=shell_wl_surface_strip(s,0,0,MIN(CW,width-tools_w),50);
    if(!tools.w||!title.w)return;
    Rect toggle={tools.x+8,tools.y+10,MAX(1,tools_w-63),32},close={tools.x+tools_w-46,tools.y+10,34,32};
    icon(a,ICON_WINDOWS,title.x+13,title.y+15,21,ORANGE);
    desktop_settings_label(a,(Rect){title.x+42,title.y+6,MAX(1,title.w-48),40},
        DESKTOP_FONT_TITLE,1,TEXT,menu?menu_win->title:overview_string("Windows","Вікна"));
    if(menu)overview_button(a,toggle,OV_BACK,menu_win->id,NULL,back,back,0,-1);
    else overview_button(a,toggle,OV_ALL,0,NULL,all,all,0,chrome_overview.all?0:-1);
    overview_button(a,close,OV_DISMISS,0,NULL,overview_string("Close","Закрити"),NULL,ICON_CLOSE,-1);
    if(menu){
        int w=MIN(600,width);
        Rect area=shell_wl_surface_strip(s,(width-w)/2,50,w,MAX(1,height-50));
        if(area.w)overview_menu(a,(Rect){area.x,area.y-50,area.w,area.h+50},menu_win);
    }else{
        const DesktopClientWindow *windows[DESKTOP_CLIENT_WINDOWS];
        int count=0;
        for(int i=0;i<desktop_client.now.window_count;i++){
            const DesktopClientWindow *win=&desktop_client.now.windows[i];
            if(chrome_overview.all||!win->output[0]||!strcmp(win->output,s->output_name))windows[count++]=win;
        }
        int cols=width>=840&&count>=3?3:width>=510?2:1;
        int usable=height-63-(chrome_overview.rejected?26:0);
        int rows=MAX(1,usable/180);
        bool paginate=count>rows*cols;
        if(paginate)rows=MAX(1,(usable-34)/180);
        chrome_overview.page_size=rows*cols;
        chrome_overview.windows=count;
        int last_page=count?(count-1)/chrome_overview.page_size:0;
        int page=CLAMP(chrome_overview.first/chrome_overview.page_size,0,last_page);
        chrome_overview.first=page*chrome_overview.page_size;
        int card_width=(width-24-(cols-1)*10)/cols;
        int card_height=MIN(207,MAX(1,(usable-(paginate?34:0)-(rows-1)*8)/rows));
        for(int j=0;j<chrome_overview.page_size&&j+chrome_overview.first<count;j++){
            int x=12+(j%cols)*(card_width+10),y=51+(j/cols)*(card_height+8);
            Rect strip=shell_wl_surface_strip(s,x-4,y-4,card_width+8,card_height+8);
            if(strip.w){
                Rect card={strip.x+4,strip.y+4,card_width,card_height};
                overview_card(a,card,card.x-x,card.y-y,windows[j+chrome_overview.first]);
            }
        }
        if(!count){
            Rect empty=shell_wl_surface_strip(s,12,62,MIN(CW,width-24),38);
            if(empty.w)desktop_settings_label(a,empty,DESKTOP_FONT_BODY,1,MUTED,overview_string("No open windows","Немає відкритих вікон"));
        }
        if(paginate){
            Rect nav=shell_wl_surface_strip(s,(width-100)/2,height-38,100,28);
            if(page)overview_button(a,(Rect){nav.x+5,nav.y,38,28},OV_PREVIOUS,0,NULL,tr("Previous"),NULL,ICON_BACK,-1);
            if(page<last_page)overview_button(a,(Rect){nav.x+56,nav.y,38,28},OV_NEXT,0,NULL,tr("Next"),NULL,ICON_CHEVRON,-1);
        }
        if(chrome_overview.rejected){
            const char *feedback=overview_string("This window could not fit in that half of the display.","Це вікно не помістилося в цій половині екрана.");
            Rect status=shell_wl_surface_strip(s,12,height-(paginate?65:34),MIN(CW,width-24),27);
            desktop_settings_label(a,status,DESKTOP_FONT_SECONDARY,1,TEXT,feedback);
            overview_control(a,status,OV_FEEDBACK,0,NULL,feedback,false);
        }
    }
    if(chrome_overview.view)mainline_overview_view_v1_commit(chrome_overview.view);
    if(preserve){
        int match=0;
        for(int i=0;i<chrome_overview.count;i++){
            const OverviewControl *candidate=&chrome_overview.controls[i];
            if(candidate->window!=prior.window)continue;
            if(candidate->command==OV_FOCUS)match=i;
            if(candidate->command==prior.command&&!strcmp(candidate->target,prior.target)){match=i;break;}
        }
        s->focus=match;
    }
    chrome_overview.revision=desktop_client.revision;
}

static void overview_set_menu(ShellWlSurface *s,enum OverviewCommand menu,uint32_t window){
    chrome_overview.menu=menu;chrome_overview.menu_window=window;
    chrome_overview.focus_after=(OverviewControl){.window=window,.command=OV_FOCUS};
    chrome_overview.restore_focus=true;
    shell_wl_surface_damage(s);
}

static void overview_snap_done(void *data,struct wl_callback *reply,uint32_t serial){
    (void)data;(void)serial;
    wl_callback_destroy(reply);chrome_overview.snap_reply=NULL;
    chrome_overview.rejected=!desktop_client.last_success;
    shell_wl_surface_damage(chrome_overview.surface);
}
static const struct wl_callback_listener overview_snap_listener={.done=overview_snap_done};

static bool chrome_overview_action(ShellWlSurface *s,App *a,int action){
    (void)a;
    OverviewControl *item=overview_from_action(action);
    if(!item)return false;
    uint32_t id=item->window;
    if(id&&!overview_find_window(id))return true;
    enum OverviewCommand cmd=item->command;
    chrome_overview.rejected=false;
    switch(cmd){
        case OV_ALL:chrome_overview.all=!chrome_overview.all;chrome_overview.first=0;break;
        case OV_DISMISS:chrome_popup_close();return true;
        case OV_BACK:overview_set_menu(s,0,id);break;
        case OV_PREVIOUS:chrome_overview.first-=chrome_overview.page_size;break;
        case OV_NEXT:chrome_overview.first+=chrome_overview.page_size;break;
        case OV_WORKSPACES:case OV_OUTPUTS:overview_set_menu(s,cmd,id);break;
        case OV_WORKSPACE:
            if(desktop_client.proxy)
                mainline_desktop_v1_move_to_workspace(desktop_client.proxy,id,(uint32_t)strtoul(item->target,NULL,10));
            overview_set_menu(s,0,id);break;
        case OV_OUTPUT:
            desktop_client_manage(id,MAINLINE_DESKTOP_V1_WINDOW_ACTION_MOVE_TO_OUTPUT,item->target);
            overview_set_menu(s,0,id);break;
        case OV_FOCUS:
            chrome_popup_close();desktop_client_manage(id,MAINLINE_DESKTOP_V1_WINDOW_ACTION_FOCUS,NULL);return true;
        case OV_MINIMIZE:case OV_MAXIMIZE:case OV_CLOSE:case OV_LEFT:case OV_RIGHT:case OV_UNSNAP:{
            static const uint32_t commands[]={
                [OV_MINIMIZE]=MAINLINE_DESKTOP_V1_WINDOW_ACTION_MINIMIZE,
                [OV_MAXIMIZE]=MAINLINE_DESKTOP_V1_WINDOW_ACTION_MAXIMIZE,
                [OV_CLOSE]=MAINLINE_DESKTOP_V1_WINDOW_ACTION_CLOSE,
                [OV_LEFT]=MAINLINE_DESKTOP_V1_WINDOW_ACTION_SNAP_LEFT,
                [OV_RIGHT]=MAINLINE_DESKTOP_V1_WINDOW_ACTION_SNAP_RIGHT,
                [OV_UNSNAP]=MAINLINE_DESKTOP_V1_WINDOW_ACTION_UNSNAP
            };
            if(chrome_overview.menu)overview_set_menu(s,0,id);
            chrome_overview.focus_after=(OverviewControl){.window=id,.command=cmd};
            chrome_overview.restore_focus=true;
            desktop_client_manage(id,commands[cmd],NULL);
            if(cmd==OV_LEFT||cmd==OV_RIGHT){
                if(chrome_overview.snap_reply)wl_callback_destroy(chrome_overview.snap_reply);
                chrome_overview.snap_reply=wl_display_sync(shell_wl.display);
                if(chrome_overview.snap_reply)wl_callback_add_listener(chrome_overview.snap_reply,&overview_snap_listener,NULL);
            }
            break;
        }
        default:return false;
    }
    shell_wl_surface_damage(s);
    return true;
}

static int chrome_overview_role(ShellWlSurface *s,int index){
    OverviewControl *item=overview_from_action(s->buttons[index].action);
    if(!item)return SHELL_WL_ROLE_BUTTON;
    if(item->command==OV_ALL)return chrome_overview.all?SHELL_WL_ROLE_TOGGLE_ON:SHELL_WL_ROLE_TOGGLE;
    if(item->command==OV_FEEDBACK)return SHELL_WL_ROLE_LABEL;
    return chrome_overview.menu&&item->window&&item->command!=OV_BACK?SHELL_WL_ROLE_MENU_ITEM:SHELL_WL_ROLE_BUTTON;
}

static bool chrome_overview_pointer(ShellWlSurface *s,App *a,ShellWlPointerEvent event,double x,double y,uint32_t button){
    (void)a;
    if(event==SHELL_WL_AXIS&&!chrome_overview.menu&&x!=0&&chrome_overview.windows>chrome_overview.page_size){
        chrome_overview.first+=x>0?chrome_overview.page_size:-chrome_overview.page_size;
        shell_wl_surface_damage(s);return true;
    }
    if(event==SHELL_WL_PRESS&&button==BTN_RIGHT&&!chrome_overview.menu){
        int hit=shell_wl_surface_hit(s,x,y);
        OverviewControl *item=hit>=0?overview_from_action(s->buttons[hit].action):NULL;
        if(item&&item->window){overview_set_menu(s,OV_ACTIONS,item->window);return true;}
    }
    return false;
}

static bool chrome_overview_key(ShellWlSurface *s,App *a,uint32_t key,xkb_keysym_t symbol,bool pressed){
    (void)key;
    if(!pressed)return false;
    if(chrome_overview.menu&&symbol==XKB_KEY_Escape){overview_set_menu(s,0,chrome_overview.menu_window);return true;}
    if(symbol==XKB_KEY_Menu||(symbol==XKB_KEY_F10&&(a->hw_mods&HW_SHIFT))){
        OverviewControl *item=s->focus>=0&&s->focus<s->button_count?overview_from_action(s->buttons[s->focus].action):NULL;
        if(item&&item->window){overview_set_menu(s,OV_ACTIONS,item->window);return true;}
    }
    return false;
}

static void chrome_overview_tick(ShellWlSurface *s,App *a){
    (void)a;
    int width=MAX(1,MIN(980,chrome.width-24)),count=0;
    for(int i=0;i<desktop_client.now.window_count;i++){
        const DesktopClientWindow *w=&desktop_client.now.windows[i];
        if(chrome_overview.all||!w->output[0]||!strcmp(w->output,s->output_name))count++;
    }
    int cols=width>=840&&count>=3?3:width>=510?2:1;
    int rows=(count+cols-1)/cols;
    int desired=count?69+MIN(2,rows)*207+(rows>1?8:0)+(rows>2?34:0):116;
    if(chrome_overview.rejected)desired+=34;
    if(chrome_overview.menu)desired=353;
    int reserve=chrome.fullscreen?0:chrome.top_height+4+(chrome.gesture?chrome.handle_height:CHROME_DOCK_HEIGHT+CHROME_DOCK_GAP);
    shell_wl_surface_set_size(s,width,MAX(1,MIN(desired,chrome.height-reserve-16)));
    if(chrome_overview.revision!=desktop_client.revision)shell_wl_surface_damage(s);
}
#endif

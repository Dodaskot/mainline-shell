/* SPDX-License-Identifier: MIT */
static const DesktopClientWindow *chrome_named_window(uint32_t id){
    for(int i=0;i<desktop_client.now.window_count;i++)if(desktop_client.now.windows[i].id==id)return &desktop_client.now.windows[i];
    return NULL;
}
static void chrome_window_command(const DesktopClientWindow *w,const char *label,const char *uk,int action,int glyph){
    if(!w)return;
    char name[384],value[48];
    if(ui_language==1)snprintf(name,sizeof(name),"%s «%s»",uk,w->title);
    else snprintf(name,sizeof(name),"%s %s",tr(label),w->title);
    snprintf(value,sizeof(value),"%u %d",w->id,action);
    chrome_row_named(tr(label),name,NULL,glyph,action==MAINLINE_DESKTOP_V1_WINDOW_ACTION_CLOSE?1:3,
                     "window",value,SHELL_WL_ROLE_MENU_ITEM,-1,true);
}
static void chrome_menu_render(void){
    if(chrome_kind("desktop-item-menu")){
        if(desktop_item_find(desktop_items.selected)){
            chrome_row("Move",NULL,ICON_NAV,3,"desktop-place",desktop_items.selected,true);
            chrome_row("Remove from desktop",NULL,ICON_TRASH,5,"desktop-remove",desktop_items.selected,true);
        }
        return;
    }
    if(chrome_kind("widgets-menu")){
        for(unsigned n=0;n<G_N_ELEMENTS(desktop_widget_types);n++){
            const char *id=desktop_widget_types[n].id;
            chrome_row(desktop_widget_types[n].label,NULL,desktop_widget_types[n].glyph,
                       desktop_widget_types[n].tone,"desktop-add",id,!desktop_item_find(id));
        }
        for(int i=0;i<desktop_items.custom_count;i++){
            const DesktopItem *item=&desktop_items.custom[i];
            chrome_row_named(item->title,item->title,NULL,item->glyph,item->tone,"desktop-add",item->id,
                             SHELL_WL_ROLE_MENU_ITEM,-1,!desktop_item_find(item->id));
        }
        return;
    }
    if(chrome_kind("window-menu")){
        const DesktopClientWindow *w=chrome_named_window(chrome_context_window);
        if(!w)return;
        chrome_window_command(w,"Minimize","Згорнути",MAINLINE_DESKTOP_V1_WINDOW_ACTION_MINIMIZE,ICON_WINDOWS);
        bool full=w->state&MAINLINE_DESKTOP_V1_WINDOW_STATE_FULLSCREEN,max=w->state&MAINLINE_DESKTOP_V1_WINDOW_STATE_MAXIMIZED;
        chrome_window_command(w,full?"Exit fullscreen":max?"Restore size":"Maximize",full?"Вийти з повноекранного режиму":max?"Відновити розмір":"Розгорнути",
                              full?MAINLINE_DESKTOP_V1_WINDOW_ACTION_FULLSCREEN:MAINLINE_DESKTOP_V1_WINDOW_ACTION_MAXIMIZE,ICON_EXPAND);
        chrome_window_command(w,"Close","Закрити",MAINLINE_DESKTOP_V1_WINDOW_ACTION_CLOSE,ICON_CLOSE);
        return;
    }
    if(chrome_kind("panel-menu")){
        chrome_link("Configure panel",ICON_TUNE,"editor");
        chrome_link("Keyboard shortcuts",ICON_KEYBOARD,"bindings");
        if(desktop_client.now.workspace_count)chrome_row("All workspaces",NULL,ICON_WINDOWS,2,"workspace-list","",true);
        if(cp.confirm[0]){
            for(int n=0;n<desktop_client.now.workspace_count;n++){
                const DesktopClientWorkspace *ws=&desktop_client.now.workspaces[n];
                if(strcmp(ws->output,chrome.output))continue;
                char number[16],label[128];snprintf(number,sizeof(number),"%u",ws->number);
                snprintf(label,sizeof(label),"%s %u · %s %u%s",ui_language==1?"Робочий стіл":tr("Workspace"),ws->number,
                         ui_language==1?"Вікон":tr("Windows"),ws->window_count,ws->active?(ui_language==1?" · Активний":tr(" · Active")):"");
                chrome_row_named(label,label,NULL,ICON_WINDOWS,ws->active?2:0,"workspace",number,SHELL_WL_ROLE_MENU_ITEM,-1,true);
            }
        }
        return;
    }
    if(chrome_kind("desktop-menu")){
        chrome_link("Add widget",ICON_OVERVIEW,"widgets-menu");
        chrome_row("Terminal",NULL,ICON_TERMINAL,3,"launch","terminal",true);
        chrome_row("Files",NULL,A_FILES,2,"launch","files",true);
        chrome_link("Applications",ICON_LAYERS,"launcher");chrome_link("Windows",ICON_WINDOWS,"overview");
        chrome_row("Change wallpaper…",NULL,ICON_IMAGE,0,"launch","settings-wallpaper",true);
        chrome_row("Displays…",NULL,ICON_MONITOR,4,"launch","settings-displays",true);
    }else if(chrome_kind("dock-menu")){
        const ChromeItem *item=NULL;
        for(int i=0;i<chrome.item_count;i++)if(!strcmp(chrome_context_key,chrome.items[i].key))item=&chrome.items[i];
        bool pinned=item&&item->pinned,group=item&&item->running;
        if(!strcmp(chrome_context_key,"apps")||!strcmp(chrome_context_key,"search"))chrome_link("Open",ICON_LAYERS,"launcher");
        else if(!strcmp(chrome_context_key,"windows"))chrome_link("Open",ICON_WINDOWS,"overview");
        else{
            int builtin=chrome_builtin(chrome_context_key),count=0;
            for(int n=0;n<desktop_client.now.window_count;n++){
                const DesktopClientWindow *w=&desktop_client.now.windows[n];
                if(strcmp(w->output,chrome.output))continue;
                if(!(builtin>=0?chrome_builtin(w->app_id)==builtin:(item&&item->window==w->id)||!g_ascii_strcasecmp(w->app_id,chrome_context_key)))continue;
                char value[64];snprintf(value,sizeof(value),"%u %d",w->id,MAINLINE_DESKTOP_V1_WINDOW_ACTION_FOCUS);
                chrome_row(w->title,NULL,ICON_WINDOWS,0,"window",value,true);count++;
            }
            chrome_row(group?"New window":"Open",NULL,ICON_WINDOWS,2,"launch",chrome_context_key,true);
            if(!group||count==1){
                if(group&&item)chrome_window_command(chrome_named_window(item->window),"Close window","Закрити вікно",MAINLINE_DESKTOP_V1_WINDOW_ACTION_CLOSE,ICON_CLOSE);
            }else chrome_row("Close windows",NULL,ICON_CLOSE,1,"group-close",chrome_context_key,true);
            chrome_row(pinned?"Unpin from dock":"Pin to dock",NULL,ICON_LAYERS,3,pinned?"unpin":"pin",chrome_context_key,true);
            char desktop_id[256];snprintf(desktop_id,sizeof(desktop_id),"app:%s",chrome_context_key);
            chrome_row("Add to desktop",NULL,ICON_HOME,3,"desktop-add",desktop_id,!desktop_item_find(desktop_id));
        }
    }
    chrome_link("Configure panel",ICON_TUNE,"editor");
    chrome_link("Keyboard shortcuts",ICON_KEYBOARD,"bindings");
    chrome_row("Settings",NULL,ICON_GEAR,3,"launch","settings",true);
}
static struct {
    char state[48],busy[32],error[384],running[96],installed[96],latest[96],source[256];
} chrome_update;
static struct {
    char state[32],busy[32],manager[32],error[384];
    uint64_t count;
    bool cached,can_install;
} chrome_system_update={.count=UINT64_MAX};
static void chrome_updates_accept(const Json *j){
    int obj=json_get(j,0,"update");
    jstring(j,obj,"state",chrome_update.state,sizeof(chrome_update.state));
    jstring(j,obj,"running",chrome_update.running,sizeof(chrome_update.running));
    jstring(j,obj,"installed",chrome_update.installed,sizeof(chrome_update.installed));
    jstring(j,obj,"latest",chrome_update.latest,sizeof(chrome_update.latest));
    jstring(j,obj,"source",chrome_update.source,sizeof(chrome_update.source));
    jstring(j,0,"busy",chrome_update.busy,sizeof(chrome_update.busy));
    jstring(j,0,"error",chrome_update.error,sizeof(chrome_update.error));
    int system=json_get(j,0,"system");
    jstring(j,system,"state",chrome_system_update.state,sizeof(chrome_system_update.state));
    jstring(j,system,"manager",chrome_system_update.manager,sizeof(chrome_system_update.manager));
    jstring(j,system,"error",chrome_system_update.error,sizeof(chrome_system_update.error));
    jstring(j,0,"system_busy",chrome_system_update.busy,sizeof(chrome_system_update.busy));
    chrome_system_update.count=json_uint(j,json_get(j,system,"count"),UINT64_MAX);
    chrome_system_update.cached=json_bool(j,json_get(j,system,"cached"),false);
    chrome_system_update.can_install=json_bool(j,json_get(j,system,"can_install"),false);
}
static const char *chrome_update_state(void){
    if(*chrome_update.busy)return tr(!strcmp(chrome_update.busy,"install")?"Installing the update…":"Checking for updates…");
    if(*chrome_update.error)return chrome_update.error;
    if(!strcmp(chrome_update.state,"available"))return tr("An update is available.");
    if(!strcmp(chrome_update.state,"current"))return tr("Mainline Shell is up to date.");
    if(!strcmp(chrome_update.state,"pending"))return tr("Update installed. Sign out and sign back in to use the new version.");
    return tr(!strcmp(chrome_update.state,"unconfigured")?"No update source is configured.":"Check for updates");
}
static void chrome_updates_render(void){
    chrome_note(chrome_update_state());
    const char *labels[]={"Running version","Installed version","Latest version","Source"};
    const char *values[]={chrome_update.running,chrome_update.installed,chrome_update.latest,chrome_update.source};
    for(unsigned i=0;i<G_N_ELEMENTS(labels);i++)if(values[i][0])chrome_row(labels[i],values[i],0,3,"label",values[i],false);
    bool system_terminal=!strcmp(chrome_system_update.busy,"terminal");
    bool system_checking=!strcmp(chrome_system_update.busy,"check");
    chrome_row("Check again",NULL,ICON_ROTATE,2,"update","check",!*chrome_update.busy&&!chrome_system_update.busy[0]);
    if(!strcmp(chrome_update.state,"available")&&*chrome_update.latest)
        chrome_row("Install update",NULL,ICON_CHECK,0,"update","install",!*chrome_update.busy&&!system_terminal);
    const char *status=NULL;
    char count[32];
    if(system_terminal)status=tr("Follow the package manager in Terminal.");
    else if(system_checking)status=tr("Checking system packages…");
    else if(*chrome_system_update.error)status=chrome_system_update.error;
    else if(!strcmp(chrome_system_update.state,"unsupported"))status=tr("No supported system package manager was found.");
    else if(!chrome_system_update.can_install&&*chrome_system_update.manager)
        status=tr("An administrator tool is required for system updates.");
    if(chrome_system_update.count!=UINT64_MAX&&!system_checking&&!system_terminal){
        snprintf(count,sizeof(count),"%" PRIu64,chrome_system_update.count);
        chrome_row(chrome_system_update.cached?"Packages to update (cached)":"Packages to update",
                   count,0,3,"label",count,false);
    }
    if(status)chrome_note(status);
    if(chrome_system_update.can_install)
        chrome_row("Update system",chrome_system_update.manager,ICON_DOWNLOAD,4,"system-update","install",
                   !chrome_system_update.busy[0]&&strcmp(chrome_update.busy,"install"));
}

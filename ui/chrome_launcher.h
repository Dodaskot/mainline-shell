/* SPDX-License-Identifier: MIT
 * Render desktop entries with exactly the same application cards and device-
 * density icon rasterizer as the Apps page. Wayland supplies window targets,
 * GIO supplies launchable entries, the coordinator performs the launch. */
#ifndef MAINLINE_CHROME_LAUNCHER_H
#define MAINLINE_CHROME_LAUNCHER_H

typedef struct {
    char *key,*name,*terms;
    GAppInfo *info;
    char icon[PATH_LEN];
    int icon_size,glyph,tint,priority;
    uint32_t window;
} ChromeLauncherEntry;

static struct {
    GPtrArray *entries,*matches;
    char *query,*window_title;
    uint32_t window;
    unsigned language;
    bool apps_changed,focus_card;
    int selection,pending_focus,columns;
    char pin[APP_ID_LEN];
} launcher;

static const DesktopClientWindow *launcher_focused_window(void){
    for(int i=0;i<desktop_client.now.window_count;i++){
        const DesktopClientWindow *w=&desktop_client.now.windows[i];
        if(!strcmp(w->output,chrome.output)&&w->workspace_active&&
           (w->state&MAINLINE_DESKTOP_V1_WINDOW_STATE_FOCUSED)&&!overview_hidden(w))return w;
    }
    return NULL;
}

static void launcher_entry_free(void *data){
    ChromeLauncherEntry *item=data;
    g_free(item->key);g_free(item->name);g_free(item->terms);
    g_clear_object(&item->info);g_free(item);
}

static char *launcher_fold(const char *text){
    char *fold=g_utf8_casefold(text?text:"",-1);
    char *normalized=g_utf8_normalize(fold,-1,G_NORMALIZE_ALL_COMPOSE);
    g_free(fold);
    return normalized;
}

static ChromeLauncherEntry *launcher_add(const char *key,const char *name,const char *aliases,
                                         GAppInfo *info,int glyph,int tint,int priority){
    ChromeLauncherEntry *item=g_new0(ChromeLauncherEntry,1);
    item->key=g_strdup(key);item->name=g_strdup(name);
    char *combined=g_strjoin(" ",key,name,aliases?aliases:"",NULL);
    item->terms=launcher_fold(combined);
    g_free(combined);
    item->info=info?g_object_ref(info):NULL;
    item->glyph=glyph;item->tint=tint;item->priority=priority;
    g_ptr_array_add(launcher.entries,item);
    return item;
}

static int launcher_order(gconstpointer left,gconstpointer right){
    const ChromeLauncherEntry *a=*(ChromeLauncherEntry *const *)left,*b=*(ChromeLauncherEntry *const *)right;
    if(a->priority!=b->priority)return a->priority-b->priority;
    int name=g_utf8_collate(a->name,b->name);
    return name?name:strcmp(a->key,b->key);
}

static void chrome_launcher_invalidate(void){launcher.apps_changed=true;}

static void launcher_window_action(const DesktopClientWindow *window){
    g_clear_pointer(&launcher.matches,g_ptr_array_unref);
    g_clear_pointer(&launcher.query,g_free);
    g_clear_pointer(&launcher.window_title,g_free);
    for(guint i=0;i<launcher.entries->len;i++){
        const ChromeLauncherEntry *entry=g_ptr_array_index(launcher.entries,i);
        if(entry->window){g_ptr_array_remove_index(launcher.entries,i);break;}
    }
    launcher.window=window?window->id:0;
    launcher.window_title=g_strdup(window?window->title:"");
    if(window){
        char *title=g_strdup_printf(ui_language==1?"Дії з вікном «%s»":"Window actions for %s",window->title);
        ChromeLauncherEntry *item=launcher_add("window-actions",title,
            "window actions window menu minimize maximize restore close дії з вікном згорнути розгорнути відновити закрити",
            NULL,ICON_WINDOWS,3,20);
        item->window=window->id;
        g_free(title);
    }
    g_ptr_array_sort(launcher.entries,launcher_order);
}

static void launcher_catalog(const DesktopClientWindow *window){
    g_clear_pointer(&launcher.entries,g_ptr_array_unref);
    launcher.language=ui_language;launcher.apps_changed=false;
    launcher.entries=g_ptr_array_new_with_free_func(launcher_entry_free);
    static const char *const ukrainian[]={"Файли","Браузер","Термінал","Плеєр","Налаштування"};
    static const char *const keys[]={"files","browser","terminal","player","settings"};
    static const int tones[]={0,1,2,5,3};
    for(unsigned i=0;i<G_N_ELEMENTS(keys);i++){
        int n=chrome_builtin(keys[i]);
        const char *name=overview_string(chrome_builtins[n].label,ukrainian[i]);
        char *aliases=g_strjoin(" ",ukrainian[i],chrome_builtins[n].label,NULL);
        launcher_add(keys[i],name,aliases,NULL,chrome_builtins[n].glyph,tones[i],(int)i);
        g_free(aliases);
    }
    launcher_add("panel-editor",overview_string("Configure panel","Налаштувати панель"),
                 "configure panel topbar dock панель налаштування",NULL,ICON_TUNE,4,20);
    launcher_add("bindings",overview_string("Keyboard shortcuts","Клавіатурні скорочення"),
                 "bindings sway i3 keyboard shortcuts клавіші комбінації",NULL,ICON_KEYBOARD,2,20);
    GList *apps=g_app_info_get_all();
    for(GList *link=apps;link;link=link->next){
        GAppInfo *info=G_APP_INFO(link->data);
        const char *key=g_app_info_get_id(info),*name=g_app_info_get_display_name(info);
        if(!key||!name||!g_app_info_should_show(info)||g_str_has_prefix(key,"org.dodaskot.MainlineShell"))continue;
        const char *const *keywords=G_IS_DESKTOP_APP_INFO(info)?g_desktop_app_info_get_keywords(G_DESKTOP_APP_INFO(info)):NULL;
        char *words=keywords?g_strjoinv(" ",(char **)keywords):NULL;
        char *aliases=g_strjoin(" ",g_app_info_get_description(info)?g_app_info_get_description(info):"",words?words:"",NULL);
        launcher_add(key,name,aliases,info,ICON_WINDOWS,g_str_hash(key)%G_N_ELEMENTS(ui_theme->tile_fill),10);
        g_free(aliases);g_free(words);
    }
    g_list_free_full(apps,g_object_unref);
    launcher_window_action(window);
}

static void launcher_search(void){
    const DesktopClientWindow *w=launcher_focused_window();
    if(!launcher.entries||launcher.apps_changed||launcher.language!=ui_language)launcher_catalog(w);
    else if(launcher.window!=(w?w->id:0)||g_strcmp0(launcher.window_title,w?w->title:""))launcher_window_action(w);
    if(!g_strcmp0(cp.query,launcher.query))return;
    g_clear_pointer(&launcher.query,g_free);
    launcher.query=g_strdup(cp.query);
    launcher.selection=0;
    g_clear_pointer(&launcher.matches,g_ptr_array_unref);
    launcher.matches=g_ptr_array_new();
    char *q=launcher_fold(cp.query);
    gchar **words=g_strsplit_set(q," \t\r\n",-1);
    for(guint i=0;i<launcher.entries->len;i++){
        ChromeLauncherEntry *item=g_ptr_array_index(launcher.entries,i);
        bool match=true;
        for(gchar **term=words;*term&&match;term++)
            if(**term&&!strstr(item->terms,*term))match=false;
        if(match)g_ptr_array_add(launcher.matches,item);
    }
    g_strfreev(words);g_free(q);
}

static void launcher_activate(ChromeLauncherEntry *item){
    if(!strcmp(item->key,"panel-editor"))chrome_popup_open("editor");
    else if(!strcmp(item->key,"bindings"))chrome_popup_open("bindings");
    else if(item->window){
        const DesktopClientWindow *w=launcher_focused_window();
        if(!w||w->id!=item->window)return;
        chrome_context_window=w->id;chrome_anchor_x=w->x+8;chrome_anchor_y=w->y+4;
        chrome_popup_open("window-menu");
    }else chrome_ipc_action("launch",item->key);
}

static void chrome_launcher_submit(void){
    launcher_search();
    if(launcher.matches->len)launcher_activate(g_ptr_array_index(launcher.matches,launcher.selection));
}

static bool chrome_launcher_context(const char *cmd,const char *value){
    if(strcmp(cmd,"launcher-entry")||!strcmp(value,"panel-editor")||!strcmp(value,"bindings"))return false;
    copy(launcher.pin,sizeof(launcher.pin),value);
    cp.search=false;cp.scroll=0;
    return true;
}

static bool launcher_targets(const ChromeLauncherEntry *item,const char *cmd,const char *value){
    if(item->window)return !strcmp(cmd,"launcher-window")&&item->window==g_ascii_strtoull(value,NULL,10);
    return !strcmp(cmd,"launcher-entry")&&!strcmp(item->key,value);
}

static bool chrome_launcher_action(const char *cmd,const char *value){
    if(!strcmp(cmd,"launcher-refresh")){
        chrome_launcher_invalidate();return true;
    }
    if(!strcmp(cmd,"launcher-pin")){
        if(launcher.pin[0])chrome_ipc_action("pin",launcher.pin);
        launcher.pin[0]=0;return true;
    }
    if(!strcmp(cmd,"launcher-desktop")){
        if(launcher.pin[0]){
            char id[256];snprintf(id,sizeof(id),"app:%s",launcher.pin);
            desktop_item_change("desktop-add",id,desktop_items.add_x,desktop_items.add_y);
        }
        launcher.pin[0]=0;chrome_popup_close();return true;
    }
    if(!strcmp(cmd,"launcher-cancel-pin")){launcher.pin[0]=0;return true;}
    if(strcmp(cmd,"launcher-entry")&&strcmp(cmd,"launcher-window"))return false;
    launcher_search();
    for(guint i=0;i<launcher.matches->len;i++){
        ChromeLauncherEntry *item=g_ptr_array_index(launcher.matches,i);
        if(launcher_targets(item,cmd,value)){
            launcher_activate(item);break;
        }
    }
    return true;
}

static bool chrome_launcher_selected(const char *cmd,const char *value){
    return launcher.matches&&launcher.matches->len&&
        launcher_targets(g_ptr_array_index(launcher.matches,launcher.selection),cmd,value);
}

static bool chrome_launcher_key(ShellWlSurface *s,xkb_keysym_t sym){
    if(launcher.pin[0])return false;
    bool search=cp.search;
    ChromeControl *focus=s->focus>=0&&s->focus<s->button_count?chrome_find_control(s->buttons[s->focus].action):NULL;
    if(launcher.focus_card&&(sym==XKB_KEY_Return||sym==XKB_KEY_KP_Enter)){
        chrome_launcher_submit();return true;
    }
    if(search&&sym!=XKB_KEY_Down)return false;
    if(!search&&!launcher.focus_card&&(!focus||focus->role!=SHELL_WL_ROLE_LIST_ITEM))return false;
    if(sym!=XKB_KEY_Left&&sym!=XKB_KEY_Right&&sym!=XKB_KEY_Up&&sym!=XKB_KEY_Down)return false;
    launcher_search();
    if(!launcher.matches->len)return false;
    int index=launcher.selection,columns=MAX(1,launcher.columns);
    if(!search){
        if(sym==XKB_KEY_Up&&index<columns){
            for(int i=0;i<s->button_count;i++){
                ChromeControl *c=chrome_find_control(s->buttons[i].action);
                if(c&&!strcmp(c->command,"search")){
                    s->focus=i;cp.search=true;cp.scroll=0;launcher.focus_card=false;return true;
                }
            }
        }
        int step=sym==XKB_KEY_Left?-1:sym==XKB_KEY_Right?1:sym==XKB_KEY_Up?-columns:columns;
        index=CLAMP(index+step,0,(int)launcher.matches->len-1);
    }
    /* Horizontally adjacent cards share a row under the fixed search field. */
    const int row_top=50+(index/columns)*125;
    int scroll=MIN(cp.scroll,row_top-50);
    scroll=MAX(scroll,row_top+119-sheet.view.h);
    cp.scroll=CLAMP(scroll,0,cp.extent);
    launcher.selection=index;launcher.focus_card=true;cp.search=false;
    desktop_focus_visible=true;
    return true;
}

static int chrome_launcher_restore_focus(int previous){
    if(!launcher.pending_focus)return previous;
    int id=launcher.pending_focus;launcher.pending_focus=0;
    return id;
}

static void chrome_launcher_render(void){
    const char *search=overview_string("Search apps and actions","Пошук програм і дій");
    const char *refresh=overview_string("Refresh applications","Оновити програми");
    launcher_search();
    ShellWlSurface *s=cp.surface;
    if(!s->button_count){launcher.selection=0;launcher.focus_card=false;launcher.pending_focus=0;}
    int focus=!launcher.focus_card&&!cp.search&&s->focus>=0&&s->focus<s->button_count?s->buttons[s->focus].action:0;
    if(launcher.pin[0]){
        const char *pin=overview_string("Pin to dock","Закріпити в доці");
        const char *cancel=tr("Cancel");
        chrome_control_tile(chrome_next_row(42),pin,pin,NULL,ICON_CHECK,2,"launcher-pin","",SHELL_WL_ROLE_MENU_ITEM,-1,true);
        char id[256];snprintf(id,sizeof(id),"app:%s",launcher.pin);
        const char *add=tr("Add to desktop");
        chrome_control_tile(chrome_next_row(42),add,add,NULL,ICON_HOME,3,"launcher-desktop","",
                            SHELL_WL_ROLE_MENU_ITEM,-1,!desktop_item_find(id));
        chrome_control_tile(chrome_next_row(42),cancel,cancel,NULL,ICON_BACK,-1,"launcher-cancel-pin","",SHELL_WL_ROLE_MENU_ITEM,-1,true);
        return;
    }
    Rect row=chrome_next_row(44),field=row;
    field.w=MAX(1,field.w-52);
    field.y+=cp.scroll; /* The search field remains reachable while results scroll. */
    Rect reload={row.x+row.w-44,field.y,44,row.h};
    chrome_control_tile(field,*cp.query?cp.query:overview_string("Search applications","Пошук програм"),search,NULL,
                        ICON_SEARCH,-1,"search","",SHELL_WL_ROLE_SEARCH,-1,true);
    chrome_control_tile(reload,"",refresh,NULL,ICON_ROTATE,3,"launcher-refresh","",SHELL_WL_ROLE_BUTTON,-1,true);
    const int columns=MAX(1,(row.w+8)/140),width=(row.w+8)/columns-8;
    launcher.columns=columns;
    for(guint start=0;start<launcher.matches->len;start+=(unsigned)columns){
        Rect line=chrome_next_row(119);
        if(line.y<field.y+field.h+4||!chrome_row_visible(line))continue;
        for(int col=0;col<columns&&start+(unsigned)col<launcher.matches->len;col++){
            ChromeLauncherEntry *item=g_ptr_array_index(launcher.matches,start+col);
            Rect box={line.x+col*(width+8),line.y,width,line.h};
            char id[32];
            snprintf(id,sizeof(id),"%u",item->window);
            ChromeControl *control=chrome_control(box,item->window?"launcher-window":"launcher-entry",
                item->window?id:item->key,SHELL_WL_ROLE_LIST_ITEM,-1);
            if(!control)continue;
            int index=(int)start+col;
            if(focus==control->id)launcher.selection=index;
            if(launcher.focus_card&&index==launcher.selection){
                launcher.pending_focus=control->id;launcher.focus_card=false;
            }
            DesktopApp app={0};
            if(item->info&&item->icon_size!=nx(36)){
                item->icon_size=nx(36);
                item->icon[0]=0;
                icon_theme_gicon(g_app_info_get_icon(item->info),item->icon_size,item->icon,sizeof(item->icon));
            }
            if(item->icon[0]){copy(app.icon_path,sizeof(app.icon_path),item->icon);app.has_icon=true;}
            desktop_apps_card(sheet.app,box,control->id,item->glyph,item->tint,item->name,item->info?&app:NULL);
        }
    }
    if(!launcher.matches->len){
        const char *empty=overview_string("No matching applications or actions","Немає відповідних програм або дій");
        Rect box=chrome_next_row(40);
        desktop_settings_label(sheet.app,box,DESKTOP_FONT_BODY,1,MUTED,empty);
        ChromeControl *label=chrome_control(box,"label",empty,SHELL_WL_ROLE_LABEL,-1);
        if(label)register_labeled_button(sheet.app,box,label->id,false,0,empty);
    }
}
#endif

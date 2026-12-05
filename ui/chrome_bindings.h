/* SPDX-License-Identifier: MIT
 * The renderer edits the visible field. The coordinator keeps the complete draft
 * (including comments, mode blocks and inactive profiles) until Apply. */
#ifndef MAINLINE_CHROME_BINDINGS_H
#define MAINLINE_CHROME_BINDINGS_H

enum ChromeKeyView { CB_PROFILE, CB_NAMES, CB_ACTIONS, CB_DIAGNOSTICS };
enum ChromeKeyInput { CB_IDLE, CB_CHORD, CB_SOURCE };
typedef struct { int line; char chord[256], title[648]; } ChromeBindingRow;
typedef struct { char id[48], title[180]; } ChromeBindingAction;

static struct {
    enum ChromeKeyView view;
    enum ChromeKeyInput input;
    bool ready,can_import,select_all;
    unsigned page,pages,text_page,text_pages;
    int names,rows,actions,line;
    char name[260],profiles[32][260],source[4098],field_name[768];
    ChromeBindingRow row[6];
    ChromeBindingAction action[40];
    GString *edit;
    gchar *report;
    size_t cursor;
} chrome_keys;

static void chrome_bindings_close(void){
    if(chrome_keys.edit)g_string_free(chrome_keys.edit,TRUE);
    g_free(chrome_keys.report);
    memset(&chrome_keys,0,sizeof(chrome_keys));
}
static void chrome_bindings_begin(void){
    chrome_bindings_close();
    chrome_ipc_action("bindings-get","");
}

static void chrome_bindings_accept(const Json *j,int config){
    if(config<0||config>=j->count||j->tokens[config].type!=J_OBJECT)return;
    json_string(j,json_get(j,config,"name"),chrome_keys.name,sizeof(chrome_keys.name));
    json_string(j,json_get(j,config,"text"),chrome_keys.source,sizeof(chrome_keys.source));
    GString *report=g_string_new(NULL);
    int diagnostics=json_get(j,config,"diagnostics");
    if(diagnostics>=0)for(int n=diagnostics+1;n<j->count&&j->tokens[n].parent==diagnostics;n=json_next(j,n)){
        char location[961]="",label[200]="",detail[801]="";
        json_string(j,json_get(j,n,"location"),location,sizeof(location));
        json_string(j,json_get(j,n,"label"),label,sizeof(label));
        json_string(j,json_get(j,n,"detail"),detail,sizeof(detail));
        if(report->len)g_string_append_c(report,'\n');
        g_string_append_printf(report,"%s  %s%s%s",location,tr(label),*detail?" ":"",detail);
    }
    g_free(chrome_keys.report);
    chrome_keys.report=g_string_free(report,FALSE);
    chrome_keys.can_import=json_bool(j,json_get(j,config,"can_import"),false);
    chrome_keys.page=json_uint(j,json_get(j,config,"page"),0);
    chrome_keys.pages=json_uint(j,json_get(j,config,"pages"),1);
    chrome_keys.text_page=json_uint(j,json_get(j,config,"text_page"),0);
    chrome_keys.text_pages=json_uint(j,json_get(j,config,"text_pages"),1);
    chrome_keys.names=chrome_keys.rows=chrome_keys.actions=0;
    int list=json_get(j,config,"names");
    if(list>=0)for(int n=list+1;n<j->count&&j->tokens[n].parent==list;n=json_next(j,n)){
        if(chrome_keys.names==(int)G_N_ELEMENTS(chrome_keys.profiles))break;
        char *name=chrome_keys.profiles[chrome_keys.names];
        if(json_string(j,n,name,sizeof(chrome_keys.profiles[0]))>=0)chrome_keys.names++;
    }
    list=json_get(j,config,"rows");
    if(list>=0)for(int n=list+1;n<j->count&&j->tokens[n].parent==list;n=json_next(j,n)){
        if(chrome_keys.rows==(int)G_N_ELEMENTS(chrome_keys.row))break;
        ChromeBindingRow *r=&chrome_keys.row[chrome_keys.rows++];
        r->line=(int)json_uint(j,json_get(j,n,"line"),0);
        json_string(j,json_get(j,n,"key"),r->chord,sizeof(r->chord));
        json_string(j,json_get(j,n,"title"),r->title,sizeof(r->title));
    }
    list=json_get(j,config,"actions");
    if(list>=0)for(int n=list+1;n<j->count&&j->tokens[n].parent==list;n=json_next(j,n)){
        if(chrome_keys.actions==(int)G_N_ELEMENTS(chrome_keys.action))break;
        ChromeBindingAction *a=&chrome_keys.action[chrome_keys.actions++];
        json_string(j,json_get(j,n,"id"),a->id,sizeof(a->id));
        json_string(j,json_get(j,n,"title"),a->title,sizeof(a->title));
    }
    char message[320];
    if(json_string(j,json_get(j,0,"feedback"),message,sizeof(message))>0){
        if(!strcmp(message,"Import preview"))
            snprintf(cp.feedback,sizeof(cp.feedback),tr("%u shortcuts in preview"),(unsigned)json_uint(j,json_get(j,config,"preview_count"),0));
        else copy(cp.feedback,sizeof(cp.feedback),tr(message));
    }
    chrome_keys.ready=true;
    if(cp.surface)shell_wl_surface_damage(cp.surface);
}

static void chrome_bindings_change(const char *command,const char *value){
    GString *request=g_string_new("{\"command\":");
    chrome_json_append(request,command);
    g_string_append_printf(request,",\"line\":%d,\"value\":",chrome_keys.line);
    chrome_json_append(request,value?value:"");
    g_string_append_c(request,'}');
    chrome_ipc_action("bindings-edit",request->str);
    g_string_free(request,TRUE);
}

static void chrome_bindings_input(enum ChromeKeyInput type,const char *text,const char *name){
    if(chrome_keys.edit)g_string_free(chrome_keys.edit,TRUE);
    chrome_keys.input=type;
    chrome_keys.select_all=(type==CB_CHORD);
    chrome_keys.edit=type==CB_IDLE?NULL:g_string_new(text);
    chrome_keys.cursor=chrome_keys.edit?chrome_keys.edit->len:0;
    copy(chrome_keys.field_name,sizeof(chrome_keys.field_name),name);
    cp.scroll=0;
}
static const char *chrome_bindings_text(void){
    return chrome_keys.edit?chrome_keys.edit->str:NULL;
}
static bool chrome_bindings_replace(const char *text){
    if(!chrome_keys.edit||!text||!g_utf8_validate(text,-1,NULL)||strlen(text)>16384)return false;
    g_string_assign(chrome_keys.edit,text);
    chrome_keys.select_all=false;
    chrome_keys.cursor=chrome_keys.edit->len;
    if(cp.surface)shell_wl_surface_damage(cp.surface);
    return true;
}
static void chrome_bindings_save(void){
    if(!chrome_keys.edit)return;
    chrome_bindings_change(chrome_keys.input==CB_SOURCE?"source":"chord",chrome_keys.edit->str);
    chrome_bindings_input(CB_IDLE,"","");
}

static void chrome_bindings_render(void){
    if(!chrome_keys.ready){
        chrome_note(tr("Loading keyboard profiles…"));
        return;
    }
    if(chrome_keys.edit){
        /* Bound display-line layout cost, keeping the complete UTF-8 field in the editable interface. */
        const char *caret=chrome_keys.edit->str+chrome_keys.cursor;
        const char *begin=caret;
        for(int i=0;i<44&&begin>chrome_keys.edit->str;i++)begin=g_utf8_prev_char(begin);
        gchar *before=g_strndup(begin,(gsize)(caret-begin));
        gchar *after=g_utf8_substring(caret,0,MIN(36,g_utf8_strlen(caret,-1)));
        gchar *preview=chrome_keys.select_all?g_strdup(chrome_keys.edit->str):g_strconcat(before,"│",after,NULL);
        chrome_row_named(chrome_keys.field_name,chrome_keys.field_name,preview,ICON_KEYBOARD,3,"kbd-field","",
                         SHELL_WL_ROLE_SEARCH,-1,true);
        g_free(preview);g_free(after);g_free(before);
        chrome_pair("Cancel","kbd-cancel","",true,"Save","kbd-save","",true);
        return;
    }
    chrome_pair("Profile","kbd-view","profile",true,"Diagnostics","kbd-view","diagnostics",true);
    if(chrome_keys.view==CB_NAMES){
        for(int n=0;n<chrome_keys.names;n++){
            const char *name=chrome_keys.profiles[n];
            chrome_row_named(name,name,NULL,ICON_KEYBOARD,3,"kbd-choose",name,
                             !strcmp(name,chrome_keys.name)?SHELL_WL_ROLE_TOGGLE_ON:SHELL_WL_ROLE_TOGGLE,-1,true);
        }
    }else if(chrome_keys.view==CB_ACTIONS){
        for(int n=0;n<chrome_keys.actions;n++){
            ChromeBindingAction *action=&chrome_keys.action[n];
            chrome_row(tr(action->title),NULL,ICON_KEYBOARD,3,"kbd-set-action",action->id,true);
        }
    }else if(chrome_keys.view==CB_DIAGNOSTICS){
        chrome_row_named(tr("Profile text"),tr("Mainline keybindings profile"),chrome_keys.source,ICON_KEYBOARD,3,
                         "kbd-source","",SHELL_WL_ROLE_BUTTON,-1,true);
        if(chrome_keys.text_pages>1)
            chrome_pair("Previous","kbd-command","text-previous",chrome_keys.text_page>0,
                        "Next","kbd-command","text-next",chrome_keys.text_page+1<chrome_keys.text_pages);
        chrome_note(tr("Import diagnostics"));
        if(chrome_keys.report&&*chrome_keys.report){
            gchar **lines=g_strsplit(chrome_keys.report,"\n",-1);
            for(char **line=lines;*line;line++)chrome_note(*line);
            g_strfreev(lines);
        }else chrome_note(tr("None"));
        chrome_row("Apply",NULL,ICON_CHECK,2,"kbd-command","apply",true);
    }else{
        chrome_row_named(tr("Keyboard profile"),tr("Keyboard profile"),chrome_keys.name,ICON_KEYBOARD,3,"kbd-view","names",
                         SHELL_WL_ROLE_BUTTON,-1,true);
        chrome_pair("New profile","kbd-command","new",chrome_keys.names<32,
                    "Copy profile","kbd-command","copy",chrome_keys.names<32);
        chrome_pair("Delete profile","kbd-command","delete",chrome_keys.names>1,
                    "Import i3/Sway config","kbd-command","import",chrome_keys.can_import);
        chrome_pair("Add shortcut","kbd-command","add",true,"Apply","kbd-command","apply",true);
        for(int n=0;n<chrome_keys.rows;n++){
            ChromeBindingRow *row=&chrome_keys.row[n];
            char value[24],name[768];
            snprintf(value,sizeof(value),"%d",n);
            Rect pair=chrome_next_row(42);
            if(!chrome_row_visible(pair))continue;
            int key_width=MAX(1,(pair.w-6)*2/5);
            snprintf(name,sizeof(name),tr("Shortcut for %s"),tr(row->title));
            chrome_control_tile((Rect){pair.x,pair.y,key_width,pair.h},row->chord,name,NULL,ICON_KEYBOARD,3,
                                "kbd-chord",value,SHELL_WL_ROLE_BUTTON,-1,true);
            snprintf(name,sizeof(name),tr("Action for %s"),row->chord);
            chrome_control_tile((Rect){pair.x+key_width+6,pair.y,pair.w-key_width-6,pair.h},tr(row->title),
                                name,NULL,ICON_TUNE,2,"kbd-actions",value,SHELL_WL_ROLE_BUTTON,-1,true);
        }
        if(chrome_keys.pages>1)
            chrome_pair("Previous","kbd-command","previous",chrome_keys.page>0,
                        "Next","kbd-command","next",chrome_keys.page+1<chrome_keys.pages);
    }
}

static bool chrome_bindings_action(const char *cmd,const char *value){
    if(!g_str_has_prefix(cmd,"kbd-"))return false;
    if(!strcmp(cmd,"kbd-field"))return true;
    if(!strcmp(cmd,"kbd-save"))chrome_bindings_save();
    else if(!strcmp(cmd,"kbd-cancel"))chrome_bindings_input(CB_IDLE,"","");
    else if(!strcmp(cmd,"kbd-command")){
        chrome_bindings_change(value,"");
        if(!strcmp(value,"import"))chrome_keys.view=CB_DIAGNOSTICS;
    }else if(!strcmp(cmd,"kbd-choose")||!strcmp(cmd,"kbd-set-action")){
        chrome_bindings_change(!strcmp(cmd,"kbd-choose")?"choose":"action",value);
        chrome_keys.view=CB_PROFILE;
    }else if(!strcmp(cmd,"kbd-view")){
        chrome_keys.view=!strcmp(value,"names")?CB_NAMES:!strcmp(value,"diagnostics")?CB_DIAGNOSTICS:CB_PROFILE;
    }else if(!strcmp(cmd,"kbd-source")){
        chrome_bindings_input(CB_SOURCE,chrome_keys.source,tr("Mainline keybindings profile"));
    }else if(!strcmp(cmd,"kbd-chord")||!strcmp(cmd,"kbd-actions")){
        unsigned n=(unsigned)atoi(value);
        if(n>=(unsigned)chrome_keys.rows)return false;
        ChromeBindingRow *row=&chrome_keys.row[n];
        chrome_keys.line=row->line;
        if(!strcmp(cmd,"kbd-actions"))chrome_keys.view=CB_ACTIONS;
        else {
            char name[768];
            snprintf(name,sizeof(name),tr("Shortcut for %s"),tr(row->title));
            chrome_bindings_input(CB_CHORD,row->chord,name);
        }
    }
    cp.scroll=0;
    if(cp.surface)shell_wl_surface_damage(cp.surface);
    return true;
}

static bool chrome_bindings_key(xkb_keysym_t symbol){
    GString *edit=chrome_keys.edit;
    if(!edit)return false;
    ShellWlSurface *s=cp.surface;
    if(s&&s->focus>=0&&s->focus<s->button_count&&symbol!=XKB_KEY_Escape){
        ChromeControl *focused=chrome_find_control(s->buttons[s->focus].action);
        if(focused&&strcmp(focused->command,"kbd-field"))return false;
    }
    bool ctrl=sheet.app&&(sheet.app->hw_mods&HW_CTRL);
    if(ctrl&&(symbol==XKB_KEY_a||symbol==XKB_KEY_A)){chrome_keys.select_all=true;return true;}
    if(ctrl&&(symbol==XKB_KEY_Return||symbol==XKB_KEY_KP_Enter)){
        chrome_bindings_save();
        if(cp.surface)shell_wl_surface_damage(cp.surface);
        return true;
    }
    if(ctrl)return false;
    if(chrome_keys.select_all){
        gunichar ch=xkb_keysym_to_utf32(symbol);
        bool erase=symbol==XKB_KEY_BackSpace||symbol==XKB_KEY_Delete;
        if(erase||(ch&&g_unichar_isprint(ch))){
            g_string_truncate(edit,0);
            chrome_keys.cursor=0;
        }
        chrome_keys.select_all=false;
        if(erase){if(cp.surface)shell_wl_surface_damage(cp.surface);return true;}
    }
    char *p=edit->str+chrome_keys.cursor;
    if(symbol==XKB_KEY_Escape)chrome_bindings_input(CB_IDLE,"","");
    else if(symbol==XKB_KEY_Tab||symbol==XKB_KEY_ISO_Left_Tab)return false;
    else if(symbol==XKB_KEY_Return&&chrome_keys.input==CB_CHORD)chrome_bindings_save();
    else if(symbol==XKB_KEY_Home)chrome_keys.cursor=0;
    else if(symbol==XKB_KEY_End)chrome_keys.cursor=edit->len;
    else if(symbol==XKB_KEY_Left&&p>edit->str)chrome_keys.cursor=(size_t)(g_utf8_prev_char(p)-edit->str);
    else if(symbol==XKB_KEY_Right&&*p)chrome_keys.cursor=(size_t)(g_utf8_next_char(p)-edit->str);
    else if(symbol==XKB_KEY_BackSpace&&p>edit->str){
        size_t prev=(size_t)(g_utf8_prev_char(p)-edit->str);
        g_string_erase(edit,prev,chrome_keys.cursor-prev);
        chrome_keys.cursor=prev;
    }else if(symbol==XKB_KEY_Delete&&*p)g_string_erase(edit,chrome_keys.cursor,g_utf8_next_char(p)-p);
    else{
        gunichar ch=symbol==XKB_KEY_Return?'\n':xkb_keysym_to_utf32(symbol);
        if(!ch||(ch!='\n'&&!g_unichar_isprint(ch)))return false;
        char bytes[6];
        int len=g_unichar_to_utf8(ch,bytes);
        if(edit->len+(size_t)len>16384)return true;
        g_string_insert_len(edit,chrome_keys.cursor,bytes,len);
        chrome_keys.cursor+=(size_t)len;
    }
    if(cp.surface)shell_wl_surface_damage(cp.surface);
    return true;
}
#endif

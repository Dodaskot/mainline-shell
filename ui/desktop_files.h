/* SPDX-License-Identifier: MIT */
#ifndef MAINLINE_DESKTOP_FILES_H
#define MAINLINE_DESKTOP_FILES_H

#include <glib.h>

enum FileMenu { FILE_MENU_NONE, FILE_MENU_FOLDER, FILE_MENU_SORT, FILE_MENU_ENTRY };

typedef struct {
    char volume[128], path[PATH_LEN], query[257];
    BrowserFilters filters;
    int64_t scroll;
} DesktopFolder;

static struct {
    enum FileMenu menu;
    FileEntry entry;
    DesktopFolder folders[16];
    unsigned next_folder;
    FileRequest clipboard;
    char last_volume[128], last_token[256], last_path[PATH_LEN], last_label[160];
} desktop_files;

static DesktopFolder *desktop_file_saved(const char *volume,const char *path){
    for(unsigned n=0;n<sizeof(desktop_files.folders)/sizeof(*desktop_files.folders);++n){
        DesktopFolder *item=&desktop_files.folders[n];
        if(!strcmp(item->volume,volume)&&!strcmp(item->path,path))return item;
    }
    return NULL;
}

static void desktop_file_remember(const App *a){
    DesktopFolder *folder=desktop_file_saved(a->volume_id,a->fs_path);
    if(!folder){
        unsigned slot=desktop_files.next_folder++%(sizeof(desktop_files.folders)/sizeof(*desktop_files.folders));
        folder=&desktop_files.folders[slot];
    }
    copy(folder->volume,sizeof(folder->volume),a->volume_id);
    copy(folder->path,sizeof(folder->path),a->fs_path);
    copy(folder->query,sizeof(folder->query),a->fs_query);
    folder->filters=a->fs_filters;
    folder->scroll=a->browser_scroll;
}

static FileRequest desktop_file_request(App *a,const char *path){
    FileRequest q=file_request(a,J_FS_LIST);
    q.folder_change=true;
    q.offset=0;
    q.filters.sort=a->fs_filters.sort;
    copy(q.path,sizeof(q.path),path);
    const DesktopFolder *folder=desktop_file_saved(q.volume,q.path);
    if(folder){
        q.filters=folder->filters;
        q.folder_scroll=folder->scroll;
        copy(q.query,sizeof(q.query),folder->query);
    }
    return q;
}

static bool desktop_file_folder(App *a,const char *path){
    if(!ui_free(a)||!files_browse(a)||!path[0]||strlen(path)>=sizeof(a->fs_path))return false;
    if(!strcmp(path,a->fs_path))return true;
    desktop_file_remember(a);
    FileRequest q=desktop_file_request(a,path);
    stop_inertia(a,"folder-change");
    return start_files_request(a,&q);
}

static const struct {
    GUserDirectory directory;
    const char *label, *fallback;
    int icon;
} file_places[]={
    {G_USER_N_DIRECTORIES,"Home folder",NULL,ICON_HOME},
    {G_USER_DIRECTORY_DOWNLOAD,"Downloads","Downloads",ICON_DOWNLOAD},
    {G_USER_DIRECTORY_DOCUMENTS,"Documents","Documents",ICON_DOCUMENT},
    {G_USER_DIRECTORY_PICTURES,"Photos","Pictures",ICON_IMAGE},
};

static char *desktop_file_place_path(unsigned place){
    const char *home=g_get_home_dir();
    if(place==0)return g_strdup(home);
    const char *path=g_get_user_special_dir(file_places[place].directory);
    if(path&&g_path_is_absolute(path)&&strcmp(path,home))return g_strdup(path);
    return g_build_filename(home,file_places[place].fallback,NULL);
}

static bool desktop_file_has_sidebar(const App *a){
    return desktop_files_wide&&a->screen==FILE_BROWSER&&!files_picking(a)&&!w7_on()&&
        desktop_files.menu==FILE_MENU_NONE&&!a->locked&&!a->qs.visible&&!a->tr.active&&
        !a->tr.armed&&a->toast_until<=a->now&&!a->bt.pairing_kind&&!a->mu.output_sheet&&
        !a->mu.device_sheet&&!task_shown(a);
}

static void desktop_file_sidebar(App *a){
    const int top=DESKTOP_FILE_PLACES_TOP;
    shell_glass(a,(Rect){12,top+2,DESKTOP_FILE_PLACES_WIDTH-22,DESKTOP_FILE_PLACES_HEIGHT-4},24);
    FileVolume *volume=current_volume(a);
    char *current=volume?(!strcmp(a->fs_path,"/")?g_strdup(volume->mountpoint):
        g_build_filename(volume->mountpoint,a->fs_path,NULL)):NULL;
    size_t count=G_N_ELEMENTS(file_places);
    for(unsigned n=0;n<=count;n++){
        bool devices=n==count;
        char *path=devices?NULL:desktop_file_place_path(n);
        bool selected=path&&current&&!strcmp(path,current);
        g_free(path);
        const char *label=devices?"Storage":file_places[n].label;
        int id=devices?D_FILE_VOLUMES:D_FILE_PLACE+(int)n;
        Rect row={24,top+12+(int)n*68,DESKTOP_FILE_PLACES_WIDTH-46,62};
        if(selected||pressed(a,id))veil(a,row,16,ORANGE,42);
        icon(a,devices?ICON_DRIVE:file_places[n].icon,row.x+12,row.y+14,34,ORANGE);
        ellipsis(a,row.x+62,row.y+19,row.w-74,0,TEXT,label);
        register_labeled_button(a,row,id,ui_free(a)&&!a->fs_select,0,tr(label));
    }
    g_free(current);
}

static void desktop_file_visit_place(App *a,unsigned place){
    if(!ui_free(a)||a->fs_select)return;
    char *path=desktop_file_place_path(place);
    char *resolved=realpath(path,NULL);
    g_free(path);
    int best=-1;
    size_t longest=0;
    for(int n=0;resolved&&n<a->volume_count;n++){
        const FileVolume *volume=&a->volumes[n];
        size_t length=strlen(volume->mountpoint);
        if(!volume->mounted||!volume->token[0]||length<=longest||
           strncmp(resolved,volume->mountpoint,length))continue;
        if(length==1||!resolved[length]||resolved[length]=='/'){best=n;longest=length;}
    }
    bool opened=false;
    if(best>=0&&g_file_test(resolved,G_FILE_TEST_IS_DIR)){
        const char *relative=longest==1?resolved:resolved+longest;
        if(!*relative)relative="/";
        if(strlen(relative)<sizeof(a->fs_path)){
            if(best==a->volume_index)opened=desktop_file_folder(a,relative);
            else{
                desktop_file_remember(a);
                const FileVolume *volume=&a->volumes[best];
                FileRequest q={.kind=J_FS_INVENTORY,.folder_change=true};
                copy(q.volume,sizeof(q.volume),volume->id);
                copy(q.volume_token,sizeof(q.volume_token),volume->token);
                copy(q.path,sizeof(q.path),relative);
                a->fs_inventory_destination=FILE_VOLUMES;
                opened=start_files_request(a,&q);
            }
        }
    }
    free(resolved);
    if(!opened)toast(a,"The folder is unavailable");
}

static const char *desktop_file_resume_name(void){
    return desktop_files.last_path[0]?desktop_files.last_label:NULL;
}

static void desktop_file_list_ready(App *a){
    const FileRequest *q=&a->fs_request;
    if(q->folder_change){
        a->fs_select=a->fs_select_all=false;
        a->fs_sel_count=0;
        a->fs_filters=q->filters;
        copy(a->fs_query,sizeof(a->fs_query),q->query);
        a->fs_status[0]=0;
        a->browser_scroll=q->folder_scroll;
        browser_clamp(a);
    }
    FileVolume *volume=current_volume(a);
    if(!volume)return;
    copy(desktop_files.last_volume,sizeof(desktop_files.last_volume),volume->id);
    copy(desktop_files.last_token,sizeof(desktop_files.last_token),volume->token);
    copy(desktop_files.last_path,sizeof(desktop_files.last_path),a->fs_path);
    const char *leaf=strrchr(a->fs_path,'/');
    const char *name=leaf&&leaf[1]?leaf+1:!strcmp(volume->id,"home")?tr("Home folder"):volume->label;
    copy(desktop_files.last_label,sizeof(desktop_files.last_label),name&&*name?name:volume->id);
}

static void desktop_file_hide(App *a){
    desktop_files.menu=FILE_MENU_NONE;
    if(a->screen==FILE_BROWSER&&!a->job.pid)desktop_file_remember(a);
    if(a->job.pid&&a->job.kind==J_FS_INVENTORY&&a->fs_request.folder_change)a->job_orphan=true;
}

static void desktop_file_open(App *a,bool resume){
    a->qs.visible=false;
    if(a->fs_dirty||a->fs_new_file){screen(a,FILE_EDIT);return;}
    if(a->job.pid)return;
    FileRequest q={.kind=J_FS_INVENTORY,.folder_change=true};
    resume=resume&&desktop_file_resume_name();
    copy(q.volume,sizeof(q.volume),resume?desktop_files.last_volume:"home");
    copy(q.path,sizeof(q.path),resume?desktop_files.last_path:"/");
    if(resume)copy(q.volume_token,sizeof(q.volume_token),desktop_files.last_token);
    a->volume_scroll=0;
    a->fs_inventory_destination=FILE_VOLUMES;
    (void)start_files_request(a,&q);
}

static int desktop_file_open_inventory(App *a){
    const FileRequest *requested=&a->fs_request;
    int home=-1, index=-1;
    for(int n=0;n<a->volume_count;n++){
        const FileVolume *volume=&a->volumes[n];
        if(!volume->mounted||!volume->token[0])continue;
        if(!strcmp(volume->id,"home"))home=n;
        if(!strcmp(volume->id,requested->volume)&&
           (!requested->volume_token[0]||!strcmp(volume->token,requested->volume_token)))index=n;
    }
    if(index<0&&home<0){screen(a,FILE_VOLUMES);return J_NONE;}
    select_volume_state(a,index>=0?index:home);
    FileRequest q=desktop_file_request(a,index>=0?requested->path:"/");
    screen(a,FILE_BROWSER);
    (void)start_files_request(a,&q);
    return J_NONE;
}

static void desktop_file_discard_clipboard(void){
    if(desktop_files.clipboard.text_file[0]){
        (void)unlink(desktop_files.clipboard.text_file);
        desktop_files.clipboard.text_file[0]=0;
    }
}

static void desktop_file_store_selection(App *a,bool move){
    if(a->job.pid||!a->fs_select||!sel_total(a)||(move&&!files_writable(a)))return;
    FileRequest q=file_request(a,J_FS_TRANSFER);
    if(!q.volume_token[0]||!write_selection(a,&q))return;
    copy(q.mode,sizeof(q.mode),move?"move":"copy");
    desktop_file_discard_clipboard();
    desktop_files.clipboard=q;
    a->fs_select=a->fs_select_all=false;
    a->fs_sel_count=0;
    toast(a,move?"Choose where to move the selection":"Selection copied");
    a->dirty=true;
}

static bool desktop_file_can_paste(App *a){
    const FileRequest *q=&desktop_files.clipboard;
    return q->text_file[0]&&!a->job.pid&&files_writable(a)&&
           (strcmp(q->volume,a->volume_id)||strcmp(q->path,a->fs_path));
}

static void desktop_file_paste(App *a){
    if(!desktop_file_can_paste(a))return;
    FileVolume *volume=current_volume(a);
    if(!volume||!volume->token[0])return;
    FileRequest q=desktop_files.clipboard;
    copy(q.destination,sizeof(q.destination),a->fs_path);
    copy(q.destination_volume,sizeof(q.destination_volume),volume->id);
    copy(q.destination_token,sizeof(q.destination_token),volume->token);
    (void)start_files_request(a,&q);
}

static int desktop_file_transfer_done(App *a,const Json *doc){
    const FileRequest *q=&a->fs_request;
    uint64_t count=json_uint(doc,json_get(doc,0,"transferred"),0);
    uint64_t total=json_uint(doc,json_get(doc,0,"total"),0);
    bool move=!strcmp(q->mode,"move");
    if(move&&count>0)desktop_file_discard_clipboard();
    if(!count||count>total||total>UINT32_MAX){
        files_problem(a,"INVALID_TRANSFER_RESULT","Could not verify the file transfer. Refresh the folder.",FILE_BROWSER);
        return J_NONE;
    }
    if(count==total){
        snprintf(a->fs_status,sizeof(a->fs_status),tr(move?"Moved %u entries":"Copied %u entries"),(unsigned)count);
    }else{
        snprintf(a->fs_status,sizeof(a->fs_status),tr("Transferred %u of %u entries"),(unsigned)count,(unsigned)total);
    }
    char error[256];
    jstring(doc,0,"transfer_error",error,sizeof(error));
    toast(a,error[0]?error:a->fs_status);
    if((a->screen!=FILE_BROWSER&&a->screen!=PROGRESS)||
       strcmp(a->volume_id,q->destination_volume)||strcmp(a->fs_path,q->destination))
        return J_NONE;
    reset_browser(a);
    if(a->screen==PROGRESS)screen(a,FILE_BROWSER);
    return J_FS_LIST;
}

static void desktop_file_breadcrumb(App *a){
    FileVolume *volume=current_volume(a);
    const char *root=volume&&volume->label[0]?volume->label:tr("Volume");
    if(volume&&!strcmp(volume->id,"home"))root=tr("Home folder");
    if(volume&&!strcmp(volume->id,"root"))root=tr("Linux filesystem");
    bool at_root=!strcmp(a->fs_path,"/")||!a->fs_path[0];
    int x=28;
    int root_width=at_root?564:178;
    surface(a,(Rect){28,204,664,64},20,PANEL,0);
    raw_text(true);
    ellipsis(a,x+16,224,root_width-26,0,TEXT,root);
    raw_text(false);
    if(!at_root)register_labeled_button(a,(Rect){x,204,root_width,64},D_FILE_HOME,files_browse(a),0,root);
    x+=root_width;
    if(!at_root){
        const char *leaf=strrchr(a->fs_path,'/')+1;
        if(leaf>a->fs_path+1){
            char parent[PATH_LEN];
            copy(parent,sizeof(parent),a->fs_path);
            parent_path(parent);
            icon(a,ICON_CHEVRON,x+2,226,20,MUTED);
            raw_text(true);
            ellipsis(a,x+30,224,146,0,TEXT,strrchr(parent,'/')+1);
            raw_text(false);
            register_labeled_button(a,(Rect){x,204,180,64},D_FILE_PARENT,files_browse(a),0,strrchr(parent,'/')+1);
            x+=180;
        }
        icon(a,ICON_CHEVRON,x+2,226,20,MUTED);
        raw_text(true);ellipsis(a,x+30,224,590-x-32,0,TEXT,leaf);raw_text(false);
    }
    surface(a,(Rect){604,204,88,64},19,PANEL,D_FILE_PATH);
    centered(a,(Rect){604,204,88,64},0,TEXT,"Edit");
    register_labeled_button(a,(Rect){604,204,88,64},D_FILE_PATH,ui_free(a)&&files_browse(a),0,tr("Edit folder path"));
}

static int desktop_file_entry_index(const App *a){
    for(int n=0;n<a->file_count;n++)
        if(!strcmp(a->files[n].path,desktop_files.entry.path)&&
           !strcmp(a->files[n].token,desktop_files.entry.token))return n;
    return -1;
}

static void desktop_file_menu(App *a);

static void desktop_file_browser(App *a){
    bool sidebar=desktop_file_has_sidebar(a);
    if(!sidebar)status_row(a);
    surface(a,(Rect){28,108,76,76},25,PANEL,A_BACK);
    icon(a,ICON_BACK,49,129,34,TEXT);
    register_labeled_button(a,(Rect){28,108,76,76},A_BACK,true,0,tr("Back"));
    if(!sidebar)text(a,124,111,3,TEXT,"Files");
    else button(a,(Rect){120,108,464,76},"Open Terminal Here",D_FILE_TERMINAL,
                ui_free(a)&&!a->fs_select&&files_browse(a),false,0);
    Rect more={608,108,84,76};
    surface(a,more,24,PANEL,D_FILE_OPTIONS);
    centered(a,more,1,TEXT,"…");
    register_labeled_button(a,more,D_FILE_OPTIONS,!a->job.pid,0,tr("Folder actions"));
    desktop_file_breadcrumb(a);

    Rect search={28,286,428,70},sort={472,286,220,70};
    desktop_tile_surface(a,search,23,A_FS_QUERY);
    icon(a,ICON_SEARCH,48,305,34,ORANGE);
    glass_close_inlay(a,search,(Rect){48,305,34,34});
    if(a->fs_query[0]){
        raw_text(true);ellipsis(a,99,307,336,0,TEXT,a->fs_query);raw_text(false);
    }else{
        ellipsis(a,99,307,336,0,MUTED,"Search in folder");
    }
    register_labeled_button(a,search,A_FS_QUERY,!a->job.pid&&!a->fs_select,0,tr("Search in folder"));
    surface(a,sort,23,PANEL,D_FILE_SORT);
    ellipsis(a,sort.x+16,sort.y+22,158,0,TEXT,a->fs_filters.sort?browser_sort_short[a->fs_filters.sort]:"By name");
    icon(a,ICON_CHEVRON,sort.x+182,sort.y+23,23,MUTED);
    register_labeled_button(a,sort,D_FILE_SORT,!a->job.pid&&!a->fs_select,0,tr("Sort by"));

    browser_clamp(a);
    Rect view=browser_viewport(a);
    int64_t extent=(int64_t)a->file_total*FILE_ROW_HEIGHT-14;
    Rect pane=view;
    pane.h=a->file_total?(extent<view.h?(int)extent:view.h):120;
    surface(a,pane,25,PANEL,0);
    a->clip_active=true;a->clip=pane;
    for(unsigned index=(unsigned)(a->browser_scroll/FILE_ROW_HEIGHT);index<a->file_total;index++){
        int y=view.y+(int)((int64_t)index*FILE_ROW_HEIGHT-a->browser_scroll);
        if(y>=view.y+view.h)break;
        if(index>0&&y>=pane.y)
            canvas_rect(a->pixels,canvas_bounds(a),nx(48),nx(y),nx(672),nx(y)+1,EDGE,130);
        if(index<a->file_offset||index-a->file_offset>=(unsigned)a->file_count)continue;
        int n=(int)(index-a->file_offset);
        const FileEntry *entry=&a->files[n];
        Rect row={38,y+3,a->fs_select?644:544,FILE_ROW_HEIGHT-8};
        if(pressed(a,A_FS_ENTRY+n)||entry_selected(a,entry))veil(a,row,14,ORANGE,34);
        file_icon(a,entry,55,y+34);
        raw_text(true);ellipsis(a,116,y+17,444,1,TEXT,entry->name);raw_text(false);
        char bytes[64];
        human_bytes(entry->size,bytes,sizeof(bytes));
        const char *detail=file_is_regular(entry)?bytes:tr(file_type_label(entry));
        raw_text(true);ellipsis(a,116,y+64,444,0,MUTED,detail);raw_text(false);
        register_labeled_button(a,row,A_FS_ENTRY+n,files_browse(a),0,entry->name);
        if(a->fs_select){
            if(entry_selected(a,entry))icon(a,ICON_CHECK,630,y+34,38,ORANGE);
            else vector_circle(a,649,y+53,18,3,LINE);
        }else{
            Rect menu={590,y+17,82,76};
            surface(a,menu,17,PANEL,D_FILE_CONTEXT+n);
            centered(a,menu,0,TEXT,"…");
            char label[320];
            snprintf(label,sizeof(label),tr("Actions for %s"),entry->name);
            register_labeled_button(a,menu,D_FILE_CONTEXT+n,!a->job.pid&&files_browse(a),0,label);
        }
    }
    if(!a->file_total)
        centered(a,(Rect){48,view.y+16,624,86},0,MUTED,
                 files_reading(a,J_FS_LIST)?"Reading folder...":(browser_filtered(a)?"No matching entries":"This folder is empty."));
    a->clip_active=false;
    scroll_indicator(a,(Rect){683,view.y,5,view.h},a->browser_scroll,extent,ORANGE);

    int row=FILE_ACTIONS_ROW;
    if(a->fs_select){
        char chosen[64];snprintf(chosen,sizeof(chosen),tr("%u selected"),sel_total(a));
        raw_text(true);ellipsis(a,34,row-46,628,0,MUTED,chosen);raw_text(false);
        button(a,(Rect){28,row,150,76},"Cancel",A_FS_SEL_CANCEL,ui_free(a),false,0);
        button(a,(Rect){188,row,150,76},"Copy",D_FILE_COPY,!a->job.pid&&sel_total(a)>0,false,0);
        button(a,(Rect){348,row,150,76},"Move",D_FILE_MOVE,!a->job.pid&&files_writable(a)&&sel_total(a)>0,false,0);
        button(a,(Rect){508,row,184,76},"Trash",A_FS_SEL_DELETE,
               ui_free(a)&&a->fs_can_trash&&sel_total(a)>0,false,0);
    }else{
        if(desktop_file_can_paste(a))
            button(a,(Rect){28,row,306,76},"Paste",D_FILE_PASTE,true,true,0);
        button(a,(Rect){386,row,306,76},"New folder",A_FS_MKDIR,!a->job.pid&&files_writable(a),true,0);
        if(a->fs_restore_batch[0])button(a,(Rect){28,row-66,318,58},"Restore from Trash",D_TRASH_RESTORE,ui_free(a),false,0);
        else files_note(a,row-44);
    }
    if(sidebar)desktop_file_sidebar(a);
    if(desktop_files.menu!=FILE_MENU_NONE)desktop_file_menu(a);
}

static const char *const desktop_file_orders[]={"By name","Newest first","Oldest first","Largest first"};

static void desktop_file_menu(App *a){
    static const char *const folder_labels[]={"Volumes","Edit folder path","New text file","Select all","Refresh"};
    static const int folder_actions[]={D_FILE_VOLUMES,D_FILE_PATH,A_FS_NEW_FILE,D_FILE_ALL,A_FS_REFRESH};
    static const char *const selection_labels[]={"Select all","Archive","Cancel"};
    static const int selection_actions[]={D_FILE_ALL,A_FS_SEL_ARCHIVE,A_FS_SEL_CANCEL};
    static const char *const entry_labels[]={"Open","Select","Copy","Move","Properties"};
    static const int entry_actions[]={D_FILE_OPEN,D_FILE_SELECT,D_FILE_COPY,D_FILE_MOVE,D_FILE_PROPERTIES};
    bool sorting=desktop_files.menu==FILE_MENU_SORT, entry=desktop_files.menu==FILE_MENU_ENTRY;
    const char *const *labels=sorting?desktop_file_orders:entry?entry_labels:a->fs_select?selection_labels:folder_labels;
    const int *actions=entry?entry_actions:a->fs_select?selection_actions:folder_actions;
    int count=sorting?4:entry||!a->fs_select?5:3;
    int y=shell_bottom(a)-count*90-136;
    a->button_count=0;
    veil(a,(Rect){0,0,CW,CH},0,0x000000u,115);
    shell_glass(a,(Rect){28,y,664,count*90+122},30);
    if(entry){raw_text(true);ellipsis(a,54,y+33,504,1,TEXT,desktop_files.entry.name);raw_text(false);}
    else text(a,54,y+33,1,TEXT,sorting?"Sort by":"Folder actions");
    Rect close={594,y+15,78,72};
    surface(a,close,21,PANEL,D_FILE_MENU_CLOSE);
    centered(a,close,0,TEXT,"×");
    register_labeled_button(a,close,D_FILE_MENU_CLOSE,true,0,tr("Close"));
    for(int i=0;i<count;i++){
        int action=sorting?D_FILE_SORT_ITEM+i:actions[i];
        const char *label=labels[i];
        bool enabled=!a->job.pid&&(!entry||desktop_file_entry_index(a)>=0);
        if(action==D_FILE_ALL&&a->fs_select_all&&!a->fs_sel_count)label="Select none";
        if(action==A_FS_NEW_FILE||action==D_FILE_MOVE)enabled=enabled&&files_writable(a);
        if(action==A_FS_SEL_ARCHIVE)enabled=sel_total(a)>0&&next_writable_volume(a,-1)>=0;
        if(action==D_FILE_ALL)enabled=enabled&&a->file_total>0&&!browser_filtered(a);
        button(a,(Rect){48,y+98+i*90,624,76},label,action,enabled,
               sorting&&a->fs_filters.sort==(unsigned)i,0);
    }
}

static void desktop_file_path_prompt(App *a){
    bool creating=a->fs_prompt_kind==J_FS_MKDIR;
    heading(a,creating?"New folder":"Folder path",creating?NULL:tr("Volume-relative path"),true);
    account_field(a,236,creating?"Folder name":"Folder path",a->fs_prompt,false,true,A_FS_CARET);
    render_keyboard(a);
    button(a,(Rect){28,1370,256,84},"Cancel",A_BACK,ui_free(a),false,0);
    button(a,(Rect){304,1370,388,84},creating?"Create folder":"Open folder",A_FS_PROMPT_NEXT,
           !a->job.pid&&a->fs_prompt[0],true,0);
}

static bool desktop_file_action(App *a,int id){
    if(a->screen==FILE_PROMPT&&a->fs_prompt_kind==D_FILE_PATH){
        if(id==A_BACK){a->fs_prompt_kind=J_NONE;screen(a,FILE_BROWSER);return true;}
        if(id==A_FS_PROMPT_NEXT&&ui_free(a)){
            const char *requested=a->fs_prompt;
            FileVolume *volume=current_volume(a);
            char path[PATH_LEN];
            size_t mount=volume?strlen(volume->mountpoint):0;
            if(mount>1&&!strncmp(requested,volume->mountpoint,mount)&&(!requested[mount]||requested[mount]=='/'))
                requested+=mount;
            if(volume&&!strcmp(volume->id,"home")&&requested[0]=='~'&&(!requested[1]||requested[1]=='/'))
                requested++;
            if(snprintf(path,sizeof(path),"%s%s",requested[0]=='/'?"":"/",requested)>=(int)sizeof(path)){
                toast(a,"Folder path is too long");return true;
            }
            screen(a,FILE_BROWSER);a->fs_prompt_kind=J_NONE;
            (void)desktop_file_folder(a,path);
            return true;
        }
    }
    if(a->screen!=FILE_BROWSER||files_picking(a))return false;
    if(id>=D_FILE_PLACE&&id<D_FILE_PLACE+(int)G_N_ELEMENTS(file_places)){
        desktop_file_visit_place(a,(unsigned)(id-D_FILE_PLACE));
        return true;
    }
    if(id==D_FILE_TERMINAL){
        FileVolume *volume=current_volume(a);
        const char *lib=getenv("MAINLINE_SHELL_LIBDIR");
        if(ui_free(a)&&!a->fs_select&&volume&&volume->mounted&&lib&&lib[0]=='/'){
            char *directory=g_build_filename(volume->mountpoint,a->fs_path,NULL);
            char *script=g_build_filename(lib,"desktop_terminal.py",NULL);
            char *argv[]={"python3","-B",script,"--directory",directory,NULL};
            if(!g_spawn_async(NULL,argv,NULL,G_SPAWN_SEARCH_PATH,NULL,NULL,NULL,NULL))
                toast(a,"Could not start the terminal");
            g_free(script);
            g_free(directory);
        }
        return true;
    }
    if(id==D_FILE_MENU_CLOSE||(id==A_BACK&&desktop_files.menu!=FILE_MENU_NONE)){
        desktop_files.menu=FILE_MENU_NONE;a->dirty=true;return true;
    }
    if(id==D_FILE_OPTIONS||id==D_FILE_SORT||(id>=D_FILE_CONTEXT&&id<D_FILE_CONTEXT+FILE_BATCH)){
        if(a->job.pid)return true;
        stop_inertia(a,"file-menu");
        a->focus=-1;
        desktop_files.menu=id==D_FILE_OPTIONS?FILE_MENU_FOLDER:FILE_MENU_SORT;
        if(id>=D_FILE_CONTEXT){
            int n=id-D_FILE_CONTEXT;
            if(n>=a->file_count)return true;
            desktop_files.entry=a->files[n];desktop_files.menu=FILE_MENU_ENTRY;
        }
        a->dirty=true;return true;
    }
    bool entry_menu=desktop_files.menu==FILE_MENU_ENTRY;
    if(desktop_files.menu!=FILE_MENU_NONE){
        desktop_files.menu=FILE_MENU_NONE;a->dirty=true;
    }
    if((id==D_FILE_HOME||id==A_FS_UP||id==D_FILE_PARENT||
        (id==A_BACK&&!a->fs_select))&&strcmp(a->fs_path,"/")&&
       (!a->fs_open_root[0]||strcmp(a->fs_open_root,a->fs_path))){
        char path[PATH_LEN];
        copy(path,sizeof(path),id==D_FILE_HOME?(a->fs_open_root[0]?a->fs_open_root:"/"):a->fs_path);
        if(id!=D_FILE_HOME)parent_path(path);
        (void)desktop_file_folder(a,path);
        return true;
    }
    if(id==D_FILE_PATH){
        a->fs_prompt_kind=D_FILE_PATH;
        copy(a->fs_prompt,sizeof(a->fs_prompt),a->fs_path);
        a->prompt_cursor=strlen(a->fs_prompt);a->prompt_scroll=0;
        screen(a,FILE_PROMPT);return true;
    }
    if(id==D_FILE_VOLUMES){action_run(a,A_FILES);return true;}
    if(id==D_FILE_COPY||id==D_FILE_MOVE){
        if(a->job.pid)return true;
        if(entry_menu){
            int i=desktop_file_entry_index(a);
            if(i<0){toast(a,"The selected entry changed");return true;}
            if(id==D_FILE_MOVE&&!files_writable(a))return true;
            files_long_press(a,i);
        }
        desktop_file_store_selection(a,id==D_FILE_MOVE);
        return true;
    }
    if(id==D_FILE_PASTE){desktop_file_paste(a);return true;}
    if(id>=D_FILE_SORT_ITEM&&id<D_FILE_SORT_ITEM+4){
        unsigned sort=(unsigned)(id-D_FILE_SORT_ITEM);
        if(sort!=a->fs_filters.sort&&ui_free(a)){
            a->fs_filters.sort=sort;reset_browser(a);start_files_job(a,J_FS_LIST);
        }
        return true;
    }
    if(id==D_FILE_ALL){
        if(a->file_total&&!browser_filtered(a)){
            a->fs_select=true;tap_action(a,A_FS_SEL_ALL);
            if(!sel_total(a))a->fs_select=false;
        }
        return true;
    }
    if(id==D_FILE_OPEN||id==D_FILE_SELECT||id==D_FILE_PROPERTIES){
        int i=desktop_file_entry_index(a);
        if(i<0){toast(a,"The selected entry changed");return true;}
        if(id==D_FILE_SELECT)files_long_press(a,i);
        else tap_action(a,(id==D_FILE_PROPERTIES?A_FS_ENTRY_MENU:A_FS_ENTRY)+i);
        return true;
    }
    return false;
}

#endif

/* SPDX-License-Identifier: MIT */
#ifndef MAINLINE_DESKTOP_FILES_H
#define MAINLINE_DESKTOP_FILES_H

#include <glib.h>

enum FileMenu { FILE_MENU_NONE, FILE_MENU_FOLDER, FILE_MENU_SORT, FILE_MENU_ENTRY };
static const char desktop_file_sort_label[]="Sort by";

typedef struct {
    char volume[128], path[PATH_LEN], query[257];
    BrowserFilters filters;
    int64_t scroll;
} DesktopFolder;

static struct {
    enum FileMenu menu;
    FileEntry entry;
    bool menu_focus_pending;
    int menu_return_action,refocus_action;
    int menu_x,menu_y;
    bool menu_at_pointer;
    DesktopFolder folders[16];
    unsigned next_folder;
    char history[32][PATH_LEN];
    unsigned history_count,history_current;
    FileRequest clipboard;
    char last_volume[128], last_token[256], last_path[PATH_LEN], last_label[160];
} desktop_files;

enum { FILE_PREVIEW_SIDE=480, FILE_PREVIEW_TIMEOUT=2800, FILE_PREVIEW_BYTES=32<<20 };

static struct {
    bool enabled, attempted, stopping, refocus;
    FileEntry selected;
    char volume[128], volume_token[256], folder[PATH_LEN];
    uint64_t clicked_at, deadline;
    pid_t pid;
    int reply, width, height;
    uint8_t *image;
} desktop_file_preview={.reply=-1};

static const size_t desktop_file_preview_capacity=16u+(size_t)FILE_PREVIEW_SIDE*FILE_PREVIEW_SIDE*4u;

static bool desktop_file_same_entry(const FileEntry *first,const FileEntry *second){
    return first->path[0]&&!strcmp(first->path,second->path)&&!strcmp(first->token,second->token);
}

static int desktop_file_preview_index(App *a){
    const FileVolume *volume=current_volume(a);
    if(!desktop_file_preview.selected.path[0]||strcmp(desktop_file_preview.volume,a->volume_id)||
       !volume||strcmp(desktop_file_preview.volume_token,volume->token)||strcmp(desktop_file_preview.folder,a->fs_path))
        return -1;
    for(int i=0;i<a->file_count;i++)
        if(desktop_file_same_entry(&desktop_file_preview.selected,&a->files[i]))return i;
    return -1;
}

static void desktop_file_preview_discard(void){
    if(desktop_file_preview.pid&&!desktop_file_preview.stopping){
        kill(desktop_file_preview.pid,SIGKILL);
        desktop_file_preview.stopping=true;
    }
    if(desktop_file_preview.reply>=0){
        close(desktop_file_preview.reply);
        desktop_file_preview.reply=-1;
    }
    if(desktop_file_preview.image){
        munmap(desktop_file_preview.image,desktop_file_preview_capacity);
        desktop_file_preview.image=NULL;
    }
    desktop_file_preview.width=desktop_file_preview.height=0;
}

static void desktop_file_preview_clear(void){
    desktop_file_preview_discard();
    desktop_file_preview.selected.path[0]=0;
    desktop_file_preview.clicked_at=0;
    desktop_file_preview.attempted=false;
    desktop_file_preview.refocus=false;
}

static void desktop_file_preview_start(App *a,const FileEntry *entry){
    desktop_file_preview.attempted=true;
    const FileVolume *volume=current_volume(a);
    if(!volume||!volume->mounted||!entry->inode||!entry->size||entry->size>FILE_PREVIEW_BYTES)return;
    uint8_t *image=mmap(NULL,desktop_file_preview_capacity,PROT_READ|PROT_WRITE,MAP_SHARED|MAP_ANONYMOUS,-1,0);
    if(image==MAP_FAILED)return;
    int reply[2];
    if(pipe2(reply,O_CLOEXEC)){
        munmap(image,desktop_file_preview_capacity);
        return;
    }
    pid_t pid=fork();
    if(pid==0){
        /* Path opening also belongs to the worker. A slow mounted volume
         * cannot block selection and input in the Files window. */
        int source=desktop_media_fd(volume,entry->path,entry->device_number,entry->inode);
        struct stat st;
        if(source<0||fstat(source,&st)||(uint64_t)st.st_size!=entry->size||
           (entry->mtime_known&&entry->mtime!=st.st_mtim.tv_sec))_exit(PHOTO_UNSAFE);
        int input=fcntl(source,F_DUPFD_CLOEXEC,8),output=fcntl(reply[1],F_DUPFD_CLOEXEC,8);
        if(input<0||output<0||dup2(input,3)<0||dup2(output,4)<0)_exit(PHOTO_UNSAFE);
        (void)close_range(5,~0u,0);
        photo_child(3,4,(size_t)entry->size,image,desktop_file_preview_capacity,FILE_PREVIEW_SIDE);
    }
    close(reply[1]);
    if(pid<0){
        close(reply[0]);
        munmap(image,desktop_file_preview_capacity);
        return;
    }
    desktop_file_preview.pid=pid;
    desktop_file_preview.reply=reply[0];
    desktop_file_preview.image=image;
    desktop_file_preview.deadline=milliseconds()+FILE_PREVIEW_TIMEOUT;
}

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

static bool desktop_file_history_available(const App *a,int direction){
    int target=(int)desktop_files.history_current+direction;
    return ui_free(a)&&!a->fs_select&&desktop_files.menu==FILE_MENU_NONE&&
        target>=0&&(unsigned)target<desktop_files.history_count;
}

static void desktop_file_history_go(App *a,int direction){
    if(!desktop_file_history_available(a,direction))return;
    int target=(int)desktop_files.history_current+direction;
    desktop_file_remember(a);
    FileRequest q=desktop_file_request(a,desktop_files.history[target]);
    q.history_target=(unsigned)target+1;
    stop_inertia(a,"folder-history");
    (void)start_files_request(a,&q);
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

static bool desktop_file_target_prompt(const App *a){
    return desktop_files_own_frame&&!desktop_mobile_session&&a->screen==FILE_PROMPT&&
           (a->fs_prompt_kind==J_FS_WRITE||a->fs_prompt_kind==J_FS_RENAME);
}

enum {
    DESKTOP_FILE_DIALOG_MARGIN=24,
    DESKTOP_FILE_REVIEW_HEIGHT=348,
    DESKTOP_FILE_REVIEW_PATH_WIDTH=340,
    DESKTOP_FILE_REVIEW_MIN_WIDTH=DESKTOP_FILE_REVIEW_PATH_WIDTH+2*(16+8)+DESKTOP_FILE_DIALOG_MARGIN,
};
static bool desktop_file_rename_review(const App *a){
    return desktop_files_own_frame&&!desktop_mobile_session&&a->screen==FILE_CONFIRM&&
           a->fs_pending.kind==J_FS_RENAME&&a->fs_confirm_from==FILE_PROMPT&&
           desktop_file_output_width>=DESKTOP_FILE_REVIEW_MIN_WIDTH&&
           desktop_file_output_height>=DESKTOP_FILE_REVIEW_HEIGHT+DESKTOP_CAPTION_LP;
}

static bool desktop_file_prompt_window(const App *a){
    return desktop_files_window()&&a->screen==FILE_PROMPT&&
        (a->fs_prompt_kind==D_FILE_PATH||a->fs_prompt_kind==J_FS_MKDIR||
         (desktop_files_own_frame&&a->fs_prompt_kind==J_FS_QUERY)||desktop_file_target_prompt(a));
}

static bool desktop_file_mkdir_prompt(const App *a){
    return !desktop_mobile_session&&desktop_file_prompt_window(a)&&a->fs_prompt_kind==J_FS_MKDIR;
}

static const char *desktop_file_mkdir_error(const App *a){
    if(!desktop_file_mkdir_prompt(a)||!a->fs_mkdir_collision||a->fs_request.kind!=J_FS_MKDIR)return NULL;
    const char *name=strrchr(a->fs_request.path,'/');
    return name&&!strcmp(name+1,a->fs_prompt)?T("This name is already in use. Choose another name."):NULL;
}

static bool desktop_leaf_browser_dialog(const App *a);
static bool desktop_leaf_dialog(const App *a);
static bool desktop_file_workspace(const App *a){
    return desktop_files_window()&&(a->screen==FILE_BROWSER||desktop_file_prompt_window(a)||desktop_file_rename_review(a)||
                                    desktop_leaf_browser_dialog(a))&&
        !files_picking(a)&&!w7_on()&&!a->locked&&!a->qs.visible&&!a->bt.pairing_kind&&!a->mu.output_sheet&&
        !a->mu.device_sheet&&!task_shown(a);
}

static bool desktop_file_has_sidebar(const App *a){
    return desktop_files_wide&&desktop_file_workspace(a);
}

static bool desktop_file_fixed_dialog(const App *a){
    return desktop_files_own_frame&&!desktop_mobile_session&&
           (((desktop_file_prompt_window(a)||desktop_file_rename_review(a))&&desktop_file_workspace(a))||
            desktop_leaf_dialog(a));
}

/* Wide desktop Files keeps its fixed-lp table under an open menu. The sheet is
 * drawn in the dialog raster and centred over the whole window by the layout,
 * like the folder forms, instead of dropping back to the 720 canvas column. */
static bool desktop_file_fixed_menu(const App *a){
    return desktop_files_own_frame&&!desktop_mobile_session&&a->screen==FILE_BROWSER&&
           desktop_files.menu!=FILE_MENU_NONE&&desktop_file_workspace(a);
}

static bool desktop_file_reflow_list(const App *a){
    return desktop_files_own_frame&&desktop_file_workspace(a)&&(a->screen==FILE_BROWSER||desktop_file_fixed_dialog(a))&&
        !desktop_files_grid&&(desktop_files.menu==FILE_MENU_NONE||desktop_file_fixed_menu(a));
}

static bool desktop_file_details_button(const App *a){
    return desktop_file_has_sidebar(a)&&desktop_files_preview_room&&!a->fs_select;
}

static Rect desktop_file_search_box(const App *a){
    return (Rect){28,286,desktop_file_details_button(a)?324:428,70};
}

static const char *desktop_file_empty_label(const App *a){
    return tr(files_reading(a,J_FS_LIST)?"Reading folder...":
              (browser_filtered(a)?"No matching entries":"This folder is empty."));
}

static bool desktop_file_preview_visible(const App *a){
    return desktop_files_preview_room&&desktop_file_preview.enabled&&desktop_file_has_sidebar(a)&&!a->fs_select;
}

static int desktop_file_canvas_width(const App *a){
    return CW+(desktop_file_has_sidebar(a)?DESKTOP_FILE_PLACES_WIDTH+20:0)+
        (desktop_file_preview_visible(a)?DESKTOP_FILE_PREVIEW_WIDTH+14:0);
}

static int desktop_file_footer_height(const App *a){
    return a->fs_select||a->fs_status[0]||a->fs_restore_batch[0]||desktop_files.clipboard.text_file[0]
        ? DESKTOP_FILE_FOOTER : 0;
}

static double desktop_file_width_scale(const App *a,int width,int height){
    if(desktop_files_own_frame)return fmin((double)width/desktop_file_canvas_width(a),DESKTOP_FILES_CANVAS_SCALE);
    /* Compatibility layout for external preview sessions using the old canvas. */
    double density=CLAMP(height/760.,.70,1.0);
    return fmin((double)width/desktop_file_canvas_width(a),density);
}

static int desktop_file_body_bottom(const App *a){
    /* Keep a whole row of files visible and scroll the rest on short windows. */
    const int minimum=FILE_LIST_TOP+(desktop_files_grid?134:46+72)+24;
    const int footer=desktop_file_footer_height(a);
    const int maximum=NH>NATIVE_HEIGHT
        ? canvas_units(NH)-DESKTOP_FILE_PLACES_HEIGHT-footer-20 : DESKTOP_FILE_PLACES_TOP-10;
    const int remainder=footer+DESKTOP_FILE_BODY-DESKTOP_FILE_TOOLBAR;
    int width=desktop_file_output_width-18,height=desktop_file_output_height-DESKTOP_FILE_MARGIN;
    if(width<=0||height<=0)return maximum;
    double scale=desktop_file_width_scale(a,width,height);
    if(!desktop_files_own_frame)scale=fmin(scale,(double)height/(minimum+remainder));
    return CLAMP((int)floor(height/scale)-remainder,minimum,maximum);
}

static int desktop_file_places_top(const App *a){
    if(NH==NATIVE_HEIGHT)return DESKTOP_FILE_PLACES_TOP;
    return MAX(DESKTOP_FILE_PLACES_TOP,desktop_file_body_bottom(a)+desktop_file_footer_height(a)+10);
}

static void desktop_file_preview_tick(App *a){
    int selected=desktop_file_preview_index(a);
    bool visible=desktop_file_preview_visible(a);
    if(selected<0&&a->screen==FILE_BROWSER&&desktop_file_preview.selected.path[0]){
        desktop_file_preview_clear();
        a->dirty=true;
    }
    if(desktop_file_preview.pid){
        int status=0;
        pid_t ended=waitpid(desktop_file_preview.pid,&status,WNOHANG);
        if(ended==0||(ended<0&&errno==EINTR)){
            if(a->now>=desktop_file_preview.deadline||selected<0){
                if(!desktop_file_preview.stopping){
                    desktop_file_preview_discard();
                    a->dirty=true;
                }
            }
            return;
        }
        bool stopped=desktop_file_preview.stopping;
        desktop_file_preview.pid=0;
        desktop_file_preview.stopping=false;
        uint32_t header[4];
        if(!stopped&&ended>0&&WIFEXITED(status)&&!WEXITSTATUS(status)&&
           read(desktop_file_preview.reply,header,sizeof(header))==(ssize_t)sizeof(header)&&header[0]==PHOTO_MAGIC&&
           header[1]&&header[1]<=FILE_PREVIEW_SIDE&&header[2]&&header[2]<=FILE_PREVIEW_SIDE){
            close(desktop_file_preview.reply);
            desktop_file_preview.reply=-1;
            desktop_file_preview.width=(int)header[1];
            desktop_file_preview.height=(int)header[2];
        }else desktop_file_preview_discard();
        if(!stopped)a->dirty=true;
    }
    if(visible&&selected>=0&&!desktop_file_preview.attempted){
        const FileEntry *entry=&a->files[selected];
        if(file_is_regular(entry)&&picture_file_name(entry->name)&&!picture_needs_player(entry->name))
            desktop_file_preview_start(a,entry);
    }
}

static int desktop_file_row_index(int id,int first,int count){
    if(id>=first&&id<first+count)return id-first;
    return -1;
}

static void desktop_file_preview_select(App *a,int index,bool mouse){
    const FileVolume *volume=current_volume(a);
    if(!volume)return;
    const FileEntry *entry=&a->files[index];
    bool same=desktop_file_preview_index(a)==index;
    uint64_t now=milliseconds();
    if(same&&mouse&&desktop_file_preview.clicked_at&&now-desktop_file_preview.clicked_at<=420){
        desktop_file_preview.clicked_at=0;
        tap_action(a,A_FS_ENTRY+index);
        return;
    }
    if(!same){
        desktop_file_preview_clear();
        desktop_file_preview.selected=*entry;
        copy(desktop_file_preview.volume,sizeof(desktop_file_preview.volume),a->volume_id);
        copy(desktop_file_preview.volume_token,sizeof(desktop_file_preview.volume_token),volume->token);
        copy(desktop_file_preview.folder,sizeof(desktop_file_preview.folder),a->fs_path);
    }
    desktop_file_preview.clicked_at=mouse?now:0;
    for(int i=0;i<a->button_count;i++)
        if(a->buttons[i].action==D_FILE_PREVIEW_ROW+index){a->focus=i;break;}
    a->dirty=true;
}

static bool desktop_file_preview_key(App *a,uint32_t key,bool pressed){
    if(!desktop_file_workspace(a)||a->fs_select||a->focus<0||a->focus>=a->button_count)return false;
    int index=desktop_file_row_index(a->buttons[a->focus].action,D_FILE_PREVIEW_ROW,a->file_count);
    if(index<0)return false;
    if(key==KEY_ENTER||key==KEY_KPENTER||key==KEY_SPACE){
        if(pressed&&!a->job.pid){
            if(key==KEY_SPACE)desktop_file_preview_select(a,index,false);
            else tap_action(a,A_FS_ENTRY+index);
        }
        return true;
    }
    int columns=file_list_columns(a);
    int step=key==KEY_UP?-columns:key==KEY_DOWN?columns:
        columns>1&&key==KEY_LEFT?-1:columns>1&&key==KEY_RIGHT?1:0;
    if(!step)return false;
    int next=index+step;
    if(pressed&&next>=0&&next<a->file_count){
        desktop_file_preview_select(a,next,false);
        int stride=file_list_stride(a),height=browser_viewport(a).h;
        int64_t row=(int64_t)(a->file_offset+next)/columns*stride;
        if(row<a->browser_scroll||row+stride>a->browser_scroll+height){
            desktop_file_preview.refocus=true;
            browser_scroll_to(a,row<a->browser_scroll?row:row+stride-height);
        }
    }
    return true;
}

static void desktop_file_keyboard_context(App *a){
    if(desktop_files.menu!=FILE_MENU_NONE)return;
    int action=a->focus>=0&&a->focus<a->button_count?a->buttons[a->focus].action:0;
    int focused=desktop_file_row_index(action,D_FILE_PREVIEW_ROW,a->file_count);
    if(focused<0)focused=desktop_file_row_index(action,D_FILE_CONTEXT,a->file_count);
    int entry=focused>=0?focused:desktop_file_preview_index(a);
    tap_action(a,entry>=0?D_FILE_CONTEXT+entry:D_FILE_OPTIONS);
    if(desktop_files.menu!=FILE_MENU_NONE){
        desktop_files.menu_focus_pending=true;
        desktop_files.menu_return_action=action?action:entry>=0?D_FILE_PREVIEW_ROW+entry:0;
    }
}

/* Three dots in the middle of BOX, as the render 01 draws "more": the text ellipsis sat low and small. */
static void desktop_file_more_dots(App *a,Rect box,uint32_t ink){
    int cx=box.x+box.w/2,cy=box.y+box.h/2,dot=box.h>=60?6:5,gap=box.h>=60?13:10;
    for(int k=-1;k<=1;k++)vector_line(a,cx+k*gap,cy,cx+k*gap,cy,dot,ink);
}

/* The places stand on a raised card of their own, as in the render 01; it is no button, so it does not glow. */
static void desktop_file_sidebar_card(App *a,Rect r){
    if(!desktop_pc_glass()){shell_glass(a,r,24);return;}
    bool light=fx_light(),was_static=desktop_pane_static;uint32_t white=0xffffffu;
    desktop_pane_static=true;
    desktop_pane_glass(a,r,24,light?mix_rgb(PANEL2,white,150u):mix_rgb(PANEL2,white,30u),
                       light?mix_rgb(PANEL2,white,70u):PANEL2,light?222u:206u,0u);
    desktop_pane_static=was_static;
    desktop_solid_pane(r,24);
}

/* A place or a list row lights under the pointer, as every PC control does (2026-12-03, the owner: a hovered control
   glows, never a thin line): the accent's light inside its body, quieter than the chosen row's veil. Daylight's frame
   would draw that light back to the ground's tint, so the row is kept as drawn (desktop_solid_pane). */
static void desktop_file_row_glow(App *a,Rect row,int radius){
    if(!desktop_pointer_over(a,row)||a->pointer_down)return;
    bool light=fx_light();
    veil(a,row,radius,0xffffffu,light?120u:26u);
    veil(a,row,radius,ORANGE,light?26u:40u);
    if(desktop_pc_glass())desktop_solid_pane(row,radius);
}

static void desktop_file_sidebar(App *a){
    const int top=desktop_file_places_top(a);
    desktop_file_sidebar_card(a,(Rect){12,top+2,DESKTOP_FILE_PLACES_WIDTH-22,DESKTOP_FILE_PLACES_HEIGHT-4});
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
        Rect row=desktop_files_own_frame?(Rect){24,top+8+(int)n*70,DESKTOP_FILE_PLACES_WIDTH-46,70}:
            (Rect){24,top+12+(int)n*68,DESKTOP_FILE_PLACES_WIDTH-46,62};
        if(selected||pressed(a,id))veil(a,row,16,ORANGE,42);
        else desktop_file_row_glow(a,row,16);
        icon(a,devices?ICON_DRIVE:file_places[n].icon,row.x+12,row.y+14,34,ORANGE);
        ellipsis(a,row.x+62,row.y+19,row.w-74,desktop_files_own_frame?1:0,TEXT,label);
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

static void desktop_file_history_update(const App *a,const FileVolume *volume,unsigned target){
    unsigned count=desktop_files.history_count,current=desktop_files.history_current;
    if(strcmp(desktop_files.last_volume,volume->id)||strcmp(desktop_files.last_token,volume->token))count=0;
    if(target&&target<=count&&!strcmp(desktop_files.history[target-1],a->fs_path)){
        desktop_files.history_current=target-1;
        return;
    }
    if(count&&!strcmp(desktop_files.history[current],a->fs_path))return;
    count=count?current+1:0;
    if(count==G_N_ELEMENTS(desktop_files.history)){
        memmove(desktop_files.history,desktop_files.history+1,(count-1)*sizeof(desktop_files.history[0]));
        count--;
    }
    copy(desktop_files.history[count],sizeof(desktop_files.history[0]),a->fs_path);
    desktop_files.history_current=count;
    desktop_files.history_count=count+1;
}

static void desktop_file_list_ready(App *a){
    const FileRequest *q=&a->fs_request;
    if(q->folder_change){
        desktop_file_preview_clear();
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
    if(q->reveal_path[0]&&desktop_file_workspace(a)){
        desktop_file_preview_clear();
        for(int i=0;i<a->file_count;i++){
            if(!file_is_directory(&a->files[i])||strcmp(a->files[i].path,q->reveal_path))continue;
            desktop_file_preview_select(a,i,false);
            desktop_file_preview.refocus=true;
            int columns=file_list_columns(a),stride=file_list_stride(a),height=browser_viewport(a).h;
            int64_t row=(int64_t)(a->file_offset+i)/columns*stride;
            a->browser_scroll=row<a->browser_scroll?row:MAX(a->browser_scroll,row+stride-height);
            browser_clamp(a);
            break;
        }
    }
    if(desktop_files_window())desktop_file_history_update(a,volume,q->history_target);
    copy(desktop_files.last_volume,sizeof(desktop_files.last_volume),volume->id);
    copy(desktop_files.last_token,sizeof(desktop_files.last_token),volume->token);
    copy(desktop_files.last_path,sizeof(desktop_files.last_path),a->fs_path);
    const char *leaf=strrchr(a->fs_path,'/');
    const char *name=leaf&&leaf[1]?leaf+1:!strcmp(volume->id,"home")?tr("Home folder"):volume->label;
    copy(desktop_files.last_label,sizeof(desktop_files.last_label),name&&*name?name:volume->id);
}

static void desktop_file_hide(App *a){
    desktop_files.menu=FILE_MENU_NONE;
    desktop_files.menu_focus_pending=false;
    desktop_files.menu_return_action=desktop_files.refocus_action=0;
    desktop_file_preview_clear();
    if(a->screen==FILE_BROWSER&&!a->job.pid)desktop_file_remember(a);
    if(a->job.pid&&a->job.kind==J_FS_INVENTORY&&a->fs_request.folder_change)a->job_orphan=true;
}

/* --wallpaper-pick: Settings opens a Files window to choose the desktop wallpaper. */
static bool desktop_files_wallpaper_pick;

static void desktop_file_open(App *a,bool resume){
    a->qs.visible=false;
    if(a->fs_dirty||a->fs_new_file){screen(a,FILE_EDIT);return;}
    if(a->job.pid)return;
    FileRequest q={.kind=J_FS_INVENTORY,.folder_change=true};
    resume=resume&&desktop_file_resume_name();
    copy(q.volume,sizeof(q.volume),resume?desktop_files.last_volume:"home");
    copy(q.path,sizeof(q.path),resume?desktop_files.last_path:"/");
    if(desktop_files_wallpaper_pick&&desktop_files_window()){
        /* Start in Pictures; a photo's Set as background then sets the desktop's wallpaper. */
        desktop_files_wallpaper_pick=false;
        a->bg_pick=true;
        a->desktop_wallpaper_pick=desktop_independent_wallpaper();
        char *pictures=desktop_file_place_path(3);
        const char *home=g_get_home_dir();
        size_t length=strlen(home);
        if(!resume&&!strncmp(pictures,home,length)&&pictures[length]=='/'&&g_file_test(pictures,G_FILE_TEST_IS_DIR))
            copy(q.path,sizeof(q.path),pictures+length);
        g_free(pictures);
        toast(a,"Open a photo and choose Set as background");
    }
    if(resume)copy(q.volume_token,sizeof(q.volume_token),desktop_files.last_token);
    a->volume_scroll=0;
    a->fs_inventory_destination=FILE_VOLUMES;
    (void)start_files_request(a,&q);
}

/* Where this visit to Files began on the phone (2026-12-04, the owner, twice: «Back, when you came into Files from
   the main menu, must return to the menu»; «Back always returns to the menu you came into this one from»): Home's
   Files, Continue and Apps open a folder directly, from a page that is not Files'. Back in that very folder returns
   to that page, not up through a parent folder, the volume's page and the list of volumes nobody passed on the way
   in; a folder opened deeper steps back to it first. */
static struct {
    bool set;
    enum Screen origin;
    char volume[128],path[PATH_LEN];
} mobile_files_entry;

static bool mobile_files_back_out(App *a){
    if(!desktop_mobile_session||!mobile_files_entry.set||a->screen!=FILE_BROWSER||a->fs_select||
       desktop_files.menu!=FILE_MENU_NONE||browser_filtered(a))return false;
    const FileVolume *volume=current_volume(a);
    if(!volume||strcmp(volume->id,mobile_files_entry.volume)||strcmp(a->fs_path,mobile_files_entry.path))return false;
    /* still the folder that page opened: nothing of Files' lies between them on the trail */
    if(a->nav_depth<2||a->nav_trail[a->nav_depth-1]!=FILE_BROWSER||
       a->nav_trail[a->nav_depth-2]!=mobile_files_entry.origin)return false;
    mobile_files_entry.set=false;
    desktop_file_hide(a);
    reopen(a,mobile_files_entry.origin);
    return true;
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
    mobile_files_entry.set=desktop_mobile_session&&!files_screen(a->screen)&&nav_stays(a->screen);
    if(mobile_files_entry.set){
        mobile_files_entry.origin=a->screen;
        copy(mobile_files_entry.volume,sizeof(mobile_files_entry.volume),a->volumes[index>=0?index:home].id);
        copy(mobile_files_entry.path,sizeof(mobile_files_entry.path),q.path);
    }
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

enum {
    FILE_INK_TEXT=-1, FILE_INK_GRID=-2, FILE_INK_LIST=-3, FILE_INK_SORT_CHEVRON=-4,
    FILE_INK_NEW_FOLDER=-5, FILE_INK_MORE=-6, FILE_INK_TYPE=-7, FILE_INK_ROW_MORE=-8,
    FILE_INK_CAPTION_MIN=-9, FILE_INK_CAPTION_MAX=-10, FILE_INK_CAPTION_RESTORE=-11, FILE_INK_CAPTION_CLOSE=-12
};
typedef struct {
    Rect box,clip;
    int glyph,font;
    uint32_t color;
    bool centered,strong;
    const char *role, *artwork;
    char label[PATH_LEN];
} DesktopFileInk;
/* Caption, toolbar and headings, then four parts per loaded row. */
static DesktopFileInk desktop_file_ink[24+3+4*FILE_BATCH];
static unsigned desktop_file_ink_count;
static bool desktop_file_defer_ink;

static DesktopFileInk *desktop_file_queue_ink(const App *a,Rect box,int glyph,uint32_t color){
    if(!desktop_file_defer_ink||!desktop_files_own_frame||!desktop_file_workspace(a)||
       desktop_file_ink_count>=G_N_ELEMENTS(desktop_file_ink))return NULL;
    DesktopFileInk *part=&desktop_file_ink[desktop_file_ink_count++];
    part->box=box;
    part->clip=a->clip_active?a->clip:(Rect){0};
    part->glyph=glyph;
    part->color=color;
    return part;
}

static void desktop_file_row_icon(App *a,const FileEntry *entry,int x,int y){
    DesktopFileInk *part=w7_on()?NULL:
        desktop_file_queue_ink(a,(Rect){x,y,38,38},FILE_INK_TYPE,file_color(entry));
    if(!part){file_icon(a,entry,x,y);return;}
    part->artwork=file_material_icon(entry);
    if(ui_theme->material==MATERIAL_DAYLIGHT)part->color=ORANGE;
    else if(!strcmp(part->artwork,"image"))part->color=ui_theme->tile_ink[2];
    else if(!strcmp(part->artwork,"music"))part->color=ui_theme->tile_ink[3];
    else if(!strcmp(part->artwork,"video"))part->color=ui_theme->tile_ink[5];
}

static bool desktop_file_queue_label(const App *a,Rect box,int font,uint32_t color,const char *label,
                                     const char *role,bool centered){
    DesktopFileInk *part=desktop_file_queue_ink(a,box,FILE_INK_TEXT,color);
    if(!part)return false;
    part->font=font;
    part->role=role;
    part->centered=centered;
    part->strong=desktop_text_strong;
    copy(part->label,sizeof(part->label),tr(label));
    return true;
}

static void desktop_file_label(App *a,int x,int y,int width,int font,uint32_t color,
                               const char *label,const char *role){
    if(width>0&&!desktop_file_queue_label(a,(Rect){x,y,width,font_line[font]},font,color,label,role,false))
        ellipsis(a,x,y,width,font,color,label);
}

static void desktop_file_breadcrumb_separator(App *a,int x){
    if(!desktop_file_queue_ink(a,(Rect){x,226,20,20},ICON_CHEVRON,MUTED))
        icon(a,ICON_CHEVRON,x,226,20,MUTED);
}

static void desktop_file_breadcrumb(App *a){
    FileVolume *volume=current_volume(a);
    const char *root=volume&&volume->label[0]?volume->label:tr("Volume");
    if(volume&&!strcmp(volume->id,"home"))root=tr("Home folder");
    if(volume&&!strcmp(volume->id,"root"))root=tr("Linux filesystem");
    bool at_root=!strcmp(a->fs_path,"/")||!a->fs_path[0];
    int x=28;
    surface(a,(Rect){28,204,664,64},20,PANEL,0);
    raw_text(true);
    int font=desktop_files_own_frame?1:0;
    int root_width=at_root?564:178;
    if(!at_root&&desktop_files_own_frame){
        /* The control's start and end stay at the same logical coordinates across outputs. */
        DesktopText *layout=desktop_layout_scaled(root,font,-1,1,font_line[font],false,1.5);
        root_width=CLAMP((int)ceil(layout->measured/1.5)+26,178,240);
    }
    desktop_file_label(a,x+16,224,root_width-26,font,TEXT,root,"breadcrumb-root");
    raw_text(false);
    if(!at_root)register_labeled_button(a,(Rect){x,204,root_width,64},D_FILE_HOME,files_browse(a),0,root);
    x+=root_width;
    if(!at_root){
        const char *last_slash=strrchr(a->fs_path,'/');
        const char *leaf=last_slash?last_slash+1:a->fs_path;
        if(leaf>a->fs_path+1){
            char parent[PATH_LEN];
            copy(parent,sizeof(parent),a->fs_path);
            parent_path(parent);
            desktop_file_breadcrumb_separator(a,x+2);
            raw_text(true);
            const char *parent_slash=strrchr(parent,'/');
            const char *parent_label=parent_slash?parent_slash+1:parent;
            desktop_file_label(a,x+30,224,146,0,TEXT,parent_label,"breadcrumb-parent");
            raw_text(false);
            register_labeled_button(a,(Rect){x,204,180,64},D_FILE_PARENT,files_browse(a),0,parent_label);
            x+=180;
        }
        desktop_file_breadcrumb_separator(a,x+2);
        raw_text(true);
        desktop_file_label(a,x+30,224,590-x-32,0,TEXT,leaf,"breadcrumb-leaf");
        raw_text(false);
    }
    Rect edit={604,204,88,64};
    surface(a,edit,19,PANEL,D_FILE_PATH);
    if(!desktop_file_queue_label(a,(Rect){edit.x,edit.y+(edit.h-24)/2,edit.w,font_line[0]},0,
                                 TEXT,"Edit","breadcrumb-edit",true))
        centered(a,edit,0,TEXT,"Edit");
    register_labeled_button(a,edit,D_FILE_PATH,ui_free(a)&&files_browse(a),0,tr("Edit folder path"));
}

static int desktop_file_entry_index(const App *a){
    for(int n=0;n<a->file_count;n++)
        if(!strcmp(a->files[n].path,desktop_files.entry.path)&&
           !strcmp(a->files[n].token,desktop_files.entry.token))return n;
    return -1;
}

static void desktop_file_menu(App *a);
static void desktop_file_menu_overlay(App *a);

static void desktop_file_restore_focus(App *a){
    if(!desktop_files.refocus_action)return;
    for(int i=0;i<a->button_count;i++)
        if(a->buttons[i].enabled&&a->buttons[i].action==desktop_files.refocus_action){a->focus=i;break;}
    desktop_files.refocus_action=0;
}

/* These labels belong to the desktop Files presentation. */
static const char *desktop_file_word(const char *const labels[LANGUAGE_COUNT]){
    return labels[ui_language<LANGUAGE_COUNT?ui_language:0];
}

static void desktop_file_preview_draw(App *a){
    const int left=DESKTOP_FILE_PLACES_WIDTH+8, top=desktop_file_places_top(a);
    const int width=DESKTOP_FILE_PREVIEW_WIDTH-20;
    Rect panel={left,top+2,width,DESKTOP_FILE_PLACES_HEIGHT-4};
    shell_glass(a,panel,24);
    int index=desktop_file_preview_index(a);
    if(index<0){
        static const char *const select[LANGUAGE_COUNT]={"Select an item","Виберіть елемент","Ein Element auswählen",
            "Seleccionar un elemento","Sélectionner un élément","Wybierz element"};
        icon(a,ICON_IMAGE,left+width/2-26,top+92,52,MUTED);
        centered(a,(Rect){left+12,top+160,width-24,62},0,MUTED,desktop_file_word(select));
        return;
    }

    const FileEntry *entry=&a->files[index];
    bool picture=file_is_regular(entry)&&picture_file_name(entry->name);
    Rect image={left+16,top+16,width-32,172};
    surface(a,image,18,PANEL2,0);
    int w=desktop_file_preview.width,h=desktop_file_preview.height;
    if(w&&h&&desktop_file_preview.image){
        double scale=fmin((double)image.w/w,(double)image.h/h);
        int fit_w=MAX(1,(int)lround(w*scale)),fit_h=MAX(1,(int)lround(h*scale));
        Rect fit={image.x+(image.w-fit_w)/2,image.y+(image.h-fit_h)/2,fit_w,fit_h};
        rectangle(a,fit,PHOTO_BACK);
        const uint32_t *pixels=(const uint32_t *)(desktop_file_preview.image+16);
        int px=nx(fit.x),py=nx(fit.y),pw=nx(fit.w),ph=nx(fit.h);
        for(int y=0;y<ph;y++){
            uint32_t *target=a->pixels+(size_t)(py+y)*NW+px;
            const uint32_t *line=pixels+(size_t)(y*h/ph)*w;
            for(int x=0;x<pw;x++)target[x]=line[x*w/pw];
        }
    }else{
        file_icon(a,entry,image.x+(image.w-38)/2,image.y+46);
        if(picture&&desktop_file_preview.pid&&!desktop_file_preview.stopping){
            centered(a,(Rect){image.x+8,image.y+91,image.w-16,38},0,MUTED,"…");
        }
    }
    raw_text(true);ellipsis(a,left+16,top+202,width-32,1,TEXT,entry->name);raw_text(false);
    char size[64],date[64];
    if(file_is_regular(entry))human_bytes(entry->size,size,sizeof(size));
    else copy(size,sizeof(size),tr(file_type_label(entry)));
    file_row_date(a,entry,date,sizeof(date));
    raw_text(true);
    ellipsis(a,left+16,top+244,width-32,0,MUTED,size);
    ellipsis(a,left+16,top+274,width-32,0,MUTED,date);
    raw_text(false);
    button(a,(Rect){left+16,top+306,width-32,38},"Open",D_FILE_PREVIEW_OPEN,ui_free(a),false,0);
}

static void desktop_file_view_button(App *a,Rect r){
    static const char *const grid[LANGUAGE_COUNT]={"Grid","Сітка","Raster","Cuadrícula","Grille","Siatka"};
    static const char *const list[LANGUAGE_COUNT]={"List","Список","Liste","Lista","Liste","Lista"};
    surface(a,r,20,PANEL,D_FILE_VIEW);
    int x=r.x+r.w/2-17,y=r.y+r.h/2-15;
    if(desktop_file_queue_ink(a,(Rect){x,y-2,34,34},desktop_files_grid?FILE_INK_LIST:FILE_INK_GRID,TEXT));
    else if(mainline_material_draw_named(a,desktop_files_grid?"list-view":"grid-view",x,y-2,34,TEXT));
    else if(desktop_files_grid){
        for(int i=0;i<3;i++)vector_line(a,x,y+i*13,x+34,y+i*13,3,TEXT);
    }else{
        for(int i=0;i<4;i++)tile_outline(a,(Rect){x+(i%2)*20,y+(i/2)*19,14,13},3,2,TEXT,255);
    }
    register_labeled_button(a,r,D_FILE_VIEW,!a->job.pid,0,desktop_file_word(desktop_files_grid?list:grid));
}

static void desktop_file_browser(App *a){
    bool sidebar=desktop_file_has_sidebar(a);
    bool workspace=desktop_file_workspace(a);
    bool reflow_list=desktop_file_reflow_list(a);
    if(!workspace)status_row(a);
    bool history=desktop_files_window()&&!a->fs_select;
    bool can_back=!history||desktop_file_history_available(a,-1);
    int back=history?D_FILE_HISTORY_BACK:A_BACK;
    int toolbar_y=desktop_files_own_frame?111:108;
    int toolbar_height=desktop_files_own_frame?70:76;
    Rect back_button={28,toolbar_y,76,toolbar_height};
    surface(a,back_button,25,PANEL,back);
    uint32_t back_ink=can_back?TEXT:MUTED;
    if(!desktop_file_queue_ink(a,(Rect){49,129,34,34},ICON_BACK,back_ink))
        icon(a,ICON_BACK,49,129,34,back_ink);
    register_labeled_button(a,back_button,back,can_back,0,tr("Back"));
    if(!workspace)text(a,124,111,3,TEXT,"Files");
    else{
        Rect terminal={120,toolbar_y,190,toolbar_height};
        bool terminal_on=ui_free(a)&&!a->fs_select&&files_browse(a);
        /* the approved toolbar: the action's icon beside its label */
        rounded(a,terminal,terminal.h/2>44?44:terminal.h/2,PANEL2);
        if(terminal_on&&pressed(a,D_FILE_TERMINAL)&&!desktop_pc_glass())veil(a,terminal,terminal.h/2,0xffffffu,24);
        Rect symbol={terminal.x+20,terminal.y+(terminal.h-32)/2,32,32};
        Rect label={terminal.x+64,terminal.y+(terminal.h-30)/2,terminal.w-80,36};
        uint32_t symbol_ink=terminal_on?ORANGE:MUTED,label_ink=terminal_on?TEXT:MUTED;
        if(!desktop_file_queue_ink(a,symbol,ICON_TERMINAL,symbol_ink))
            icon(a,ICON_TERMINAL,symbol.x,symbol.y,symbol.w,symbol_ink);
        desktop_file_label(a,label.x,label.y,label.w,desktop_files_own_frame?1:0,label_ink,"Terminal","label");
        register_labeled_button(a,terminal,D_FILE_TERMINAL,terminal_on,0,tr("Terminal"));
        desktop_file_view_button(a,(Rect){324,toolbar_y,76,toolbar_height});
        bool new_folder=!a->job.pid&&files_writable(a)&&!a->fs_select;
        Rect key={412,toolbar_y,180,toolbar_height};
        if(desktop_files_own_frame&&ui_theme->material==MATERIAL_DAYLIGHT&&new_folder){
            int previous_tone=fx_tone;
            fx_tone=1;
            desktop_tile_surface(a,key,22,A_FS_MKDIR);
            fx_tone=previous_tone;
            Rect new_folder_icon={key.x+18,key.y+(key.h-32)/2,34,34};
            if(!desktop_file_queue_ink(a,new_folder_icon,FILE_INK_NEW_FOLDER,ORANGE)){
                icon(a,A_FILES,new_folder_icon.x,new_folder_icon.y,32,ORANGE);
                vector_line(a,key.x+44,key.y+key.h/2+2,key.x+44,key.y+key.h/2+14,2,ORANGE);
                vector_line(a,key.x+38,key.y+key.h/2+8,key.x+50,key.y+key.h/2+8,2,ORANGE);
            }
            desktop_file_label(a,key.x+58,key.y+(key.h-26)/2,key.w-66,0,TEXT,"New folder","new-folder-label");
            register_labeled_button(a,key,A_FS_MKDIR,true,0,tr("New folder"));
        }else button(a,key,"New folder",A_FS_MKDIR,new_folder,true,0);
    }
    Rect more={608,toolbar_y,84,toolbar_height};
    surface(a,more,24,PANEL,D_FILE_OPTIONS);
    if(!desktop_file_queue_ink(a,(Rect){more.x+(more.w-36)/2,more.y+(more.h-36)/2,36,36},FILE_INK_MORE,TEXT))
        desktop_file_more_dots(a,more,TEXT);
    register_labeled_button(a,more,D_FILE_OPTIONS,!a->job.pid,0,tr("Folder actions"));
    desktop_file_breadcrumb(a);

    bool details_toggle=desktop_file_details_button(a);
    Rect search=desktop_file_search_box(a);
    Rect sort={search.x+search.w+12,286,details_toggle?168:220,70};
    desktop_tile_surface(a,search,23,A_FS_QUERY);
    Rect search_icon={48,305,34,34};
    if(!desktop_file_queue_ink(a,search_icon,ICON_SEARCH,ORANGE))
        icon(a,ICON_SEARCH,search_icon.x,search_icon.y,search_icon.w,ORANGE);
    glass_close_inlay(a,search,search_icon);
    if(!reflow_list){
        const bool query=a->fs_query[0]!=0;
        const char *label=query?a->fs_query:"Search in folder";
        const int font=!query&&desktop_files_own_frame?1:0;
        const uint32_t ink=query?TEXT:MUTED;
        raw_text(query);
        if(w7_on())ellipsis(a,99,307,search.w-84,font,ink,label);
        else desktop_file_label(a,99,307,search.w-84,font,ink,label,NULL);
        raw_text(false);
    }
    register_labeled_button(a,search,A_FS_QUERY,!a->job.pid&&!a->fs_select,0,tr("Search in folder"));
    surface(a,sort,23,PANEL,D_FILE_SORT);
    const char *sort_label=a->fs_filters.sort?browser_sort_short[a->fs_filters.sort]:"By name";
    desktop_file_label(a,sort.x+16,sort.y+22,sort.w-46,desktop_files_own_frame?1:0,TEXT,sort_label,"sort-label");
    int cx=sort.x+sort.w-20,cy=sort.y+sort.h/2;
    if(!desktop_file_queue_ink(a,(Rect){cx-8,cy-8,16,16},FILE_INK_SORT_CHEVRON,MUTED)){
        vector_line(a,cx-6,cy-3,cx,cy+3,2,MUTED);vector_line(a,cx,cy+3,cx+6,cy-3,2,MUTED);
    }
    register_labeled_button(a,sort,D_FILE_SORT,!a->job.pid&&!a->fs_select,0,tr(desktop_file_sort_label));
    if(details_toggle)
        button(a,(Rect){544,286,148,70},"Details",D_FILE_PREVIEW,!a->job.pid,desktop_file_preview.enabled,0);

    browser_clamp(a);
    Rect view=browser_viewport(a);
    int columns=file_list_columns(a),stride=file_list_stride(a);
    int selected=workspace?desktop_file_preview_index(a):-1;
    int64_t extent=browser_extent(a);
    if(workspace&&columns==1){
        static const char *const size[LANGUAGE_COUNT]={"Size","Розмір","Größe","Tamaño","Taille","Rozmiar"};
        surface(a,(Rect){view.x,FILE_LIST_TOP,view.w,40},12,PANEL,0);
        int heading=FILE_LIST_TOP+7;
        desktop_file_label(a,86,heading,249,0,MUTED,"Name",NULL);
        desktop_file_label(a,347,heading,190,0,MUTED,"Modified",NULL);
        desktop_file_label(a,548,heading,84,0,MUTED,desktop_file_word(size),NULL);
    }
    Rect pane=view;
    if(!workspace||NH==NATIVE_HEIGHT)
        pane.h=a->file_total?(extent<view.h?(int)extent:view.h):120;
    surface(a,pane,25,PANEL,0);
    a->clip_active=true;a->clip=pane;
    for(unsigned index=(unsigned)(a->browser_scroll/stride*columns);index<a->file_total;index++){
        int y=view.y+(int)((int64_t)(index/columns)*stride-a->browser_scroll);
        if(y>=view.y+view.h)break;
        if(columns==1&&index>0&&y>=pane.y)
            canvas_rect(a->pixels,canvas_bounds(a),nx(48),nx(y),nx(672),nx(y)+1,EDGE,130);
        if(index<a->file_offset||index-a->file_offset>=(unsigned)a->file_count)continue;
        int n=(int)(index-a->file_offset);
        const FileEntry *entry=&a->files[n];
        const int action=(workspace&&!a->fs_select?D_FILE_PREVIEW_ROW:A_FS_ENTRY)+n;
        char bytes[64];
        human_bytes(entry->size,bytes,sizeof(bytes));
        const char *detail=file_is_regular(entry)?bytes:tr(file_type_label(entry));
        Rect row;
        if(columns>1){
            int card=(view.w-16)/columns;
            row=(Rect){view.x+8+(int)(index%columns)*card,y+3,card-12,stride-14};
            surface(a,row,16,(n==selected||entry_selected(a,entry))?PANEL2:PANEL,0);
            if(n==selected)tile_outline(a,row,16,2,ORANGE,220);
            desktop_file_row_icon(a,entry,row.x+16,y+17);
            raw_text(true);
            if(w7_on())ellipsis(a,row.x+16,y+71,row.w-32,0,TEXT,entry->name);
            else desktop_file_label(a,row.x+16,y+71,row.w-32,0,TEXT,entry->name,NULL);
            raw_text(false);
        }else if(workspace){
            row=desktop_files_own_frame?(Rect){38,y,a->fs_select?644:565,stride}:
                (Rect){38,y+3,a->fs_select?644:596,stride-7};
            if(pressed(a,action)||n==selected||entry_selected(a,entry))veil(a,row,12,ORANGE,n==selected?62:34);
            else desktop_file_row_glow(a,row,12);
            desktop_file_row_icon(a,entry,45,y+15);
            char date[64];file_row_date(a,entry,date,sizeof(date));
            raw_text(true);
            if(!reflow_list)
                ellipsis(a,90,y+(desktop_files_own_frame?21:23),249,desktop_files_own_frame?1:0,TEXT,entry->name);
            desktop_file_label(a,347,y+23,190,0,MUTED,date,NULL);
            /* a folder has no size of its own: a dash, as the render 01 has it, not an empty cell */
            desktop_file_label(a,548,y+23,84,0,MUTED,file_is_regular(entry)?detail:"—",NULL);
            raw_text(false);
        }else{
            row=(Rect){38,y+3,a->fs_select?644:544,stride-8};
            if(pressed(a,action)||entry_selected(a,entry))veil(a,row,14,ORANGE,34);
            else desktop_file_row_glow(a,row,14);
            file_icon(a,entry,55,y+34);
            raw_text(true);
            ellipsis(a,116,y+17,444,1,TEXT,entry->name);
            ellipsis(a,116,y+64,444,0,MUTED,detail);
            raw_text(false);
        }
        register_labeled_button(a,row,action,files_browse(a),0,entry->name);
        if(n==selected&&desktop_file_preview.refocus&&a->button_count>0&&
           a->buttons[a->button_count-1].action==action){
            a->focus=a->button_count-1;
            desktop_file_preview.refocus=false;
        }
        if(a->fs_select){
            int cx=columns>1?row.x+row.w-30:649,cy=y+(workspace?33:53);
            if(entry_selected(a,entry))icon(a,ICON_CHECK,cx-18,cy-18,36,ORANGE);
            else vector_circle(a,cx,cy,14,3,LINE);
        }else{
            Rect menu=columns>1?(desktop_files_own_frame?(Rect){row.x+row.w-79,y+8,70,70}:
                (Rect){row.x+row.w-49,y+12,40,44}):
                workspace?(desktop_files_own_frame?(Rect){620,y,70,70}:(Rect){641,y+11,40,48}):
                (Rect){590,y+17,82,76};
            /* a list row's actions are three dots on the row itself (the render 01); the key shows, and glows, under
               the pointer or held down */
            bool bare=workspace&&columns==1;
            if(!bare||pressed(a,D_FILE_CONTEXT+n)||(a->mouse_shown&&inside(menu,a->mouse_x,a->mouse_y)))
                surface(a,menu,17,PANEL,D_FILE_CONTEXT+n);
            if(bare){
                const int size=menu.h>=60?36:28;
                Rect mark={menu.x+(menu.w-size)/2,menu.y+(menu.h-size)/2,size,size};
                if(w7_on()||!desktop_file_queue_ink(a,mark,FILE_INK_ROW_MORE,MUTED))
                    desktop_file_more_dots(a,menu,MUTED);
            }else{
                Rect mark={menu.x,menu.y+(menu.h-24)/2,menu.w,font_line[0]};
                if(columns<=1||w7_on()||!desktop_file_queue_label(a,mark,0,TEXT,"…",NULL,true))
                    centered(a,menu,0,TEXT,"…");
            }
            char label[320];
            snprintf(label,sizeof(label),tr("Actions for %s"),entry->name);
            register_labeled_button(a,menu,D_FILE_CONTEXT+n,!a->job.pid&&files_browse(a),0,label);
        }
    }
    if(!a->file_total&&!reflow_list){
        raw_text(true);
        centered(a,(Rect){48,view.y+16,624,86},0,MUTED,desktop_file_empty_label(a));
        raw_text(false);
    }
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
        if(!workspace)button(a,(Rect){386,row,306,76},"New folder",A_FS_MKDIR,!a->job.pid&&files_writable(a),true,0);
        if(a->fs_restore_batch[0])button(a,(Rect){28,row-66,318,58},"Restore from Trash",D_TRASH_RESTORE,ui_free(a),false,0);
        else files_note(a,row-44);
    }
    if(sidebar)desktop_file_sidebar(a);
    if(desktop_file_preview_visible(a))desktop_file_preview_draw(a);
    if(desktop_file_fixed_menu(a))desktop_file_menu_overlay(a);
    else if(desktop_files.menu!=FILE_MENU_NONE)desktop_file_menu(a);
    else desktop_file_restore_focus(a);
}

static const char *const desktop_file_orders[]={"By name","Newest first","Oldest first","Largest first"};

typedef struct {const char *label;int id;bool enabled,selected;} FileMenuAction;

static int desktop_file_menu_count(const App *a){
    if(desktop_files.menu==FILE_MENU_FOLDER&&!a->fs_select&&!desktop_mobile_session)return 6;
    return desktop_files.menu==FILE_MENU_SORT?4:desktop_files.menu==FILE_MENU_ENTRY||!a->fs_select?5:3;
}

static int desktop_file_menu_actions(App *a,FileMenuAction items[6],const char **title){
    static const char *const folder_labels[]={"Paste","Volumes","Edit folder path","New text file","Select all","Refresh"};
    static const int folder_actions[]={D_FILE_PASTE,D_FILE_VOLUMES,D_FILE_PATH,A_FS_NEW_FILE,D_FILE_ALL,A_FS_REFRESH};
    static const char *const selection_labels[]={"Select all","Archive","Cancel"};
    static const int selection_actions[]={D_FILE_ALL,A_FS_SEL_ARCHIVE,A_FS_SEL_CANCEL};
    static const char *const entry_labels[]={"Open","Select","Copy","Move","Properties"};
    static const int entry_actions[]={D_FILE_OPEN,D_FILE_SELECT,D_FILE_COPY,D_FILE_MOVE,D_FILE_PROPERTIES};
    bool sorting=desktop_files.menu==FILE_MENU_SORT, entry=desktop_files.menu==FILE_MENU_ENTRY;
    int first=desktop_mobile_session?1:0;
    const char *const *labels=sorting?desktop_file_orders:entry?entry_labels:a->fs_select?selection_labels:folder_labels+first;
    const int *actions=entry?entry_actions:a->fs_select?selection_actions:folder_actions+first;
    int count=desktop_file_menu_count(a);
    *title=entry?desktop_files.entry.name:tr(sorting?desktop_file_sort_label:"Folder actions");
    bool entry_valid=!entry||desktop_file_entry_index(a)>=0;
    for(int i=0;i<count;i++){
        int action=sorting?D_FILE_SORT_ITEM+i:actions[i];
        const char *label=labels[i];
        bool enabled=!a->job.pid&&entry_valid;
        if(action==D_FILE_ALL&&a->fs_select_all&&!a->fs_sel_count)label="Select none";
        if(action==A_FS_NEW_FILE||action==D_FILE_MOVE)enabled=enabled&&files_writable(a);
        if(action==D_FILE_PASTE)enabled=enabled&&desktop_file_can_paste(a);
        if(action==A_FS_SEL_ARCHIVE)enabled=sel_total(a)>0&&next_writable_volume(a,-1)>=0;
        if(action==D_FILE_ALL)enabled=enabled&&a->file_total>0&&!browser_filtered(a);
        items[i]=(FileMenuAction){label,action,enabled,sorting&&a->fs_filters.sort==(unsigned)i};
    }
    return count;
}

static void desktop_file_menu_initial_focus(App *a){
    if(desktop_files.menu_focus_pending){
        a->focus=-1;
        for(int i=0;i<a->button_count;i++)
            if(a->buttons[i].enabled&&a->buttons[i].action!=D_FILE_MENU_CLOSE){a->focus=i;break;}
        desktop_files.menu_focus_pending=false;
    }
}

static void desktop_file_menu(App *a){
    FileMenuAction actions[6];
    const char *title;
    int count=desktop_file_menu_actions(a,actions,&title);
    bool desktop=desktop_file_workspace(a);
    int step=desktop?62:90;
    int header=desktop?75:98;
    int height=header+count*step+(desktop?20:24);
    int y=desktop?(DESKTOP_FILE_TOOLBAR+file_list_bottom(a)-height)/2:shell_bottom(a)-count*90-136;
    a->button_count=0;
    int top=desktop?DESKTOP_FILE_TOOLBAR:0;
    veil(a,(Rect){0,top,CW,desktop?file_list_bottom(a)-top:CH},0,0x000000u,115);
    shell_glass(a,(Rect){28,y,664,height},30);
    int title_y=y+(desktop?25:33);
    raw_text(true);ellipsis(a,54,title_y,504,1,TEXT,title);raw_text(false);
    Rect close={594,y+12,78,desktop?52:72};
    surface(a,close,21,PANEL,D_FILE_MENU_CLOSE);
    centered(a,close,0,TEXT,"×");
    register_labeled_button(a,close,D_FILE_MENU_CLOSE,true,0,tr("Close"));
    for(int i=0;i<count;i++)
        button(a,(Rect){48,y+header+i*step,624,desktop?52:76},actions[i].label,actions[i].id,
               actions[i].enabled,actions[i].selected,0);
    desktop_file_menu_initial_focus(a);
}

#include "mobile_files.h"
#include "desktop_file_dialog.h"
#include "mobile_text.h"
#include "desktop_file_leaf.h"

static void desktop_file_path_prompt(App *a){
    bool creating=a->fs_prompt_kind==J_FS_MKDIR;
    const char *error=desktop_file_mkdir_error(a);
    if(desktop_file_workspace(a)){
        desktop_file_browser(a);
        a->button_count=0;
        int bottom=file_list_bottom(a);
        int extra=desktop_file_mkdir_prompt(a)?64:0;
        int height=310+extra;
        int y=(DESKTOP_FILE_TOOLBAR+bottom-height)/2;
        veil(a,(Rect){0,DESKTOP_FILE_TOOLBAR,CW,bottom-DESKTOP_FILE_TOOLBAR},0,0x000000u,115);
        shell_glass(a,(Rect){12,y,696,height},24);
        text(a,36,y+20,1,TEXT,creating?"New folder":"Folder path");
        account_field(a,y+74,creating?"Folder name":"Folder path",a->fs_prompt,false,true,A_FS_CARET);
        if(error)wrapped(a,36,y+214,648,0,RED,error,2);
        button(a,(Rect){28,y+228+extra,256,64},"Cancel",A_BACK,ui_free(a),false,0);
        button(a,(Rect){304,y+228+extra,388,64},creating?"Create folder":"Open folder",A_FS_PROMPT_NEXT,
               !a->job.pid&&a->fs_prompt[0],true,0);
        return;
    }
    heading(a,creating?"New folder":"Folder path",creating?NULL:tr("Volume-relative path"),true);
    account_field(a,236,creating?"Folder name":"Folder path",a->fs_prompt,false,true,A_FS_CARET);
    if(error)wrapped(a,36,384,648,0,RED,error,2);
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
    if(id==D_FILE_HISTORY_BACK){desktop_file_history_go(a,-1);return true;}
    if(id==D_FILE_PREVIEW){
        desktop_file_preview.enabled=!desktop_file_preview.enabled;
        if(!desktop_file_preview.enabled){desktop_file_preview_discard();desktop_file_preview.attempted=false;}
        a->dirty=true;return true;
    }
    if(id==D_FILE_VIEW){
        int current=desktop_file_preview_index(a);
        desktop_files_grid=!desktop_files_grid;
        int64_t row=current>=0?(int64_t)(a->file_offset+current)/file_list_columns(a)*file_list_stride(a):0;
        browser_scroll_to(a,row);
        return true;
    }
    int preview=desktop_file_row_index(id,D_FILE_PREVIEW_ROW,a->file_count);
    if(preview>=0){
        if(!a->job.pid)desktop_file_preview_select(a,preview,desktop_file_mouse_release);
        return true;
    }
    if(id==D_FILE_PREVIEW_OPEN){
        int index=desktop_file_preview_index(a);
        if(index>=0&&!a->job.pid)tap_action(a,A_FS_ENTRY+index);
        return true;
    }
    if(id>=D_FILE_PLACE&&id<D_FILE_PLACE+(int)G_N_ELEMENTS(file_places)){
        desktop_file_visit_place(a,(unsigned)(id-D_FILE_PLACE));
        return true;
    }
    if(id==D_FILE_TERMINAL){
        FileVolume *volume=current_volume(a);
        if(ui_free(a)&&!a->fs_select&&volume&&volume->mounted){
            char *directory=g_build_filename(volume->mountpoint,a->fs_path,NULL);
            if(desktop_mobile_session&&!desktop_window_page){
                /* the phone's Terminal page: a new shell starts there, a running one is taken there */
                static char folder[PATH_MAX];
                copy(folder,sizeof(folder),directory);
                if(shell_terminal_alive()){
                    char *quoted=g_shell_quote(folder);
                    snprintf(a->terminal_command,sizeof(a->terminal_command),"cd %s\n",quoted);
                    g_free(quoted);
                }else shell_terminal_directory=folder;
                tap_action(a,A_TERMINAL);
            }else{
                char *argv[]={"mainline-shell","--desktop-page","terminal","--directory",directory,NULL};
                if(!g_spawn_async(NULL,argv,NULL,G_SPAWN_SEARCH_PATH,NULL,NULL,NULL,NULL))
                    toast(a,"Could not start the terminal");
            }
            g_free(directory);
        }
        return true;
    }
    if(id==D_FILE_MENU_CLOSE||(id==A_BACK&&desktop_files.menu!=FILE_MENU_NONE)){
        int restore=desktop_files.menu_return_action;
        if(desktop_files.menu==FILE_MENU_ENTRY&&
           (desktop_file_row_index(restore,D_FILE_PREVIEW_ROW,FILE_BATCH)>=0||
            desktop_file_row_index(restore,D_FILE_CONTEXT,FILE_BATCH)>=0)){
            int entry=desktop_file_entry_index(a);
            restore=entry>=0?(mobile_files_fixed(a)?D_FILE_CONTEXT:D_FILE_PREVIEW_ROW)+entry:0;
        }
        desktop_files.refocus_action=restore;
        desktop_files.menu_return_action=0;
        desktop_files.menu_focus_pending=false;
        desktop_files.menu=FILE_MENU_NONE;a->focus=-1;a->dirty=true;return true;
    }
    if(id==D_FILE_OPTIONS||id==D_FILE_SORT||(id>=D_FILE_CONTEXT&&id<D_FILE_CONTEXT+FILE_BATCH)){
        if(a->job.pid)return true;
        stop_inertia(a,"file-menu");
        desktop_files.menu_at_pointer=false;
        if(mobile_files_fixed(a))desktop_files.menu_return_action=id;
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
        desktop_files.menu_return_action=0;
        desktop_files.menu_focus_pending=false;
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

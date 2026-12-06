/* SPDX-License-Identifier: MIT */
#ifndef MAINLINE_MOBILE_FILES_H
#define MAINLINE_MOBILE_FILES_H

/* a light modal dim: the sheet stands out without turning the pastel rows to a muddy grey (2026-12-04) */
enum { MOBILE_FILES_ROW_LP=64, MOBILE_FILES_ROW_GAP_LP=8, MOBILE_FILES_SCRIM_ALPHA=60 };
enum { MOBILE_VOLUME_ROW_STEP=MOBILE_CONTROL_LP+MOBILE_FILES_ROW_GAP_LP };

static bool mobile_files_fixed(const App *a){
    return desktop_mobile_session&&desktop_mode&&!desktop_window_page&&a->screen==FILE_BROWSER&&
        !files_picking(a)&&!w7_on()&&!a->locked&&!a->qs.visible&&!a->bt.pairing_kind&&!a->mu.output_sheet&&
        !a->mu.device_sheet&&!task_shown(a)&&desktop_file_output_width>=320&&
        desktop_file_output_height>=360;
}

static bool mobile_files_wide(void){return mobile_home_width()>=620;}

static bool mobile_file_volumes_fixed(const App *a){
    return desktop_mobile_session&&desktop_mode&&!desktop_window_page&&a->screen==FILE_VOLUMES&&
        !w7_on()&&!a->locked&&!a->qs.visible&&!a->source_sheet&&!a->bt.pairing_kind&&!a->mu.output_sheet&&
        !a->mu.device_sheet&&!task_shown(a)&&desktop_file_output_width>=320&&desktop_file_output_height>=320;
}

static int mobile_file_volumes_columns(void){
    return mobile_files_wide()?2:1;
}

static int mobile_file_volumes_status_height(void){
    return MOBILE_HOME_STATUS_HEIGHT;
}

static int64_t mobile_file_volumes_extent(const App *a){
    int columns=mobile_file_volumes_columns();
    int rows=(a->volume_count+columns-1)/columns;
    return rows>0?(int64_t)rows*MOBILE_VOLUME_ROW_STEP-MOBILE_FILES_ROW_GAP_LP:0;
}

static int mobile_file_volumes_bottom(const App *a){
    return tab_bar_shown(a)?mobile_home_nav_top(a):
           mobile_home_height()-(a->nav_mode==NAV_GESTURES?MOBILE_HOME_GESTURE:4);
}

static Rect mobile_file_volumes_view(const App *a){
    int pad=MOBILE_PAGE_MARGIN_LP,gap=MOBILE_GRID_GAP_LP;
    int top=MOBILE_HOME_STATUS_HEIGHT+MOBILE_CONTROL_LP+48;
    int bottom=mobile_file_volumes_bottom(a)-gap;
    if(mobile_file_internal_index(a)>=0)bottom-=MOBILE_CONTROL_LP+gap;
    return (Rect){pad,top,mobile_home_width()-2*pad,MAX(0,bottom-top)};
}

static const char *mobile_file_volumes_status(const App *a){
    if(mobile_file_inventory_pending(a))return tr("Reading storage volumes...");
    if(a->fs_status[0])return a->fs_status;
    if(!a->mobile_volume_inventory_fresh)return tr("No volume inventory received. Tap Refresh to try again.");
    if(!a->volume_count)return tr("No volumes");
    return NULL;
}

static const char *mobile_file_volume_status(const FileVolume *v){
    if(v->mounted)return tr(v->read_only||!v->write_supported?"Mounted read-only":"Mounted with write access");
    if(v->mountable)return tr("Not mounted");
    return v->reason[0]?v->reason:tr("File browsing unavailable");
}

static int mobile_file_volume_icon(const FileVolume *v){
    if(!strncmp(v->id,"usb-",4)||!strncmp(v->id,"udisks-",7))return ICON_DRIVE_USB;
    switch(volume_kind(v)){
    case V_SD:return ICON_DRIVE_SD;
    case V_LOCKED:return ICON_DRIVE_LOCKED;
    case V_RAW:case V_UNSUPPORTED:return ICON_DRIVE_ERROR;
    default:return ICON_DRIVE;
    }
}

static int mobile_files_stride(void){return MOBILE_FILES_ROW_LP+MOBILE_FILES_ROW_GAP_LP;}
static int64_t mobile_files_extent(const App *a){
    return (int64_t)a->file_total*mobile_files_stride()-MOBILE_FILES_ROW_GAP_LP;
}

static int mobile_files_footer(const App *a){
    return mobile_home_nav_top(a)-MOBILE_GRID_GAP_LP-MOBILE_CONTROL_LP;
}

static Rect mobile_files_viewport(const App *a){
    int pad=MOBILE_PAGE_MARGIN_LP,gap=MOBILE_GRID_GAP_LP;
    int top=MOBILE_HOME_STATUS_HEIGHT+(MOBILE_CONTROL_LP+gap)*(mobile_files_wide()?2:3);
    int bottom=mobile_files_footer(a)-gap-(a->fs_status[0]||a->fs_restore_batch[0]?MOBILE_CONTROL_LP+gap:0);
    if(mobile_files_wide()&&!a->fs_select&&!desktop_files.clipboard.text_file[0]&&!a->fs_status[0]&&!a->fs_restore_batch[0])
        bottom=mobile_home_nav_top(a)-gap;
    return (Rect){pad,top,mobile_home_width()-2*pad,MAX(0,bottom-top)};
}

static void mobile_files_action_button(App *a,Rect r,int action,int glyph,const char *label,bool enabled,int tone){
    desktop_settings_tile(a,r,action,14,tone);
    int indent=glyph?42:9;
    uint32_t color=enabled?TEXT:MUTED;
    if(glyph)mobile_fixed_icon(a,glyph,r.x+10,r.y+(r.h-MOBILE_ICON_LP)/2,MOBILE_ICON_LP,enabled?ORANGE:MUTED);
    mobile_home_label(a,(Rect){r.x+indent,r.y,r.w-indent-9,r.h},MOBILE_FONT_BODY,2,color,label,!glyph);
    register_labeled_button(a,r,action,enabled,0,label);
}

static void render_mobile_file_volumes(App *a,const char *title,const char *subtitle){
    char clock[24],date[128];
    clock_text(a,clock,sizeof(clock),date,sizeof(date));
    mobile_home_status(a,clock);
    int pad=MOBILE_PAGE_MARGIN_LP,touch=MOBILE_CONTROL_LP,gap=MOBILE_GRID_GAP_LP;
    int width=mobile_home_width()-2*pad,top=MOBILE_HOME_STATUS_HEIGHT;
    mobile_home_button(a,(Rect){pad,top,touch,touch},A_BACK,ICON_BACK,tr("Back"),true);
    mobile_home_label(a,(Rect){pad+touch+gap,top,width-2*(touch+gap),touch},MOBILE_HOME_TITLE_FONT,1,TEXT,tr(title),false);
    mobile_home_button(a,(Rect){pad+width-touch,top,touch,touch},A_FS_REFRESH,ICON_ROTATE,tr("Refresh volumes"),
                       files_browse(a)&&!mobile_file_inventory_pending(a));
    const char *status=mobile_file_volumes_status(a);
    mobile_home_label(a,(Rect){pad,top+touch+5,width,38},MOBILE_FONT_SECONDARY,2,MUTED,
                      status?status:tr(shell_picking(a)?subtitle:"Storage"),false);

    a->volume_scroll=(int64_t)scroll_clamp((double)a->volume_scroll,(double)volume_max_scroll(a));
    Rect view=mobile_file_volumes_view(a);
    int columns=mobile_file_volumes_columns(),card=(view.w-gap*(columns-1))/columns;
    int first=(int)(a->volume_scroll/MOBILE_VOLUME_ROW_STEP)*columns;
    a->clip=view;a->clip_active=true;
    for(int i=first;i<a->volume_count;i++){
        int y=view.y+(i/columns)*MOBILE_VOLUME_ROW_STEP-(int)a->volume_scroll;
        if(y>=view.y+view.h)break;
        FileVolume *v=&a->volumes[i];
        Rect row={view.x+(i%columns)*(card+gap),y,card,touch};
        int id=A_FS_VOLUME_ITEM+i;
        bool enabled=volume_enabled(a,v);
        const char *label=v->label[0]?v->label:v->id;
        const char *access=v->mounted?tr(v->read_only||!v->write_supported?"Read-only":"Read and write"):
                           mobile_file_volume_status(v);
        char size[64],detail[256];
        human_bytes(v->bytes,size,sizeof(size));
        if(v->bytes)snprintf(detail,sizeof(detail),"%s · %s",access,size);
        else copy(detail,sizeof(detail),access);
        desktop_settings_tile(a,row,id,14,enabled?i%6:-1);
        mobile_fixed_icon(a,mobile_file_volume_icon(v),row.x+10,row.y+12,MOBILE_ICON_LP,enabled?ORANGE:MUTED);
        int text_width=row.w-78;
        mobile_home_label(a,(Rect){row.x+44,row.y+2,text_width,24},MOBILE_FONT_BODY,1,enabled?TEXT:MUTED,label,false);
        mobile_home_label(a,(Rect){row.x+44,row.y+23,text_width,22},MOBILE_FONT_SECONDARY,1,MUTED,detail,false);
        if(enabled)mobile_fixed_icon(a,ICON_CHEVRON,row.x+row.w-28,row.y+14,20,MUTED);
        register_labeled_button(a,row,id,enabled,0,label);
    }
    a->clip_active=false;
    scroll_indicator(a,(Rect){view.x+view.w+4,view.y,3,view.h},a->volume_scroll,mobile_file_volumes_extent(a),ORANGE);

    int internal=mobile_file_internal_index(a);
    if(internal>=0)
        mobile_files_action_button(a,(Rect){pad,mobile_file_volumes_bottom(a)-gap-touch,width,touch},A_FS_INTERNAL,
                                   ICON_DRIVE_SYSTEM,tr("Internal storage"),mobile_file_internal_enabled(a,internal),0);
    if(tab_bar_shown(a))mobile_home_nav(a);
    else if(a->nav_mode==NAV_GESTURES)
        flat_fill(a,(Rect){(mobile_home_width()-126)/2,mobile_home_height()-9,126,4},2,MUTED);
}

static void mobile_files_more(App *a,Rect r,int action,const char *label,bool enabled){
    int middle=r.x+r.w/2;
    for(int n=-1;n<=1;n++)
        vector_circle(a,middle+n*6,r.y+r.h/2,1.5f,1.5f,enabled?TEXT:MUTED);
    register_labeled_button(a,r,action,enabled,0,label);
}

static void mobile_files_breadcrumb(App *a,Rect r){
    FileVolume *volume=current_volume(a);
    const char *root=volume&&volume->label[0]?volume->label:tr("Volume");
    if(volume&&!strcmp(volume->id,"home"))root=tr("Home folder");
    if(volume&&!strcmp(volume->id,"root"))root=tr("Linux filesystem");
    bool at_root=!a->fs_path[0]||!strcmp(a->fs_path,"/");
    int key_width=MOBILE_CONTROL_LP;
    desktop_settings_tile(a,r,0,14,-1);
    Rect edit={r.x+r.w-key_width,r.y,key_width,r.h};
    mobile_home_button(a,edit,D_FILE_PATH,ICON_TUNE,tr("Edit folder path"),ui_free(a)&&files_browse(a));
    int available=r.w-key_width,root_width=at_root?available:available*52/100;
    mobile_fixed_icon(a,A_FILES,r.x+9,r.y+(r.h-MOBILE_ICON_LP)/2,MOBILE_ICON_LP,ORANGE);
    mobile_home_label(a,(Rect){r.x+38,r.y,root_width-44,r.h},MOBILE_FONT_BODY,1,TEXT,root,false);
    if(at_root)return;
    register_labeled_button(a,(Rect){r.x,r.y,root_width,r.h},D_FILE_HOME,files_browse(a),0,root);
    const char *leaf=strrchr(a->fs_path,'/')+1;
    int x=r.x+root_width,rest=available-root_width;
    if(leaf>a->fs_path+1&&rest>=176){
        char parent[PATH_LEN];
        copy(parent,sizeof(parent),a->fs_path);
        parent_path(parent);
        const char *name=strrchr(parent,'/')+1;
        int width=rest/2;
        mobile_fixed_icon(a,ICON_CHEVRON,x+3,r.y+15,18,MUTED);
        mobile_home_label(a,(Rect){x+22,r.y,width-24,r.h},MOBILE_FONT_BODY,1,TEXT,name,false);
        register_labeled_button(a,(Rect){x,r.y,width,r.h},D_FILE_PARENT,files_browse(a),0,name);
        x+=width;rest-=width;
    }
    mobile_fixed_icon(a,ICON_CHEVRON,x+3,r.y+15,18,MUTED);
    mobile_home_label(a,(Rect){x+22,r.y,rest-27,r.h},MOBILE_FONT_BODY,1,TEXT,leaf,false);
}

static void mobile_files_toolbar(App *a){
    int pad=MOBILE_PAGE_MARGIN_LP,gap=MOBILE_GRID_GAP_LP,touch=MOBILE_CONTROL_LP;
    int w=mobile_home_width()-2*pad,y=MOBILE_HOME_STATUS_HEIGHT;
    bool wide=mobile_files_wide();
    Rect back={pad,y,touch,touch},more={pad+w-touch,y,touch,touch};
    mobile_home_button(a,back,A_BACK,ICON_BACK,tr("Back"),true);
    desktop_settings_tile(a,more,D_FILE_OPTIONS,14,-1);
    mobile_files_more(a,more,D_FILE_OPTIONS,tr("Folder actions"),!a->job.pid);
    mobile_home_label(a,(Rect){pad+touch+gap,y,w-2*touch-2*gap-(wide?160:0),touch},
                      MOBILE_HOME_TITLE_FONT,1,TEXT,tr("Files"),false);
    if(wide&&!a->fs_select)
        mobile_files_action_button(a,(Rect){more.x-gap-148,y,148,touch},A_FS_MKDIR,A_FILES,tr("New folder"),
                                   !a->job.pid&&files_writable(a),5);

    y+=touch+gap;
    int path_width=wide?w*38/100:w;
    mobile_files_breadcrumb(a,(Rect){pad,y,path_width,touch});
    int x=wide?pad+path_width+gap:pad;
    if(!wide)y+=touch+gap;
    if(a->fs_select){
        char chosen[64];
        snprintf(chosen,sizeof(chosen),tr("%u selected"),sel_total(a));
        mobile_home_label(a,(Rect){x+8,y,pad+w-x-8,touch},MOBILE_FONT_BODY,1,TEXT,chosen,false);
        return;
    }

    int sort_width=MIN(154,(pad+w-x)/2);
    Rect search={x,y,pad+w-x-sort_width-gap,touch},sort={pad+w-sort_width,y,sort_width,touch};
    desktop_settings_tile(a,search,A_FS_QUERY,15,-1);
    mobile_fixed_icon(a,ICON_SEARCH,search.x+10,search.y+12,MOBILE_ICON_LP,ORANGE);
    mobile_home_label(a,(Rect){search.x+43,search.y,search.w-51,search.h},MOBILE_FONT_BODY,1,
                      a->fs_query[0]?TEXT:MUTED,a->fs_query[0]?a->fs_query:tr("Search in folder"),false);
    register_labeled_button(a,search,A_FS_QUERY,!a->job.pid,0,tr("Search in folder"));
    desktop_settings_tile(a,sort,D_FILE_SORT,15,-1);
    mobile_fixed_icon(a,ICON_CHEVRON,sort.x+sort.w-26,sort.y+15,18,MUTED);
    unsigned order=a->fs_filters.sort<G_N_ELEMENTS(desktop_file_orders)?a->fs_filters.sort:0;
    mobile_home_label(a,(Rect){sort.x+10,sort.y,sort.w-38,sort.h},MOBILE_FONT_BODY,2,TEXT,tr(desktop_file_orders[order]),false);
    register_labeled_button(a,sort,D_FILE_SORT,!a->job.pid,0,tr(desktop_file_sort_label));
}

static int mobile_files_icon(const FileEntry *entry){
    if(file_is_directory(entry))return A_FILES;
    if(file_is_executable(entry))return ICON_TERMINAL;
    if(picture_file_name(entry->name))return ICON_IMAGE;
    bool video=false;
    if(media_name(entry->name,&video))return video?ICON_VIDEO:ICON_MUSIC;
    return !strcmp(entry->type,"symlink")?ICON_CHEVRON:ICON_DOCUMENT;
}

static void mobile_files_row(App *a,Rect row,const FileEntry *entry,int index,unsigned ordinal){
    bool selecting=a->fs_select,chosen=selecting&&entry_selected(a,entry);
    int id=A_FS_ENTRY+index,tone=(int)(ordinal%6),touch=MOBILE_CONTROL_LP;
    desktop_settings_tile(a,row,id,16,chosen?0:tone);
    if(chosen)mobile_state_glow(a,row,16,0);
    int glyph_left=row.x+12+(selecting?31:0),title_left=glyph_left+37;
    mobile_fixed_icon(a,mobile_files_icon(entry),glyph_left,row.y+(row.h-MOBILE_ICON_LP)/2,MOBILE_ICON_LP,ORANGE);
    if(selecting){
        Rect check={row.x+10,row.y+(row.h-19)/2,19,19};
        if(chosen){
            flat_fill(a,check,5,ORANGE);
            mobile_fixed_icon(a,ICON_CHECK,check.x,check.y,19,ON_ORANGE);
        }else tile_outline(a,check,5,1,MUTED,220);
    }
    int right=row.x+row.w-(selecting?10:touch+13);
    mobile_home_label(a,(Rect){title_left,row.y+6,right-title_left,26},MOBILE_FONT_BODY,1,TEXT,entry->name,false);
    char kind[80],date[64],detail[180];
    if(file_is_regular(entry))human_bytes(entry->size,kind,sizeof(kind));
    else copy(kind,sizeof(kind),tr(file_type_label(entry)));
    file_row_date(a,entry,date,sizeof(date));
    snprintf(detail,sizeof(detail),"%s%s%s",kind,date[0]?" · ":"",date);
    mobile_home_label(a,(Rect){title_left,row.y+32,right-title_left,25},MOBILE_FONT_SECONDARY,1,MUTED,detail,false);
    Rect target=row;
    if(!selecting)target.w-=touch+4;
    register_labeled_button(a,target,id,files_browse(a),0,entry->name);
    if(!selecting){
        Rect more={row.x+row.w-touch-3,row.y+(row.h-touch)/2,touch,touch};
        char label[320];
        snprintf(label,sizeof(label),tr("Actions for %s"),entry->name);
        mobile_files_more(a,more,D_FILE_CONTEXT+index,label,!a->job.pid&&files_browse(a));
    }
}

static void mobile_files_footer_draw(App *a){
    int pad=MOBILE_PAGE_MARGIN_LP,touch=MOBILE_CONTROL_LP,gap=MOBILE_GRID_GAP_LP;
    int width=mobile_home_width()-2*pad,y=mobile_files_footer(a);
    if(a->fs_select){
        const unsigned total=sel_total(a);
        const struct {int id;const char *name;bool enabled;} actions[]={
            {A_FS_SEL_CANCEL,"Cancel",ui_free(a)},
            {D_FILE_COPY,"Copy",!a->job.pid&&total>0},
            {D_FILE_MOVE,"Move",!a->job.pid&&total>0&&files_writable(a)},
            {A_FS_SEL_DELETE,"Trash",ui_free(a)&&a->fs_can_trash&&total>0},
        };
        int w=(width-12)/4;
        for(unsigned n=0;n<G_N_ELEMENTS(actions);n++)
            mobile_files_action_button(a,(Rect){pad+n*(w+4),y,w,touch},actions[n].id,0,
                                       tr(actions[n].name),actions[n].enabled,n==3?5:-1);
        return;
    }
    if(a->fs_restore_batch[0])
        mobile_files_action_button(a,(Rect){pad,y-touch-gap,MIN(218,width),touch},D_TRASH_RESTORE,0,
                                   tr("Restore from Trash"),ui_free(a),-1);
    else if(a->fs_status[0])
        mobile_home_label(a,(Rect){pad,y-touch-gap,width,touch},MOBILE_FONT_SECONDARY,2,MUTED,a->fs_status,false);
    if(desktop_file_can_paste(a))
        mobile_files_action_button(a,(Rect){pad,y,MIN(146,width/2-gap),touch},D_FILE_PASTE,0,tr("Paste"),true,2);
    if(!mobile_files_wide())
        mobile_files_action_button(a,(Rect){pad+width-MIN(190,width/2),y,MIN(190,width/2),touch},A_FS_MKDIR,
                                   A_FILES,tr("New folder"),!a->job.pid&&files_writable(a),5);
}

static void mobile_files_menu(App *a){
    FileMenuAction actions[6];
    const char *title;
    int count=desktop_file_menu_actions(a,actions,&title);
    if(desktop_files.menu==FILE_MENU_FOLDER&&a->fs_select){
        static const char *const labels[LANGUAGE_COUNT]={"Selection actions","Дії для вибраного","Auswahlaktionen",
            "Acciones de selección","Actions de sélection","Działania dla zaznaczenia"};
        title=mobile_files_label(labels);
    }
    int pad=MOBILE_PAGE_MARGIN_LP,gap=MOBILE_GRID_GAP_LP,touch=MOBILE_CONTROL_LP;
    int w=mobile_home_width(),h=mobile_home_height(),bottom=mobile_home_nav_top(a)-gap;
    int cols=mobile_files_wide()||touch+count*(touch+8)+20>bottom-14?2:1;
    int rows=(count+cols-1)/cols,height=touch+rows*(touch+8)+20;
    Rect sheet={pad,bottom-height,w-2*pad,height},close={sheet.x+sheet.w-touch-6,sheet.y+6,touch,touch};
    a->button_count=0;
    veil(a,(Rect){0,0,w,h},0,0x000000u,MOBILE_FILES_SCRIM_ALPHA);
    desktop_settings_tile(a,sheet,0,20,-1);
    veil(a,(Rect){sheet.x+4,sheet.y+4,sheet.w-8,sheet.h-8},16,PANEL,145);
    flat_fill(a,(Rect){sheet.x+sheet.w/2-18,sheet.y+5,36,3},2,MUTED);
    mobile_home_label(a,(Rect){sheet.x+14,sheet.y+8,sheet.w-touch-26,touch},MOBILE_FONT_BODY,1,TEXT,title,false);
    mobile_home_button(a,close,D_FILE_MENU_CLOSE,ICON_CLOSE,tr("Close"),true);
    int inner=sheet.w-16,width=(inner-(cols-1)*8)/cols;
    for(int n=0;n<count;n++){
        Rect key={sheet.x+8+(n%cols)*(width+8),sheet.y+touch+12+(n/cols)*(touch+8),width,touch};
        mobile_files_action_button(a,key,actions[n].id,0,tr(actions[n].label),actions[n].enabled,
                                   actions[n].selected?3:n%6);
    }
    desktop_file_menu_initial_focus(a);
}

static void render_mobile_files(App *a){
    bool menu=desktop_files.menu!=FILE_MENU_NONE;
    bool defer=fixed_defer_ink;
    /* A sheet dims the page behind it. Leave that ink in the canvas so the scrim covers it. */
    fixed_defer_ink=defer&&!menu;
    char clock[24],date[128];
    clock_text(a,clock,sizeof(clock),date,sizeof(date));
    mobile_home_status(a,clock);
    mobile_files_toolbar(a);
    browser_clamp(a);
    Rect view=mobile_files_viewport(a);
    int stride=mobile_files_stride();
    a->clip=view;a->clip_active=true;
    for(unsigned n=(unsigned)(a->browser_scroll/stride);n<a->file_total;n++){
        int y=view.y+(int)((int64_t)n*stride-a->browser_scroll);
        if(y>=view.y+view.h)break;
        if(n<a->file_offset||n-a->file_offset>=(unsigned)a->file_count)continue;
        int index=(int)(n-a->file_offset);
        mobile_files_row(a,(Rect){view.x,y,view.w,MOBILE_FILES_ROW_LP},&a->files[index],index,n);
    }
    if(!a->file_total)
        mobile_home_label(a,(Rect){view.x+10,view.y+8,view.w-20,48},MOBILE_FONT_BODY,2,MUTED,
                          desktop_file_empty_label(a),false);
    a->clip_active=false;
    scroll_indicator(a,(Rect){view.x+view.w+4,view.y+4,3,MAX(0,view.h-8)},
                     a->browser_scroll,browser_extent(a),ORANGE);
    mobile_files_footer_draw(a);
    fixed_defer_ink=defer;
    if(menu)mobile_files_menu(a);
    else desktop_file_restore_focus(a);
    mobile_home_nav(a);
}

static void render_mobile_files_toast(App *a){
    if(desktop_files.menu!=FILE_MENU_NONE)return;
    int width=MIN(400,mobile_home_width()-2*MOBILE_PAGE_MARGIN_LP);
    Rect view=mobile_files_viewport(a);
    int top=view.y+view.h-MOBILE_CONTROL_LP;
    Rect toast_rect={(mobile_home_width()-width)/2,top,width,MOBILE_CONTROL_LP};
    flat_fill(a,toast_rect,16,TOAST_FILL);
    icon(a,a->toast_icon,toast_rect.x+10,toast_rect.y+12,MOBILE_ICON_LP,ORANGE);
    mobile_home_label(a,(Rect){toast_rect.x+43,toast_rect.y,toast_rect.w-52,toast_rect.h},
                      MOBILE_FONT_SECONDARY,2,TOAST_TEXT,tr(a->toast),false);
}

#endif

/* SPDX-License-Identifier: MIT */
#ifndef MAINLINE_DESKTOP_FILE_DIALOG_H
#define MAINLINE_DESKTOP_FILE_DIALOG_H

/* Forms keep a small independent raster. Their logical input coordinates are
 * outside the tall Files atlas, so the list can use its ordinary full height. */
enum {
    DESKTOP_FILE_DIALOG_Y=CANVAS_ATLAS_LP,
    DESKTOP_FILE_DIALOG_WIDTH=438,
    DESKTOP_FILE_DIALOG_SEARCH_HEIGHT=320,
    DESKTOP_FILE_DIALOG_PATH_HEIGHT=208,
    DESKTOP_FILE_DIALOG_FOLDER_HEIGHT=228,
    DESKTOP_FILE_DIALOG_TARGET_HEIGHT=282,
    DESKTOP_FILE_REVIEW_PATH_LINES=3,
    DESKTOP_FILE_DIALOG_MAX_HEIGHT=460,
    DESKTOP_FILE_DIALOG_PIXELS=MAX(DESKTOP_FILE_REVIEW_HEIGHT,DESKTOP_FILE_DIALOG_MAX_HEIGHT)*CANVAS_MAX_HALF/2,
};
/* The PC leaf dialogs (desktop_file_leaf.h): reviews, prompts, discard and results. */
static bool desktop_leaf_dialog(const App *a);
static int desktop_leaf_dialog_height(App *a,int width);
static int desktop_leaf_dialog_draw(App *a,Rect form,bool draw);
static void desktop_leaf_dialog_background(App *a);
static uint32_t desktop_file_dialog_pixels[CANVAS_MAX_WIDTH*DESKTOP_FILE_DIALOG_PIXELS];
static bool desktop_file_dialog_entry_deferred;
static double desktop_file_dialog_output_scale;

static Rect desktop_file_dialog_form(const App *a){
    if(desktop_leaf_dialog(a)){
        int width=CLAMP(desktop_file_output_width-DESKTOP_FILE_DIALOG_MARGIN,1,DESKTOP_FILE_DIALOG_WIDTH);
        return (Rect){0,0,width,desktop_leaf_dialog_height((App *)a,width)};
    }
    int height=desktop_file_rename_review(a)?DESKTOP_FILE_REVIEW_HEIGHT:
               a->fs_prompt_kind==J_FS_QUERY?DESKTOP_FILE_DIALOG_SEARCH_HEIGHT:
               a->fs_prompt_kind==J_FS_MKDIR?DESKTOP_FILE_DIALOG_FOLDER_HEIGHT:
               desktop_file_target_prompt(a)?DESKTOP_FILE_DIALOG_TARGET_HEIGHT:DESKTOP_FILE_DIALOG_PATH_HEIGHT;
    int width=CLAMP(desktop_file_output_width-DESKTOP_FILE_DIALOG_MARGIN,1,DESKTOP_FILE_DIALOG_WIDTH);
    return (Rect){0,0,width,height};
}

static Rect desktop_file_dialog_field(const App *a){
    Rect form=desktop_file_dialog_form(a);
    return (Rect){16,74,MAX(1,form.w-32),DESKTOP_CONTROL_LP};
}

static void desktop_file_dialog_pane(App *a,Rect box,int radius,uint32_t top,uint32_t bottom){
    canvas_rounded(a->pixels,canvas_bounds(a),nx(box.x),nx(box.y),nx(box.x+box.w),nx(box.y+box.h),
                   (float)radius*canvas_unit,top,bottom,255);
    if(ui_effects!=FX_OFF){
        glass_edge(a,box,radius,2,0,0xffffffu,fx_light()?170u:60u,fx_light()?78u:20u);
        glass_edge(a,box,radius,1,2,ui_theme->shadow,25,fx_light()?50u:70u);
    }
}

static void desktop_file_dialog_action(App *a,Rect box,int id,const char *label,bool enabled,bool primary){
    uint32_t body=primary?(fx_light()?ui_theme->tile_fill[1]:ORANGE_DARK):PANEL;
    if(pressed(a,id))body=mix_rgb(body,ORANGE,70);
    uint32_t top=ui_effects==FX_OFF?body:mix_rgb(body,0xffffffu,fx_light()?49:20);
    desktop_file_dialog_pane(a,box,12,top,body);
    int hold=id==A_FS_CONFIRM?hold_time(2000):0;
    if(id==A_FS_CONFIRM_PREV||id==A_FS_CONFIRM_NEXT){
        int x=box.x+box.w/2,y=box.y+box.h/2,d=id==A_FS_CONFIRM_PREV?-5:5;
        uint32_t color=enabled?TEXT:MUTED;
        line(a,x-d,y-6,x+d,y,2,color);line(a,x+d,y,x-d,y+6,2,color);
    }else{
        DesktopText *layout=desktop_layout(tr(label),DESKTOP_FONT_BODY,MAX(1,box.w-8),1,nx(18),true);
        desktop_paint_layout(a,nx(box.x+4),nx(box.y+11),enabled?TEXT:MUTED,layout);
    }
    if(hold&&pressed(a,id)&&a->now>=a->pressed_at){
        int filled=(int)((box.w-22)*MIN(a->now-a->pressed_at,(uint64_t)hold)/(uint64_t)hold);
        if(filled>0)rounded(a,(Rect){box.x+11,box.y+box.h-6,filled,2},1,ORANGE);
    }
    register_labeled_button(a,box,id,enabled,hold,tr(label));
}

static PangoLayout *desktop_file_review_layout(const char *path){
    return desktop_literal_path_layout(path,DESKTOP_FONT_SECONDARY,DESKTOP_FILE_REVIEW_PATH_WIDTH);
}

static unsigned desktop_file_review_pages(const FileRequest *q){
    PangoLayout *source=desktop_file_review_layout(q->path), *destination=desktop_file_review_layout(q->destination);
    int lines=MAX(pango_layout_get_line_count(source),pango_layout_get_line_count(destination));
    g_object_unref(source);g_object_unref(destination);
    return (unsigned)(lines+DESKTOP_FILE_REVIEW_PATH_LINES-1)/DESKTOP_FILE_REVIEW_PATH_LINES;
}

static void desktop_file_review_path(App *a,Rect box,const char *path){
    desktop_file_dialog_pane(a,box,10,mix_rgb(PANEL2,0xffffffu,fx_light()?58:19),PANEL2);
    PangoLayout *layout=desktop_file_review_layout(path);
    cairo_surface_t *surface=cairo_image_surface_create_for_data((unsigned char *)a->pixels,CAIRO_FORMAT_RGB24,
                                                               NW,NH,NW*4);
    cairo_t *cr=cairo_create(surface);
    cairo_rectangle(cr,nx(box.x+7),nx(box.y+4),nx(box.w-14),nx(box.h-8));
    cairo_clip(cr);
    uint32_t ink=TEXT;
    cairo_set_source_rgb(cr,((ink>>16)&255u)/255.,((ink>>8)&255u)/255.,(ink&255u)/255.);
    unsigned first=a->fs_confirm_page*DESKTOP_FILE_REVIEW_PATH_LINES;
    for(unsigned i=0;i<DESKTOP_FILE_REVIEW_PATH_LINES;i++){
        PangoLayoutLine *line=pango_layout_get_line_readonly(layout,(int)(first+i));
        if(!line)break;
        cairo_move_to(cr,nx(box.x+8),nx(box.y+17+(int)i*17));
        pango_cairo_show_layout_line(cr,line);
    }
    cairo_destroy(cr);
    cairo_surface_flush(surface);
    cairo_surface_destroy(surface);
    g_object_unref(layout);
}

static void desktop_file_review_draw(App *a,Rect form){
    const FileRequest *q=&a->fs_pending;
    unsigned pages=desktop_file_review_pages(q);
    bool last=a->fs_confirm_page+1>=pages;
    icon(a,ICON_DOCUMENT,16,16,24,ORANGE);
    desktop_settings_label(a,(Rect){50,11,form.w-182,34},DESKTOP_FONT_TITLE,1,TEXT,tr("Rename"));
    if(pages>1){
        char status[64];
        snprintf(status,sizeof(status),tr("Path %u / %u"),a->fs_confirm_page+1,pages);
        desktop_settings_label(a,(Rect){form.w-124,11,108,34},DESKTOP_FONT_SECONDARY,1,MUTED,status);
    }
    desktop_settings_label(a,(Rect){16,43,form.w-32,23},DESKTOP_FONT_SECONDARY,1,MUTED,
                           tr("Review the exact target before continuing."));
    desktop_settings_label(a,(Rect){16,69,76,19},DESKTOP_FONT_SECONDARY,1,MUTED,tr("VOLUME"));
    desktop_settings_label(a,(Rect){96,69,form.w-112,19},DESKTOP_FONT_SECONDARY,1,TEXT,q->volume);
    desktop_settings_label(a,(Rect){16,92,form.w-32,19},DESKTOP_FONT_SECONDARY,1,MUTED,tr("PATH"));
    desktop_file_review_path(a,(Rect){16,111,form.w-32,64},q->path);
    desktop_settings_label(a,(Rect){16,179,form.w-32,19},DESKTOP_FONT_SECONDARY,1,MUTED,tr("DESTINATION"));
    desktop_file_review_path(a,(Rect){16,198,form.w-32,64},q->destination);
    desktop_settings_label(a,(Rect){16,267,form.w-32,28},DESKTOP_FONT_SECONDARY,2,MUTED,
                           tr("The destination must be a new name. Existing files will not be replaced."));
    int y=form.h-52,x=92;
    desktop_file_dialog_action(a,(Rect){16,y,70,DESKTOP_CONTROL_LP},A_BACK,"Cancel",ui_free(a),false);
    if(pages>1){
        desktop_file_dialog_action(a,(Rect){x,y,40,DESKTOP_CONTROL_LP},A_FS_CONFIRM_PREV,"Previous",
                                   ui_free(a)&&a->fs_confirm_page>0,false);
        desktop_file_dialog_action(a,(Rect){x+46,y,40,DESKTOP_CONTROL_LP},A_FS_CONFIRM_NEXT,"Next",
                                   ui_free(a)&&!last,false);
        x+=92;
    }
    desktop_file_dialog_action(a,(Rect){x,y,form.w-x-16,DESKTOP_CONTROL_LP},A_FS_CONFIRM,
                               "Hold 1 second to confirm",ui_free(a)&&last,true);
}

static DesktopText *desktop_file_dialog_text(const App *a,int width,double scale,int *origin,int *caret){
    DesktopText *layout=desktop_layout_scaled(a->fs_prompt,DESKTOP_FONT_BODY,-1,1,0,false,scale);
    PangoRectangle position;
    pango_layout_get_cursor_pos(layout->layout,(int)MIN(strlen(a->fs_prompt),a->prompt_cursor),&position,NULL);
    *caret=PANGO_PIXELS(position.x);
    int room=(int)lround(MAX(1,width-24)*scale);
    *origin=(int)lround(12*scale)-MAX(0,*caret-room+(int)ceil(scale));
    return layout;
}

static void desktop_file_dialog_entry_ink(const App *a,cairo_t *cr,Rect box,int width,double scale){
    int origin,caret,height;
    DesktopText *layout=desktop_file_dialog_text(a,width,scale,&origin,&caret);
    pango_layout_get_pixel_size(layout->layout,NULL,&height);
    const int left=(int)lround(10*scale),top=(int)lround(4*scale);
    cairo_rectangle(cr,box.x+left,box.y+top,MAX(1,box.w-2*left),MAX(1,box.h-2*top));
    cairo_clip(cr);
    cairo_set_source_rgb(cr,((TEXT>>16)&255u)/255.,((TEXT>>8)&255u)/255.,(TEXT&255u)/255.);
    cairo_move_to(cr,box.x+origin,box.y+(box.h-height)/2.);
    pango_cairo_show_layout(cr,layout->layout);
    if(a->focus<=0){
        const int x=(int)lround(box.x+origin+caret-scale/2);
        cairo_rectangle(cr,x,box.y+lround(10*scale),scale,lround(20*scale));
        cairo_fill(cr);
    }
}

static void desktop_file_dialog_entry(App *a,Rect field,const char *label){
    desktop_settings_label(a,(Rect){field.x,field.y-25,field.w,20},DESKTOP_FONT_SECONDARY,1,MUTED,tr(label));
    desktop_file_dialog_pane(a,field,12,mix_rgb(PANEL2,0xffffffu,fx_light()?88:17),PANEL2);
    if(a->focus<=0)tile_outline(a,field,12,2,ORANGE,190);
    if(desktop_file_defer_ink){
        desktop_file_dialog_entry_deferred=true;
    }else{
        cairo_surface_t *surface=cairo_image_surface_create_for_data((unsigned char *)a->pixels,CAIRO_FORMAT_RGB24,
                                                                   NW,NH,NW*4);
        cairo_t *cr=cairo_create(surface);
        desktop_file_dialog_entry_ink(a,cr,(Rect){nx(field.x),nx(field.y),nx(field.w),nx(field.h)},
                                      field.w,canvas_unit);
        cairo_destroy(cr);
        cairo_surface_flush(surface);
        cairo_surface_destroy(surface);
    }
    register_labeled_button(a,field,A_FS_CARET,ui_free(a),0,tr(label));
}

static void desktop_file_dialog_caret_at(App *a){
    Rect field=desktop_file_dialog_field(a);
    if(a->pointer_y<DESKTOP_FILE_DIALOG_Y+field.y||a->pointer_y>=DESKTOP_FILE_DIALOG_Y+field.y+field.h)return;
    a->focus=0;
    int origin,caret,index=0,trailing=0;
    double scale=desktop_file_dialog_entry_deferred&&desktop_file_dialog_output_scale>0?
        desktop_file_dialog_output_scale:canvas_unit;
    DesktopText *layout=desktop_file_dialog_text(a,field.w,scale,&origin,&caret);
    int x=(int)lround(((a->pointer_x-field.x)*scale-origin)*PANGO_SCALE);
    pango_layout_xy_to_index(layout->layout,x,0,&index,&trailing);
    if(index>=0&&(size_t)index<=strlen(a->fs_prompt))
        a->prompt_cursor=(size_t)(g_utf8_offset_to_pointer(a->fs_prompt+index,trailing)-a->fs_prompt);
    a->dirty=true;
}

static void desktop_file_dialog_filter(App *a,Rect box,int id,int glyph,const char *label,const char *value){
    desktop_file_dialog_pane(a,box,12,mix_rgb(PANEL,ui_theme->tile_fill[0],72),PANEL);
    icon(a,glyph,box.x+10,box.y+9,22,ORANGE);
    icon(a,ICON_CHEVRON,box.x+box.w-28,box.y+10,20,MUTED);
    int split=box.w*43/100;
    desktop_settings_label(a,(Rect){box.x+42,box.y,MAX(1,split-44),box.h},DESKTOP_FONT_BODY,1,TEXT,tr(label));
    desktop_settings_label(a,(Rect){box.x+split,box.y,MAX(1,box.w-split-34),box.h},DESKTOP_FONT_SECONDARY,1,MUTED,tr(value));
    char name[256];snprintf(name,sizeof(name),"%s · %s",tr(label),tr(value));
    register_labeled_button(a,box,id,ui_free(a),0,name);
}

static void desktop_file_dialog_step_focus(App *a,int step){
    int start=a->focus>=0?a->focus:step>0?a->button_count-1:0;
    for(int count=1;count<=a->button_count;count++){
        int index=(start+a->button_count+step*count)%a->button_count;
        if(a->buttons[index].r.y>=DESKTOP_FILE_DIALOG_Y&&a->buttons[index].enabled){
            a->focus=index;a->dirty=true;return;
        }
    }
}

static bool desktop_file_dialog_key(App *a,uint32_t key,bool pressed){
    if(key==KEY_TAB){
        if(pressed)desktop_file_dialog_step_focus(a,(a->hw_mods&HW_SHIFT)?-1:1);
        return true;
    }
    bool enter=key==KEY_ENTER||key==KEY_KPENTER;
    int action=A_FS_CARET;
    if(a->focus>=0&&a->focus<a->button_count)action=a->buttons[a->focus].action;
    if(enter||(key==KEY_SPACE&&action!=A_FS_CARET)){
        if(!pressed)return true;
        if(action==A_FS_CARET)action=A_FS_PROMPT_NEXT;
        for(int i=0;i<a->button_count;i++){
            const Button *control=&a->buttons[i];
            if(control->r.y>=DESKTOP_FILE_DIALOG_Y&&control->action==action&&control->enabled&&!control->hold_ms){
                tap_action(a,action);
                break;
            }
        }
        return true;
    }
    if(action!=A_FS_CARET&&(key==KEY_BACKSPACE||key==KEY_LEFT||key==KEY_RIGHT||
                          key==KEY_HOME||key==KEY_END||key==KEY_DELETE))return true;
    if(key!=KEY_LEFT&&key!=KEY_RIGHT&&key!=KEY_HOME&&key!=KEY_END&&key!=KEY_DELETE)return false;
    if(!pressed)return true;
    size_t length=strlen(a->fs_prompt);
    a->prompt_cursor=MIN(a->prompt_cursor,length);
    if(key==KEY_HOME||key==KEY_END)
        a->prompt_cursor=key==KEY_HOME?0:length;
    else{
        DesktopText *layout=desktop_single_line(a->fs_prompt,DESKTOP_FONT_BODY,-1);
        int index=(int)a->prompt_cursor,trailing=0;
        if(key==KEY_DELETE&&a->prompt_cursor<length){
            const char *start=a->fs_prompt+index;
            const PangoLogAttr *attrs=pango_layout_get_log_attrs_readonly(layout->layout,NULL);
            glong offset=g_utf8_pointer_to_offset(a->fs_prompt,start);
            const char *end=start;
            do{end=g_utf8_next_char(end);offset++;}while(*end&&!attrs[offset].is_cursor_position);
            memmove(a->fs_prompt+index,end,length-(size_t)(end-a->fs_prompt)+1);
        }else if(key==KEY_LEFT||key==KEY_RIGHT){
            pango_layout_move_cursor_visually(layout->layout,TRUE,index,0,key==KEY_LEFT?-1:1,&index,&trailing);
            if(index>=0&&(size_t)index<=length)
                a->prompt_cursor=(size_t)(g_utf8_offset_to_pointer(a->fs_prompt+index,trailing)-a->fs_prompt);
        }
    }
    a->dirty=true;
    return true;
}

static bool desktop_file_dialog_target_valid(const App *a){
    char path[PATH_LEN];
    return relative_path(a->fs_prompt,path,sizeof(path))&&strcmp(path,"/");
}

static const char *desktop_file_dialog_target_context_title(const App *a){
    return tr(a->fs_prompt_kind==J_FS_RENAME?"SELECTED ENTRY":"CURRENT FOLDER");
}

static const char *desktop_file_dialog_target_context_path(const App *a){
    return a->fs_prompt_kind==J_FS_RENAME?a->fs_selected.path:a->fs_path;
}

static const char *desktop_file_dialog_target_note(const App *a){
    if(a->fs_prompt[0]&&!desktop_file_dialog_target_valid(a))
        return tr("Enter a file or folder path without '.' or '..' components.");
    return tr("Existing names are never overwritten by this action.");
}

enum {DESKTOP_FILE_MENU_HEADER=60, DESKTOP_FILE_MENU_STEP=DESKTOP_CONTROL_LP+8};

static int desktop_file_menu_header(void){
    return desktop_files.menu==FILE_MENU_SORT?DESKTOP_FILE_MENU_HEADER:8;
}

static Rect desktop_file_menu_form(const App *a){
    int width=CLAMP(desktop_file_output_width-DESKTOP_FILE_DIALOG_MARGIN,1,DESKTOP_FILE_DIALOG_WIDTH);
    if(desktop_files.menu!=FILE_MENU_SORT)width=MIN(width,264);
    int bottom=desktop_files.menu==FILE_MENU_SORT?8:0;
    return (Rect){0,0,width,desktop_file_menu_header()+desktop_file_menu_count(a)*DESKTOP_FILE_MENU_STEP+bottom};
}

static void desktop_file_menu_overlay(App *a){
    FileMenuAction actions[6];
    const char *title;
    int count=desktop_file_menu_actions(a,actions,&title);
    int modal_focus=a->focus;
    fx_flush(a);
    a->button_count=0;
    a->focus=modal_focus;
    uint32_t *background=a->pixels;
    int background_height=canvas_height;
    Rect form=desktop_file_menu_form(a);
    a->pixels=desktop_file_dialog_pixels;
    canvas_height=nx(form.h);
    uint32_t top=mix_rgb(PANEL2,ui_theme->tile_fill[3],fx_light()?95:40);
    uint32_t bottom=mix_rgb(PANEL,ui_theme->tile_fill[4],fx_light()?110:46);
    if(ui_effects==FX_OFF)top=bottom=PANEL;
    canvas_rect(a->pixels,canvas_bounds(a),0,0,nx(form.w),NH,top,255);
    desktop_file_dialog_pane(a,form,DESKTOP_FRAME_RADIUS_LP,top,bottom);
    if(desktop_files.menu==FILE_MENU_SORT){
        Rect close={form.w-16-DESKTOP_CONTROL_LP,10,DESKTOP_CONTROL_LP,DESKTOP_CONTROL_LP};
        desktop_settings_label(a,(Rect){16,13,close.x-24,34},DESKTOP_FONT_TITLE,1,TEXT,title);
        uint32_t face=pressed(a,D_FILE_MENU_CLOSE)?mix_rgb(PANEL,ORANGE,70):PANEL;
        desktop_file_dialog_pane(a,close,12,ui_effects==FX_OFF?face:mix_rgb(face,0xffffffu,fx_light()?49:20),face);
        centered(a,close,0,TEXT,"×");
        register_labeled_button(a,close,D_FILE_MENU_CLOSE,true,0,tr("Close"));
    }
    for(int i=0;i<count;i++)
        desktop_file_dialog_action(a,(Rect){16,desktop_file_menu_header()+i*DESKTOP_FILE_MENU_STEP,form.w-32,DESKTOP_CONTROL_LP},
                                   actions[i].id,actions[i].label,actions[i].enabled,actions[i].selected);
    desktop_file_menu_initial_focus(a);
    /* A pointer leaves no keyboard focus (-1), so no ring is drawn for it. */
    desktop_focus_ring(a);
    for(int i=0;i<a->button_count;i++)a->buttons[i].r.y+=DESKTOP_FILE_DIALOG_Y;
    canvas_height=background_height;
    a->pixels=background;
}

static void desktop_file_dialog_render(App *a){
    int modal_focus=a->focus;
    bool leaf=desktop_leaf_dialog(a);
    if(leaf)desktop_leaf_dialog_background(a);
    else desktop_file_browser(a);
    fx_flush(a);
    a->button_count=0;
    a->focus=modal_focus;
    uint32_t *background=a->pixels;
    int background_height=canvas_height;
    Rect form=desktop_file_dialog_form(a);
    bool review=desktop_file_rename_review(a);
    bool search=a->fs_prompt_kind==J_FS_QUERY,folder=a->fs_prompt_kind==J_FS_MKDIR;
    bool target=desktop_file_target_prompt(a),rename=a->fs_prompt_kind==J_FS_RENAME;
    bool valid_target=!target||desktop_file_dialog_target_valid(a);
    a->pixels=desktop_file_dialog_pixels;
    canvas_height=nx(form.h);
    uint32_t top=mix_rgb(PANEL2,ui_theme->tile_fill[3],fx_light()?95:40);
    uint32_t bottom=mix_rgb(PANEL,ui_theme->tile_fill[4],fx_light()?110:46);
    if(ui_effects==FX_OFF)top=bottom=PANEL;
    canvas_rect(a->pixels,canvas_bounds(a),0,0,nx(form.w),NH,top,255);
    desktop_file_dialog_pane(a,form,DESKTOP_FRAME_RADIUS_LP,top,bottom);
    if(review){
        desktop_file_review_draw(a,form);
        goto finish;
    }
    if(leaf){
        (void)desktop_leaf_dialog_draw(a,form,true);
        /* Only a prompt has a field to take the first keyboard focus. */
        review=a->screen!=FILE_PROMPT;
        goto finish;
    }
    const char *title=search?"Search and filters":folder?"New folder":"Folder path";
    const char *field=search?"Search in folder":folder?"Folder name":"Folder path";
    const char *action=search?"Apply":folder?"Create folder":"Open folder";
    if(target){
        title=rename?"Rename":"New text file";
        field="NEW PATH";
        action=rename?"Review":"Write text";
    }
    icon(a,search?ICON_SEARCH:target?ICON_DOCUMENT:A_FILES,16,16,24,ORANGE);
    if(folder){
        /* A folder with a plus, as the design's New folder. */
        flat_fill(a,(Rect){31,30,10,10},5,mix_rgb(PANEL2,0xffffffu,40));
        line(a,33,35,39,35,2,ORANGE);line(a,36,32,36,38,2,ORANGE);
    }
    desktop_settings_label(a,(Rect){50,11,form.w-66,34},DESKTOP_FONT_TITLE,1,TEXT,tr(title));
    desktop_file_dialog_entry(a,desktop_file_dialog_field(a),field);
    if(search){
        desktop_file_dialog_filter(a,(Rect){16,124,form.w-32,DESKTOP_CONTROL_LP},A_FS_FILTER_TYPE,ICON_TUNE,
                                   "File type",browser_filter_types[a->fs_filter_draft.type]);
        desktop_file_dialog_filter(a,(Rect){16,170,form.w-32,DESKTOP_CONTROL_LP},A_FS_FILTER_DATE,ICON_CLOCK,
                                   "Modified",browser_filter_dates[a->fs_filter_draft.date]);
        desktop_file_dialog_filter(a,(Rect){16,216,form.w-32,DESKTOP_CONTROL_LP},A_FS_FILTER_SORT,ICON_TUNE,
                                   "Sort by",browser_filter_orders[a->fs_filter_draft.sort]);
        desktop_file_dialog_action(a,(Rect){16,form.h-56,MIN(108,(form.w-48)/3),DESKTOP_CONTROL_LP},
                                   A_FS_FILTER_RESET,"Clear filters",ui_free(a),false);
    }else if(target){
        desktop_settings_label(a,(Rect){16,122,form.w-32,19},DESKTOP_FONT_SECONDARY,1,MUTED,
                               desktop_file_dialog_target_context_title(a));
        desktop_settings_label(a,(Rect){16,141,form.w-32,34},DESKTOP_FONT_BODY,2,TEXT,
                               desktop_file_dialog_target_context_path(a));
        desktop_settings_label(a,(Rect){16,177,form.w-32,19},DESKTOP_FONT_SECONDARY,1,MUTED,
                               tr("Enter a path relative to the volume root."));
        desktop_settings_label(a,(Rect){16,197,form.w-32,29},DESKTOP_FONT_SECONDARY,2,
                               a->fs_prompt[0]&&!valid_target?RED:MUTED,desktop_file_dialog_target_note(a));
    }else{
        FileVolume *volume=current_volume(a);
        const char *root=volume&&!strcmp(volume->id,"home")?tr("Home folder"):
                         volume&&volume->label[0]?volume->label:tr("Volume");
        /* The folder as a breadcrumb: Home folder › Documents › … */
        char path[PATH_LEN+256];snprintf(path,sizeof(path),"%s",root);
        for(const char *part=a->fs_path;*part;){
            while(*part=='/')part++;
            if(!*part)break;
            const char *end=strchr(part,'/');
            size_t length=end?(size_t)(end-part):strlen(part);
            size_t used=strlen(path);
            snprintf(path+used,sizeof(path)-used,"  ›  %.*s",(int)length,part);
            part+=length;
        }
        icon(a,A_FILES,16,127,20,ORANGE);
        desktop_settings_label(a,(Rect){44,120,form.w-60,34},DESKTOP_FONT_SECONDARY,1,MUTED,path);
        const char *error=desktop_file_mkdir_error(a);
        if(error)desktop_settings_label(a,(Rect){16,153,form.w-32,20},DESKTOP_FONT_SECONDARY,1,RED,error);
    }
    int primary=MIN(folder?142:120,(form.w-48)/3);
    int cancel=MIN(96,(form.w-48)/3);
    int y=form.h-56,x=form.w-16-primary;
    desktop_file_dialog_action(a,(Rect){x-cancel-8,y,cancel,DESKTOP_CONTROL_LP},A_BACK,"Cancel",ui_free(a),false);
    bool apply=search?strlen(a->fs_prompt)<sizeof(a->fs_query):a->fs_prompt[0]!=0;
    if(target)apply=valid_target&&files_writable(a);
    desktop_file_dialog_action(a,(Rect){x,y,primary,DESKTOP_CONTROL_LP},A_FS_PROMPT_NEXT,
                               action,ui_free(a)&&apply,true);
finish:
    if(a->focus>=0&&(review||a->focus>0)&&a->focus<a->button_count)desktop_focus_ring(a);
    if(!review&&(a->focus<0||a->focus>=a->button_count))a->focus=0;
    for(int i=0;i<a->button_count;i++)a->buttons[i].r.y+=DESKTOP_FILE_DIALOG_Y;
    canvas_height=background_height;
    a->pixels=background;
}
#endif

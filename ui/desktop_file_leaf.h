/* SPDX-License-Identifier: MIT
 * PC child pages of Files: the text editor, file properties, volumes and the
 * review, prompt, discard and error dialogs. They use fixed logical units: 40 lp
 * controls on a canvas whose unit is the window's logical pixel. A wider window
 * gets its extra width in one empty column of the page, so controls keep their
 * size and the content uses the room. Phone sessions keep their own pages.
 */
#ifndef MAINLINE_DESKTOP_FILE_LEAF_H
#define MAINLINE_DESKTOP_FILE_LEAF_H

enum {
    DESKTOP_LEAF_ROW_GAP = 8,
    DESKTOP_TEXT_STATUS_HEIGHT = 36,
    DESKTOP_TEXT_SAVE_WIDTH = 104,
    DESKTOP_TEXT_SAVE_AS_WIDTH = 128,
    DESKTOP_TEXT_EDIT_WIDTH = 148,
    DESKTOP_TEXT_FONT_PX = 51,  /* 17 lp in the 1.5x native canvas, as twice the value */
    DESKTOP_TEXT_BASELINE = 29,
};

/* Every PC leaf page needs the own-frame Files window and a usable size. */
static bool desktop_leaf_frame(const App *a){
    return desktop_files_own_frame&&!desktop_mobile_session&&desktop_mode&&!files_picking(a)&&!w7_on()&&
        !a->locked&&!a->qs.visible&&!a->bt.pairing_kind&&!a->mu.output_sheet&&!a->mu.device_sheet&&
        !task_shown(a)&&desktop_file_output_width>=320&&desktop_file_output_height>=240;
}

static bool desktop_text_fixed(const App *a){
    return desktop_leaf_frame(a)&&(a->screen==FILE_TEXT||a->screen==FILE_EDIT);
}

static bool desktop_leaf_volume_simple(const FileVolume *v);
/* Dialogs keep the page they were opened from behind them. */
enum DesktopLeafOrigin { LEAF_BROWSER, LEAF_TEXT, LEAF_INFO, LEAF_VOLUME, LEAF_VOLUMES };

static bool desktop_leaf_prompt_kind(int kind){
    return kind==A_FS_SAVE_AS||kind==J_FS_COPY||kind==J_FS_COPY_TREE||kind==J_FS_CHMOD||
           kind==J_FS_CHOWN||kind==J_ARCHIVE_PACK;
}

static bool desktop_leaf_confirm_kind(const FileRequest *q){
    if(!strcmp(q->volume,"userdata")&&(q->kind==J_FS_FORMAT||q->kind==J_FS_MOUNT))return false;
    switch(q->kind){
    case J_FS_WRITE:case J_FS_DELETE:case J_FS_DELETE_MANY:case J_FS_RENAME:case J_FS_COPY:case J_FS_COPY_TREE:
    case J_FS_CHMOD:case J_FS_CHOWN:case J_ARCHIVE_PACK:case J_ARCHIVE_UNPACK:case J_FS_MOUNT:return true;
    default:return false;
    }
}

/* A file operation's outcome without the recovery's follow-up offers. */
static bool desktop_leaf_result(const App *a){
    if(a->screen!=RESULT||a->result_return<FILE_VOLUMES||a->result_return>FILE_DISCARD)return false;
    if(a->systems_remove_offer||a->root_app_offer||a->zip_ran||a->first_boot_ready||a->flash_from_file)return false;
    if(!a->successful&&(!strcmp(a->status,"OPERATION_BUSY")||!strcmp(a->status,"USB_EXPORT_ACTIVE")))return false;
    return true;
}

static bool desktop_leaf_dialog(const App *a){
    if(!desktop_leaf_frame(a))return false;
    switch(a->screen){
    case FILE_DISCARD:return true;
    case FILE_PROMPT:return desktop_leaf_prompt_kind(a->fs_prompt_kind);
    case FILE_CONFIRM:return desktop_leaf_confirm_kind(&a->fs_pending)&&!desktop_file_rename_review(a);
    case RESULT:return desktop_leaf_result(a);
    case PROGRESS:return a->job.pid&&file_job(a->job.kind);
    default:return false;
    }
}

static int desktop_leaf_prompt_origin(int kind){
    if(kind==A_FS_SAVE_AS)return LEAF_TEXT;
    if(kind==J_FS_COPY||kind==J_FS_COPY_TREE||kind==J_FS_CHMOD||kind==J_FS_CHOWN||kind==J_FS_RENAME)return LEAF_INFO;
    return LEAF_BROWSER;
}

static int desktop_leaf_screen_origin(const App *a,enum Screen s){
    switch(s){
    case FILE_TEXT:case FILE_EDIT:case FILE_DISCARD:return LEAF_TEXT;
    case FILE_INFO:return LEAF_INFO;
    case FILE_VOLUME:return desktop_leaf_volume_simple(current_volume((App *)a))?LEAF_VOLUME:LEAF_BROWSER;
    case FILE_VOLUMES:return LEAF_VOLUMES;
    case FILE_PROMPT:return desktop_leaf_prompt_origin(a->fs_prompt_kind);
    default:return LEAF_BROWSER;
    }
}

static int desktop_leaf_origin(const App *a){
    switch(a->screen){
    case FILE_DISCARD:return LEAF_TEXT;
    case FILE_PROMPT:return desktop_leaf_prompt_origin(a->fs_prompt_kind);
    case FILE_CONFIRM:return desktop_leaf_screen_origin(a,a->fs_confirm_from);
    case RESULT:return desktop_leaf_screen_origin(a,a->result_return);
    /* A job started from a review shows over that review's page. */
    case PROGRESS:return a->job.kind==a->fs_pending.kind?desktop_leaf_screen_origin(a,a->fs_confirm_from):LEAF_BROWSER;
    default:return desktop_leaf_screen_origin(a,a->screen);
    }
}

static bool desktop_leaf_browser_dialog(const App *a){
    return desktop_leaf_dialog(a)&&desktop_leaf_origin(a)==LEAF_BROWSER;
}

/* The editor is on screen, itself or behind one of its dialogs. */
static bool desktop_text_page(const App *a){
    return desktop_text_fixed(a)||(desktop_leaf_dialog(a)&&desktop_leaf_origin(a)==LEAF_TEXT);
}

static bool desktop_text_editing(const App *a){
    if(a->screen==FILE_TEXT)return false;
    if(a->screen==RESULT)return a->result_return!=FILE_TEXT;
    return true;
}

/* The editor's controls and text sit on one canvas page at most CW wide. Above
 * CW the window's extra width goes to the column [left, right), which holds
 * only material that is the same across: the pill, field and panel bodies. */
typedef struct {
    int width, height, page, extra, left, right;
    Rect back, pill, find_button, primary, secondary, find, find_next, find_close, box, status;
    bool editing, finding;
} DesktopTextLayout;

static DesktopTextLayout desktop_text_layout(const App *a){
    DesktopTextLayout o={0};
    const int pad=DESKTOP_CONTENT_MARGIN_LP,gap=DESKTOP_LEAF_ROW_GAP,key=DESKTOP_CONTROL_LP;
    o.width=desktop_file_output_width;o.height=desktop_file_output_height;
    o.page=MIN(o.width,CW);o.extra=MAX(0,o.width-o.page);
    o.editing=desktop_text_editing(a);o.finding=mobile_text.finding&&desktop_text_page(a);
    int y=DESKTOP_CAPTION_LP+4,right=o.page-pad;
    if(o.editing){
        o.secondary=(Rect){right-DESKTOP_TEXT_SAVE_AS_WIDTH,y,DESKTOP_TEXT_SAVE_AS_WIDTH,key};
        o.primary=(Rect){o.secondary.x-gap-DESKTOP_TEXT_SAVE_WIDTH,y,DESKTOP_TEXT_SAVE_WIDTH,key};
    }else o.primary=(Rect){right-DESKTOP_TEXT_EDIT_WIDTH,y,DESKTOP_TEXT_EDIT_WIDTH,key};
    o.find_button=(Rect){o.primary.x-gap-key,y,key,key};
    o.back=(Rect){pad,y,key,key};
    o.pill=(Rect){o.back.x+key+gap,y,MAX(key,o.find_button.x-gap-o.back.x-key-gap),key};
    /* Narrow windows keep the actions and give the pill what is left. */
    if(o.pill.w<2*key){
        o.pill.w=MAX(0,o.find_button.x-gap-o.pill.x);
    }
    y+=key+10;
    if(o.finding){
        o.find_close=(Rect){right-key,y,key,key};
        o.find_next=(Rect){o.find_close.x-gap-key,y,key,key};
        o.find=(Rect){pad,y,MAX(key,o.find_next.x-gap-pad),key};
        y+=key+10;
    }
    o.status=(Rect){pad,o.height-pad-DESKTOP_TEXT_STATUS_HEIGHT,o.page-2*pad,DESKTOP_TEXT_STATUS_HEIGHT};
    o.box=(Rect){pad,y,o.page-2*pad,MAX(2*key,o.status.y-gap-y)};
    /* The pill's rounded end and its rim stay in the right part, outside the stretch. */
    o.right=MAX(pad+key,o.pill.x+o.pill.w-28);
    o.left=MAX(pad+key,o.right-24);
    return o;
}

/* Canvas x on the page -> logical x in the window. */
static int desktop_text_logical_x(const DesktopTextLayout *o,int x){
    if(!o->extra||x<o->left)return x;
    if(x>=o->right)return x+o->extra;
    return o->left+(int)((int64_t)(x-o->left)*(o->right-o->left+o->extra)/MAX(1,o->right-o->left));
}

/* The text area in window logical units: the whole width of the window. */
static Rect desktop_text_box(const App *a){
    DesktopTextLayout o=desktop_text_layout(a);
    Rect box=o.box;
    box.w+=o.extra;
    return box;
}

/* Exact window coordinates of the pointer, also over the stretched column. */
static void desktop_text_pointer_position(const App *a,const DesktopTextLayout *o,int *x,int *y){
    *x=desktop_text_logical_x(o,a->pointer_x);*y=a->pointer_y;
    if(desktop_logical_pointer_x>=0&&desktop_logical_pointer_y>=0){
        *x=(int)floor(desktop_logical_pointer_x);*y=(int)floor(desktop_logical_pointer_y);
    }
}

/* Pages drawn entirely by this file: the footer, tab bar and Files caption of
 * the phone canvas stay off them. */
static bool desktop_leaf_column(const App *a);
static bool desktop_leaf_window(const App *a){
    return desktop_text_page(a)||desktop_leaf_column(a)||(desktop_leaf_dialog(a)&&desktop_leaf_origin(a)!=LEAF_BROWSER);
}

static int desktop_text_tap_x(const App *a,int *y){
    DesktopTextLayout o=desktop_text_layout(a);
    int x;
    desktop_text_pointer_position(a,&o,&x,y);
    return x;
}

static bool desktop_text_editable(App *a){
    return ui_free(a)&&!a->fs_truncated&&valid_sha256(a->fs_sha256)&&editor_writable(a);
}

static void desktop_text_line_column(const App *a,unsigned *line,unsigned *column){
    size_t cursor=MIN(a->fs_cursor,a->fs_length),start=0;
    *line=1;
    for(size_t i=0;i<cursor;i++)if(a->fs_text[i]=='\n'){(*line)++;start=i+1;}
    *column=1+(unsigned)g_utf8_strlen(a->fs_text+start,(gssize)(cursor-start));
}

/* Keep the scroll in range and the caret in view, as text_viewport does. */
static void desktop_text_sync(App *a,Rect box){
    Rect content=text_content(box);
    int64_t maximum=text_max_scroll(a,false,box);
    a->fs_scroll=(size_t)scroll_clamp((double)a->fs_scroll,(double)maximum);
    if(a->fs_caret_follow){
        size_t top=(size_t)text_cursor_row(a,a->fs_cursor)*TEXT_ROW_HEIGHT;
        if(top<a->fs_scroll)a->fs_scroll=top;
        else if(top+TEXT_ROW_HEIGHT>a->fs_scroll+(size_t)content.h)a->fs_scroll=top+TEXT_ROW_HEIGHT-(size_t)content.h;
        a->fs_scroll=(size_t)scroll_clamp((double)a->fs_scroll,(double)maximum);
        a->fs_caret_follow=false;
    }
}

static const char *desktop_text_name(const App *a){
    const char *name=strrchr(a->fs_file,'/');
    return name&&name[1]?name+1:a->fs_file;
}

static void desktop_text_folder(const App *a,char *out,size_t size){
    const char *name=strrchr(a->fs_file,'/');
    size_t length=name?(size_t)(name-a->fs_file):0;
    const char *start=a->fs_file;
    for(size_t i=0;i<length;i++)if(a->fs_file[i]=='/')start=a->fs_file+i+1;
    if(!length||start>=a->fs_file+length){
        const FileVolume *volume=current_volume((App *)a);
        snprintf(out,size,"%s",volume&&!strcmp(volume->id,"home")?tr("Home folder"):
                 volume&&volume->label[0]?volume->label:tr("Volume"));
        return;
    }
    snprintf(out,size,"%.*s",(int)(a->fs_file+length-start),start);
}

static int desktop_text_measure(const char *s,int font){
    return canvas_units_ceil(desktop_single_line(s,font,-1)->measured);
}

static void desktop_text_symbol(App *a,int glyph,int x,int y,int size,uint32_t ink){
    if(!desktop_fixed_queue_symbol(a,glyph,x,y,size,ink))icon(a,glyph,x,y,size,ink);
}

static void desktop_text_pill(App *a,const DesktopTextLayout *o){
    Rect pill=o->pill;
    if(pill.w<DESKTOP_CONTROL_LP)return;
    desktop_settings_tile(a,pill,0,14,-1);
    desktop_text_symbol(a,ICON_DOCUMENT,pill.x+12,pill.y+9,22,ORANGE);
    /* Labels stay out of the stretched column, so they are never widened. */
    int end=pill.x+pill.w-12;
    if(o->extra)end=MIN(end,o->left-6);
    int x=pill.x+42,room=end-x;
    if(room<24)return;
    const char *name=desktop_text_name(a);
    char folder[PATH_LEN];
    desktop_text_folder(a,folder,sizeof(folder));
    int name_w=MIN(desktop_text_measure(name,DESKTOP_FONT_TITLE)+4,room);
    int rest=room-name_w-56;
    if(rest<40){name_w=room;rest=0;}
    desktop_settings_label(a,(Rect){x,pill.y,name_w,pill.h},DESKTOP_FONT_TITLE,1,TEXT,name);
    if(rest>0){
        x+=name_w+8;
        desktop_text_symbol(a,ICON_CHEVRON,x,pill.y+13,14,MUTED);
        x+=20;
        desktop_text_symbol(a,A_FILES,x,pill.y+10,20,ORANGE);
        x+=28;
        desktop_settings_label(a,(Rect){x,pill.y,MAX(1,end-x),pill.h},DESKTOP_FONT_BODY,1,MUTED,folder);
    }
}

static void desktop_text_find_query(App *a,Rect field,int end){
    Rect text_box={field.x+42,field.y,MAX(1,end-field.x-42),field.h};
    if(!mobile_text.query[0]){
        mobile_text.query_scroll=0;
        desktop_settings_label(a,text_box,DESKTOP_FONT_BODY,1,MUTED,tr("Find in document"));
        if(mobile_text.find_focus)flat_fill(a,(Rect){text_box.x-1,field.y+10,2,field.h-20},1,ORANGE);
        return;
    }
    DesktopText *query=desktop_single_line(mobile_text.query,DESKTOP_FONT_BODY,-1);
    int caret=desktop_browser_address_cursor(query,mobile_text_query_caret());
    int available=nx(text_box.w)-2,height=0;
    mobile_text.query_scroll=CLAMP(mobile_text.query_scroll,MAX(0,caret-available),caret);
    mobile_text.query_scroll=MIN(mobile_text.query_scroll,MAX(0,MAX(query->measured,caret)-available));
    int origin=nx(text_box.x)-mobile_text.query_scroll;
    pango_layout_get_pixel_size(query->layout,NULL,&height);
    fx_flush(a);
    cairo_surface_t *surface=cairo_image_surface_create_for_data((unsigned char *)a->pixels,CAIRO_FORMAT_RGB24,NW,NH,NW*4);
    cairo_t *cr=cairo_create(surface);
    cairo_rectangle(cr,nx(text_box.x),nx(field.y),nx(text_box.w),nx(field.h));
    cairo_clip(cr);
    cairo_set_source_rgb(cr,((TEXT>>16)&255u)/255.,((TEXT>>8)&255u)/255.,(TEXT&255u)/255.);
    cairo_move_to(cr,origin,nx(field.y)+(nx(field.h)-height)/2.);
    pango_cairo_show_layout(cr,query->layout);
    if(mobile_text.find_focus){
        cairo_set_source_rgb(cr,((ORANGE>>16)&255u)/255.,((ORANGE>>8)&255u)/255.,(ORANGE&255u)/255.);
        cairo_rectangle(cr,origin+caret,nx(field.y+10),2,nx(field.h-20));
        cairo_fill(cr);
    }
    cairo_destroy(cr);
    cairo_surface_flush(surface);
    cairo_surface_destroy(surface);
}

static void desktop_text_query_point_at(App *a){
    DesktopTextLayout o=desktop_text_layout(a);
    if(!o.finding||!inside(o.find,a->pointer_x,a->pointer_y))return;
    int x0=o.find.x+42;
    DesktopText *query=desktop_single_line(mobile_text.query,DESKTOP_FONT_BODY,-1);
    int index=0,trailing=0;
    int origin=nx(x0)-mobile_text.query_scroll;
    pango_layout_xy_to_index(query->layout,(nx(a->pointer_x)-origin)*PANGO_SCALE,0,&index,&trailing);
    if(index>=0&&(size_t)index<=strlen(mobile_text.query)){
        const char *point=g_utf8_offset_to_pointer(mobile_text.query+index,trailing);
        mobile_text_query_set_caret(a,(size_t)(point-mobile_text.query));
    }
}

static void desktop_text_status(App *a,const DesktopTextLayout *o){
    Rect bar=o->status;
    desktop_settings_tile(a,bar,0,14,-1);
    char right[160],left[200];
    snprintf(right,sizeof(right),"UTF-8 · %zu %s%s",a->fs_length,tr("bytes"),
             a->fs_truncated?tr(" / preview truncated"):a->fs_dirty||a->fs_new_file?tr(" / unsaved"):"");
    size_t start,end;
    mobile_text_range(a,&start,&end);
    uint32_t left_color=MUTED;
    if(a->toast_until){snprintf(left,sizeof(left),"%s",tr(a->toast));left_color=ORANGE;}
    else if(mobile_text.finding&&mobile_text.not_found)snprintf(left,sizeof(left),"%s",tr("No results"));
    else if(start!=end)snprintf(left,sizeof(left),tr("%u selected"),(unsigned)g_utf8_strlen(a->fs_text+start,(gssize)(end-start)));
    else if(!o->editing&&a->fs_truncated){
        snprintf(left,sizeof(left),"%s",tr("Editing disabled: file exceeds the 64 KiB UI limit."));left_color=ORANGE;
    }else if(!o->editing&&!files_writable(a)&&editor_writable(a))
        snprintf(left,sizeof(left),"%s",tr("Use Save as to keep edits on another volume."));
    else if(!o->editing&&!files_writable(a))
        snprintf(left,sizeof(left),"%s",tr(current_volume(a)&&current_volume(a)->write_supported?
                 "Enable writes in Volume before editing.":"This volume is available for reading only."));
    else{
        unsigned line,column;
        desktop_text_line_column(a,&line,&column);
        snprintf(left,sizeof(left),tr("Ln %u, Col %u"),line,column);
    }
    int right_w=MIN(desktop_text_measure(right,DESKTOP_FONT_SECONDARY)+4,bar.w/2);
    Rect right_box={bar.x+bar.w-16-right_w,bar.y,right_w,bar.h};
    int left_end=right_box.x-12;
    if(o->extra)left_end=MIN(left_end,o->left-4);
    desktop_settings_label(a,(Rect){bar.x+16,bar.y,MAX(1,left_end-bar.x-16),bar.h},DESKTOP_FONT_SECONDARY,1,left_color,left);
    desktop_settings_label(a,right_box,DESKTOP_FONT_SECONDARY,1,MUTED,right);
}

static void desktop_text_scrollbar(App *a,const DesktopTextLayout *o,Rect box){
    Rect content=text_content(box);
    int64_t extent=(int64_t)a->text_row_count*TEXT_ROW_HEIGHT;
    if(extent<=content.h)return;
    Rect track={o->box.x+o->box.w-12,content.y,5,content.h};
    rounded(a,track,2,mix_rgb(PANEL2,TEXT,24));
    int thumb=MAX(28,(int)((int64_t)content.h*content.h/extent));
    int y=track.y+(int)((int64_t)(track.h-thumb)*(int64_t)a->fs_scroll/MAX(1,extent-content.h));
    rounded(a,(Rect){track.x,y,track.w,thumb},2,mix_rgb(ORANGE,PANEL2,70));
}

static void render_desktop_text(App *a){
    DesktopTextLayout o=desktop_text_layout(a);
    Rect box=desktop_text_box(a);
    bool editing=o.editing;
    int controls=o.page-DESKTOP_CONTENT_MARGIN_LP-3*DESKTOP_CONTROL_LP-8;
    desktop_fixed_caption(a,editing?"Edit text":"Text file",ICON_DOCUMENT,controls,false);
    desktop_media_button(a,o.back,A_BACK,ICON_BACK,-1,tr("Back"),true,false,false);
    desktop_text_pill(a,&o);
    desktop_media_button(a,o.find_button,D_TEXT_FIND,ICON_SEARCH,-1,tr("Find in document"),true,o.finding,false);
    if(editing){
        bool writable=ui_free(a)&&!a->fs_truncated&&editor_writable(a);
        desktop_media_button(a,o.primary,A_FS_SAVE,ICON_DOWNLOAD,0,tr("Save"),
                             writable&&files_writable(a)&&(a->fs_dirty||a->fs_new_file),false,true);
        desktop_media_button(a,o.secondary,A_FS_SAVE_AS,ICON_DOWNLOAD,1,tr("Save as"),writable,false,true);
    }else desktop_media_button(a,o.primary,A_FS_EDIT,ICON_DOCUMENT,1,tr("Edit text"),desktop_text_editable(a),false,true);
    if(o.finding){
        desktop_settings_tile(a,o.find,D_TEXT_FIND,12,-1);
        desktop_text_symbol(a,ICON_SEARCH,o.find.x+12,o.find.y+9,22,ORANGE);
        int end=o.find.x+o.find.w-10;
        if(o.extra)end=MIN(end,o.left-6);
        desktop_text_find_query(a,o.find,end);
        register_labeled_button(a,o.find,D_TEXT_FIND,true,0,tr("Find in document"));
        desktop_media_button(a,o.find_next,D_TEXT_FIND_NEXT,ICON_CHEVRON,-1,tr("Find next"),mobile_text.query[0]!=0,false,false);
        desktop_media_button(a,o.find_close,A_BACK,ICON_CLOSE,-1,tr("Close search"),true,false,false);
    }
    desktop_settings_tile(a,o.box,0,16,-1);
    text_layout(a,false,text_content(box).w);
    desktop_text_sync(a,box);
    desktop_text_scrollbar(a,&o,box);
    /* The text, its selection and the caret are drawn at the output's own
     * resolution over the composed window (desktop_text_paint_foreground). */
    register_labeled_button(a,o.box,A_FS_CARET,!a->job.pid,0,tr("Text"));
    desktop_text_status(a,&o);
}

/* Paint the document into the composed frame. SCALE is output pixels per logical unit. */
static void desktop_text_paint_foreground(App *a,uint32_t *pixels,int width,int height,double scale){
    if(!desktop_text_page(a)||!a->desktop_editor||scale<=0.)return;
    Rect content=text_content(desktop_text_box(a));
    cairo_surface_t *surface=cairo_image_surface_create_for_data((unsigned char *)pixels,CAIRO_FORMAT_RGB24,
                                                               width,height,width*4);
    cairo_t *cr=cairo_create(surface);
    cairo_scale(cr,scale,scale);
    cairo_rectangle(cr,content.x,content.y,content.w,content.h);
    cairo_clip(cr);
    size_t start,end;
    mobile_text_range(a,&start,&end);
    const double unit=1./((double)canvas_unit*PANGO_SCALE);
    unsigned first=(unsigned)(a->fs_scroll/TEXT_ROW_HEIGHT);
    for(unsigned index=first;index<a->text_row_count;index++){
        double y=content.y+(double)((int64_t)index*TEXT_ROW_HEIGHT-(int64_t)a->fs_scroll);
        if(y>=content.y+content.h)break;
        DesktopEditorLine *row=&g_array_index(a->desktop_editor->lines,DesktopEditorLine,index);
        size_t line_start=(size_t)row->line->start_index,line_end=line_start+(size_t)row->line->length;
        if(start<end&&line_start<end&&start<line_end){
            int *ranges=NULL,count=0;
            pango_layout_line_get_x_ranges(row->line,(int)MAX(start,line_start),(int)MIN(end,line_end),&ranges,&count);
            uint32_t tint=mix_rgb(ORANGE,0xffffffu,fx_light()?150:40);
            cairo_set_source_rgb(cr,((tint>>16)&255u)/255.,((tint>>8)&255u)/255.,(tint&255u)/255.);
            for(int n=0;n<count;n++){
                double left=(ranges[2*n]+row->x)*unit,right=(ranges[2*n+1]+row->x)*unit;
                cairo_rectangle(cr,content.x+left,y+2,MAX(2.,right-left),TEXT_ROW_HEIGHT-4);
            }
            cairo_fill(cr);
            g_free(ranges);
        }
        cairo_save(cr);
        cairo_translate(cr,content.x,y);
        cairo_scale(cr,1./(double)canvas_unit,1./(double)canvas_unit);
        cairo_set_source_rgb(cr,((TEXT>>16)&255u)/255.,((TEXT>>8)&255u)/255.,(TEXT&255u)/255.);
        cairo_move_to(cr,(double)row->x/PANGO_SCALE,DESKTOP_TEXT_BASELINE);
        pango_cairo_show_layout_line(cr,row->line);
        cairo_restore(cr);
    }
    if(a->screen==FILE_EDIT&&desktop_text_fixed(a)&&!mobile_text.find_focus&&start==end){
        PangoRectangle strong;
        size_t cursor=MIN(a->fs_cursor,a->fs_length);
        pango_layout_get_cursor_pos(a->desktop_editor->layout,(int)cursor,&strong,NULL);
        unsigned row=text_cursor_row(a,cursor);
        double y=content.y+(double)((int64_t)row*TEXT_ROW_HEIGHT-(int64_t)a->fs_scroll);
        cairo_set_source_rgb(cr,((ORANGE>>16)&255u)/255.,((ORANGE>>8)&255u)/255.,(ORANGE&255u)/255.);
        cairo_rectangle(cr,content.x+strong.x*unit,y+3,1.6,TEXT_ROW_HEIGHT-6);
        cairo_fill(cr);
    }
    cairo_destroy(cr);
    cairo_surface_flush(surface);
    cairo_surface_destroy(surface);
}

/* The byte offset under a window-logical point in the text area. */
static size_t desktop_text_offset_at(App *a,int x,int y){
    Rect content=text_content(desktop_text_box(a));
    text_layout(a,false,content.w);
    if(!a->desktop_editor||!a->text_row_count)return 0;
    int64_t offset=(int64_t)y-content.y+(int64_t)a->fs_scroll;
    if(offset<0)offset=0;
    unsigned row=(unsigned)(offset/TEXT_ROW_HEIGHT);
    if(row>=a->text_row_count)row=a->text_row_count-1;
    return desktop_editor_position(a,a->fs_text,(int)row,x-content.x);
}

static struct { bool dragging; } desktop_text_drag;

/* A mouse in the text: press places the caret (Shift extends the selection),
 * a drag selects and scrolls past the edges. Touch keeps scrolling the text. */
static bool desktop_text_pointer(App *a,bool down,int x,int y){
    (void)x;(void)y;
    if(!desktop_text_fixed(a)){desktop_text_drag.dragging=false;return false;}
    DesktopTextLayout o=desktop_text_layout(a);
    int lx,ly;
    desktop_text_pointer_position(a,&o,&lx,&ly);
    if(desktop_text_drag.dragging){
        Rect box=desktop_text_box(a),content=text_content(box);
        if(ly<content.y)text_scroll_to(a,false,(int64_t)a->fs_scroll-TEXT_ROW_HEIGHT);
        else if(ly>=content.y+content.h)text_scroll_to(a,false,(int64_t)a->fs_scroll+TEXT_ROW_HEIGHT);
        a->fs_cursor=desktop_text_offset_at(a,lx,CLAMP(ly,content.y,content.y+content.h-1));
        if(!mobile_text.select){mobile_text.select=true;}
        if(!down){
            desktop_text_drag.dragging=false;a->pointer_down=false;a->pressed_action=0;
            if(mobile_text.anchor==a->fs_cursor)mobile_text_stop_selection();
        }
        a->dirty=true;
        return true;
    }
    if(!down||a->pointer_down||!a->mouse_down||a->job.pid)return false;
    Rect box=desktop_text_box(a);
    if(lx<box.x||lx>=box.x+box.w||ly<box.y||ly>=box.y+box.h)return false;
    if(a->screen==FILE_TEXT){
        if(!desktop_text_editable(a))return false;
        a->fs_new_file=false;screen(a,FILE_EDIT);
    }
    stop_inertia(a,"text");
    mobile_text.find_focus=false;
    size_t at=desktop_text_offset_at(a,lx,ly);
    if(a->hw_mods&HW_SHIFT){
        if(!mobile_text.select){mobile_text.anchor=MIN(a->fs_cursor,a->fs_length);mobile_text.select=true;}
    }else{
        mobile_text_stop_selection();
        mobile_text.anchor=at;
    }
    a->fs_cursor=at;
    mobile_text.select=mobile_text.select||(a->hw_mods&HW_SHIFT);
    desktop_text_drag.dragging=true;
    a->pointer_down=true;a->pressed_action=0;a->focus=-1;
    a->fs_caret_follow=false;a->dirty=true;
    return true;
}

/* Home, End and Delete, which the phone editor has no keys for. */
static bool desktop_text_key(App *a,unsigned key,bool shift,bool ctrl){
    if(!desktop_text_fixed(a)||a->screen!=FILE_EDIT||mobile_text.find_focus)return false;
    if(key!=KEY_HOME&&key!=KEY_END&&key!=KEY_DELETE)return false;
    size_t length=a->fs_length,cursor=MIN(a->fs_cursor,length);
    if(key==KEY_DELETE){
        if(mobile_text_delete_selection(a))return true;
        if(cursor>=length)return true;
        size_t next=cursor;
        text_layout(a,false,text_content(desktop_text_box(a)).w);
        const char *p=a->fs_text+cursor;
        (void)utf8_next(&p);next=(size_t)(p-a->fs_text);
        if(a->desktop_editor){
            const PangoLogAttr *attrs=pango_layout_get_log_attrs_readonly(a->desktop_editor->layout,NULL);
            glong offset=g_utf8_pointer_to_offset(a->fs_text,a->fs_text+next);
            while(next<length&&!attrs[offset].is_cursor_position){p=a->fs_text+next;(void)utf8_next(&p);next=(size_t)(p-a->fs_text);offset++;}
        }
        memmove(a->fs_text+cursor,a->fs_text+next,length-next+1);
        a->fs_length-=next-cursor;
        a->fs_dirty=a->fs_caret_follow=a->dirty=true;
        return true;
    }
    if(shift){if(!mobile_text.select){mobile_text.anchor=cursor;mobile_text.select=true;}}
    else mobile_text_stop_selection();
    if(ctrl)a->fs_cursor=key==KEY_HOME?0:length;
    else{
        text_layout(a,false,text_content(desktop_text_box(a)).w);
        unsigned row=text_cursor_row(a,cursor);
        size_t start=a->text_rows[row];
        size_t end=length;
        if(row+1<a->text_row_count){
            /* A row ends before its newline, or before the space where it wrapped. */
            end=MIN((size_t)a->text_rows[row+1],length);
            if(end>start)end=utf8_previous(a->fs_text,end);
        }
        a->fs_cursor=key==KEY_HOME?start:end;
    }
    a->fs_caret_follow=a->dirty=true;
    return true;
}

static bool desktop_text_action(App *a,int id){
    /* Storage opens from the Files sidebar: Back returns to the folder, not to a home page. */
    if(id==A_BACK&&a->screen==FILE_VOLUMES&&desktop_leaf_column(a)){desktop_file_open(a,true);return true;}
    if(!desktop_text_fixed(a))return false;
    switch(id){
    case D_TEXT_FIND:
        if(a->tapped&&mobile_text.finding)desktop_text_query_point_at(a);
        mobile_text.menu=mobile_text.keyboard=false;
        mobile_text.finding=mobile_text.find_focus=true;
        a->fs_caret_follow=a->dirty=true;
        return true;
    case A_FS_CARET:
        if(a->screen==FILE_TEXT){
            if(desktop_text_editable(a)){a->fs_new_file=false;screen(a,FILE_EDIT);}
            return true;
        }
        return false;
    default:
        return false;
    }
}


/* ---- Column pages: properties, a volume and the storage volumes --------------------------- */

static bool desktop_leaf_volume_simple(const FileVolume *v){
    /* Android data and the phone's own partitions keep the recovery's page and its formats. */
    return v&&strcmp(v->id,"userdata")&&strcmp(v->id,"cache")&&strncmp(v->id,"sdcard",6)&&strncmp(v->id,"usb-",4);
}

static bool desktop_leaf_column(const App *a){
    if(!desktop_leaf_frame(a))return false;
    if(a->screen==FILE_INFO)return !a->install.pick_source&&!a->mi_review&&!a->aq_review&&!a->systems_pick_manifest&&
                                   !a->fs_install_sheet;
    if(a->screen==FILE_VOLUME)return desktop_leaf_volume_simple(current_volume((App *)a));
    return a->screen==FILE_VOLUMES;
}

typedef struct { int width, height, page, left; Rect view; } DesktopLeafColumn;

static DesktopLeafColumn desktop_leaf_column_geometry(void){
    DesktopLeafColumn o={0};
    o.width=desktop_file_output_width;o.height=desktop_file_output_height;
    o.page=MIN(o.width,CW);o.left=(o.width-o.page)/2;
    int top=DESKTOP_CAPTION_LP+4;
    o.view=(Rect){0,top,o.page,MAX(0,o.height-top-DESKTOP_CONTENT_MARGIN_LP/2)};
    return o;
}

static Rect desktop_leaf_viewport(const App *a){
    (void)a;
    return desktop_leaf_column_geometry().view;
}

typedef struct { int id, glyph, tone; const char *label; bool enabled; } DesktopLeafAction;

static int desktop_leaf_info_actions(App *a,DesktopLeafAction *out){
    int n=0;
    const FileEntry *e=&a->fs_selected;
    bool free=ui_free(a),regular=file_is_regular(e),directory=file_is_directory(e),ordinary=regular||directory;
    bool there=current_volume(a)&&current_volume(a)->mounted,migration=false;
    int options[FO_COUNT]={-1},installable=file_options(a,options);
#define LEAF_ACTION(i,g,t,l,en) (out[n++]=(DesktopLeafAction){(i),(g),(t),(l),(en)})
    if(!strcmp(e->type,"symlink")){
        LEAF_ACTION(A_FS_RESOLVE,ICON_SEARCH,-1,"Resolve link",free&&e->token[0]);
        LEAF_ACTION(A_FS_FOLLOW,ICON_CHEVRON,1,"Open resolved target",free&&a->fs_link_resolved&&
                    (file_is_regular(&a->fs_resolved)||file_is_directory(&a->fs_resolved)));
        LEAF_ACTION(A_FS_VOLUME,ICON_USB,-1,"Volume settings",free);
        return n;
    }
    if(theme_file_name(e->name)&&regular){
        LEAF_ACTION(A_THEME_USE,ICON_THEME,1,"Use this theme",free);
        LEAF_ACTION(A_FS_READ,ICON_DOCUMENT,-1,"Open as text",free);
    }else if(ad_twrp_file(a)){
        LEAF_ACTION(A_AD_TWRP_REVIEW,ICON_SHIELD,1,ad_l("Check TWRP / OrangeFox backup","Перевірити копію TWRP / OrangeFox","TWRP- / OrangeFox-Sicherung prüfen"),free);
    }else if(ad_media_file(a)&&ad_encrypted_media(e->name)){
        LEAF_ACTION(A_AD_APP_INSPECT,ICON_ANDROID,1,ad_l("App data","Дані застосунків","App-Daten"),free);
        LEAF_ACTION(A_AD_MEDIA_INSPECT,A_FILES,-1,ad_l("Shared files","Спільні файли","Gemeinsame Dateien"),free);
        LEAF_ACTION(A_AD_FIRST_BOOT,ICON_ANDROID,-1,ad_l("New system: root, adb, apps","Нова система: root, adb, програми","Neues System: Root, adb, Apps"),free);
        migration=true;
    }else if(regular&&tar_archive_name(e->name)){
        if(ad_media_file(a)){
            LEAF_ACTION(A_AD_MEDIA_INSPECT,ICON_ANDROID,1,ad_l("Restore to Android","На Android","Auf Android"),free);
            LEAF_ACTION(A_FS_EXTRACT,ICON_LAYERS,-1,"Extract here",free&&files_writable(a));
        }else if(installable){
            LEAF_ACTION(A_FS_INSTALL,ICON_DOWNLOAD,1,"Install...",free);
            LEAF_ACTION(A_FS_EXTRACT,ICON_LAYERS,-1,"Extract here",free&&files_writable(a));
        }else LEAF_ACTION(A_FS_EXTRACT,ICON_LAYERS,1,"Extract here",free&&files_writable(a));
    }else if(regular&&image_file_name(e->name)){
        LEAF_ACTION(A_FS_FLASH,ICON_FLASH,1,"Flash to a partition",free);
        if(installable>1)LEAF_ACTION(A_FS_INSTALL,ICON_DOWNLOAD,-1,"Install...",free);
    }else if(regular&&options[0]==FO_SCRIPT&&installable==1){
        LEAF_ACTION(A_FS_RUN_SCRIPT,ICON_TERMINAL,1,"Run in the terminal",free&&there);
        LEAF_ACTION(A_FS_READ,ICON_DOCUMENT,-1,"Open as text",free);
    }else if(regular&&picture_file_name(e->name)){
        LEAF_ACTION(A_PH_VIEW,ICON_IMAGE,1,"View",there);
        LEAF_ACTION(A_PH_QUEUE,ICON_QUEUE,-1,"Add to the player",there);
    }else if(regular&&media_name(e->name,&(bool){false})){
        LEAF_ACTION(A_FS_PLAY,ICON_PLAY,1,"Play",there);
        LEAF_ACTION(A_FS_ENQUEUE,ICON_QUEUE,-1,"Add to queue",there);
    }else if(installable)LEAF_ACTION(A_FS_INSTALL,ICON_DOWNLOAD,1,"Install...",free);
    else LEAF_ACTION(A_FS_READ,directory?A_FILES:ICON_DOCUMENT,1,directory?"Open folder":"Open as text",free&&ordinary);
    LEAF_ACTION(A_FS_RENAME,ICON_DOCUMENT,-1,"Rename",free&&ordinary&&files_writable(a));
    LEAF_ACTION(A_FS_COPY,ICON_LAYERS,-1,directory?"Copy folder":"Copy file",
                free&&(regular||(directory&&a->fs_copy_directories))&&e->token[0]);
    bool metadata=free&&files_writable(a)&&e->metadata_supported&&e->token[0];
    if(!migration){
        LEAF_ACTION(A_FS_CHMOD,ICON_LOCK,-1,"Permissions",metadata);
        LEAF_ACTION(A_FS_CHOWN,ICON_SHIELD,-1,"Owner / group",metadata);
    }
    LEAF_ACTION(A_FS_DELETE,ICON_TRASH,5,"Delete",free&&ordinary&&files_writable(a));
    LEAF_ACTION(A_FS_VOLUME,ICON_USB,-1,"Volume settings",free);
#undef LEAF_ACTION
    return n;
}

/* Buttons in as many 40 lp columns as fit; returns the next y. */
static int desktop_leaf_action_grid(App *a,const DesktopLeafAction *items,int count,int x,int y,int width){
    const int gap=DESKTOP_LEAF_ROW_GAP;
    int columns=width>=600?3:width>=380?2:1;
    int cell=(width-(columns-1)*gap)/columns;
    for(int i=0;i<count;i++){
        Rect r={x+(i%columns)*(cell+gap),y+(i/columns)*(DESKTOP_CONTROL_LP+gap),cell,DESKTOP_CONTROL_LP};
        desktop_media_button(a,r,items[i].id,items[i].glyph,items[i].tone,tr(items[i].label),items[i].enabled,false,true);
    }
    int rows=(count+columns-1)/columns;
    return y+rows*(DESKTOP_CONTROL_LP+gap);
}

static void desktop_leaf_column_begin(App *a,DesktopLeafColumn *o,const char *title,int glyph){
    *o=desktop_leaf_column_geometry();
    desktop_fixed_caption(a,title,glyph,o->page-DESKTOP_CONTENT_MARGIN_LP-3*DESKTOP_CONTROL_LP-8,false);
    a->clip_active=true;a->clip=o->view;
}

/* Back sits left of the page's first card, as in the editor's toolbar. */
static int desktop_leaf_back(App *a,int y){
    desktop_media_button(a,(Rect){DESKTOP_CONTENT_MARGIN_LP,y,DESKTOP_CONTROL_LP,DESKTOP_CONTROL_LP},A_BACK,ICON_BACK,-1,
                         tr("Back"),true,false,false);
    return DESKTOP_CONTENT_MARGIN_LP+DESKTOP_CONTROL_LP+DESKTOP_LEAF_ROW_GAP;
}

static void desktop_leaf_column_end(App *a,const DesktopLeafColumn *o,int y,int64_t scroll){
    a->clip_active=false;
    a->page_content=(int)(y+scroll-o->view.y+DESKTOP_CONTENT_MARGIN_LP);
}

static int desktop_leaf_note(App *a,int x,int y,int width,uint32_t color,const char *note,int lines){
    if(!note||!note[0])return y;
    DesktopText *t=desktop_layout(tr(note),DESKTOP_FONT_SECONDARY,MAX(1,width),lines,nx(16),false);
    int height=MAX(1,t->lines)*16;
    desktop_settings_label(a,(Rect){x,y,width,height+4},DESKTOP_FONT_SECONDARY,lines,color,tr(note));
    return y+height+10;
}

static void render_desktop_info(App *a){
    DesktopLeafColumn o;
    desktop_leaf_column_begin(a,&o,"Properties",ICON_INFO);
    a->page_scroll=(int64_t)scroll_clamp((double)a->page_scroll,(double)page_max_scroll(a));
    const FileEntry *e=&a->fs_selected;
    const int pad=DESKTOP_CONTENT_MARGIN_LP,inner=o.page-2*pad;
    int y=o.view.y+4-(int)a->page_scroll;
    int x=desktop_leaf_back(a,y);
    Rect card={x,y,o.page-pad-x,128};
    desktop_settings_tile(a,card,0,16,-1);
    file_icon(a,e,card.x+16,card.y+16);
    desktop_settings_label(a,(Rect){card.x+66,card.y+12,card.w-82,26},DESKTOP_FONT_TITLE,1,TEXT,e->name);
    desktop_settings_label(a,(Rect){card.x+66,card.y+38,card.w-82,20},DESKTOP_FONT_SECONDARY,1,MUTED,tr(file_type_label(e)));
    desktop_settings_label(a,(Rect){card.x+16,card.y+64,card.w-32,36},DESKTOP_FONT_BODY,2,MUTED,e->path);
    char bytes[64],metadata[256],date[32];
    human_bytes(e->size,bytes,sizeof(bytes));file_row_date(a,e,date,sizeof(date));
    snprintf(metadata,sizeof(metadata),"%s  ·  %s %s  ·  UID %llu  ·  GID %llu%s%s",bytes,tr("Mode"),
             e->mode[0]?e->mode:tr("unknown"),(unsigned long long)e->uid,(unsigned long long)e->gid,date[0]?"  ·  ":"",date);
    desktop_settings_label(a,(Rect){card.x+16,card.y+100,card.w-32,20},DESKTOP_FONT_SECONDARY,1,TEXT,metadata);
    y=card.y+card.h+12;
    if(!strcmp(e->type,"symlink")){
        Rect link={pad,y,inner,104};
        desktop_settings_tile(a,link,0,16,-1);
        desktop_settings_label(a,(Rect){link.x+16,link.y+8,link.w-32,19},DESKTOP_FONT_SECONDARY,1,MUTED,tr("LINK TEXT"));
        desktop_settings_label(a,(Rect){link.x+16,link.y+27,link.w-32,20},DESKTOP_FONT_BODY,1,TEXT,
                               e->link_target[0]?e->link_target:tr("No link text returned"));
        desktop_settings_label(a,(Rect){link.x+16,link.y+54,link.w-32,19},DESKTOP_FONT_SECONDARY,1,MUTED,tr("RESOLVED INSIDE THIS VOLUME"));
        desktop_settings_label(a,(Rect){link.x+16,link.y+73,link.w-32,20},DESKTOP_FONT_BODY,1,TEXT,
                               a->fs_link_resolved?a->fs_resolved.path:tr("Resolve before opening the target."));
        y+=link.h+12;
    }
    DesktopLeafAction items[16];
    int count=desktop_leaf_info_actions(a,items);
    y=desktop_leaf_action_grid(a,items,count,pad,y,inner)+4;
    if(strcmp(e->type,"symlink")){
        y=desktop_leaf_note(a,pad+4,y,inner-8,MUTED,e->metadata_reason[0]?e->metadata_reason:
            "Copy and rename require a new destination. Delete removes a regular file or an empty folder.",3);
        if(!files_writable(a))
            y=desktop_leaf_note(a,pad+4,y,inner-8,ORANGE,current_volume(a)&&current_volume(a)->write_supported?
                "Read-only volume. Enable writes in Volume.":"This volume is available for reading only.",2);
    }
    if(a->fs_status[0])y=desktop_leaf_note(a,pad+4,y,inner-8,MUTED,a->fs_status,2);
    desktop_leaf_column_end(a,&o,y,a->page_scroll);
}

static const char *desktop_leaf_volume_state(const FileVolume *v){
    if(v->mounted)return v->mount_mode_unconfirmed?"Mount mode unconfirmed":v->read_only?"Mounted read-only":"Write access enabled";
    return v->mountable?"Not mounted":v->reason[0]?v->reason:"File browsing unavailable";
}

static void render_desktop_volume(App *a){
    DesktopLeafColumn o;
    desktop_leaf_column_begin(a,&o,"Volume",ICON_DRIVE);
    a->page_scroll=(int64_t)scroll_clamp((double)a->page_scroll,(double)page_max_scroll(a));
    FileVolume *v=current_volume(a);
    const int pad=DESKTOP_CONTENT_MARGIN_LP,inner=o.page-2*pad;
    int y=o.view.y+4-(int)a->page_scroll;
    int x=desktop_leaf_back(a,y);
    Rect card={x,y,o.page-pad-x,132};
    desktop_settings_tile(a,card,0,16,-1);
    volume_icon(a,v,card.x+16,card.y+16);
    desktop_settings_label(a,(Rect){card.x+70,card.y+10,card.w-86,26},DESKTOP_FONT_TITLE,1,TEXT,v->label[0]?v->label:v->id);
    char bytes[64],detail[256];
    human_bytes(v->bytes,bytes,sizeof(bytes));
    snprintf(detail,sizeof(detail),"%s  ·  %s  ·  %s",tr(volume_type_label(v)),v->fs_type[0]?v->fs_type:tr("Not identified"),
             v->bytes?bytes:tr("size unknown"));
    desktop_settings_label(a,(Rect){card.x+70,card.y+36,card.w-86,20},DESKTOP_FONT_SECONDARY,1,MUTED,detail);
    desktop_settings_label(a,(Rect){card.x+16,card.y+70,card.w-32,20},DESKTOP_FONT_BODY,1,
                           v->mounted?GREEN:MUTED,tr(desktop_leaf_volume_state(v)));
    desktop_settings_label(a,(Rect){card.x+16,card.y+94,card.w-32,34},DESKTOP_FONT_SECONDARY,2,MUTED,
                           v->mountpoint[0]?v->mountpoint:v->id);
    y=card.y+card.h+12;
    bool free=!a->job.pid&&!a->android_format_cancel_grant[0]&&!a->android_cancel_requested;
    DesktopLeafAction items[4];
    int count=0;
    if(v->mounted){
        items[count++]=(DesktopLeafAction){A_FS_OPEN,A_FILES,1,"Open files",free};
        if(!strcmp(v->mount_owner,"udisks2"))items[count++]=(DesktopLeafAction){A_FS_UNMOUNT,ICON_USB,-1,"Unmount",free};
    }else{
        items[count++]=(DesktopLeafAction){A_FS_MOUNT_RO,ICON_USB,1,"Mount read-only",free&&v->mountable};
        items[count++]=(DesktopLeafAction){A_FS_MOUNT_RW,ICON_USB,-1,"Mount with write access",
                                           free&&v->mountable&&v->write_supported};
    }
    y=desktop_leaf_action_grid(a,items,count,pad,y,inner)+4;
    const char *reason=v->reason[0]?v->reason:(!v->write_supported&&v->read_only_reason[0]?v->read_only_reason:
        "Open read-only to inspect files. Enable writes only when you want to make changes.");
    if(v->mount_mode_unconfirmed)reason="Mount mode was not confirmed. Refresh the volume before making changes.";
    y=desktop_leaf_note(a,pad+4,y,inner-8,v->mountable||v->mounted?MUTED:ORANGE,reason,4);
    if(a->fs_status[0])y=desktop_leaf_note(a,pad+4,y,inner-8,MUTED,a->fs_status,2);
    desktop_leaf_column_end(a,&o,y,a->page_scroll);
}

enum { DESKTOP_LEAF_VOLUME_ROW = DESKTOP_SETTINGS_TILE_HEIGHT_LP+8 };

static void render_desktop_volumes(App *a){
    DesktopLeafColumn o;
    desktop_leaf_column_begin(a,&o,"Storage",ICON_DRIVE);
    const int pad=DESKTOP_CONTENT_MARGIN_LP,inner=o.page-2*pad,key=DESKTOP_CONTROL_LP;
    /* The list scrolls between the caption and the actions at the bottom. */
    Rect actions={pad,o.view.y+o.view.h-key-DESKTOP_LEAF_ROW_GAP,inner,key};
    Rect list=desktop_leaf_volumes_view(a);
    int top=list.y,view_h=list.h,x=desktop_leaf_back(a,top);
    a->volume_scroll=(int64_t)scroll_clamp((double)a->volume_scroll,(double)desktop_leaf_volumes_max_scroll(a));
    a->clip=(Rect){0,top,o.page,view_h};
    for(int i=0;i<a->volume_count;i++){
        int y=top+(int)((int64_t)i*DESKTOP_LEAF_VOLUME_ROW-a->volume_scroll);
        if(y+DESKTOP_LEAF_VOLUME_ROW<top)continue;
        if(y>=top+view_h)break;
        FileVolume *v=&a->volumes[i];
        Rect row={x,y,o.page-pad-x,DESKTOP_SETTINGS_TILE_HEIGHT_LP};
        desktop_settings_tile(a,row,A_FS_VOLUME_ITEM+i,14,-1);
        int glyph=!strcmp(v->id,"home")?ICON_HOME:!strcmp(v->id,"root")?ICON_MONITOR:ICON_DRIVE;
        icon(a,glyph,row.x+16,row.y+(row.h-22)/2,22,volume_enabled(a,v)?ORANGE:MUTED);
        char bytes[64],detail[256];
        human_bytes(v->bytes,bytes,sizeof(bytes));
        snprintf(detail,sizeof(detail),"%s  ·  %s  ·  %s",tr(volume_type_label(v)),v->fs_type[0]?v->fs_type:tr("raw"),
                 v->bytes?bytes:tr("size unknown"));
        desktop_settings_label(a,(Rect){row.x+50,row.y+6,row.w*3/5-50,24},DESKTOP_FONT_BODY,1,TEXT,v->label[0]?v->label:v->id);
        desktop_settings_label(a,(Rect){row.x+50,row.y+30,row.w*3/5-50,22},DESKTOP_FONT_SECONDARY,1,MUTED,detail);
        desktop_settings_label(a,(Rect){row.x+row.w*3/5,row.y,row.w*2/5-40,row.h},DESKTOP_FONT_SECONDARY,2,
                               v->mounted?GREEN:v->mountable?MUTED:ORANGE,tr(desktop_leaf_volume_state(v)));
        icon(a,ICON_CHEVRON,row.x+row.w-30,row.y+(row.h-18)/2,18,MUTED);
        register_labeled_button(a,row,A_FS_VOLUME_ITEM+i,volume_enabled(a,v),0,v->label[0]?v->label:v->id);
    }
    a->clip=o.view;
    if(!a->volume_count)
        desktop_leaf_note(a,pad+4,top+8,inner-8,MUTED,files_reading(a,J_FS_INVENTORY)?"Reading storage volumes...":
                          a->fs_beside_busy?BESIDE_BUSY_LONG:"No volume inventory received. Tap Refresh to try again.",3);
    int data=-1;
    for(int i=0;i<a->volume_count;i++)if(!strcmp(a->volumes[i].id,"userdata")){data=i;break;}
    DesktopLeafAction items[2];
    int count=0;
    if(data>=0)items[count++]=(DesktopLeafAction){A_FS_INTERNAL,A_FILES,1,"Internal storage",
                                                  ui_free(a)||(files_beside(a)&&a->volumes[data].mounted)};
    items[count++]=(DesktopLeafAction){A_FS_REFRESH,ICON_ROTATE,-1,data>=0?"Refresh":"Refresh volumes",files_browse(a)};
    desktop_leaf_action_grid(a,items,count,actions.x,actions.y,actions.w);
    a->clip_active=false;
}

static Rect desktop_leaf_volumes_view(const App *a){
    (void)a;
    DesktopLeafColumn o=desktop_leaf_column_geometry();
    int top=o.view.y+4,bottom=o.view.y+o.view.h-DESKTOP_CONTROL_LP-DESKTOP_LEAF_ROW_GAP-12;
    return (Rect){0,top,o.page,MAX(0,bottom-top)};
}

static int64_t desktop_leaf_volumes_max_scroll(const App *a){
    return MAX(0,(int64_t)a->volume_count*DESKTOP_LEAF_VOLUME_ROW-desktop_leaf_volumes_view(a).h);
}

static bool render_desktop_leaf_column(App *a){
    if(!desktop_leaf_column(a))return false;
    if(a->screen==FILE_INFO)render_desktop_info(a);
    else if(a->screen==FILE_VOLUME)render_desktop_volume(a);
    else render_desktop_volumes(a);
    return true;
}


/* A short message on a PC leaf page, in place of the phone's toast near the
 * bottom of its canvas. The editor shows it in its status bar. */
static void desktop_leaf_toast_pill(App *a,Rect r){
    desktop_settings_tile(a,r,0,r.h/2,-1);
    icon(a,a->toast_icon?a->toast_icon:ICON_INFO,r.x+12,r.y+(r.h-20)/2,20,ORANGE);
    desktop_settings_label(a,(Rect){r.x+40,r.y,r.w-52,r.h},DESKTOP_FONT_BODY,1,TEXT,tr(a->toast));
}

static int desktop_leaf_toast_width(const App *a,int room){
    return MIN(room,canvas_units_ceil(desktop_single_line(tr(a->toast),DESKTOP_FONT_BODY,-1)->measured)+60);
}

static Rect desktop_photo_toast_band(const App *a);
static bool desktop_leaf_toast(App *a){
    if(!a->toast_until)return false;
    if(desktop_text_page(a))return true;
    if(desktop_leaf_column(a)){
        DesktopLeafColumn o=desktop_leaf_column_geometry();
        int w=desktop_leaf_toast_width(a,o.page-48);
        a->clip_active=false;
        desktop_leaf_toast_pill(a,(Rect){(o.page-w)/2,o.view.y+o.view.h-DESKTOP_CONTROL_LP-12,w,DESKTOP_CONTROL_LP});
        return true;
    }
    Rect band=desktop_photo_toast_band(a);
    if(band.w>0){desktop_leaf_toast_pill(a,band);return true;}
    return false;
}

/* ---- Dialogs: review, prompt, discard and result ------------------------------------------- */

static const char *desktop_leaf_dialog_title(const App *a){
    switch(a->screen){
    case FILE_DISCARD:return "Discard edits?";
    case FILE_PROMPT:return a->fs_prompt_kind==A_FS_SAVE_AS?"Save as":files_operation_title(a->fs_prompt_kind);
    case FILE_CONFIRM:return a->fs_pending.save_as?"Save as":files_operation_title(a->fs_pending.kind);
    case RESULT:{
        const char *storage=a->successful?NULL:storage_result_title(a->status);
        return storage?storage:a->successful?"Completed":"Not completed";
    }
    case PROGRESS:return a->job.pid?job_title(a->job.kind):"Working";
    default:return "Files";
    }
}

static const char *desktop_leaf_review_note(const App *a){
    const FileRequest *q=&a->fs_pending;
    bool sealed=q->kind==J_ARCHIVE_PACK&&a->backup_encrypt&&backup_password_sent(a);
    if(q->kind==J_FS_DELETE_MANY)return "Restore these items from Trash in this folder or in your desktop file manager.";
    if(sealed)return "Protected with the password of copies: it gets the name .enc and opens in Files with that password, or with openssl on a computer (see the README).";
    switch(q->kind){
    case J_ARCHIVE_PACK:return "Owners, permissions and links are kept. The archive opens in Files on any A22x, or with tar --zstd -xf on a computer.";
    case J_ARCHIVE_UNPACK:return "Extracts into a new folder beside the archive, named after it. Nothing outside that folder is written.";
    case J_FS_DELETE:return "This deletes the selected file or empty folder. There is no undo.";
    case J_FS_WRITE:return q->create?"Create this text file. An existing file will not be overwritten.":
                                      "Replace this file only if its contents still match the version you opened.";
    case J_FS_MOUNT:return "Write access allows changes on this volume. Nothing is formatted.";
    case J_FS_CHMOD:case J_FS_CHOWN:return "Change only this exact entry if it still matches the version you inspected. This action is not recursive.";
    default:return "The destination must be a new name. Existing files will not be replaced.";
    }
}

static const char *desktop_leaf_confirm_label(const App *a,int *hold){
    const FileRequest *q=&a->fs_pending;
    if(q->kind==J_FS_DELETE_MANY){*hold=2000;return "Hold to move to Trash";}
    if(q->kind==J_FS_DELETE){*hold=3000;return "Hold 1 second to delete";}
    *hold=2000;
    return "Hold 1 second to confirm";
}

static void desktop_leaf_dialog_button(App *a,Rect box,int id,const char *label,bool enabled,bool primary,int hold){
    uint32_t body=primary?(fx_light()?ui_theme->tile_fill[1]:ORANGE_DARK):PANEL;
    if(pressed(a,id))body=mix_rgb(body,ORANGE,70);
    uint32_t top=ui_effects==FX_OFF?body:mix_rgb(body,0xffffffu,fx_light()?49:20);
    desktop_file_dialog_pane(a,box,12,top,body);
    DesktopText *layout=desktop_layout(tr(label),DESKTOP_FONT_BODY,MAX(1,box.w-8),1,nx(18),true);
    desktop_paint_layout(a,nx(box.x+4),nx(box.y+11),enabled?TEXT:MUTED,layout);
    int time=hold?hold_time(hold):0;
    if(time&&pressed(a,id)&&a->now>=a->pressed_at){
        int filled=(int)((box.w-22)*MIN(a->now-a->pressed_at,(uint64_t)time)/(uint64_t)time);
        if(filled>0)rounded(a,(Rect){box.x+11,box.y+box.h-6,filled,2},1,ORANGE);
    }
    register_labeled_button(a,box,id,enabled,time,tr(label));
}

static void desktop_leaf_dialog_header(App *a,Rect form,int glyph,const char *title,uint32_t ink){
    icon(a,glyph,16,16,24,ink);
    desktop_settings_label(a,(Rect){50,11,form.w-66,34},DESKTOP_FONT_TITLE,1,TEXT,tr(title));
}

/* One labelled value; returns the next y. A literal value is never translated. */
static int desktop_leaf_dialog_value(App *a,Rect form,int y,const char *label,const char *value,int font,int lines,
                                     bool draw){
    int height=font==DESKTOP_FONT_SECONDARY?17:19;
    if(draw){
        desktop_settings_label(a,(Rect){16,y,form.w-32,19},DESKTOP_FONT_SECONDARY,1,MUTED,tr(label));
        desktop_settings_label(a,(Rect){16,y+19,form.w-32,lines*height+4},font,lines,TEXT,value);
    }
    return y+19+lines*height+10;
}

static int desktop_leaf_dialog_path(App *a,Rect form,int y,const char *label,const char *path,bool draw){
    if(draw){
        desktop_settings_label(a,(Rect){16,y,form.w-32,19},DESKTOP_FONT_SECONDARY,1,MUTED,tr(label));
        desktop_file_review_path(a,(Rect){16,y+19,form.w-32,64},path);
    }
    return y+19+64+8;
}

/* Lays out a review; with DRAW false it only returns the height. */
static int desktop_leaf_review(App *a,Rect form,bool draw){
    const FileRequest *q=&a->fs_pending;
    unsigned pages=desktop_file_review_pages(q);
    bool last=a->fs_confirm_page+1>=pages;
    if(draw){
        bool erase=q->kind==J_FS_DELETE||q->kind==J_FS_DELETE_MANY;
        desktop_leaf_dialog_header(a,form,erase?ICON_TRASH:ICON_DOCUMENT,desktop_leaf_dialog_title(a),erase?RED:ORANGE);
        if(pages>1){
            char status[64];
            snprintf(status,sizeof(status),tr("Path %u / %u"),a->fs_confirm_page+1,pages);
            desktop_settings_label(a,(Rect){form.w-124,11,108,34},DESKTOP_FONT_SECONDARY,1,MUTED,status);
        }
        desktop_settings_label(a,(Rect){16,43,form.w-32,23},DESKTOP_FONT_SECONDARY,1,MUTED,
                               tr("Review the exact target before continuing."));
        desktop_settings_label(a,(Rect){16,69,76,19},DESKTOP_FONT_SECONDARY,1,MUTED,tr("VOLUME"));
        desktop_settings_label(a,(Rect){96,69,form.w-112,19},DESKTOP_FONT_SECONDARY,1,TEXT,q->volume);
    }
    int y=94;
    if(q->kind==J_FS_MOUNT)y=desktop_leaf_dialog_value(a,form,y,"ACCESS",tr("Read and write"),DESKTOP_FONT_BODY,1,draw);
    else y=desktop_leaf_dialog_path(a,form,y,"PATH",q->path,draw);
    if(q->kind==J_FS_RENAME||q->kind==J_FS_COPY||q->kind==J_FS_COPY_TREE){
        y=desktop_leaf_dialog_path(a,form,y,"DESTINATION",q->destination,draw);
        if(q->kind!=J_FS_RENAME){
            if(draw)desktop_settings_label(a,(Rect){16,y-6,form.w-32,19},DESKTOP_FONT_SECONDARY,1,MUTED,q->destination_volume);
            y+=18;
        }
    }
    if(q->kind==J_FS_CHMOD)y=desktop_leaf_dialog_value(a,form,y,"NEW MODE / OCTAL",q->mode,DESKTOP_FONT_TITLE,1,draw);
    if(q->kind==J_FS_CHOWN){
        char owner[96];snprintf(owner,sizeof(owner),tr("UID %s  /  GID %s"),q->uid,q->gid);
        y=desktop_leaf_dialog_value(a,form,y,"NEW OWNER",owner,DESKTOP_FONT_BODY,1,draw);
    }
    if(q->kind==J_FS_DELETE_MANY||q->kind==J_ARCHIVE_PACK){
        char count[96];snprintf(count,sizeof(count),tr("%u selected"),sel_total(a));
        char names[3*256+8]="";
        if(a->fs_select_all)snprintf(names,sizeof(names),"%s",tr(a->fs_sel_count?"Everything in this folder except the entries left out":"Everything in this folder"));
        else for(unsigned n=0;n<a->fs_sel_count&&n<3;n++){
            if(n)append(names,sizeof(names),", ");
            append(names,sizeof(names),a->fs_sel[n]);
        }
        if(draw){
            desktop_settings_label(a,(Rect){16,y,form.w-32,19},DESKTOP_FONT_SECONDARY,1,MUTED,tr("SELECTED"));
            desktop_settings_label(a,(Rect){16,y+19,form.w-32,21},DESKTOP_FONT_BODY,1,TEXT,count);
            desktop_settings_label(a,(Rect){16,y+40,form.w-32,19},DESKTOP_FONT_SECONDARY,1,MUTED,names);
        }
        y+=19+21+19+10;
    }
    if(q->kind==J_FS_DELETE||q->kind==J_FS_DELETE_MANY){
        char bytes[64],line[128];
        if(q->kind==J_FS_DELETE_MANY)snprintf(line,sizeof(line),"%s",tr(a->fs_delete_known?"Selection verified":"Checking the selected entries..."));
        else if(a->fs_delete_known){human_bytes(a->fs_delete_bytes,bytes,sizeof(bytes));snprintf(line,sizeof(line),tr("Total file size: %s"),bytes);}
        else snprintf(line,sizeof(line),"%s",tr("Measuring selected files..."));
        if(draw)desktop_settings_label(a,(Rect){16,y,form.w-32,21},DESKTOP_FONT_SECONDARY,1,TEXT,line);
        y+=27;
    }
    if(q->kind==J_ARCHIVE_PACK){
        if(draw){
            desktop_settings_label(a,(Rect){16,y,form.w-32,19},DESKTOP_FONT_SECONDARY,1,MUTED,tr("ARCHIVE"));
            desktop_settings_label(a,(Rect){16,y+19,form.w-32,21},DESKTOP_FONT_BODY,1,TEXT,q->destination);
            desktop_settings_label(a,(Rect){16,y+40,form.w-32,19},DESKTOP_FONT_SECONDARY,1,MUTED,q->destination_volume);
            desktop_leaf_dialog_button(a,(Rect){16,y+64,form.w-32,DESKTOP_CONTROL_LP},A_FS_ARCHIVE_KINDS,
                                       archive_kinds_title(a->fs_archive_kinds),!a->job.pid,a->fs_archive_kinds!=0,0);
        }
        y+=64+DESKTOP_CONTROL_LP+10;
    }
    bool erase=q->kind==J_FS_DELETE;
    if(draw)desktop_settings_label(a,(Rect){16,y,form.w-32,34},DESKTOP_FONT_SECONDARY,2,erase?RED:MUTED,
                                   tr(desktop_leaf_review_note(a)));
    y+=34+12;
    if(draw){
        int hold=0,x=92,bottom=y;
        const char *confirm=desktop_leaf_confirm_label(a,&hold);
        bool measured=q->kind!=J_FS_DELETE_MANY||a->fs_delete_known;
        desktop_leaf_dialog_button(a,(Rect){16,bottom,70,DESKTOP_CONTROL_LP},A_BACK,"Cancel",ui_free(a),false,0);
        if(pages>1){
            desktop_file_dialog_action(a,(Rect){x,bottom,40,DESKTOP_CONTROL_LP},A_FS_CONFIRM_PREV,"Previous",
                                       ui_free(a)&&a->fs_confirm_page>0,false);
            desktop_file_dialog_action(a,(Rect){x+46,bottom,40,DESKTOP_CONTROL_LP},A_FS_CONFIRM_NEXT,"Next",
                                       ui_free(a)&&!last,false);
            x+=92;
        }
        desktop_leaf_dialog_button(a,(Rect){x,bottom,form.w-x-16,DESKTOP_CONTROL_LP},A_FS_CONFIRM,confirm,
                                   ui_free(a)&&measured&&last,true,hold);
    }
    return y+DESKTOP_CONTROL_LP+16;
}

static bool desktop_leaf_prompt_metadata(int kind){return kind==J_FS_CHMOD||kind==J_FS_CHOWN;}
static bool desktop_leaf_prompt_destination(int kind){
    return kind==A_FS_SAVE_AS||kind==J_FS_COPY||kind==J_FS_COPY_TREE||kind==J_ARCHIVE_PACK;
}

static bool desktop_leaf_prompt_valid(const App *a){
    if(!a->fs_prompt[0])return false;
    if(desktop_leaf_prompt_metadata(a->fs_prompt_kind))return files_writable((App *)a);
    char path[PATH_LEN];
    if(!relative_path(a->fs_prompt,path,sizeof(path))||!strcmp(path,"/"))return false;
    if(desktop_leaf_prompt_destination(a->fs_prompt_kind)){
        int index=a->fs_destination_index;
        return index>=0&&index<a->volume_count&&a->volumes[index].mounted&&!a->volumes[index].read_only&&
               a->volumes[index].write_supported;
    }
    return true;
}

static const char *desktop_leaf_prompt_note(const App *a){
    int kind=a->fs_prompt_kind;
    if(kind==J_FS_CHMOD)return "Changes only this entry. No recursive mode changes.";
    if(kind==J_FS_CHOWN)return "Changes only this entry. The kernel may clear setuid, setgid or file capabilities when ownership changes.";
    if(a->fs_prompt[0]&&!desktop_leaf_prompt_valid(a)&&!desktop_leaf_prompt_destination(kind))
        return "Enter a file or folder path without '.' or '..' components.";
    return "Existing names are never overwritten by this action.";
}

static int desktop_leaf_prompt(App *a,Rect form,bool draw){
    int kind=a->fs_prompt_kind;
    bool metadata=desktop_leaf_prompt_metadata(kind),destination=desktop_leaf_prompt_destination(kind);
    const char *field=metadata?(kind==J_FS_CHMOD?"NEW MODE / OCTAL":"NEW OWNER / UID:GID"):"NEW PATH";
    if(draw){
        desktop_leaf_dialog_header(a,form,ICON_DOCUMENT,desktop_leaf_dialog_title(a),ORANGE);
        desktop_file_dialog_entry(a,desktop_file_dialog_field(a),field);
    }
    int y=122;
    char context[PATH_LEN+64];
    const char *context_title=kind==A_FS_SAVE_AS?"OPEN DOCUMENT":kind==J_ARCHIVE_PACK?"CURRENT FOLDER":"SELECTED ENTRY";
    const char *context_path=kind==A_FS_SAVE_AS?a->fs_file:kind==J_ARCHIVE_PACK?a->fs_path:a->fs_selected.path;
    if(kind==J_ARCHIVE_PACK){
        char count[64];snprintf(count,sizeof(count),tr("%u selected"),sel_total(a));
        snprintf(context,sizeof(context),"%s · %s",count,context_path);
        context_path=context;
    }
    if(draw){
        desktop_settings_label(a,(Rect){16,y,form.w-32,19},DESKTOP_FONT_SECONDARY,1,MUTED,tr(context_title));
        desktop_settings_label(a,(Rect){16,y+19,form.w-32,34},DESKTOP_FONT_BODY,2,TEXT,context_path);
        desktop_settings_label(a,(Rect){16,y+55,form.w-32,19},DESKTOP_FONT_SECONDARY,1,MUTED,
            tr(metadata?(kind==J_FS_CHMOD?"Enter the Unix mode as four octal digits.":"Enter numeric UID:GID for this entry."):
               "Enter a path relative to the volume root."));
    }
    y+=19+34+2+19+8;
    if(destination){
        if(draw){
            FileVolume *v=a->fs_destination_index>=0&&a->fs_destination_index<a->volume_count?&a->volumes[a->fs_destination_index]:NULL;
            char label[240];
            snprintf(label,sizeof(label),tr("To: %.170s"),v?(v->label[0]?v->label:v->id):tr("No writable volume"));
            Rect target={16,y,form.w-32,DESKTOP_CONTROL_LP};
            desktop_file_dialog_pane(a,target,12,mix_rgb(PANEL,ui_theme->tile_fill[0],72),PANEL);
            icon(a,ICON_USB,target.x+10,target.y+9,22,ORANGE);
            icon(a,ICON_CHEVRON,target.x+target.w-28,target.y+10,20,MUTED);
            desktop_settings_label(a,(Rect){target.x+42,target.y,target.w-76,target.h},DESKTOP_FONT_BODY,1,TEXT,label);
            register_labeled_button(a,target,A_FS_DEST_NEXT,ui_free(a),0,label);
        }
        y+=DESKTOP_CONTROL_LP+8;
    }
    bool valid=desktop_leaf_prompt_valid(a);
    if(draw)desktop_settings_label(a,(Rect){16,y,form.w-32,30},DESKTOP_FONT_SECONDARY,2,
                                   a->fs_prompt[0]&&!valid?RED:MUTED,tr(desktop_leaf_prompt_note(a)));
    y+=30+12;
    if(draw){
        int primary=MIN(120,(form.w-48)/3),cancel=MIN(96,(form.w-48)/3);
        int x=form.w-16-primary;
        desktop_leaf_dialog_button(a,(Rect){x-cancel-8,y,cancel,DESKTOP_CONTROL_LP},A_BACK,"Cancel",ui_free(a),false,0);
        desktop_leaf_dialog_button(a,(Rect){x,y,primary,DESKTOP_CONTROL_LP},A_FS_PROMPT_NEXT,"Review",ui_free(a)&&valid,true,0);
    }
    return y+DESKTOP_CONTROL_LP+16;
}

static int desktop_leaf_discard(App *a,Rect form,bool draw){
    if(draw){
        desktop_leaf_dialog_header(a,form,ICON_DOCUMENT,"Discard edits?",ORANGE);
        desktop_settings_label(a,(Rect){16,52,form.w-32,40},DESKTOP_FONT_BODY,2,MUTED,
                               tr("The file on storage has not been changed."));
        int discard=MIN(220,(form.w-40)*3/5),keep=MIN(140,form.w-40-discard);
        int x=form.w-16-discard,y=104;
        desktop_leaf_dialog_button(a,(Rect){x-keep-8,y,keep,DESKTOP_CONTROL_LP},A_BACK,"Keep editing",true,false,0);
        desktop_leaf_dialog_button(a,(Rect){x,y,discard,DESKTOP_CONTROL_LP},A_FS_DISCARD,"Hold 1 second to discard",true,true,1000);
    }
    return 104+DESKTOP_CONTROL_LP+16;
}

static int desktop_leaf_result_dialog(App *a,Rect form,bool draw){
    const char *message=a->message[0]?a->message:a->successful?"Completed":"Not completed";
    DesktopText *text=desktop_layout(tr(message),DESKTOP_FONT_BODY,MAX(1,form.w-32),6,nx(18),false);
    int lines=MAX(1,text->lines);
    int y=48;
    if(draw){
        desktop_leaf_dialog_header(a,form,a->successful?ICON_CHECK:ICON_INFO,desktop_leaf_dialog_title(a),a->successful?GREEN:RED);
        if(a->status[0])desktop_settings_label(a,(Rect){16,y,form.w-32,19},DESKTOP_FONT_SECONDARY,1,MUTED,a->status);
    }
    if(a->status[0])y+=24;
    if(draw)desktop_settings_label(a,(Rect){16,y,form.w-32,lines*18+4},DESKTOP_FONT_BODY,6,TEXT,tr(message));
    y+=lines*18+16;
    if(draw){
        bool picking=files_picking(a);
        const char *back=!picking&&a->result_return!=FILE_VOLUME?"Back to files":"Back";
        int width=MIN(180,form.w-32);
        desktop_leaf_dialog_button(a,(Rect){form.w-16-width,y,width,DESKTOP_CONTROL_LP},A_DONE,back,true,true,0);
    }
    return y+DESKTOP_CONTROL_LP+16;
}

/* A file operation in progress: its phase, share, file and time, Cancel and Collapse. */
static int desktop_leaf_progress(App *a,Rect form,bool draw){
    int y=50;
    char elapsed[32];progress_elapsed(a,elapsed,sizeof(elapsed));
    if(draw){
        desktop_leaf_dialog_header(a,form,ICON_LAYERS,desktop_leaf_dialog_title(a),ORANGE);
        desktop_settings_label(a,(Rect){16,y,form.w-32,22},DESKTOP_FONT_BODY,1,TEXT,
                               a->progress_phase[0]?phase_label(a,a->progress_phase):tr("Waiting for backend"));
        Rect track={16,y+30,form.w-32,8};
        rounded(a,track,4,mix_rgb(PANEL2,TEXT,24));
        if(a->progress_total){
            uint64_t done=MIN(a->progress_done,a->progress_total);
            int fill=(int)((int64_t)track.w*(int64_t)done/(int64_t)a->progress_total);
            if(fill>0)rounded(a,(Rect){track.x,track.y,MAX(8,fill),track.h},4,ORANGE);
        }else{
            /* Nothing to count yet: a short segment travels along the track. */
            int segment=track.w/4,offset=(int)((a->now%1600u)*(uint64_t)(track.w+segment)/1600u)-segment;
            int x0=MAX(track.x,track.x+offset),x1=MIN(track.x+track.w,track.x+offset+segment);
            if(x1>x0)rounded(a,(Rect){x0,track.y,x1-x0,track.h},4,ORANGE);
            a->dirty=true;
        }
    }
    y+=48;
    if(a->progress_part[0]&&!progress_fraction(a)){
        if(draw)desktop_settings_label(a,(Rect){16,y,form.w-32,20},DESKTOP_FONT_SECONDARY,1,MUTED,a->progress_part);
        y+=24;
    }
    char line[256];
    if(a->progress_total){
        char done[48],total[48],speed[48],left[64];
        human_bytes(MIN(a->progress_done,a->progress_total),done,sizeof(done));human_bytes(a->progress_total,total,sizeof(total));
        bool fast=progress_speed(a,speed,sizeof(speed)),known=progress_left(a,left,sizeof(left));
        if(progress_fraction(a)){
            snprintf(done,sizeof(done),"%u %%",(unsigned)(MIN(a->progress_done,a->progress_total)*100/a->progress_total));
            total[0]=0;fast=false;
        }
        snprintf(line,sizeof(line),"%s%s%s  ·  %s %s%s%s%s%s",done,total[0]?" / ":"",total,tr("ELAPSED"),elapsed,
                 fast?"  ·  ":"",fast?speed:"",known?"  ·  ":"",known?left:"");
    }else snprintf(line,sizeof(line),"%s %s",tr("ELAPSED"),elapsed);
    if(draw)desktop_settings_label(a,(Rect){16,y,form.w-32,20},DESKTOP_FONT_SECONDARY,1,TEXT,line);
    y+=32;
    if(draw){
        bool cancellable=job_cancellable(a->job.kind);
        int width=MIN(132,(form.w-48)/3),x=form.w-16-width;
        desktop_leaf_dialog_button(a,(Rect){x,y,width,DESKTOP_CONTROL_LP},A_JOB_COLLAPSE,"Collapse",true,true,0);
        if(cancellable&&a->job_cancel_asked){
            desktop_leaf_dialog_button(a,(Rect){x-8-width,y,width,DESKTOP_CONTROL_LP},A_JOB_CANCEL_YES,"Stop",true,false,0);
            desktop_leaf_dialog_button(a,(Rect){x-16-2*width,y,width,DESKTOP_CONTROL_LP},A_JOB_KEEP,"Keep going",true,false,0);
        }else if(cancellable)
            desktop_leaf_dialog_button(a,(Rect){x-8-width,y,width,DESKTOP_CONTROL_LP},A_JOB_CANCEL,"Cancel",true,false,0);
    }
    return y+DESKTOP_CONTROL_LP+16;
}

static int desktop_leaf_dialog_draw(App *a,Rect form,bool draw){
    switch(a->screen){
    case PROGRESS:return desktop_leaf_progress(a,form,draw);
    case FILE_DISCARD:return desktop_leaf_discard(a,form,draw);
    case FILE_PROMPT:return desktop_leaf_prompt(a,form,draw);
    case FILE_CONFIRM:return desktop_leaf_review(a,form,draw);
    case RESULT:return desktop_leaf_result_dialog(a,form,draw);
    default:return 160;
    }
}

static int desktop_leaf_dialog_height(App *a,int width){
    return MIN(DESKTOP_FILE_DIALOG_MAX_HEIGHT,desktop_leaf_dialog_draw(a,(Rect){0,0,width,0},false));
}

/* The page under a leaf dialog, drawn as it was before the dialog opened. */
static void desktop_leaf_dialog_background(App *a){
    enum Screen shown=a->screen;
    switch(desktop_leaf_origin(a)){
    case LEAF_TEXT:render_desktop_text(a);break;
    case LEAF_INFO:a->screen=FILE_INFO;render_desktop_info(a);a->screen=shown;break;
    case LEAF_VOLUME:
        if(desktop_leaf_volume_simple(current_volume(a))){a->screen=FILE_VOLUME;render_desktop_volume(a);a->screen=shown;}
        else desktop_file_browser(a);
        break;
    case LEAF_VOLUMES:a->screen=FILE_VOLUMES;render_desktop_volumes(a);a->screen=shown;break;
    default:desktop_file_browser(a);break;
    }
}

static void desktop_leaf_dialog_description(const App *a,char *out,size_t size){
    out[0]=0;
    if(a->screen==FILE_CONFIRM){
        const FileRequest *q=&a->fs_pending;
        snprintf(out,size,"%s: %s\n%s: %s%s%s\n%s",tr("VOLUME"),q->volume,tr("PATH"),q->path,
                 q->destination[0]?"\n":"",q->destination,tr(desktop_leaf_review_note(a)));
    }else if(a->screen==RESULT)snprintf(out,size,"%s · %s",a->status,tr(a->message));
    else if(a->screen==FILE_DISCARD)snprintf(out,size,"%s",tr("The file on storage has not been changed."));
    else if(a->screen==FILE_PROMPT)snprintf(out,size,"%s",tr(desktop_leaf_prompt_note(a)));
    else if(a->screen==PROGRESS)snprintf(out,size,"%s",a->progress_phase[0]?phase_label(a,a->progress_phase):tr("Waiting for backend"));
}
#endif

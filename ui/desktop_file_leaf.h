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
    o.editing=a->screen==FILE_EDIT;o.finding=mobile_text.finding;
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
static bool desktop_leaf_window(const App *a){
    return desktop_text_fixed(a);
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
    return (desktop_single_line(s,font,-1)->measured*2+2)/3;
}

static void desktop_text_pill(App *a,const DesktopTextLayout *o){
    Rect pill=o->pill;
    if(pill.w<DESKTOP_CONTROL_LP)return;
    desktop_settings_tile(a,pill,0,14,-1);
    icon(a,ICON_DOCUMENT,pill.x+12,pill.y+9,22,ORANGE);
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
        icon(a,ICON_CHEVRON,x,pill.y+13,14,MUTED);
        x+=20;
        icon(a,A_FILES,x,pill.y+10,20,ORANGE);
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
    if(mobile_text.finding&&mobile_text.not_found)snprintf(left,sizeof(left),"%s",tr("No results"));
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
        icon(a,ICON_SEARCH,o.find.x+12,o.find.y+9,22,ORANGE);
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
    if(!desktop_text_fixed(a)||!a->desktop_editor||scale<=0.)return;
    Rect content=text_content(desktop_text_box(a));
    cairo_surface_t *surface=cairo_image_surface_create_for_data((unsigned char *)pixels,CAIRO_FORMAT_RGB24,
                                                               width,height,width*4);
    cairo_t *cr=cairo_create(surface);
    cairo_scale(cr,scale,scale);
    cairo_rectangle(cr,content.x,content.y,content.w,content.h);
    cairo_clip(cr);
    size_t start,end;
    mobile_text_range(a,&start,&end);
    const double unit=1./(1.5*PANGO_SCALE);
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
        cairo_scale(cr,1./1.5,1./1.5);
        cairo_set_source_rgb(cr,((TEXT>>16)&255u)/255.,((TEXT>>8)&255u)/255.,(TEXT&255u)/255.);
        cairo_move_to(cr,(double)row->x/PANGO_SCALE,DESKTOP_TEXT_BASELINE);
        pango_cairo_show_layout_line(cr,row->line);
        cairo_restore(cr);
    }
    if(a->screen==FILE_EDIT&&!mobile_text.find_focus&&start==end){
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
#endif

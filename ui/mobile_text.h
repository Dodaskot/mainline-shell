/* SPDX-License-Identifier: MIT */
#ifndef MAINLINE_MOBILE_TEXT_H
#define MAINLINE_MOBILE_TEXT_H

static struct {
    bool keyboard, menu, finding, find_focus, select, select_pending, not_found;
    size_t anchor, query_cursor;
    int query_scroll;
    char query[257];
} mobile_text;

static bool mobile_text_fixed(const App *a){
    return desktop_mobile_session&&desktop_mode&&!desktop_window_page&&
        (a->screen==FILE_TEXT||a->screen==FILE_EDIT||a->screen==FILE_DISCARD)&&
        !a->locked&&!a->qs.visible&&!a->mu.output_sheet&&!a->bt.pairing_kind&&
        !pip_shown(a)&&!task_shown(a)&&!w7_on()&&
        desktop_file_output_width>=320&&desktop_file_output_height>=320;
}

/* The PC editor (desktop_file_leaf.h) shares the selection, find and keys. */
static bool desktop_text_fixed(const App *a);
static bool desktop_text_action(App *a,int id);
static bool text_document_fixed(const App *a){return mobile_text_fixed(a)||desktop_text_fixed(a);}

static bool mobile_text_input(const App *a){
    return text_document_fixed(a)&&!mobile_text.menu&&
        (a->screen==FILE_EDIT||(a->screen==FILE_TEXT&&mobile_text.find_focus));
}

static void mobile_text_reset(void){
    memset(&mobile_text,0,sizeof(mobile_text));
}

static void mobile_text_range(const App *a,size_t *start,size_t *end){
    *start=*end=MIN(a->fs_cursor,a->fs_length);
    if((desktop_mobile_session||desktop_text_fixed(a))&&mobile_text.select){
        size_t anchor=MIN(a->fs_length,mobile_text.anchor);
        *start=MIN(anchor,*start);
        *end=MAX(anchor,*end);
    }
}

static void mobile_text_stop_selection(void){mobile_text.select=mobile_text.select_pending=false;}

static bool mobile_text_delete_selection(App *a){
    if((!desktop_mobile_session&&!desktop_text_fixed(a))||a->screen!=FILE_EDIT)return false;
    size_t start,end;
    mobile_text_range(a,&start,&end);
    mobile_text_stop_selection();
    if(start==end)return false;
    memmove(a->fs_text+start,a->fs_text+end,a->fs_length-end+1);
    a->fs_length-=end-start;
    a->fs_cursor=start;
    a->fs_dirty=a->fs_caret_follow=a->dirty=true;
    return true;
}

typedef struct {
    Rect header, find, box, meta, buttons, keyboard;
    int key_height;
    bool compact_keyboard, compact_find;
} MobileTextLayout;

static MobileTextLayout mobile_text_layout(const App *a){
    int pad=MOBILE_PAGE_MARGIN_LP,gap=8,key=MOBILE_CONTROL_LP;
    int width=mobile_home_width(),height=mobile_home_height();
    int inner=width-2*pad,bottom=height-(a->nav_mode==NAV_BUTTONS?key+8:24);
    bool keyboard=mobile_text.keyboard&&mobile_text_input(a);
    bool side=keyboard&&width>=560&&width>height;
    MobileTextLayout out={0};
    out.compact_keyboard=keyboard&&!side&&height<430;
    out.compact_find=out.compact_keyboard&&mobile_text.finding;
    out.header=(Rect){pad,out.compact_keyboard?4:MOBILE_HOME_STATUS_HEIGHT,inner,key};
    int top=out.header.y+key+gap;
    if(out.compact_find){
        /* Reflow the search into the title row while the keyboard is open. */
        out.find=out.header;
        top-=4;
    }else if(mobile_text.finding){
        out.find=(Rect){pad,top,inner,key};
        top+=key+gap;
    }
    if(keyboard){
        int keyboard_gap=out.compact_find?4:gap;
        int min_content=out.compact_find?56+keyboard_gap:104;
        int room=side?bottom-out.header.y-key-gap:bottom-top-min_content;
        int min_row=side||out.compact_find?18:24;
        int row=CLAMP((room-key-8)/4-MOBILE_KEY_GAP,min_row,MOBILE_KEY_ROW);
        int height=4*(row+MOBILE_KEY_GAP)+key+8;
        int keyboard_width=side?MIN(360,inner/2):inner;
        out.key_height=row;
        out.keyboard=(Rect){pad+inner-keyboard_width,bottom-height,keyboard_width,height};
        if(side){
            inner-=keyboard_width+MOBILE_GRID_GAP_LP;
            if(out.find.h)out.find.w=inner;
        }else bottom=out.keyboard.y-keyboard_gap;
    }
    if(!out.compact_keyboard||bottom-top>=124){
        out.buttons=(Rect){pad,bottom-key,inner,key};
        bottom=out.buttons.y-gap;
    }
    if(bottom-top>=114){out.meta=(Rect){pad,bottom-24,inner,24};bottom=out.meta.y-3;}
    out.box=(Rect){pad,top,inner,MAX(0,bottom-top)};
    return out;
}

static Rect mobile_text_box(const App *a){return mobile_text_layout(a).box;}

static int mobile_text_status_height(const App *a){
    return mobile_text_layout(a).compact_keyboard?0:MOBILE_HOME_STATUS_HEIGHT;
}

static size_t mobile_text_query_caret(void){
    size_t cursor=MIN(mobile_text.query_cursor,strlen(mobile_text.query));
    while(cursor&&((unsigned char)mobile_text.query[cursor]&0xc0)==0x80)cursor--;
    return cursor;
}

static void mobile_text_query_set_caret(App *a,size_t byte){
    mobile_text.query_cursor=byte;
    mobile_text.query_cursor=mobile_text_query_caret();
    a->dirty=true;
}

static Rect mobile_text_find_field(MobileTextLayout layout){
    Rect field=layout.find;
    field.w-=(layout.compact_find?3:2)*(MOBILE_CONTROL_LP+4);
    return field;
}

static Rect mobile_text_query_box(Rect field){
    return (Rect){field.x+42,field.y,field.w-52,field.h};
}

static DesktopText *mobile_text_query_layout(Rect box,int *origin,int *caret){
    DesktopText *query=desktop_single_line(mobile_text.query,MOBILE_FONT_BODY,-1);
    *caret=desktop_browser_address_cursor(query,mobile_text_query_caret());
    int available=nx(box.w)-2;
    mobile_text.query_scroll=CLAMP(mobile_text.query_scroll,MAX(0,*caret-available),*caret);
    mobile_text.query_scroll=MIN(mobile_text.query_scroll,MAX(0,MAX(query->measured,*caret)-available));
    *origin=nx(box.x)-mobile_text.query_scroll;
    return query;
}

static void mobile_text_query_set_position(App *a,int index,int trailing){
    if(index<0||(size_t)index>strlen(mobile_text.query))return;
    const char *point=g_utf8_offset_to_pointer(mobile_text.query+index,trailing);
    mobile_text_query_set_caret(a,(size_t)(point-mobile_text.query));
}

static void mobile_text_query_point_at(App *a){
    Rect field=mobile_text_find_field(mobile_text_layout(a));
    if(!inside(field,a->pointer_x,a->pointer_y))return;
    Rect box=mobile_text_query_box(field);
    int origin,caret,index=0,trailing=0;
    DesktopText *query=mobile_text_query_layout(box,&origin,&caret);
    pango_layout_xy_to_index(query->layout,(nx(a->pointer_x)-origin)*PANGO_SCALE,0,&index,&trailing);
    mobile_text_query_set_position(a,index,trailing);
}

static void mobile_text_find(App *a){
    if(!mobile_text.query[0])return;
    size_t cursor=MIN(a->fs_cursor,a->fs_length);
    const char *found=strstr(a->fs_text+cursor,mobile_text.query);
    if(!found)found=strstr(a->fs_text,mobile_text.query);
    mobile_text.not_found=!found;
    mobile_text.keyboard=false;
    a->dirty=true;
    if(!found){mobile_text_stop_selection();toast(a,"No results");return;}
    mobile_text.select=true;
    mobile_text.select_pending=false;
    mobile_text.anchor=(size_t)(found-a->fs_text);
    a->fs_cursor=mobile_text.anchor+strlen(mobile_text.query);
    a->fs_caret_follow=a->dirty=true;
}

static bool mobile_text_search_key(App *a,uint32_t cp){
    if(!mobile_text_input(a)||!mobile_text.find_focus)return false;
    size_t length=strlen(mobile_text.query);
    size_t caret=mobile_text_query_caret();
    if(cp=='\n')mobile_text_find(a);
    else{
        mobile_text.not_found=false;
        if(!cp&&caret){
            size_t previous=utf8_previous(mobile_text.query,caret);
            memmove(mobile_text.query+previous,mobile_text.query+caret,length-caret+1);
            mobile_text_query_set_caret(a,previous);
        }else if(cp>=32){
            char bytes[5];
            size_t count=utf8_encode(cp,bytes);
            if(count<sizeof(mobile_text.query)-length){
                memmove(mobile_text.query+caret+count,mobile_text.query+caret,length-caret+1);
                memcpy(mobile_text.query+caret,bytes,count);
                mobile_text_query_set_caret(a,caret+count);
            }
        }
    }
    a->dirty=true;
    return true;
}

static bool mobile_text_query_key(App *a,unsigned int key,bool down){
    if(!mobile_text_input(a)||!mobile_text.find_focus)return false;
    if(key==KEY_BACKSPACE){
        if(down)mobile_text_search_key(a,0);
        return true;
    }
    if(key!=KEY_LEFT&&key!=KEY_RIGHT&&key!=KEY_HOME&&key!=KEY_END&&key!=KEY_DELETE)return false;
    if(!down)return true;
    size_t length=strlen(mobile_text.query),caret=mobile_text_query_caret();
    if(key==KEY_HOME)mobile_text_query_set_caret(a,0);
    else if(key==KEY_END)mobile_text_query_set_caret(a,length);
    else if(key==KEY_LEFT||key==KEY_RIGHT){
        DesktopText *query=desktop_single_line(mobile_text.query,MOBILE_FONT_BODY,-1);
        int index,trailing;
        pango_layout_move_cursor_visually(query->layout,TRUE,(int)caret,0,key==KEY_LEFT?-1:1,&index,&trailing);
        mobile_text_query_set_position(a,index,trailing);
    }else if(caret<length){
        const char *next=mobile_text.query+caret;
        (void)utf8_next(&next);
        size_t end=(size_t)(next-mobile_text.query);
        memmove(mobile_text.query+caret,next,length-end+1);
        mobile_text.not_found=false;
        a->dirty=true;
    }
    return true;
}

static void mobile_text_selection_mode(App *a){
    mobile_text.select=true;
    mobile_text.anchor=MIN(a->fs_length,a->fs_cursor);
}

static bool mobile_text_action(App *a,int id){
    if(desktop_text_action(a,id))return true;
    if(!text_document_fixed(a)||a->screen==FILE_DISCARD)return false;
    if(id==A_BACK&&(mobile_text.menu||mobile_text.keyboard||mobile_text.finding)){
        if(mobile_text.menu)mobile_text.menu=false;
        else if(mobile_text.keyboard&&!mobile_text.finding){mobile_text.keyboard=false;a->fs_caret_follow=true;}
        else{
            mobile_text.finding=mobile_text.find_focus=mobile_text.keyboard=false;
            mobile_text_stop_selection();
            a->fs_caret_follow=true;
        }
        a->dirty=true;
        return true;
    }
    switch(id){
    case D_TEXT_MENU:mobile_text.menu=!mobile_text.menu;break;
    case D_TEXT_KEYBOARD:
        mobile_text.keyboard=!mobile_text.keyboard;
        a->fs_caret_follow=true;
        break;
    case D_TEXT_FIND:
        if(a->tapped&&mobile_text.finding&&!mobile_text.menu)mobile_text_query_point_at(a);
        mobile_text.menu=false;
        mobile_text.finding=mobile_text.find_focus=true;
        mobile_text.keyboard=true;
        a->fs_caret_follow=true;
        break;
    case D_TEXT_FIND_NEXT:mobile_text_find(a);break;
    case D_TEXT_SELECT:
        mobile_text.menu=mobile_text.find_focus=false;
        mobile_text_selection_mode(a);
        mobile_text.select_pending=true;
        break;
    case D_TEXT_SELECT_ALL:
        mobile_text.menu=mobile_text.find_focus=false;
        mobile_text.anchor=0;
        mobile_text.select=true;
        mobile_text.select_pending=false;
        a->fs_cursor=a->fs_length;
        break;
    case D_COPY_TEXT:case D_PASTE_TEXT:
        mobile_text.menu=false;
        a->dirty=true;
        return false;
    case A_FS_CARET:
        mobile_text.find_focus=false;
        if(mobile_text.select_pending)mobile_text.select_pending=false;
        else mobile_text_stop_selection();
        return false;
    default:return false;
    }
    a->dirty=true;
    return true;
}

static void mobile_text_navigation(App *a){
    int width=mobile_home_width(),height=mobile_home_height(),key=MOBILE_CONTROL_LP;
    if(a->nav_mode==NAV_GESTURES){
        int handle=MIN(126,width/2);
        flat_fill(a,(Rect){(width-handle)/2,height-9,handle,4},2,MUTED);
    }else if(a->nav_mode==NAV_BUTTONS){
        mobile_home_button(a,(Rect){width/6-key/2,height-key,key,key},A_NAV_BACK,ICON_BACK,tr("Back"),true);
        mobile_home_button(a,(Rect){width/2-key/2,height-key,key,key},A_NAV_HOME,ICON_HOME,tr("Home"),true);
        mobile_home_button(a,(Rect){5*width/6-key/2,height-key,key,key},A_NAV_TERMINAL,ICON_OVERVIEW,tr("Windows"),true);
    }
}

static void mobile_text_surface(App *a,Rect bounds,int radius){
    if(ui_effects==FX_OFF)flat_fill(a,bounds,radius,PANEL);
    else glass_surface(a,bounds,radius,false);
}

static void mobile_text_more(App *a,Rect r,bool editing){
    struct MobileTextItem {int action,glyph;const char *label;bool enabled,visible;} const items[]={
        {D_TEXT_FIND,ICON_SEARCH,"Find in document",true,true},
        {D_COPY_TEXT,ICON_DOCUMENT,"Copy text",a->fs_length>0,true},
        {D_TEXT_SELECT,ICON_DOCUMENT,"Select text",a->fs_length>0,editing},
        {D_TEXT_SELECT_ALL,ICON_DOCUMENT,"Select all",a->fs_length>0,editing},
        {D_PASTE_TEXT,ICON_DOCUMENT,"Paste",!a->fs_truncated,editing},
        {A_FS_VOLUME,ICON_USB,"Volume",ui_free(a),!editing},
    };
    int gap=8,key=MOBILE_CONTROL_LP,width=(r.w-gap)/2,count=0;
    int rows=editing?3:2;
    mobile_text_surface(a,(Rect){r.x,r.y,r.w,key*rows+gap*(rows+1)},16);
    for(unsigned n=0;n<G_N_ELEMENTS(items);n++){
        const struct MobileTextItem *item=&items[n];
        if(!item->visible)continue;
        mobile_files_action_button(a,(Rect){r.x+4+count%2*(width+gap),r.y+gap+count/2*(key+gap),width-4,key},
                                   item->action,item->glyph,tr(item->label),item->enabled,-1);
        count++;
    }
}

static void mobile_text_find_entry(App *a,Rect field){
    desktop_settings_tile(a,field,D_TEXT_FIND,14,-1);
    icon(a,ICON_SEARCH,field.x+10,field.y+12,MOBILE_ICON_LP,ORANGE);
    Rect text_box=mobile_text_query_box(field);
    if(!mobile_text.query[0]){
        mobile_text.query_scroll=0;
        mobile_home_label(a,text_box,MOBILE_FONT_BODY,1,MUTED,tr("Find in document"),false);
        if(mobile_text.find_focus)
            flat_fill(a,(Rect){text_box.x-2,field.y+12,1,field.h-24},0,ORANGE);
    }else{
        int origin,caret,height;
        DesktopText *query=mobile_text_query_layout(text_box,&origin,&caret);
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
            cairo_rectangle(cr,origin+caret,nx(field.y+12),2,nx(field.h-24));
            cairo_fill(cr);
        }
        cairo_destroy(cr);
        cairo_surface_flush(surface);
        cairo_surface_destroy(surface);
    }
    register_labeled_button(a,field,D_TEXT_FIND,true,0,tr("Find in document"));
}

static void render_mobile_text(App *a,bool editing){
    MobileTextLayout layout=mobile_text_layout(a);
    Rect head=layout.header;
    int key=MOBILE_CONTROL_LP;
    char clock[64],date[64];
    clock_text(a,clock,sizeof(clock),date,sizeof(date));
    if(!layout.compact_keyboard)mobile_home_status(a,clock);
    mobile_text_surface(a,head,17);
    if(!layout.compact_find){
        mobile_home_button(a,(Rect){head.x,head.y,key,key},A_BACK,ICON_BACK,tr("Back"),true);
        Rect more={head.x+head.w-key,head.y,key,key};
        desktop_settings_tile(a,more,D_TEXT_MENU,14,-1);
        mobile_files_more(a,more,D_TEXT_MENU,tr("Document actions"),true);
        int title_end=more.x;
        if(editing||mobile_text.finding){
            title_end-=key+4;
            mobile_home_button(a,(Rect){title_end,head.y,key,key},D_TEXT_KEYBOARD,ICON_KEYBOARD,tr("Keyboard"),true);
        }
        const char *name=strrchr(a->fs_file,'/');
        mobile_home_label(a,(Rect){head.x+key+8,head.y,title_end-head.x-key-14,key},MOBILE_FONT_BODY,1,TEXT,
                          name?name+1:a->fs_file,false);
    }
    if(!mobile_text.menu&&layout.find.w){
        Rect field=mobile_text_find_field(layout);
        mobile_text_find_entry(a,field);
        Rect action={field.x+field.w+4,field.y,key,key};
        mobile_home_button(a,action,D_TEXT_FIND_NEXT,ICON_CHEVRON,tr("Find next"),mobile_text.query[0]);
        action.x+=key+4;
        if(layout.compact_find){
            mobile_home_button(a,action,D_TEXT_KEYBOARD,ICON_KEYBOARD,tr("Keyboard"),true);
            action.x+=key+4;
        }
        mobile_home_button(a,action,A_BACK,ICON_CLOSE,tr("Close search"),true);
    }
    if(mobile_text.menu){
        mobile_text_more(a,(Rect){head.x,head.y+key+8,head.w,0},editing);
    }else{
        if(layout.box.h>=56){
            desktop_settings_tile(a,layout.box,0,19,-1);
            text_viewport(a,layout.box,false,editing&&!mobile_text.find_focus);
            if(editing&&mobile_text.find_focus)
                register_button(a,layout.box,A_FS_CARET,!a->job.pid,0);
        }
        if(layout.meta.h){
            char detail[160];
            size_t start,end;
            mobile_text_range(a,&start,&end);
            if(mobile_text.finding&&mobile_text.not_found)snprintf(detail,sizeof(detail),"%s",tr("No results"));
            else if(start!=end)snprintf(detail,sizeof(detail),tr("%u selected"),(unsigned)g_utf8_strlen(a->fs_text+start,(gssize)(end-start)));
            else if(mobile_text.select)snprintf(detail,sizeof(detail),"%s",tr("Tap to select text"));
            else snprintf(detail,sizeof(detail),"UTF-8 · %zu %s%s",a->fs_length,tr("bytes"),
                          a->fs_truncated?tr(" / preview truncated"):a->fs_dirty?tr(" / unsaved"):"");
            mobile_home_label(a,layout.meta,MOBILE_FONT_SECONDARY,1,MUTED,detail,false);
        }
        Rect left=layout.buttons,right=left;
        left.w=(left.w-8)/2;right.x+=left.w+8;right.w-=left.w+8;
        bool writable=ui_free(a)&&!a->fs_truncated&&editor_writable(a);
        if(layout.buttons.h&&editing){
            mobile_files_action_button(a,left,A_FS_SAVE_AS,0,tr("Save as"),writable,-1);
            mobile_files_action_button(a,right,A_FS_SAVE,ICON_DOWNLOAD,tr("Save"),
                                       writable&&files_writable(a)&&(a->fs_dirty||a->fs_new_file),3);
        }else if(layout.buttons.h){
            mobile_files_action_button(a,left,A_FS_VOLUME,ICON_USB,tr("Volume"),ui_free(a),-1);
            mobile_files_action_button(a,right,A_FS_EDIT,ICON_DOCUMENT,tr("Edit text"),writable,3);
        }
        if(layout.keyboard.h){
            a->kb_drawn=true;
            mobile_draw_keyboard(a,layout.keyboard,layout.key_height);
        }
    }
    mobile_text_navigation(a);
}

static void render_mobile_text_discard(App *a){
    int width=mobile_home_width(),height=mobile_home_height(),key=MOBILE_CONTROL_LP;
    int w=MIN(460,width-2*MOBILE_PAGE_MARGIN_LP);
    Rect surface={(width-w)/2,(height-218)/2,w,218};
    char clock[64],date[64];
    clock_text(a,clock,sizeof(clock),date,sizeof(date));
    mobile_home_status(a,clock);
    mobile_text_surface(a,surface,20);
    mobile_home_label(a,(Rect){surface.x+16,surface.y+9,w-32,32},MOBILE_HOME_TITLE_FONT,1,TEXT,tr("Discard edits?"),false);
    mobile_home_label(a,(Rect){surface.x+16,surface.y+46,w-32,43},MOBILE_FONT_BODY,2,MUTED,
                      tr("The file on storage has not been changed."),false);
    Rect keep={surface.x+16,surface.y+99,w-32,key};
    mobile_home_button(a,keep,A_BACK,0,tr("Keep editing"),true);
    Rect discard={keep.x,keep.y+key+8,keep.w,key};
    desktop_settings_tile(a,discard,A_FS_DISCARD,14,5);
    mobile_home_label(a,discard,MOBILE_FONT_BODY,1,TEXT,tr("Hold 1 second to discard"),true);
    register_labeled_button(a,discard,A_FS_DISCARD,true,1000,tr("Hold 1 second to discard"));
    mobile_text_navigation(a);
}
#endif

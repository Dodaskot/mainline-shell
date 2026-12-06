/* SPDX-License-Identifier: MIT */
#ifndef MAINLINE_DESKTOP_BROWSER_H
#define MAINLINE_DESKTOP_BROWSER_H

enum {
    DESKTOP_BROWSER_TITLE_END = 126,
    DESKTOP_BROWSER_TAB_WIDTH = 142,
    DESKTOP_BROWSER_SHORTCUT_WIDTH = 132,
    DESKTOP_BROWSER_SHORTCUT_HEIGHT = 96,
    DESKTOP_BROWSER_PAGE_RADIUS = 12,
    DESKTOP_BROWSER_WIDE = 660,
    DESKTOP_BROWSER_FOOTER_Y = CH - DESKTOP_CONTROL_LP - 8,
    /* A wide window stretches the caption's address field (layout_browser_window): this much of its plain body,
       just left of its right end, is drawn wider; the end itself (its corner and Clear) keeps its size. */
    DESKTOP_BROWSER_ADDRESS_CAP = 32,
    DESKTOP_BROWSER_ADDRESS_SLICE = 12,
};

static int desktop_browser_tab_offset,desktop_browser_active_tab=-1;
static int desktop_browser_last_visible_tabs;
static struct { int action, top, height; } desktop_browser_focus_order[2*WEB_TABS+32];
static unsigned desktop_browser_focus_count;
static int desktop_browser_pending_focus;
static int desktop_browser_address_target;
static size_t desktop_browser_caret,desktop_browser_anchor;

static struct {
    Rect box,clip;
    size_t caret,anchor;
    bool pending,show_caret;
    uint32_t ink,accent;
    char text[sizeof(((App *)0)->web_entry)];
} desktop_browser_entry_ink;

enum {
    FIXED_BROWSER_MENU=-21, FIXED_BROWSER_RELOAD=-22, FIXED_BROWSER_ADD=-23, FIXED_BROWSER_DARK=-24,
    FIXED_BROWSER_SHORTCUT=-29, /* Four consecutive shortcut vectors. */
};

static void cancel_pointer(App *a);
static bool web_page_covered(const App *a);

static int desktop_browser_width(void){
    return MIN(CW,desktop_file_output_width);
}

static int desktop_browser_caption_controls(void){
    return desktop_browser_width()-DESKTOP_CONTENT_MARGIN_LP-3*DESKTOP_CONTROL_LP-8;
}

static bool desktop_browser_compact(void){
    return desktop_browser_width()<DESKTOP_BROWSER_WIDE;
}

/* A window wider than the canvas: the caption's address field reaches the tab counter (render 02). */
static bool desktop_browser_address_stretches(void){
    return desktop_file_output_width>desktop_browser_width()&&!desktop_browser_compact();
}

static int desktop_browser_tabs_top(void){
    return DESKTOP_CAPTION_LP+8+(desktop_browser_compact()?DESKTOP_CONTROL_LP+8:0);
}

static int desktop_browser_body_top(void){
    return desktop_browser_tabs_top()+DESKTOP_CONTROL_LP+8;
}

static bool desktop_browser_native(void){
    return desktop_own_glass_frame&&g_strcmp0(desktop_window_page,"browser")==0;
}

static bool desktop_browser_fixed(const App *a){
    return desktop_browser_native()&&a->screen==WEB_BROWSER&&!a->web_menu&&
        !a->web_grid&&!a->web_page&&!a->web_fullscreen&&a->web_mode!=2&&
        !a->locked&&!a->qs.visible&&!a->mu.output_sheet&&!a->bt.pairing_kind&&!desktop_browser_legacy_capture&&
        !(a->web_visible&&a->web_note[0]&&a->now<a->web_snack_until);
}

static bool desktop_browser_fullscreen(const App *a)
{
    return desktop_browser_native() && a->screen==WEB_BROWSER && !a->locked &&
           (a->web_fullscreen=='N'||a->web_fullscreen=='W');
}

static void desktop_browser_toggle_fullscreen(App *a)
{
    if(!desktop_browser_native()||!web_page_shown(a))return;
    if(desktop_browser_fullscreen(a)){
        web_send(a,"F0");
        a->web_fullscreen=0;
    }else{
        a->web_fullscreen='W';
        a->web_mode=0;
        a->web_menu=false;
        a->web_menu_out_at=0;
    }
    a->focus=-1;
    a->dirty=true;
}

static Rect desktop_browser_page_viewport(void){
    const int pad=DESKTOP_CONTENT_MARGIN_LP,top=desktop_browser_body_top();
    int width=CLAMP(desktop_file_output_width-2*pad,0,WEB_DESKTOP_SLOT_EDGE);
    int height=CLAMP(desktop_file_output_height-top-pad,0,WEB_DESKTOP_SLOT_EDGE);
    if(width>0)height=MIN(height,(int)(WEB_DESKTOP_SLOT_PIXELS/(size_t)width));
    return (Rect){(desktop_file_output_width-width)/2,top,width,height};
}

static Rect desktop_browser_content_viewport(const App *a)
{
    if(!desktop_browser_fullscreen(a))return desktop_browser_page_viewport();
    int width=CLAMP(desktop_file_output_width,0,WEB_DESKTOP_SLOT_EDGE);
    int height=CLAMP(desktop_file_output_height,0,WEB_DESKTOP_SLOT_EDGE);
    if(width>0)height=MIN(height,(int)(WEB_DESKTOP_SLOT_PIXELS/(size_t)width));
    return (Rect){0,0,width,height};
}

static void desktop_browser_request_viewport(App *a){
    if(a->web_fd<0||(!desktop_browser_fixed(a)&&!desktop_browser_fullscreen(a))||
       web_slot_pixels(a)!=WEB_DESKTOP_SLOT_PIXELS)return;
    Rect box=desktop_browser_content_viewport(a);
    int pixel_width,pixel_height;
    shell_wl_browser_pixels(a,box,&pixel_width,&pixel_height);
    if(!box.w||!box.h||(box.w==a->web_css_width&&box.h==a->web_css_height&&
                        pixel_width==a->web_viewport_width&&pixel_height==a->web_viewport_height))return;
    unsigned generation=a->web_viewport_generation+1u;
    if(!generation)generation=1;
    char command[80];
    snprintf(command,sizeof(command),"v%u %d %d %d %d",generation,box.w,box.h,pixel_width,pixel_height);
    if(web_send(a,command)){
        a->web_viewport_generation=generation;
        a->web_css_width=box.w;a->web_css_height=box.h;
        a->web_viewport_width=pixel_width;a->web_viewport_height=pixel_height;
        a->web_x=a->web_y=-1;
    }
}

static bool desktop_browser_live_frame(const App *a){
    return a->web_visible&&a->web_frame_generation&&(desktop_browser_fixed(a)||desktop_browser_fullscreen(a))&&
           web_page_shown(a)&&!web_page_covered(a);
}

static bool desktop_browser_input_ready(const App *a,Rect box){
    return desktop_browser_live_frame(a)&&a->web_frame_generation==a->web_viewport_generation&&
           a->web_css_width==box.w&&a->web_css_height==box.h;
}

static bool desktop_browser_point(App *a,Rect box,double x,double y,char action){
    if(!desktop_browser_input_ready(a,box))return false;
    int px=(int)CLAMP(x-box.x,0,box.w-1),py=(int)CLAMP(y-box.y,0,box.h-1);
    if((action=='m'||action=='M')&&px==a->web_x&&py==a->web_y)return true;
    char command[40];
    snprintf(command,sizeof(command),"%c%d %d",action,px,py);
    if(!web_send(a,command))return false;
    a->web_x=px;a->web_y=py;
    return true;
}

static Rect desktop_browser_start_viewport(void){
    int top=desktop_browser_body_top(),pad=DESKTOP_CONTENT_MARGIN_LP;
    int bottom=MIN(DESKTOP_BROWSER_FOOTER_Y,desktop_file_output_height-DESKTOP_CONTROL_LP-pad-8);
    return (Rect){0,top,desktop_browser_width(),MAX(0,bottom-top)};
}

static bool desktop_browser_start_scrolls(const App *a){
    return desktop_browser_fixed(a)&&web_ntp(a);
}

static void desktop_browser_register(App *a,Rect box,int id,bool enabled,const char *name,int top){
    if(desktop_browser_start_scrolls(a)&&enabled&&desktop_browser_focus_count<G_N_ELEMENTS(desktop_browser_focus_order)){
        unsigned slot=desktop_browser_focus_count++;
        desktop_browser_focus_order[slot].action=id;
        desktop_browser_focus_order[slot].top=top;
        desktop_browser_focus_order[slot].height=box.h;
    }
    int before=a->button_count;
    register_labeled_button(a,box,id,enabled,0,name);
    if(a->button_count>before&&desktop_browser_pending_focus==id){
        a->focus=before;
        desktop_browser_pending_focus=0;
    }
}

static void desktop_browser_step_focus(App *a,int step){
    unsigned count=desktop_browser_focus_count;
    if(!count)return;
    int current=a->focus>=0&&a->focus<a->button_count?a->buttons[a->focus].action:0;
    unsigned index=0;
    while(index<count&&desktop_browser_focus_order[index].action!=current)index++;
    if(index==count)index=step>0?0:count-1;
    else index=(index+count+step)%count;
    int top=desktop_browser_focus_order[index].top;
    int64_t offset=a->page_scroll;
    if(top>=0){
        int bottom=top+desktop_browser_focus_order[index].height;
        int room=desktop_browser_start_viewport().h;
        if(top<offset)offset=top;
        else if(bottom>offset+room)offset=MIN(top,bottom-room);
    }
    cancel_pointer(a);
    page_scroll_to(a,offset);
    desktop_browser_pending_focus=desktop_browser_focus_order[index].action;
}

static bool desktop_browser_editing(const App *a){
    return desktop_browser_fixed(a)&&a->web_mode==1;
}

static void desktop_browser_begin_address(App *a,int target){
    if(a->web_mode!=1)copy(a->web_entry,sizeof(a->web_entry),web_blank(a->web_url)?"":a->web_url);
    desktop_browser_address_target=target;
    a->web_mode=1;a->web_caret_at=a->now;
    desktop_browser_caret=strlen(a->web_entry);
    desktop_browser_anchor=0;
    a->dirty=true;
}

static void desktop_browser_select_address(App *a){
    desktop_browser_anchor=0;
    desktop_browser_caret=strlen(a->web_entry);
    a->web_caret_at=a->now;a->dirty=true;
}

static void desktop_browser_replace_address(App *a,const char *text,size_t length){
    size_t entry_length=strlen(a->web_entry);
    size_t start=MIN(entry_length,MIN(desktop_browser_caret,desktop_browser_anchor));
    size_t end=MIN(entry_length,MAX(desktop_browser_caret,desktop_browser_anchor));
    if(length>=sizeof(a->web_entry)-(entry_length-(end-start)))return;
    memmove(a->web_entry+start+length,a->web_entry+end,entry_length-end+1);
    if(length)memcpy(a->web_entry+start,text,length);
    desktop_browser_anchor=desktop_browser_caret=start+length;
    a->web_caret_at=a->now;a->dirty=true;
}

static bool desktop_browser_address_key(App *a,unsigned key,bool extend){
    size_t length=strlen(a->web_entry),caret=MIN(desktop_browser_caret,length);
    size_t anchor=MIN(desktop_browser_anchor,length);
    size_t next=caret;
    if(key==KEY_HOME)next=0;
    else if(key==KEY_END)next=length;
    else if(key==KEY_LEFT){
        next=!extend&&caret!=anchor?MIN(caret,anchor):utf8_previous(a->web_entry,caret);
    }else if(key==KEY_RIGHT){
        const char *p=a->web_entry+caret;
        if(*p)(void)utf8_next(&p);
        next=!extend&&caret!=anchor?MAX(caret,anchor):(size_t)(p-a->web_entry);
    }else if(key==KEY_BACKSPACE||key==KEY_DELETE){
        if(caret==anchor){
            const char *p=a->web_entry+caret;
            if(*p)(void)utf8_next(&p);
            desktop_browser_anchor=key==KEY_BACKSPACE?utf8_previous(a->web_entry,caret):(size_t)(p-a->web_entry);
        }
        desktop_browser_replace_address(a,"",0);
        return true;
    }else return false;
    desktop_browser_caret=next;
    if(!extend)desktop_browser_anchor=next;
    a->web_caret_at=a->now;a->dirty=true;
    return true;
}

static int desktop_browser_address_cursor(const DesktopText *layout,size_t byte){
    PangoRectangle position;
    pango_layout_get_cursor_pos(layout->layout,(int)byte,&position,NULL);
    return PANGO_PIXELS(position.x);
}

static void desktop_browser_draw_entry(App *a,Rect box){
    if(fixed_defer_ink){
        desktop_browser_entry_ink.box=box;
        desktop_browser_entry_ink.clip=a->clip_active?a->clip:box;
        desktop_browser_entry_ink.caret=desktop_browser_caret;
        desktop_browser_entry_ink.anchor=desktop_browser_anchor;
        desktop_browser_entry_ink.pending=true;
        desktop_browser_entry_ink.show_caret=web_caret_on(a);
        desktop_browser_entry_ink.ink=TEXT;
        desktop_browser_entry_ink.accent=ORANGE;
        copy(desktop_browser_entry_ink.text,sizeof(desktop_browser_entry_ink.text),a->web_entry);
        return;
    }
    DesktopText *layout=desktop_layout(a->web_entry,DESKTOP_FONT_BODY,-1,1,nx(18),false);
    size_t length=strlen(a->web_entry);
    int caret=desktop_browser_address_cursor(layout,MIN(length,desktop_browser_caret));
    int anchor=desktop_browser_address_cursor(layout,MIN(length,desktop_browser_anchor));
    int shift=MAX(0,caret-nx(box.w)+2);
    int x=nx(box.x)-shift,y=box.y+10;
    Rect previous=a->clip;
    bool clipped=a->clip_active;
    a->clip=box;a->clip_active=true;
    if(clipped){
        int left=MAX(previous.x,box.x),top=MAX(previous.y,box.y);
        int right=MIN(previous.x+previous.w,box.x+box.w),bottom=MIN(previous.y+previous.h,box.y+box.h);
        a->clip=(Rect){left,top,MAX(0,right-left),MAX(0,bottom-top)};
    }
    if(caret!=anchor){
        int left=(int)floor((x+MIN(caret,anchor))/(double)canvas_unit);
        int right=(int)ceil((x+MAX(caret,anchor))/(double)canvas_unit);
        veil(a,(Rect){left,y,right-left,20},5,ORANGE,70);
    }
    desktop_paint_layout(a,x,nx(box.y+11),TEXT,layout);
    if(caret==anchor&&web_caret_on(a))rectangle(a,(Rect){(int)floor((x+caret)/(double)canvas_unit),y,1,20},ORANGE);
    a->clip=previous;a->clip_active=clipped;
}

static void desktop_browser_symbol(App *a,int glyph,int x,int y,int size,uint32_t color){
    if(!desktop_fixed_queue_symbol(a,glyph,x,y,size,color))icon(a,glyph,x,y,size,color);
}

static void desktop_browser_address(App *a,Rect field,int top){
    const char *placeholder=tr("Search or type an address");
    int action=top<0?A_WEB_ADDRESS:D_BROWSER_START_ADDRESS;
    bool typing=desktop_browser_editing(a)&&desktop_browser_address_target==action;
    desktop_settings_tile(a,field,action,18,-1);
    if(typing)tile_outline(a,field,18,1,ORANGE,174);
    desktop_browser_symbol(a,ICON_SEARCH,field.x+10,field.y+(field.h-20)/2,20,ORANGE);
    Rect text_box={field.x+36,field.y,MAX(1,field.w-44),field.h};
    /* the stretched slice must hold the field's body alone, so the text stops before it */
    if(action==A_WEB_ADDRESS&&desktop_browser_address_stretches())
        text_box.w=MAX(1,field.w-36-DESKTOP_BROWSER_ADDRESS_CAP-DESKTOP_BROWSER_ADDRESS_SLICE);
    if(typing&&a->web_entry[0]&&field.w>=112){
        Rect clear={field.x+field.w-DESKTOP_CONTROL_LP,field.y,DESKTOP_CONTROL_LP,field.h};
        desktop_browser_symbol(a,ICON_CLOSE,clear.x+10,clear.y+(clear.h-20)/2,20,MUTED);
        desktop_browser_register(a,clear,A_WEB_CLEAR,true,tr("Clear"),top);
        text_box.w=MIN(text_box.w,MAX(1,field.w-80));
    }
    if(typing){
        if(!a->web_entry[0])desktop_settings_label(a,text_box,DESKTOP_FONT_BODY,1,MUTED,placeholder);
        desktop_browser_draw_entry(a,text_box);
    }else{
        char host[160]="";
        if(!web_ntp(a))web_host(a->web_url,host,sizeof(host));
        desktop_settings_label(a,text_box,DESKTOP_FONT_BODY,1,host[0]?TEXT:MUTED,host[0]?host:placeholder);
    }
    desktop_browser_register(a,field,action,true,placeholder,top);
}

static void desktop_browser_control(App *a,Rect box,int action,const char *name,int glyph,bool enabled){
    desktop_settings_tile(a,box,action,12,-1);
    int x=box.x+(box.w-22)/2,y=box.y+(box.h-22)/2;
    uint32_t ink=enabled?ORANGE:MUTED;
    if(action==A_WEB_MENU){
        if(!desktop_fixed_queue_symbol(a,FIXED_BROWSER_MENU,x,y,22,ink))
            for(int n=-1;n<=1;n++)vector_circle(a,box.x+box.w/2+n*5,box.y+box.h/2,1.3f,3,ink);
    }else if(action==A_WEB_RELOAD){
        if(!desktop_fixed_queue_symbol(a,FIXED_BROWSER_RELOAD,x,y,22,ink))
            web_glyph_reload(a,box.x+box.w/2,box.y+box.h/2,ink);
    }else if(action==A_WEB_NEW_TAB){
        if(!desktop_fixed_queue_symbol(a,FIXED_BROWSER_ADD,x,y,22,ink))
            web_glyph_plus(a,box.x+box.w/2,box.y+box.h/2,8,ink);
    }
    else if(action==A_WEB_DARK){
        int cx=box.x+box.w/2,cy=box.y+box.h/2;
        if(!desktop_fixed_queue_symbol(a,FIXED_BROWSER_DARK,x,y,22,ink)){
            vector_arc(a,cx,cy,9,2,0.2f,4.2f,ink);
            vector_arc(a,cx+3,cy-3,7,2,1.1f,2.4f,ink);
        }
        if(a->web_dark)veil(a,box,12,ORANGE,42);
    }
    else if(action==A_WEB_DOWNLOADS){
        desktop_browser_symbol(a,ICON_DOWNLOAD,box.x+9,y,22,ink);
        desktop_settings_label(a,(Rect){box.x+37,box.y,box.w-43,box.h},DESKTOP_FONT_SECONDARY,1,TEXT,name);
    }else if(glyph)desktop_browser_symbol(a,glyph,x,y,22,ink);
    else desktop_settings_label(a,(Rect){box.x+14,box.y,box.w-18,box.h},DESKTOP_FONT_SECONDARY,1,ink,name);
    desktop_browser_register(a,box,action,enabled,name,-1);
}

static int desktop_browser_counter_x(void){
    int end=desktop_browser_compact()?desktop_browser_width()-DESKTOP_CONTENT_MARGIN_LP:
            desktop_browser_caption_controls()-8;
    return end-2*DESKTOP_CONTROL_LP-8;
}

static int desktop_browser_footer_right(void){
    int width=desktop_browser_width();
    int actions=width>=460?4:2;
    return width-DESKTOP_CONTENT_MARGIN_LP-actions*(DESKTOP_CONTROL_LP+8)+8;
}

static void desktop_browser_toolbar(App *a){
    int width=desktop_browser_width(),control=DESKTOP_CONTROL_LP,gap=8;
    bool compact=desktop_browser_compact(),page=!web_ntp(a);
    int x=compact?DESKTOP_CONTENT_MARGIN_LP:DESKTOP_BROWSER_TITLE_END;
    int y=compact?DESKTOP_CAPTION_LP+4:(DESKTOP_CAPTION_LP-control)/2;
    int end=compact?width-DESKTOP_CONTENT_MARGIN_LP:desktop_browser_caption_controls()-gap;
    desktop_browser_control(a,(Rect){x,y,control,control},A_WEB_HOME,tr("Home"),ICON_HOME,true);
    x+=control+gap;
    if(page&&width>=508){
        desktop_browser_control(a,(Rect){x,y,control,control},A_WEB_HISTORY,tr("Back"),ICON_BACK,a->web_can_back);
        x+=control+gap;
        desktop_browser_control(a,(Rect){x,y,control,control},A_WEB_FORWARD,tr("Forward"),ICON_CHEVRON,a->web_can_forward);
        x+=control+gap;
        desktop_browser_control(a,(Rect){x,y,control,control},A_WEB_RELOAD,tr("Reload"),0,true);
        x+=control+gap;
    }
    int counter=desktop_browser_counter_x();
    desktop_browser_address(a,(Rect){x,y,counter-x-gap,control},-1);
    Rect count={counter,y,control,control};
    char text[8];snprintf(text,sizeof(text),"%d",a->web_tab_count);
    desktop_settings_tile(a,count,A_WEB_TABS,12,-1);
    if(!a->web_menu)mainline_tab_counter_icon(a,count);
    desktop_fixed_label(a,count,DESKTOP_FONT_BODY,1,18,true,TEXT,text);
    desktop_browser_register(a,count,A_WEB_TABS,true,tr("Tabs"),-1);
    desktop_browser_control(a,(Rect){end-control,y,control,control},A_WEB_MENU,tr("Menu"),0,true);
}

static int desktop_browser_visible_tabs(const App *a){
    int width=desktop_browser_width()-2*DESKTOP_CONTENT_MARGIN_LP;
    int slots=MAX(1,(width-DESKTOP_CONTROL_LP)/(DESKTOP_BROWSER_TAB_WIDTH+8));
    if(a->web_tab_count>slots)
        slots=MAX(1,(width-3*(DESKTOP_CONTROL_LP+8))/(DESKTOP_BROWSER_TAB_WIDTH+8));
    return MIN(slots,a->web_tab_count);
}

static void desktop_browser_tabs(App *a){
    int pad=DESKTOP_CONTENT_MARGIN_LP,control=DESKTOP_CONTROL_LP,gap=8;
    int width=desktop_browser_width()-2*pad,y=desktop_browser_tabs_top();
    int visible=desktop_browser_visible_tabs(a), last=MAX(0,a->web_tab_count-visible);
    desktop_browser_tab_offset=CLAMP(desktop_browser_tab_offset,0,last);
    if(desktop_browser_active_tab!=a->web_tab||desktop_browser_last_visible_tabs!=visible){
        desktop_browser_tab_offset=CLAMP(desktop_browser_tab_offset,MAX(0,a->web_tab-visible+1),MIN(last,a->web_tab));
        desktop_browser_active_tab=a->web_tab;
        desktop_browser_last_visible_tabs=visible;
    }
    int x=pad, arrows=last>0?2:0;
    if(arrows){
        desktop_browser_control(a,(Rect){x,y,control,control},D_BROWSER_TAB_PREVIOUS,tr("Previous"),
                                ICON_BACK,desktop_browser_tab_offset>0);
        x+=control+gap;
    }
    int tab_width=MIN(DESKTOP_BROWSER_TAB_WIDTH,(width-(arrows+1)*(control+gap))/MAX(1,visible)-gap);
    for(int n=desktop_browser_tab_offset;n<desktop_browser_tab_offset+visible;n++){
        Rect tab={x,y,tab_width,control}, close={x+tab_width-control,y,control,control};
        const char *name=a->web_tabs[n].title[0]?a->web_tabs[n].title:
            web_blank(a->web_tabs[n].url)?tr("New tab"):a->web_tabs[n].url;
        desktop_settings_tile(a,tab,A_WEB_TAB+n,12,n==a->web_tab?0:3);
        if(tab_width>=116)desktop_browser_symbol(a,ICON_BROWSER,x+8,y+11,18,ORANGE);
        int text_left=tab_width>=116?33:10;
        desktop_settings_label(a,(Rect){x+text_left,y,tab_width-text_left-40,control},DESKTOP_FONT_SECONDARY,1,TEXT,name);
        desktop_browser_symbol(a,ICON_CLOSE,close.x+11,close.y+11,18,TEXT);
        desktop_browser_register(a,close,A_WEB_TAB_CLOSE+n,true,tr("Close tab"),-1);
        desktop_browser_register(a,tab,A_WEB_TAB+n,true,name,-1);
        x+=tab_width+gap;
    }
    if(arrows){
        desktop_browser_control(a,(Rect){x,y,control,control},D_BROWSER_TAB_NEXT,tr("Next"),
                                ICON_CHEVRON,desktop_browser_tab_offset<last);
        x+=control+gap;
    }
    desktop_browser_control(a,(Rect){x,y,control,control},A_WEB_NEW_TAB,tr("New tab"),0,a->web_tab_count<WEB_TABS);
}

static void desktop_browser_shortcut_icon(App *a,int index,int x,int y,int size,uint32_t c){
    if(desktop_fixed_queue_symbol(a,FIXED_BROWSER_SHORTCUT+index,x,y,size,c))return;
    if(index==0){
        ICON_PATH(5,11,43,11,43,37,5,37,5,11);
        ICON_PATH(20,16,33,24,20,32,20,16);
    }else if(index==1){
        ICON_PATH(5,9,13,39,23,17,31,39,43,9);
    }else if(index==2){
        icon_ring(a,x,y,size,c,24,24,19);
        ICON_PATH(14,32,14,24,17,21,17,14,22,17,26,17,31,14,31,21,34,24,34,32);
    }else{
        icon_ring(a,x,y,size,c,24,24,18);
        ICON_PATH(23,23,42,23,42,29,39,34,35,38);
    }
}

static void desktop_browser_start(App *a){
    const int gap=DESKTOP_GRID_GAP_LP,pad=DESKTOP_CONTENT_MARGIN_LP;
    Rect view=desktop_browser_start_viewport();
    const int tile_width=DESKTOP_BROWSER_SHORTCUT_WIDTH,tile_height=DESKTOP_BROWSER_SHORTCUT_HEIGHT;
    int fit=(view.w-2*pad+gap)/(tile_width+gap);
    int cols=fit>=4?4:fit>=2?2:1;
    int field_width=MIN(488,view.w-2*pad);
    int grid_width=cols*tile_width+(cols-1)*gap,grid_x=(view.w-grid_width)/2;
    int rows=(4+cols-1)/cols;
    int content=190+rows*(tile_height+gap);
    int lead=MAX(16,(view.h-content)/2);
    a->page_content=lead+content;
    a->page_scroll=MIN(a->page_scroll,page_max_scroll(a));
    int y=view.y+lead-(int)a->page_scroll;
    a->clip_active=true;a->clip=view;
    desktop_browser_symbol(a,ICON_BROWSER,(view.w-48)/2,y,48,ORANGE);
    /* The start page's hero title, display-sized like the approved Browser (font 2: 34 lp semibold). */
    desktop_fixed_label(a,(Rect){0,y+54,view.w,40},2,1,40,true,TEXT,tr("Browser"));
    Rect field={(view.w-field_width)/2,y+104,field_width,DESKTOP_CONTROL_LP};
    desktop_browser_address(a,field,field.y-view.y+(int)a->page_scroll);
    static const int tones[]={0,1,2,5};
    for(int n=0;n<4;n++){
        Rect tile={grid_x+(n%cols)*(tile_width+gap),y+166+(n/cols)*(tile_height+gap),tile_width,tile_height};
        desktop_settings_tile(a,tile,A_WEB_SHORTCUT+n,22,tones[n]);
        desktop_browser_shortcut_icon(a,n,tile.x+(tile.w-24)/2,tile.y+21,24,ORANGE);
        const char *name=tr(web_shortcuts[n].name);
        desktop_fixed_label(a,(Rect){tile.x+8,tile.y+58,tile.w-16,18},DESKTOP_FONT_BODY,1,18,true,TEXT,name);
        desktop_browser_register(a,tile,A_WEB_SHORTCUT+n,true,name,tile.y-view.y+(int)a->page_scroll);
    }
    a->clip_active=false;
    scroll_indicator(a,(Rect){view.w-9,view.y+4,3,MAX(0,view.h-8)},a->page_scroll,a->page_content,ORANGE);
    int footer=DESKTOP_BROWSER_FOOTER_Y,room=view.w-2*pad;
    bool wide=view.w>=460;
    int right_count=wide?4:2;
    desktop_browser_control(a,(Rect){pad,footer,MIN(144,room-right_count*(DESKTOP_CONTROL_LP+8)),DESKTOP_CONTROL_LP},
                            A_WEB_DOWNLOADS,tr("Downloads"),0,true);
    int x=desktop_browser_footer_right();
    if(wide){
        desktop_browser_control(a,(Rect){x,footer,DESKTOP_CONTROL_LP,DESKTOP_CONTROL_LP},
                                A_WEB_DESKTOP,tr("Desktop site"),ICON_DISPLAY,true);
        if(a->web_desktop)veil(a,(Rect){x,footer,DESKTOP_CONTROL_LP,DESKTOP_CONTROL_LP},12,ORANGE,42);
        x+=DESKTOP_CONTROL_LP+8;
    }
    desktop_browser_control(a,(Rect){x,footer,DESKTOP_CONTROL_LP,DESKTOP_CONTROL_LP},A_WEB_DARK,tr("Dark sites"),0,true);
    x+=DESKTOP_CONTROL_LP+8;
    desktop_browser_control(a,(Rect){x,footer,DESKTOP_CONTROL_LP,DESKTOP_CONTROL_LP},
                            A_WEB_SETTINGS,tr("Browser settings"),ICON_TUNE,true);
    if(wide)
        desktop_browser_control(a,(Rect){x+DESKTOP_CONTROL_LP+8,footer,DESKTOP_CONTROL_LP,DESKTOP_CONTROL_LP},
                                D_SYSTEM_BROWSER,tr("Open in system browser"),ICON_EXPAND,true);
}

static void desktop_browser_render(App *a){
    desktop_browser_focus_count=0;
    desktop_browser_toolbar(a);
    desktop_browser_tabs(a);
    if(web_ntp(a))desktop_browser_start(a);
    else{
        if(desktop_browser_live_frame(a))a->web_frame_changed=a->web_pixels_stale=false;
        else web_render_frame(a);
        if(!a->web_visible){
            int width=desktop_browser_width(),top=desktop_browser_body_top(),action=MIN(248,width-32);
            desktop_settings_label(a,(Rect){16,top+14,width-32,32},DESKTOP_FONT_BODY,1,MUTED,tr(web_starting_title(a)));
            if(a->web_fd<0){
                desktop_browser_control(a,(Rect){16,top+62,action,40},A_WEB_RELOAD,tr("Try again"),0,!a->web_pid);
                desktop_browser_control(a,(Rect){16,top+110,action,40},D_SYSTEM_BROWSER,tr("Open in system browser"),0,true);
            }
        }
    }
}

#endif

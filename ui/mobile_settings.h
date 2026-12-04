/* SPDX-License-Identifier: MIT */
#ifndef MAINLINE_MOBILE_SETTINGS_H
#define MAINLINE_MOBILE_SETTINGS_H

enum {
    MOBILE_SETTINGS_CAPTION_LP = 56,
    MOBILE_SETTINGS_ROW_LP = 64,
    MOBILE_SETTINGS_COLUMNS_LP = 620,
    MOBILE_SETTINGS_KEYBOARD_SIDE_LP = 310,
};

static bool mobile_settings_fixed(const App *a){
    return desktop_mobile_session&&desktop_settings_visible(a)&&!a->locked&&!a->mu.output_sheet&&
        !a->bt.pairing_kind&&!pip_shown(a)&&!task_shown(a)&&!w7_on()&&
        desktop_file_output_width>=320&&desktop_file_output_height>=360;
}

static bool mobile_settings_has_search(void){
    return desktop_settings.group<0||desktop_settings.keyboard||desktop_settings.query[0];
}

static int mobile_settings_header_end(void){
    return MOBILE_HOME_STATUS_HEIGHT+MOBILE_SETTINGS_CAPTION_LP+MOBILE_GRID_GAP_LP;
}

static bool mobile_settings_leaf_fixed(const App *a){
    return desktop_mobile_session&&(a->screen==GLASS_SETTINGS||a->screen==ANIMATIONS||a->screen==LANGUAGE)&&!a->locked&&!a->qs.visible&&
        !a->mu.output_sheet&&!a->bt.pairing_kind&&!pip_shown(a)&&!task_shown(a)&&!w7_on()&&
        desktop_file_output_width>=320&&desktop_file_output_height>=320;
}

static Rect mobile_settings_leaf_viewport(const App *a){
    const int pad=MOBILE_PAGE_MARGIN_LP,top=mobile_settings_header_end();
    int bottom_gap=a->screen==LANGUAGE?8:pad;
    return (Rect){pad,top,mobile_home_width()-2*pad,MAX(0,mobile_display_bottom(a)-top-bottom_gap)};
}

static bool mobile_settings_side_keyboard(void){
    return desktop_settings.keyboard&&mobile_home_width()>=MOBILE_SETTINGS_COLUMNS_LP&&
        desktop_file_output_width>desktop_file_output_height;
}

static bool mobile_settings_compact_keyboard(void){
    return desktop_settings.keyboard&&!mobile_settings_side_keyboard()&&mobile_home_height()<440;
}

static int mobile_settings_nav_top(const App *a){
    return mobile_settings_compact_keyboard()?mobile_home_height()-MOBILE_HOME_GESTURE:mobile_home_nav_top(a);
}

static int mobile_settings_key_height(const App *a){
    int rows=mobile_settings_nav_top(a)-mobile_settings_header_end()-MOBILE_CONTROL_LP;
    if(!mobile_settings_side_keyboard())rows-=MOBILE_CONTROL_LP;
    return CLAMP((rows-3*MOBILE_GRID_GAP_LP)/4-MOBILE_KEY_GAP,20,MOBILE_KEY_ROW);
}

static Rect mobile_settings_keybox(const App *a){
    const int pad=MOBILE_PAGE_MARGIN_LP;
    int height=4*(mobile_settings_key_height(a)+MOBILE_KEY_GAP)+MOBILE_CONTROL_LP+8;
    int width=mobile_settings_side_keyboard()?MOBILE_SETTINGS_KEYBOARD_SIDE_LP:mobile_home_width()-2*pad;
    return (Rect){mobile_home_width()-width-pad,mobile_settings_nav_top(a)-height-6,width,height};
}

static Rect mobile_settings_viewport(const App *a){
    const int pad=MOBILE_PAGE_MARGIN_LP,gap=MOBILE_GRID_GAP_LP;
    int top=mobile_settings_header_end()+(mobile_settings_has_search()?MOBILE_CONTROL_LP+gap:0);
    int width=mobile_home_width()-2*pad,bottom=mobile_settings_nav_top(a)-gap;
    if(desktop_settings.keyboard){
        Rect panel=mobile_settings_keybox(a);
        if(mobile_settings_side_keyboard())width=panel.x-gap-pad;
        else bottom=panel.y-gap;
    }
    return (Rect){pad,top,width,MAX(0,bottom-top)};
}

static void mobile_settings_caption(App *a,const char *label){
    const int pad=MOBILE_PAGE_MARGIN_LP,touch=MOBILE_CONTROL_LP;
    char time[16],date[96];
    clock_text(a,time,sizeof(time),date,sizeof(date));
    mobile_home_status(a,time);
    copy(a->heading_title,sizeof(a->heading_title),label);
    Rect title={pad,MOBILE_HOME_STATUS_HEIGHT,mobile_home_width()-2*pad,MOBILE_SETTINGS_CAPTION_LP};
    desktop_settings_tile(a,title,0,20,3);
    Rect back={title.x+4,title.y+4,touch,touch};
    /* A button set into the caption glass shares its backdrop. */
    veil(a,back,16,PANEL,fx_light()?164u:96u);
    glass_edge(a,back,16,1,0,0xffffffu,fx_light()?190u:90u,44u);
    if(pressed(a,A_BACK)||(a->mouse_shown&&inside(back,a->mouse_x,a->mouse_y)))
        mobile_touch_glow(a,back,16,3,pressed(a,A_BACK));
    icon(a,ICON_BACK,back.x+12,back.y+12,MOBILE_ICON_LP,ORANGE);
    desktop_settings_control(a,back,A_BACK,true,"Back",-1);
    mobile_home_label(a,(Rect){title.x+64,title.y,title.w-112,title.h},DESKTOP_FONT_TITLE,1,TEXT,tr(label),false);
    icon(a,ICON_TUNE,title.x+title.w-38,title.y+16,MOBILE_ICON_LP,ORANGE);
}

static void render_mobile_language(App *a){
    const int height=60,gap=MOBILE_GRID_GAP_LP;
    const int palette[]={0,2,1,3,4,5};
    desktop_settings.focus_count=0;
    mobile_settings_caption(a,"Language");
    Rect view=mobile_settings_leaf_viewport(a);
    int columns=mobile_home_width()>=MOBILE_SETTINGS_COLUMNS_LP?2:1;
    int width=(view.w-(columns-1)*gap)/columns;
    int rows=(LANGUAGE_COUNT+columns-1)/columns;
    a->page_content=rows*(height+gap)-gap+8;
    a->page_scroll=MIN(a->page_scroll,page_max_scroll(a));
    a->clip=view;
    a->clip_active=true;
    for(unsigned n=0;n<LANGUAGE_COUNT;n++){
        int offset=4+((int)n/columns)*(height+gap);
        Rect row={view.x+((int)n%columns)*(width+gap),view.y+offset-(int)a->page_scroll,width,height};
        int action=A_LANGUAGE_ITEM+(int)n;
        bool enabled=ui_free(a);
        if(row.y+height>view.y&&row.y<view.y+view.h){
            desktop_settings_tile(a,row,action,18,palette[n]);
            mobile_home_label(a,(Rect){row.x+20,row.y,row.w-66,height},MOBILE_FONT_BODY,1,
                              enabled?TEXT:MUTED,language_names[n],false);
            if(n==ui_language)icon(a,ICON_CHECK,row.x+row.w-40,row.y+18,MOBILE_ICON_LP,ORANGE);
        }
        raw_text(true);
        desktop_settings_control(a,row,action,enabled,language_names[n],offset);
        raw_text(false);
    }
    a->clip_active=false;
    scroll_indicator(a,(Rect){view.x+view.w+3,view.y,3,view.h},a->page_scroll,a->page_content,ORANGE);
}

static void mobile_settings_search(App *a,Rect view,bool searching){
    const int gap=8,touch=MOBILE_CONTROL_LP;
    Rect field={view.x,mobile_settings_header_end(),view.w-(searching?touch+gap:0),touch};
    desktop_settings_tile(a,field,D_SETTINGS_SEARCH,18,-1);
    icon(a,ICON_SEARCH,field.x+12,field.y+12,MOBILE_ICON_LP,ORANGE);
    mobile_home_label(a,(Rect){field.x+45,field.y,field.w-54,field.h},MOBILE_FONT_BODY,1,searching?TEXT:MUTED,
                      searching?desktop_settings.query:tr("Search settings"),false);
    desktop_settings_control(a,field,D_SETTINGS_SEARCH,true,"Search settings",-1);
    if(searching){
        Rect clear={field.x+field.w+gap,field.y,touch,touch};
        mobile_home_button(a,clear,D_SETTINGS_CLEAR,ICON_CLOSE,tr("Clear search"),true);
    }
}

static void render_mobile_settings(App *a,const DesktopSetting *const *items,int count,bool overview,bool searching){
    const int gap=MOBILE_GRID_GAP_LP;
    const int stride=MOBILE_SETTINGS_ROW_LP+gap;
    static const int group_glyphs[]={ICON_WIFI,ICON_SUN,ICON_SPEAKER,ICON_THEME,ICON_NAV,ICON_TUNE};
    desktop_settings.focus_count=0;
    int group=desktop_settings.group;
    mobile_settings_caption(a,overview||searching||group<0?"Settings":settings_groups[group].label);
    Rect view=mobile_settings_viewport(a);
    if(mobile_settings_has_search())mobile_settings_search(a,view,searching);
    int columns=view.w>=MOBILE_SETTINGS_COLUMNS_LP-2*MOBILE_PAGE_MARGIN_LP?2:1;
    int row_width=(view.w-(columns-1)*gap)/columns;
    a->tools_content=MAX(0,((count+columns-1)/columns)*stride-gap+8);
    a->tools_scroll=MIN(a->tools_scroll,tools_max_scroll(a));
    a->clip_active=true;a->clip=view;
    for(int n=0;n<count;n++){
        int category=columns==2&&overview?(n%2)*3+n/2:n;
        const DesktopSetting *item=overview?NULL:items[n];
        const int offset=4+(n/columns)*stride;
        Rect row={view.x+(n%columns)*(row_width+gap),view.y+offset-(int)a->tools_scroll,row_width,MOBILE_SETTINGS_ROW_LP};
        const char *label=item?item->label:settings_groups[category].label;
        int action=item?item->id:D_SETTINGS_GROUP+category;
        bool enabled=!item||desktop_setting_enabled(item);
        if(row.y+row.h>view.y&&row.y<view.y+view.h){
            desktop_settings_tile(a,row,action,17,item?n%6:category);
            int glyph=item?item->icon:group_glyphs[category];
            uint32_t ink=enabled?ORANGE:MUTED;
            desktop_settings_group_icon(a,glyph,row.x+16,row.y+(row.h-MOBILE_ICON_LP)/2,MOBILE_ICON_LP,ink);
            const char *detail=searching&&item?settings_groups[item->group].label:NULL;
            Rect title={row.x+54,row.y,row.w-88,detail?38:row.h};
            mobile_home_label(a,title,MOBILE_FONT_BODY,detail?1:2,enabled?TEXT:MUTED,tr(label),false);
            if(detail)mobile_home_label(a,(Rect){title.x,row.y+34,title.w,24},MOBILE_FONT_SECONDARY,1,MUTED,tr(detail),false);
            bool selected=item&&desktop_setting_selected(a,item,enabled);
            icon(a,selected?ICON_CHECK:ICON_CHEVRON,row.x+row.w-30,row.y+22,20,selected?ORANGE:MUTED);
        }
        desktop_settings_control(a,row,action,enabled,label,offset);
    }
    if(!count)mobile_home_label(a,(Rect){view.x,view.y,view.w,48},MOBILE_FONT_BODY,1,MUTED,tr("No settings found"),false);
    a->clip_active=false;
    scroll_indicator(a,(Rect){view.x+view.w+5,view.y,3,view.h},a->tools_scroll,a->tools_content,ORANGE);
    if(desktop_settings.keyboard)mobile_draw_keyboard(a,mobile_settings_keybox(a),mobile_settings_key_height(a));
    if(!mobile_settings_compact_keyboard())mobile_home_nav(a);
    else if(a->nav_mode==NAV_GESTURES)
        flat_fill(a,(Rect){(mobile_home_width()-126)/2,mobile_home_height()-9,126,4},2,MUTED);
}

#endif

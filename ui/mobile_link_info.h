/* SPDX-License-Identifier: MIT */
#ifndef MAINLINE_MOBILE_LINK_INFO_H
#define MAINLINE_MOBILE_LINK_INFO_H

enum { MOBILE_LINK_CAPTION_LP = 56, MOBILE_LINK_INFO_PAD = 14, MOBILE_LINK_VALUE_LINE = 20 };
typedef struct { const char *label,*value; } MobileLinkFact;

static bool mobile_link_info_fixed(const App *a){
    return desktop_mobile_session&&desktop_mode&&!desktop_window_page&&a->screen==FILE_INFO&&
        !strcmp(a->fs_selected.type,"symlink")&&!files_picking(a)&&!a->fs_install_sheet&&!w7_on()&&
        !a->locked&&!a->qs.visible&&!a->mu.output_sheet&&!a->bt.pairing_kind&&!task_shown(a)&&
        desktop_file_output_width>=320&&desktop_file_output_height>=320;
}

static Rect mobile_link_info_viewport(const App *a){
    int pad=MOBILE_PAGE_MARGIN_LP,gap=MOBILE_GRID_GAP_LP;
    int top=MOBILE_HOME_STATUS_HEIGHT+MOBILE_LINK_CAPTION_LP+gap;
    int bottom=mobile_text_dialog_bottom(a)-MOBILE_CONTROL_LP-gap;
    return (Rect){pad,top,mobile_home_width()-2*pad,MAX(0,bottom-top)};
}

static const char *mobile_link_info_raw_target(const App *a){
    return a->fs_selected.link_target[0]?a->fs_selected.link_target:tr("No link text returned");
}

static const char *mobile_link_info_resolved_target(const App *a){
    return a->fs_link_resolved?a->fs_resolved.path:tr("Resolve before opening the target.");
}

static void mobile_link_info_caption(App *a,Rect view){
    char clock[24],date[128];
    clock_text(a,clock,sizeof(clock),date,sizeof(date));
    mobile_home_status(a,clock);
    const int key=MOBILE_CONTROL_LP;
    Rect title={view.x,MOBILE_HOME_STATUS_HEIGHT,view.w,MOBILE_LINK_CAPTION_LP};
    desktop_settings_tile(a,title,0,20,3);
    Rect back={title.x+4,title.y+4,key,key},volume={title.x+title.w-key-4,title.y+4,key,key};
    const Rect buttons[]={back,volume};
    const int actions[]={A_BACK,A_FS_VOLUME},icons[]={ICON_BACK,ICON_DRIVE};
    const char *const labels[]={"Back","Volume settings"};
    for(unsigned n=0;n<G_N_ELEMENTS(buttons);n++){
        Rect r=buttons[n];
        bool enabled=n==0||ui_free(a);
        mobile_home_foreground_tile(a,r,actions[n],15);
        icon(a,icons[n],r.x+12,r.y+12,MOBILE_ICON_LP,enabled?ORANGE:MUTED);
        register_labeled_button(a,r,actions[n],enabled,0,tr(labels[n]));
    }
    mobile_caption_title(a,(Rect){back.x+key+8,title.y,volume.x-back.x-key-16,title.h},tr("Properties"));
}

static DesktopText *mobile_link_fact_text(const char *text,int width,bool label){
    /* Measure and paint with the same fractional advances so the card
       keeps its line breaks when its output scale changes. */
    return desktop_layout_with_metrics(text,label?MOBILE_FONT_SECONDARY:MOBILE_FONT_BODY,width,label?2:64,
                                       nx(label?17:MOBILE_LINK_VALUE_LINE),false,canvas_unit,true);
}

static int mobile_link_facts_height(const MobileLinkFact *facts,int count,int width){
    int height=0;
    for(int n=0;n<count;n++){
        height+=mobile_link_fact_text(tr(facts[n].label),width,true)->lines*17;
        height+=mobile_link_fact_text(facts[n].value,width,false)->lines*MOBILE_LINK_VALUE_LINE+6;
    }
    return height;
}

static void mobile_link_draw_facts(App *a,const MobileLinkFact *facts,int count,int x,int y,int width){
    for(int n=0;n<count;n++){
        DesktopText *label=mobile_link_fact_text(tr(facts[n].label),width,true);
        desktop_paint_layout(a,nx(x),nx(y),MUTED,label);
        y+=label->lines*17;
        DesktopText *value=mobile_link_fact_text(facts[n].value,width,false);
        desktop_paint_layout(a,nx(x),nx(y),TEXT,value);
        y+=value->lines*MOBILE_LINK_VALUE_LINE+6;
    }
}

static void mobile_link_info_action(App *a,Rect r,int action,int tone,const char *label,bool enabled){
    desktop_settings_tile(a,r,action,16,enabled?tone:-1);
    mobile_home_label(a,(Rect){r.x+8,r.y,r.w-16,r.h},MOBILE_FONT_BODY,2,enabled?TEXT:MUTED,tr(label),true);
    register_labeled_button(a,r,action,enabled,0,tr(label));
}

static void mobile_link_glyph(App *a,int x,int y){
    int size=MOBILE_ICON_LP;
    uint32_t c=ORANGE;
    if(mainline_material_draw_named(a,"link",x,y,size,c))return;
    icon_ring(a,x,y,size,c,16,16,9);
    icon_ring(a,x,y,size,c,32,32,9);
    ICON_PATH(18,18,30,30);
}

static void render_mobile_link_info(App *a){
    const int pad=MOBILE_LINK_INFO_PAD,gap=MOBILE_GRID_GAP_LP,key=MOBILE_CONTROL_LP;
    Rect view=mobile_link_info_viewport(a);
    mobile_link_info_caption(a,view);
    const FileEntry *entry=&a->fs_selected;
    char bytes[64],ownership[64],mode[11],modified[64];
    human_bytes(entry->size,bytes,sizeof(bytes));
    snprintf(ownership,sizeof(ownership),"%llu / %llu",(unsigned long long)entry->uid,(unsigned long long)entry->gid);
    file_mode_text(entry,mode);
    file_row_date(a,entry,modified,sizeof(modified));
    const MobileLinkFact facts[]={
        {"PATH",entry->path},{"Size",bytes},{"Modified",modified[0]?modified:tr("unknown")},
        {"Permissions",mode[0]?mode:tr("unknown")},{"Owner / group",ownership},
    };
    const MobileLinkFact targets[]={
        {"LINK TEXT",mobile_link_info_raw_target(a)},
        {"RESOLVED INSIDE THIS VOLUME",mobile_link_info_resolved_target(a)},
    };
    bool wide=view.w>=560;
    int card_width=wide?(view.w-gap)/2:view.w;
    int link_width=wide?view.w-card_width-gap:view.w;
    int field_width=card_width-2*pad,link_field=link_width-2*pad;
    int name_width=field_width-MOBILE_ICON_LP-12;
    int name_height=mobile_link_fact_text(entry->name,name_width,false)->lines*MOBILE_LINK_VALUE_LINE;
    int title_height=MAX(key,name_height+20);
    int property_height=2*pad+title_height+gap+mobile_link_facts_height(facts,G_N_ELEMENTS(facts),field_width);
    int link_height=2*pad+mobile_link_facts_height(targets,G_N_ELEMENTS(targets),link_field);
    a->page_content=wide?MAX(property_height,link_height):property_height+gap+link_height;
    a->page_scroll=MIN(a->page_scroll,page_max_scroll(a));

    int top=view.y-(int)a->page_scroll;
    Rect info={view.x,top,card_width,property_height};
    /* A short target card stays readable beside scrolling properties. Long
       targets use the same scroll viewport so the complete path is reachable. */
    int link_y=wide?(link_height<=view.h?view.y:top):top+property_height+gap;
    Rect link={wide?view.x+card_width+gap:view.x,link_y,link_width,link_height};
    a->clip=view;
    a->clip_active=true;
    desktop_settings_tile(a,info,0,20,0);
    mobile_link_glyph(a,info.x+pad,info.y+pad+(key-MOBILE_ICON_LP)/2);
    int name_x=info.x+pad+MOBILE_ICON_LP+12,header_y=info.y+pad;
    DesktopText *name=mobile_link_fact_text(entry->name,name_width,false);
    desktop_paint_layout(a,nx(name_x),nx(header_y),TEXT,name);
    mobile_home_label(a,(Rect){name_x,header_y+name_height,field_width-MOBILE_ICON_LP-12,20},
                      MOBILE_FONT_SECONDARY,1,MUTED,tr("Symbolic link"),false);
    mobile_link_draw_facts(a,facts,G_N_ELEMENTS(facts),info.x+pad,header_y+title_height+gap,field_width);
    desktop_settings_tile(a,link,0,20,2);
    mobile_link_draw_facts(a,targets,G_N_ELEMENTS(targets),link.x+pad,link.y+pad,link_field);
    a->clip_active=false;
    scroll_indicator(a,(Rect){view.x+view.w+4,view.y,3,view.h},a->page_scroll,a->page_content,ORANGE);

    int footer_y=view.y+MIN(view.h,(int)a->page_content)+gap;
    int half=(view.w-gap)/2;
    mobile_link_info_action(a,(Rect){view.x,footer_y,half,key},A_FS_RESOLVE,3,"Resolve link",ui_free(a)&&entry->token[0]);
    bool can_open=a->fs_link_resolved&&(file_is_regular(&a->fs_resolved)||file_is_directory(&a->fs_resolved));
    mobile_link_info_action(a,(Rect){view.x+half+gap,footer_y,view.w-half-gap,key},A_FS_FOLLOW,4,"Open resolved target",
                            ui_free(a)&&can_open);
    mobile_text_navigation(a);
}

#endif

/* SPDX-License-Identifier: MIT */
#ifndef MAINLINE_MOBILE_SYSTEM_H
#define MAINLINE_MOBILE_SYSTEM_H

enum { MOBILE_SYSTEM_ROW_LP = 56, MOBILE_POWER_CONFIRM_LP = 180 };

static bool mobile_system_fixed(const App *a){
    const bool page=a->screen==SYSTEM||a->screen==POWER||a->screen==POWER_MENU||a->screen==POWER_CONFIRM;
    return desktop_mobile_session&&page&&!a->locked&&!a->qs.visible&&!a->mu.output_sheet&&
        !a->bt.pairing_kind&&!task_shown(a)&&!w7_on()&&
        desktop_file_output_width>=320&&desktop_file_output_height>=300;
}

static Rect mobile_system_viewport(const App *a){
    const int pad=MOBILE_PAGE_MARGIN_LP,top=mobile_settings_header_end();
    return (Rect){pad,top,mobile_home_width()-2*pad,MAX(0,mobile_display_bottom(a)-top-pad)};
}

static void mobile_system_title(App *a,const char *label,int glyph){
    const int pad=MOBILE_PAGE_MARGIN_LP,touch=MOBILE_CONTROL_LP;
    char time[16],date[96];
    clock_text(a,time,sizeof(time),date,sizeof(date));
    mobile_home_status(a,time);
    copy(a->heading_title,sizeof(a->heading_title),label);
    Rect title={pad,MOBILE_HOME_STATUS_HEIGHT,mobile_home_width()-2*pad,MOBILE_SETTINGS_CAPTION_LP};
    desktop_settings_tile(a,title,0,20,3);
    Rect back={title.x+4,title.y+4,touch,touch};
    veil(a,back,15,PANEL,pressed(a,A_BACK)?224:167);
    icon(a,ICON_BACK,back.x+12,back.y+12,MOBILE_ICON_LP,ORANGE);
    register_labeled_button(a,back,A_BACK,true,0,tr("Back"));
    icon(a,glyph,title.x+title.w-38,title.y+16,MOBILE_ICON_LP,ORANGE);
    mobile_caption_title(a,(Rect){title.x+64,title.y,title.w-112,title.h},tr(label));
}

static void mobile_system_nav(App *a){
    int width=mobile_home_width(),bottom=mobile_home_height();
    if(a->nav_mode==NAV_GESTURES){
        veil(a,(Rect){(width-126)/2,bottom-10,126,4},2,TEXT,145);
    }else if(a->nav_mode==NAV_BUTTONS){
        const int actions[]={A_NAV_BACK,A_NAV_HOME,A_NAV_TERMINAL};
        const int glyphs[]={ICON_BACK,ICON_HOME,ICON_OVERVIEW};
        const char *labels[]={"Back","Home","Windows"};
        for(int n=0;n<3;n++){
            Rect key={(2*n+1)*width/6-MOBILE_CONTROL_LP/2,bottom-54,MOBILE_CONTROL_LP,MOBILE_CONTROL_LP};
            mobile_home_button(a,key,actions[n],glyphs[n],tr(labels[n]),true);
        }
    }
}

static void mobile_system_fact(App *a,Rect row,const char *label,const char *value,int glyph,int tone){
    desktop_settings_tile(a,row,0,15,tone);
    icon(a,glyph,row.x+10,row.y+(row.h-MOBILE_ICON_LP)/2,MOBILE_ICON_LP,ORANGE);
    int x=row.x+44,width=row.w-54;
    int label_width=width*53/100;
    mobile_home_label(a,(Rect){x,row.y,label_width,row.h},MOBILE_FONT_BODY,2,TEXT,tr(label),false);
    mobile_home_label(a,(Rect){x+label_width+8,row.y,width-label_width-8,row.h},
                      MOBILE_FONT_SECONDARY,2,MUTED,value,false);
}

static const char *mobile_system_value(App *a,const char *label){
    for(unsigned n=0;n<a->sys_row_count;n++)
        if(!strcmp(a->sys_rows[n].label,label))return a->sys_rows[n].value;
    return tr("Unavailable");
}

static void mobile_system_surface(App *a){
    if(shell_wl.page.width<1||shell_wl.page.height<1)return;
    char value[64];
    snprintf(value,sizeof(value),"%d × %d  ·  %d×",shell_wl.page.width,shell_wl.page.height,shell_wl.page.scale);
    for(unsigned n=0;n<a->sys_row_count;n++){
        SysRow *row=&a->sys_rows[n];
        if(!strcmp(row->label,"Wayland surface")){
            copy(row->value,sizeof(row->value),value);
            return;
        }
    }
    desktop_system_row(a,"Wayland surface",value);
}

static void mobile_system_information(App *a,Rect view){
    static const struct {const char *label;int glyph,tone;} facts[]={
        {"Operating system",ICON_MONITOR,0}, {"Kernel",ICON_TERMINAL,1},
        {"Architecture",ICON_LAYERS,2}, {"Processor",ICON_CPU,3},
        {"Logical CPUs online",ICON_CPU,4}, {"Memory",ICON_RAM,5},
        {"Available memory",ICON_RAM,0}, {"Wayland surface",ICON_MONITOR,1},
    };
    mobile_system_surface(a);
    const int gap=MOBILE_GRID_GAP_LP,inset=6;
    int columns=view.w>=588?2:1,stride=MOBILE_SYSTEM_ROW_LP+gap;
    int count=G_N_ELEMENTS(facts),rows=(count+columns-1)/columns;
    int card_height=2*inset+rows*stride-gap;
    int footer_y=view.y+MIN(card_height,MAX(0,view.h-MOBILE_CONTROL_LP-gap))+gap;
    Rect body={view.x,view.y,view.w,MAX(0,footer_y-view.y-gap)};
    a->page_content=card_height+MOBILE_CONTROL_LP+gap;
    a->page_scroll=MIN(MAX(0,a->page_scroll),page_max_scroll(a));
    veil(a,body,20,PANEL,140);
    if(ui_effects!=FX_OFF)glass_edge(a,body,20,1,0,0xffffffu,fx_light()?200u:80u,fx_light()?70u:24u);
    else tile_outline(a,body,20,1,LINE,160);
    a->clip=body;a->clip_active=true;
    int width=(body.w-2*inset-(columns-1)*gap)/columns;
    for(int n=0;n<count;n++){
        Rect row={body.x+inset+(n%columns)*(width+gap),
                  body.y+inset+(n/columns)*stride-(int)a->page_scroll,width,MOBILE_SYSTEM_ROW_LP};
        if(row.y>=body.y+body.h||row.y+row.h<=body.y)continue;
        mobile_system_fact(a,row,facts[n].label,mobile_system_value(a,facts[n].label),facts[n].glyph,facts[n].tone);
    }
    a->clip_active=false;
    int half=(view.w-gap)/2;
    mobile_display_button(a,(Rect){view.x,footer_y,half,MOBILE_CONTROL_LP},"Refresh",A_REFRESH,ICON_ROTATE,4,true);
    mobile_display_button(a,(Rect){view.x+half+gap,footer_y,view.w-half-gap,MOBILE_CONTROL_LP},
                          "Storage",A_STORAGE,A_FILES,3,ui_free(a));
    scroll_indicator(a,(Rect){body.x+body.w+4,body.y,3,body.h},a->page_scroll,card_height,ORANGE);
}

static void mobile_power_icon(App *a,int glyph,int x,int y,int size,uint32_t c){
    if(glyph!=D_LOGOUT){
        icon(a,glyph,x,y,size,c);
        return;
    }
    if(mainline_material_draw_named(a,"logout",x,y,size,c))return;
    ICON_PATH(27,8,7,8,7,40,27,40);
    ICON_PATH(19,24,42,24);
    ICON_PATH(34,16,42,24,34,32);
}

static void mobile_power_row(App *a,Rect r,const char *label,int action,int glyph,int tone,bool enabled,const char *detail){
    desktop_settings_tile(a,r,action,16,tone);
    mobile_power_icon(a,glyph,r.x+12,r.y+(r.h-MOBILE_ICON_LP)/2,MOBILE_ICON_LP,enabled?ORANGE:MUTED);
    icon(a,ICON_CHEVRON,r.x+r.w-29,r.y+(r.h-18)/2,18,MUTED);
    if(detail){
        mobile_home_label(a,(Rect){r.x+48,r.y+3,r.w-82,26},MOBILE_FONT_BODY,1,MUTED,tr(label),false);
        mobile_home_label(a,(Rect){r.x+48,r.y+27,r.w-82,r.h-29},MOBILE_FONT_SECONDARY,1,MUTED,detail,false);
    }else mobile_home_label(a,(Rect){r.x+48,r.y,r.w-82,r.h},MOBILE_FONT_BODY,2,
                            enabled?TEXT:MUTED,tr(label),false);
    register_labeled_button(a,r,action,enabled,0,tr(label));
}

static void render_mobile_power(App *a,Rect view){
    const struct {const char *label;int action,glyph,tone;bool enabled;} options[]={
        {"Lock session",D_LOCK,ICON_LOCK,0,desktop_state.locker},
        {"Suspend",D_SUSPEND,ICON_CLOCK,4,controls.suspend_available},
        {"Log out",D_LOGOUT,D_LOGOUT,1,desktop_power_available(D_LOGOUT)},
        {"Restart",A_REBOOT,ICON_ROTATE,2,desktop_power_available(A_REBOOT)},
        {"Power off",A_SHUTDOWN,A_POWER,3,desktop_power_available(A_SHUTDOWN)},
        {"System information",A_SYSTEM,ICON_INFO,0,true},
        {"Switch user",D_SWITCH_USER,ICON_LAYERS,5,controls.switch_user_available},
    };
    bool confirmation=a->screen==POWER_CONFIRM;
    bool unavailable=!controls.suspend_available||!desktop_power_available(A_REBOOT)||!desktop_power_available(A_SHUTDOWN);
    const int key=MOBILE_CONTROL_LP,gap=MOBILE_GRID_GAP_LP;
    int count=G_N_ELEMENTS(options)-(controls.switch_user_available?0:1);
    int columns=view.w>=588?2:1,stride=MOBILE_SYSTEM_ROW_LP+gap;
    int width=(view.w-(columns-1)*gap)/columns,rows=(count+columns-1)/columns;
    a->page_content=rows*stride+(unavailable?key:-gap);
    a->page_scroll=MIN(MAX(0,a->page_scroll),MAX(0,a->page_content-view.h));
    int y=view.y-(int)a->page_scroll;
    a->clip=view;a->clip_active=true;
    for(int n=0;n<count;n++){
        Rect row={view.x+(n%columns)*(width+gap),y+(n/columns)*stride,width,MOBILE_SYSTEM_ROW_LP};
        if(row.y>=view.y+view.h||row.y+row.h<=view.y)continue;
        mobile_power_row(a,row,options[n].label,options[n].action,options[n].glyph,options[n].tone,options[n].enabled,NULL);
    }
    if(unavailable){
        Rect note={view.x+6,y+rows*stride,view.w-12,key};
        mobile_home_label(a,note,MOBILE_FONT_SECONDARY,2,MUTED,tr("Some power actions require an active local session and system permission."),false);
    }
    a->clip_active=false;
    if(!confirmation)
        scroll_indicator(a,(Rect){view.x+view.w+4,view.y,3,view.h},a->page_scroll,a->page_content,ORANGE);
}

static void render_mobile_power_question(App *a){
    /* The question owns input until its affirmative action or Cancel. */
    a->button_count=0;
    veil(a,(Rect){0,0,mobile_home_width(),mobile_home_height()},0,0x14182fu,106);
    const int key=MOBILE_CONTROL_LP,gap=MOBILE_GRID_GAP_LP;
    Rect view=mobile_system_viewport(a);
    int h=MOBILE_POWER_CONFIRM_LP,w=MIN(430,view.w);
    Rect pane={(mobile_home_width()-w)/2,MAX(MOBILE_HOME_STATUS_HEIGHT,(mobile_display_bottom(a)-h)/2),w,h};
    const int intent=a->power_intent;
    int glyph=intent==D_LOGOUT?D_LOGOUT:intent==A_REBOOT?ICON_ROTATE:A_POWER;
    const char *label=intent==D_LOGOUT?"Log out":intent==A_REBOOT?"Restart":"Power off";
    gradient(a,pane,22,mix_rgb(PANEL,ui_theme->tile_fill[3],108),
              mix_rgb(PANEL,ui_theme->tile_fill[0],98));
    if(gg_mode)gg_pane(a,pane,22,false,0,0,0);
    else glass_surface(a,pane,22,true);
    mobile_power_icon(a,glyph,pane.x+(pane.w-28)/2,pane.y+10,28,ORANGE);
    mobile_home_label(a,(Rect){pane.x+12,pane.y+41,pane.w-24,44},DESKTOP_FONT_TITLE,2,TEXT,
                      tr(desktop_power_question(intent)),true);
    mobile_home_label(a,(Rect){pane.x+15,pane.y+81,pane.w-30,36},MOBILE_FONT_SECONDARY,2,MUTED,
                      tr(desktop_power_warning),true);
    int half=(pane.w-24-gap)/2,buttons_y=pane.y+pane.h-key-12;
    mobile_display_button(a,(Rect){pane.x+12,buttons_y,half,key},"Cancel",A_BACK,0,0,true);
    mobile_display_button(a,(Rect){pane.x+12+half+gap,buttons_y,pane.w-24-half-gap,key},
                          label,A_POWER_CONFIRM,0,1,desktop_power_available(intent));
}

static void render_mobile_system(App *a){
    const bool information=a->screen==SYSTEM;
    const bool confirmation=a->screen==POWER_CONFIRM;
    const bool gpu=gg_mode;
    /* Composite the dimmed background as one plate. Prior GPU panes would
       otherwise be painted above the modal surface. */
    if(confirmation)gg_mode=false;
    mobile_system_title(a,information?"System information":"Power",information?ICON_TUNE:A_POWER);
    Rect view=mobile_system_viewport(a);
    if(information)mobile_system_information(a,view);
    else render_mobile_power(a,view);
    if(confirmation){
        if(a->nav_mode==NAV_GESTURES)mobile_system_nav(a);
        fx_flush(a);
        gg_mode=gpu;
        render_mobile_power_question(a);
    }else mobile_system_nav(a);
}
#endif

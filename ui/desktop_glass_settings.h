/* SPDX-License-Identifier: MIT */
#ifndef MAINLINE_DESKTOP_GLASS_SETTINGS_H
#define MAINLINE_DESKTOP_GLASS_SETTINGS_H

enum {
    DESKTOP_GLASS_TOP_LP = DESKTOP_CAPTION_LP + DESKTOP_CONTROL_LP + 2 * DESKTOP_GRID_GAP_LP,
    DESKTOP_GLASS_RAIL_LP = 144,
    DESKTOP_GLASS_ROW_LP = DESKTOP_CONTROL_LP + 8,
};

static bool desktop_glass_fixed(const App *a){
    return desktop_own_glass_frame&&g_strcmp0(desktop_window_page,"settings")==0&&
        a->screen==GLASS_SETTINGS&&!a->locked&&!a->qs.visible&&!a->mu.output_sheet&&!a->bt.pairing_kind;
}

static Rect desktop_glass_viewport(const App *a){
    (void)a;
    int width=desktop_settings_width(),pad=DESKTOP_CONTENT_MARGIN_LP;
    int rail_height=DESKTOP_GLASS_TOP_LP+(SETTINGS_GROUPS+2)*DESKTOP_GLASS_ROW_LP+8+pad;
    int left=width>=620&&desktop_file_output_height>=rail_height?pad+DESKTOP_GLASS_RAIL_LP+DESKTOP_GRID_GAP_LP:pad;
    int height=MAX(0,MIN(CH,desktop_file_output_height)-DESKTOP_GLASS_TOP_LP-pad);
    return (Rect){left,DESKTOP_GLASS_TOP_LP,width-left-pad,height};
}

static void desktop_glass_label(App *a,Rect r,int inset,const char *label,uint32_t ink){
    r.x+=inset;r.w-=inset+8;
    desktop_settings_label(a,r,DESKTOP_FONT_BODY,1,ink,tr(label));
}

static void desktop_glass_option(App *a,Rect r,int id,const char *label,bool chosen,int offset){
    desktop_settings_tile(a,r,id,12,chosen?1:-1);
    if(chosen)tile_outline(a,r,12,1,ORANGE,135);
    desktop_glass_label(a,r,10,label,TEXT);
    desktop_settings_control(a,r,id,true,label,offset);
}

static void desktop_glass_nav(App *a,Rect view){
    if(view.x==DESKTOP_CONTENT_MARGIN_LP)return;
    const int pad=DESKTOP_CONTENT_MARGIN_LP;
    Rect nav={pad,view.y,DESKTOP_GLASS_RAIL_LP,(SETTINGS_GROUPS+2)*DESKTOP_GLASS_ROW_LP+8};
    desktop_settings_tile(a,nav,0,16,-1);
    Rect row={nav.x+5,nav.y+6,nav.w-10,DESKTOP_CONTROL_LP};
    desktop_settings_tile(a,row,D_SETTINGS_SEARCH,12,-1);
    icon(a,ICON_SEARCH,row.x+8,row.y+10,20,ORANGE);
    desktop_glass_label(a,row,35,"Search settings",MUTED);
    desktop_settings_control(a,row,D_SETTINGS_SEARCH,true,"Search settings",-1);
    static const int groups[]={SETTINGS_CONNECTIONS,SETTINGS_APPEARANCE,SETTINGS_DISPLAY,SETTINGS_INPUT,
        SETTINGS_SOUND,SETTINGS_SESSION};
    for(unsigned n=0;n<G_N_ELEMENTS(groups);n++){
        int group=groups[n],id=D_SETTINGS_GROUP+group;
        row.y+=DESKTOP_GLASS_ROW_LP;
        desktop_settings_tile(a,row,id,12,(int)n);
        desktop_settings_group_icon(a,settings_groups[group].icon,row.x+8,row.y+9,22,ORANGE);
        desktop_settings_label(a,(Rect){row.x+36,row.y,row.w-42,row.h},DESKTOP_FONT_SECONDARY,2,TEXT,
                               tr(settings_groups[group].label));
        desktop_settings_control(a,row,id,true,settings_groups[group].label,-1);
    }
    row.y+=DESKTOP_GLASS_ROW_LP;
    desktop_settings_tile(a,row,0,12,3);
    icon(a,ICON_LAYERS,row.x+8,row.y+9,22,ORANGE);
    desktop_glass_label(a,row,35,"Light and glass",TEXT);
}

static void desktop_glass_step_buttons(App *a,Rect group,int row_y,int field,int offset){
    static const char *titles[]={"Light direction","Light height","Light strength","Rainbow"};
    static const int glyphs[]={ICON_SUN,ICON_EXPAND,ICON_TORCH,ICON_TUNE};
    int x=group.x+8,right=group.x+group.w-8,w=group.w-16;
    int value=glass_setting(field),low=glass_ranges[field].low,high=glass_ranges[field].high;
    int controls_x=x+(w>=430?184:MAX(108,w*41/100));
    int row_middle=row_y+DESKTOP_CONTROL_LP/2;
    char amount[20],name[120];
    snprintf(amount,sizeof(amount),field<2?"%d°":"%d%%",value);
    if(w>=430)icon(a,glyphs[field],x+4,row_middle-11,22,ORANGE);
    int inset=w>=430?34:4;
    desktop_settings_label(a,(Rect){x+inset,row_y,controls_x-x-inset-8,23},DESKTOP_FONT_BODY,1,TEXT,tr(titles[field]));
    desktop_settings_label(a,(Rect){x+inset,row_y+20,controls_x-x-inset-8,20},DESKTOP_FONT_SECONDARY,1,MUTED,amount);

    Rect minus={controls_x,row_y,DESKTOP_CONTROL_LP,DESKTOP_CONTROL_LP};
    Rect plus={right-DESKTOP_CONTROL_LP,row_y,DESKTOP_CONTROL_LP,DESKTOP_CONTROL_LP};
    int start=minus.x+minus.w+10,end=plus.x-10,knob=start+(end-start)*(value-low)/(high-low);
    if(end>start){
        flat_fill(a,(Rect){start,row_middle-3,end-start,6},3,LINE);
        if(knob>start)flat_fill(a,(Rect){start,row_middle-3,knob-start,6},3,ORANGE);
        vector_circle(a,knob,row_middle,6,6,ui_theme->knob);
    }
    Rect buttons[]={minus,plus};
    for(int dir=0;dir<2;dir++){
        Rect key=buttons[dir];
        int id=(dir?A_GLASS_UP:A_GLASS_DOWN)+field,cx=key.x+key.w/2;
        bool enabled=glass_ranges[field].wraps||(dir?value<high:value>low);
        desktop_settings_tile(a,key,id,12,-1);
        if(!mainline_material_draw_named(a,dir?"plus":"minus",cx-11,row_middle-11,22,enabled?TEXT:MUTED)){
            line(a,cx-7,row_middle,cx+7,row_middle,2,enabled?TEXT:MUTED);
            if(dir)line(a,cx,row_middle-7,cx,row_middle+7,2,enabled?TEXT:MUTED);
        }
        snprintf(name,sizeof(name),"%s %s",tr(titles[field]),dir?"+":"−");
        desktop_settings_control(a,key,id,enabled,name,offset);
    }
}

static void desktop_glass_toggle(App *a,Rect row,int id,int glyph,const char *label,const char *detail,
                                 bool on,bool enabled,int offset){
    int right=row.x+row.w-8;
    Rect track={right-48,row.y+8,46,24};
    icon(a,glyph,row.x+6,row.y+9,22,enabled?ORANGE:MUTED);
    Rect title={row.x+37,row.y,track.x-row.x-45,detail?23:row.h};
    desktop_settings_label(a,title,DESKTOP_FONT_BODY,1,enabled?TEXT:MUTED,tr(label));
    if(detail){
        title.y+=20;title.h=20;
        desktop_settings_label(a,title,DESKTOP_FONT_SECONDARY,1,MUTED,tr(detail));
    }
    flat_fill(a,track,12,on&&enabled?ORANGE:LINE);
    vector_circle(a,on&&enabled?track.x+33:track.x+13,track.y+12,9,9,ui_theme->knob);
    desktop_settings_control(a,row,id,enabled,label,offset);
}

static void render_desktop_glass_settings(App *a){
    desktop_settings.focus_count=0;
    Rect view=desktop_glass_viewport(a);
    int pad=DESKTOP_CONTENT_MARGIN_LP,gap=DESKTOP_GRID_GAP_LP,row_height=DESKTOP_CONTROL_LP;
    int head=DESKTOP_CAPTION_LP+gap;
    Rect back={pad,head,row_height,row_height};
    desktop_settings_tile(a,back,A_BACK,12,-1);
    icon(a,ICON_BACK,back.x+9,back.y+9,22,ORANGE);
    desktop_settings_control(a,back,A_BACK,true,"Back",-1);
    int title_x=view.x>pad?view.x:back.x+back.w+gap;
    icon(a,ICON_LAYERS,title_x,head+9,22,ORANGE);
    desktop_settings_label(a,(Rect){title_x+32,head,view.x+view.w-title_x-32,row_height},
                           DESKTOP_FONT_TITLE,1,TEXT,tr("Light and glass"));
    desktop_glass_nav(a,view);

    bool wide=view.w>=430;
    int performance_height=wide?56:76,sample_height=wide?98:142;
    int adjust_height=GLASS_SETTING_COUNT*DESKTOP_GLASS_ROW_LP+8,toggle_height=3*DESKTOP_GLASS_ROW_LP+8;
    a->page_content=performance_height+sample_height+adjust_height+toggle_height+row_height+gap*4;
    a->page_scroll=MIN(a->page_scroll,page_max_scroll(a));
    int y=view.y-(int)a->page_scroll;
    Rect previous=a->clip;bool clipped=a->clip_active;
    a->clip=view;a->clip_active=true;

    Rect performance={view.x,y,view.w,performance_height};
    desktop_settings_tile(a,performance,0,15,-1);
    int text_width=wide?144:performance.w-22;
    desktop_settings_label(a,(Rect){view.x+10,y+3,text_width,28},DESKTOP_FONT_BODY,1,TEXT,tr("Graphic effects"));
    int options_x=wide?view.x+152:view.x+8,options_y=y+(wide?8:30);
    int option_width=(view.x+view.w-8-options_x-12)/FX_COUNT;
    for(int i=0;i<FX_COUNT;i++)
        desktop_glass_option(a,(Rect){options_x+i*(option_width+6),options_y,option_width,row_height},
                             A_EFFECTS+i,effects_names[i],ui_effects==(unsigned)i,options_y-y);

    y+=performance_height+gap;
    Rect sample={view.x,y,view.w,sample_height};
    desktop_settings_tile(a,sample,0,15,-1);
    int sample_width=wide?sample.w-176:sample.w;
    desktop_settings_label(a,(Rect){sample.x+10,y+2,sample_width-20,24},
                           DESKTOP_FONT_SECONDARY,1,MUTED,tr("Glass sample"));
    static const int tones[]={0,1,2};
    int tile_width=MIN(100,(sample_width-32)/3);
    for(int n=0;n<3;n++)
        desktop_settings_tile(a,(Rect){sample.x+8+n*(tile_width+8),y+26,tile_width,56},0,16,tones[n]);
    static const char *styles[]={"Realistic glass","Rainbow"};
    for(int i=0;i<GLASS_STYLE_COUNT;i++){
        Rect mode=wide?(Rect){sample.x+sample.w-167,y+7+i*44,159,row_height}:
                       (Rect){sample.x+8+i*(sample.w-8)/2,y+91,(sample.w-24)/2,row_height};
        desktop_glass_option(a,mode,A_GLASS_STYLE+i,styles[i],glass_light.style==i,
                             mode.y-view.y+(int)a->page_scroll);
    }

    y+=sample_height+gap;
    Rect adjust={view.x,y,view.w,adjust_height};
    desktop_settings_tile(a,adjust,0,15,-1);
    bool changed=!a->glass_motion||!glass_mirror_wanted||glass_light.style!=GLASS_REAL;
    for(int k=0;k<GLASS_SETTING_COUNT;k++){
        int row_y=y+4+k*DESKTOP_GLASS_ROW_LP;
        if(k)line(a,view.x+8,row_y-4,view.x+view.w-8,row_y-4,1,LINE);
        desktop_glass_step_buttons(a,adjust,row_y,k,row_y-view.y+(int)a->page_scroll);
        changed|=glass_setting(k)!=glass_ranges[k].initial;
    }

    y+=adjust_height+gap;
    Rect toggles={view.x,y,view.w,toggle_height};
    desktop_settings_tile(a,toggles,0,15,-1);
    bool gpu=desktop_gpu_available(),sensor=desktop_motion_present();
    DesktopSensorState motion=desktop_motion_state();
    const char *sensor_detail=!sensor?"No motion sensor found":
        motion==DESKTOP_SENSOR_BUSY?"Sensor busy: screen rotation only":
        motion==DESKTOP_SENSOR_LIVE||!a->glass_motion?"Tilt the phone: the light turns":"Waiting for sensor data";
    struct {int id,glyph;const char *name,*detail;bool on,enabled;} switches[]={
        {A_GLASS_MIRROR,ICON_LAYERS,"Reflection on the glass",NULL,glass_mirror_wanted,true},
        {A_GLASS_GPU,ICON_CPU,"Glass on the GPU",!gpu?"This build has no GPU renderer":
            gg.failed?"The GPU renderer failed: drawn by the CPU":NULL,gg.ready,gpu},
        {A_GLASS_MOTION,ICON_PHONE,"Light follows the phone",sensor_detail,a->glass_motion&&sensor,sensor},
    };
    for(unsigned n=0;n<G_N_ELEMENTS(switches);n++){
        Rect row={view.x+5,y+4+(int)n*DESKTOP_GLASS_ROW_LP,view.w-10,row_height};
        if(n)line(a,view.x+8,row.y-4,view.x+view.w-8,row.y-4,1,LINE);
        desktop_glass_toggle(a,row,switches[n].id,switches[n].glyph,switches[n].name,switches[n].detail,
            switches[n].on,switches[n].enabled,row.y-view.y+(int)a->page_scroll);
    }
    y+=toggle_height+gap;
    Rect reset={view.x,y,view.w,row_height};
    desktop_settings_tile(a,reset,A_GLASS_RESET,14,changed?4:-1);
    icon(a,ICON_ROTATE,reset.x+10,reset.y+9,22,changed?ORANGE:MUTED);
    desktop_glass_label(a,reset,42,"Reset light and glass",changed?TEXT:MUTED);
    desktop_settings_control(a,reset,A_GLASS_RESET,changed,"Reset light and glass",
                             reset.y-view.y+(int)a->page_scroll);
    a->clip=previous;a->clip_active=clipped;
    if(view.h>0&&a->page_content>view.h){
        int height=MAX(20,(int)((int64_t)view.h*view.h/a->page_content));
        int bar_y=view.y+(view.h-height)*(int)a->page_scroll/(int)page_max_scroll(a);
        Rect bar={view.x+view.w+5,view.y,4,view.h};
        flat_fill(a,bar,2,LINE);
        flat_fill(a,(Rect){bar.x,bar_y,bar.w,height},2,ORANGE);
    }
}
#endif

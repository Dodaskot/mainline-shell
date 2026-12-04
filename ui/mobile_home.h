/* SPDX-License-Identifier: MIT */
#ifndef MAINLINE_MOBILE_HOME_H
#define MAINLINE_MOBILE_HOME_H

enum {
    MOBILE_HOME_GESTURE = 20,
    MOBILE_HOME_STATUS_HEIGHT = 42, MOBILE_APPS_TOP = 158, MOBILE_OVERVIEW_TOP = 126,
    MOBILE_KEY_ROW = 36, MOBILE_KEY_GAP = 4,
    MOBILE_HOME_TITLE_FONT = 1, MOBILE_HOME_CLOCK_FONT = 2,
    MOBILE_TABLET_WIDTH = 720, MOBILE_APPS_SIDE_KEYBOARD = 314,
    MOBILE_APPS_MIN_KEY_ROW = 24, MOBILE_APPS_COMPACT_GAP = 4,
};

typedef struct {int columns,width,height,left,step;} MobileHomeGrid;
typedef struct {Rect view,keyboard;int search_y,key_height;bool compact,status;} MobileAppsLayout;

static bool mobile_home_fixed(const App *a){
    return desktop_mobile_session&&desktop_mode&&a->screen==HOME&&desktop_state.view<=2&&
        !desktop_window_page&&!a->locked&&!a->qs.visible&&!a->mu.output_sheet&&!a->bt.pairing_kind&&
        !task_shown(a)&&!w7_on()&&desktop_file_output_width>=320&&desktop_file_output_height>=320;
}

static int mobile_home_width(void){return MIN(CW,desktop_file_output_width);}
static int mobile_home_height(void){return MIN(CH,desktop_file_output_height);}

static MobileHomeGrid mobile_home_grid(int width_available){
    int inner=width_available-2*MOBILE_PAGE_MARGIN_LP;
    bool wide=desktop_file_output_width>=MOBILE_TABLET_WIDTH||mobile_home_width()>mobile_home_height();
    int capacity=(inner+MOBILE_GRID_GAP_LP)/(MOBILE_CARD_MIN_WIDTH_LP+MOBILE_GRID_GAP_LP);
    int columns=CLAMP(capacity,1,wide?4:2);
    int width=MIN(MOBILE_CARD_MAX_WIDTH_LP,(inner-MOBILE_GRID_GAP_LP*(columns-1))/columns);
    int height=(2*width+1)/3;
    int left=(width_available-width*columns-MOBILE_GRID_GAP_LP*(columns-1))/2;
    return (MobileHomeGrid){columns,width,height,left,height+MOBILE_GRID_GAP_LP};
}

static int mobile_home_nav_top(const App *a){
    return mobile_home_height()-MOBILE_BAR_LP-(a->nav_mode==NAV_GESTURES?MOBILE_HOME_GESTURE:4);
}

static int mobile_apps_keyboard_height(int key_height){
    return 4*(key_height+MOBILE_KEY_GAP)+MOBILE_CONTROL_LP+8;
}

static MobileAppsLayout mobile_apps_layout(const App *a){
    int width=mobile_home_width(),bottom=mobile_home_nav_top(a),key_height=MOBILE_KEY_ROW;
    MobileAppsLayout layout={.view={0,MOBILE_APPS_TOP,width,MAX(0,bottom-MOBILE_APPS_TOP-MOBILE_GRID_GAP_LP)},
                             .search_y=MOBILE_HOME_STATUS_HEIGHT+42,.key_height=key_height,.status=true};
    if(!desktop_state.search_keyboard)return layout;

    int keyboard_width=width-16,top=bottom-mobile_apps_keyboard_height(key_height);
    const int side_reservation=MOBILE_APPS_SIDE_KEYBOARD+8;
    bool short_stack=top-MOBILE_APPS_TOP-MOBILE_GRID_GAP_LP<mobile_home_grid(width).height;
    if(short_stack&&width-side_reservation>=2*MOBILE_PAGE_MARGIN_LP+MOBILE_CARD_MIN_WIDTH_LP){
        layout.view.w=width-side_reservation;
        keyboard_width=MOBILE_APPS_SIDE_KEYBOARD;
        if(layout.view.h<mobile_home_grid(layout.view.w).height){
            layout.compact=true;
            layout.search_y=MOBILE_HOME_STATUS_HEIGHT;
            layout.view.y=layout.search_y+MOBILE_CONTROL_LP+MOBILE_APPS_COMPACT_GAP;
            layout.view.h=bottom-layout.view.y-MOBILE_APPS_COMPACT_GAP;
        }
    }else if(short_stack){
        const int room_for_search_and_result=2*(MOBILE_CONTROL_LP+MOBILE_APPS_COMPACT_GAP);
        layout.compact=true;
        layout.status=bottom-mobile_apps_keyboard_height(MOBILE_APPS_MIN_KEY_ROW)>=
                      MOBILE_HOME_STATUS_HEIGHT+room_for_search_and_result;
        layout.search_y=layout.status?MOBILE_HOME_STATUS_HEIGHT:MOBILE_APPS_COMPACT_GAP;
        layout.view.y=layout.search_y+MOBILE_CONTROL_LP+MOBILE_APPS_COMPACT_GAP;
        int room=bottom-layout.search_y-room_for_search_and_result-MOBILE_CONTROL_LP-8;
        key_height=CLAMP(room/4-MOBILE_KEY_GAP,MOBILE_APPS_MIN_KEY_ROW,MOBILE_KEY_ROW);
        top=bottom-mobile_apps_keyboard_height(key_height);
        int view_height=top-layout.view.y-MOBILE_APPS_COMPACT_GAP;
        /* At the minimum height keep the entry and Enter visible, and reveal
           results when Enter dismisses the keyboard. */
        layout.view.h=view_height>=MOBILE_CONTROL_LP?view_height:0;
    }else layout.view.h=MAX(0,top-MOBILE_APPS_TOP-MOBILE_GRID_GAP_LP);
    layout.keyboard=(Rect){width-keyboard_width-8,top,keyboard_width,bottom-top-4};
    layout.key_height=key_height;
    return layout;
}

static MobileHomeGrid mobile_apps_grid(MobileAppsLayout layout){
    if(!layout.compact)return mobile_home_grid(layout.view.w);
    return (MobileHomeGrid){1,layout.view.w-2*MOBILE_PAGE_MARGIN_LP,MOBILE_CONTROL_LP,MOBILE_PAGE_MARGIN_LP,
                           MOBILE_CONTROL_LP+MOBILE_APPS_COMPACT_GAP};
}

static Rect mobile_home_viewport(const App *a){
    if(desktop_state.view==1)return mobile_apps_layout(a).view;
    int top=desktop_state.view==2?MOBILE_OVERVIEW_TOP:MOBILE_HOME_STATUS_HEIGHT;
    return (Rect){0,top,mobile_home_width(),MAX(0,mobile_home_nav_top(a)-top-MOBILE_GRID_GAP_LP)};
}

static void mobile_home_label(App *a,Rect r,int font,int lines,uint32_t color,const char *label,bool center){
    int step=font==MOBILE_FONT_SECONDARY?17:font==MOBILE_HOME_TITLE_FONT?30:font==MOBILE_HOME_CLOCK_FONT?38:20;
    DesktopText *layout=desktop_layout(label,font,r.w,lines,nx(step),center);
    desktop_paint_layout(a,nx(r.x),nx(r.y+(r.h-layout->lines*step)/2),color,layout);
}

/* A page's title in its caption bar: the pages' title face, as Home, Apps, Files and the Player have it, when it
   fits one line. A longer (localized) title keeps every word in two lines of the caption face, not an ellipsis. */
static void mobile_caption_title(App *a,Rect r,const char *label){
    if(desktop_layout(label,MOBILE_HOME_TITLE_FONT,-1,1,nx(30),false)->measured<=nx(r.w))
        mobile_home_label(a,r,MOBILE_HOME_TITLE_FONT,1,TEXT,label,false);
    else mobile_home_label(a,r,DESKTOP_FONT_TITLE,2,TEXT,label,false);
}

/* State without a thin line (2026-12-04, the owner: "hover and press glow, without a thin outline"): what is
   chosen, on or active glows in its tone round its tile. Minimal has no light: a tonal state layer marks it. */
/* A light glow round R in its tone: on a pastel page the halo must be lighter than the ground or it reads as a
   shadow (the PC's formula, made for white windows, gave a mid-tone band here). */
static void mobile_glow(App *a,Rect r,int radius,int tone,int blur,unsigned strength,unsigned lift){
    bool light=fx_light();
    uint32_t glow=tone>=0&&tone<6?mix_rgb(ui_theme->tile_fill[tone],ui_theme->tile_ink[tone],light?90u:60u):
                                   mix_rgb(ui_theme->accent,0xffffffu,120u);
    uint32_t halo=mix_rgb(glow,0xffffffu,light?lift:120u);
    fx_over(a,(Rect){r.x-14,r.y-14,r.w+28,r.h+28});
    canvas_drop_shadow(a->pixels,canvas_bounds(a),nx(r.x),nx(r.y),nx(r.x+r.w),nx(r.y+r.h),(float)radius*1.5f,
                       0,0,nx(blur),halo,light?strength:strength*2u/3u);
}

static void mobile_state_glow(App *a,Rect r,int radius,int tone){
    if(ui_effects==FX_OFF){veil(a,r,radius,ORANGE,44u);return;}
    mobile_glow(a,r,radius,tone,9,225u,150u);
}

/* Touch feedback: a pressed (or, with a mouse, hovered) tile glows in its own tone and its face lightens. An
   accent veil darkened the pastel body to a muddy tint. The halo is light, the tone lifted toward white as the PC
   panes have it (desktop_pane_glass), and is laid before the glass so the pane rests on it; Minimal keeps a flat
   state layer of the ink. */
static void mobile_touch_halo(App *a,Rect r,int radius,int tone,bool down){
    /* The GPU's glass owns the band round its pane (its shadow pad): a halo laid there on the CPU was cut to a
       square-cornered box. On the GPU the lifted face alone answers the touch until its shader can glow. */
    if(ui_effects==FX_OFF||gg_mode)return;
    mobile_glow(a,r,radius,tone,down?11:9,down?240u:215u,down?140u:175u);
}

static void mobile_touch_face(App *a,Rect r,int radius,bool down){
    if(ui_effects==FX_OFF){veil(a,r,radius,TEXT,down?31u:20u);return;}
    bool light=fx_light();
    veil(a,r,radius,0xffffffu,light?(down?64u:40u):(down?30u:18u));
}

static void mobile_touch_glow(App *a,Rect r,int radius,int tone,bool down){
    mobile_touch_halo(a,r,radius,tone,down);
    mobile_touch_face(a,r,radius,down);
}

static void mobile_home_neutral_tile(App *a,Rect r,int id,int radius){
    if(ui_theme->material!=MATERIAL_DAYLIGHT||ui_effects==FX_OFF||fx_aero()){
        desktop_settings_tile(a,r,id,radius,-1);
        return;
    }
    bool touched=id&&(pressed(a,id)||(a->mouse_shown&&inside(r,a->mouse_x,a->mouse_y)));
    /* The readable shader has no lens. Draw the neutral rim in the base
       frame in that mode, while Maximum can render the full pane on the GPU. */
    bool gpu=gg_mode;
    if(gpu&&gg_readable())gg_mode=false;
    if(touched)mobile_touch_halo(a,r,radius,-1,pressed(a,id));
    glass_inlay=true;
    liquid_glass(a,r,radius,true,0,0,0);
    glass_close_inlay(a,r,(Rect){0});
    gg_mode=gpu;
    if(touched)mobile_touch_face(a,r,radius,pressed(a,id));
}

static void mobile_home_foreground_tile(App *a,Rect r,int id,int radius){
    /* A raised control on a larger live pane has its own foreground rim. */
    bool gpu=gg_mode;
    gg_mode=false;
    mobile_home_neutral_tile(a,r,id,radius);
    gg_mode=gpu;
}

static void mobile_home_button(App *a,Rect r,int id,int glyph,const char *label,bool enabled){
    if(id==D_SETTINGS||id==D_EDIT_PINS)mobile_home_neutral_tile(a,r,id,14);
    else desktop_settings_tile(a,r,id,14,-1);
    if(glyph)icon(a,glyph,r.x+(r.w-MOBILE_ICON_LP)/2,r.y+(r.h-MOBILE_ICON_LP)/2,MOBILE_ICON_LP,enabled?ORANGE:MUTED);
    else mobile_home_label(a,(Rect){r.x+6,r.y,r.w-12,r.h},MOBILE_FONT_BODY,1,enabled?TEXT:MUTED,label,true);
    register_labeled_button(a,r,id,enabled,0,label);
}

static void mobile_home_status(App *a,const char *clock){
    int x=MOBILE_PAGE_MARGIN_LP,w=mobile_home_width();
    mobile_home_label(a,(Rect){x,4,94,34},MOBILE_FONT_BODY,1,TEXT,clock,false);
    int right=w-x;
    if(a->battery[0]){
        right-=26;
        uint32_t ink=a->battery_percent<20&&!a->battery_charging?RED:TEXT;
        tile_outline(a,(Rect){right,13,22,12},3,1,ink,255);
        flat_fill(a,(Rect){right+2,15,MAX(1,18*a->battery_percent/100),8},2,ink);
        flat_fill(a,(Rect){right+23,16,2,6},1,ink);
    }
    if(a->wifi_connected){
        right-=25;
        int size=20,x=right,y=9;
        uint32_t c=TEXT;
        char glass[]="wifi-signal-0";unsigned percent=a->wifi_signal_percent;
        glass[12]=(char)('0'+(percent<=100?(percent>=70)+(percent>=40)+(percent>=10):0));
        if(!mainline_material_draw_named(a,glass,x,y,size,c)){
            ICON_PATH(24,40,24,40);
            for(unsigned n=0;n<3;n++)
                icon_arc(a,x,y,size,a->wifi_signal_percent>=10+30*n&&a->wifi_signal_percent<=100?TEXT:MUTED,
                         24,40,8+9*(int)n,225,315);
        }
    }
    if(a->bt.known&&a->bt.available&&a->bt.powered)
        icon(a,ICON_BLUETOOTH,right-22,10,19,TEXT);
}

static void mobile_home_nav(App *a){
    Rect bar={MOBILE_PAGE_MARGIN_LP,mobile_home_nav_top(a),mobile_home_width()-2*MOBILE_PAGE_MARGIN_LP,MOBILE_BAR_LP};
    desktop_settings_tile(a,bar,0,20,-1);
    static const int glyphs[]={ICON_HOME,ICON_LAYERS,ICON_OVERVIEW,ICON_TUNE};
    for(int n=0;n<TAB_COUNT;n++){
        int left=bar.x+n*bar.w/TAB_COUNT,right=bar.x+(n+1)*bar.w/TAB_COUNT;
        Rect key={left+2,bar.y+2,right-left-4,bar.h-4};
        bool selected=n==desktop_selected_tab(a);
        /* the destination shown: one lavender pill that glows, as in every reference, without an edge line */
        if(selected){
            if(ui_effects!=FX_OFF)desktop_settings_glow(a,key,16,3);
            veil(a,key,16,ui_theme->tile_fill[3],ui_effects==FX_OFF?255u:170u);
        }else if(pressed(a,A_TAB+n)||(a->mouse_shown&&inside(key,a->mouse_x,a->mouse_y)))
            mobile_touch_glow(a,key,16,3,pressed(a,A_TAB+n));
        icon(a,glyphs[n],key.x+(key.w-MOBILE_ICON_LP)/2,key.y+5,MOBILE_ICON_LP,selected?ORANGE:MUTED);
        const char *label=desktop_tab_label(n);
        mobile_home_label(a,(Rect){key.x+3,key.y+30,key.w-6,26},MOBILE_FONT_SECONDARY,1,selected?TEXT:MUTED,label,true);
        register_labeled_button(a,key,A_TAB+n,true,0,label);
    }
    if(a->nav_mode==NAV_GESTURES){
        int width=MIN(126,bar.w/2);
        flat_fill(a,(Rect){(mobile_home_width()-width)/2,mobile_home_height()-9,width,4},2,MUTED);
    }
}

static void mobile_home_search(App *a,Rect field,int action,const char *query){
    mobile_home_neutral_tile(a,field,action,18);
    icon(a,ICON_SEARCH,field.x+12,field.y+(field.h-24)/2,24,ORANGE);
    mobile_home_label(a,(Rect){field.x+46,field.y,field.w-56,field.h},MOBILE_FONT_BODY,1,query?TEXT:MUTED,
                      query?query:tr("Search applications"),false);
    register_labeled_button(a,field,action,true,0,tr("Search applications"));
}

static void mobile_home_card_shadow(App *a,GgPane *pane){
    pane->kind=GG_MOBILE_DAYLIGHT_CARD;
    Bounds clip=canvas_bounds(a);
    int x0=(int)pane->box[0],y0=(int)pane->box[1],x1=(int)pane->box[2],y1=(int)pane->box[3];
    int left=MAX(clip.x0,x0-GG_READABLE_SHADOW_PAD),right=MIN(clip.x1,x1+GG_READABLE_SHADOW_PAD);
    int top=MAX(clip.y0,y0-GG_READABLE_SHADOW_PAD),bottom=MIN(clip.y1,y1+GG_READABLE_SHADOW_PAD);
    /* Let the rounded shadow fade across the pane's bounds. The pane itself
       keeps the original mask for its hover state and foreground ink. */
    for(int y=top;y<bottom;y++){
        uint32_t *row=a->pixels+(size_t)y*NW;
        int left_end=y<y0||y>=y1?right:MIN(right,x0);
        for(int x=left;x<left_end;x++)row[x]|=0xff000000u;
        int right_start=y<y0||y>=y1?right:MAX(left,x1);
        for(int x=right_start;x<right;x++)row[x]|=0xff000000u;
    }
}

static void mobile_home_card(App *a,Rect r,int id,int glyph,int tone,const char *title,const char *detail,
                             const DesktopApp *entry){
    int panes_before=gg_count;
    desktop_settings_tile(a,r,id,18,tone);
    if(ui_theme->material==MATERIAL_DAYLIGHT&&gg_mode&&gg_readable()&&gg_count==panes_before+1){
        GgPane *pane=&gg.panes[panes_before];
        if(pane->kind==GG_INLAID_BUTTON&&pane->glow[3]>0.f)
            mobile_home_card_shadow(a,pane);
    }
    bool row=r.h==MOBILE_CONTROL_LP;
    int icon_y=r.y+(row?(r.h-MOBILE_ICON_LP)/2:15);
    if(entry&&entry->has_icon)desktop_app_icon(a,r.x+16,icon_y,MOBILE_ICON_LP,entry);
    else desktop_home_card_icon(a,glyph,r.x+16,icon_y,MOBILE_ICON_LP,ORANGE);
    Rect label=row?(Rect){r.x+52,r.y,r.w-68,r.h}:(Rect){r.x+16,r.y+43,r.w-32,detail?24:40};
    mobile_home_label(a,label,MOBILE_FONT_BODY,detail?1:2,TEXT,title,false);
    if(detail)mobile_home_label(a,(Rect){r.x+16,r.y+65,r.w-32,r.h-68},MOBILE_FONT_SECONDARY,2,MUTED,detail,false);
    register_labeled_button(a,r,id,true,0,title);
}

static Rect mobile_home_card_rect(MobileHomeGrid grid,int index,int y){
    return (Rect){grid.left+(index%grid.columns)*(grid.width+MOBILE_GRID_GAP_LP),
                  y+(index/grid.columns)*grid.step,grid.width,grid.height};
}

static void mobile_home_continue(App *a,Rect row,int id,int glyph,int tone,const char *title,const char *detail){
    desktop_settings_tile(a,row,id,14,tone);
    icon(a,glyph,row.x+12,row.y+(row.h-24)/2,24,ORANGE);
    icon(a,ICON_CHEVRON,row.x+row.w-28,row.y+(row.h-18)/2,18,MUTED);
    Rect label={row.x+46,row.y,row.w-78,detail?30:row.h};
    mobile_home_label(a,label,MOBILE_FONT_BODY,1,TEXT,title,false);
    if(detail){
        label.y+=27;label.h=24;
        mobile_home_label(a,label,MOBILE_FONT_SECONDARY,1,MUTED,detail,false);
    }
    register_labeled_button(a,row,id,true,0,id==D_RESUME_FILES?tr("Resume Files"):title);
}

static void mobile_home_media(App *a,Rect row){
    desktop_settings_tile(a,row,0,14,-1);
    icon(a,ICON_MUSIC,row.x+11,row.y+(row.h-24)/2,24,ORANGE);
    int right=row.x+row.w-4,pad=4;
    Rect next={right-MOBILE_CONTROL_LP,row.y+pad,MOBILE_CONTROL_LP,MOBILE_CONTROL_LP};
    Rect play={next.x-MOBILE_CONTROL_LP-pad,next.y,next.w,next.h};
    Rect title={row.x+42,row.y,play.x-row.x-48,row.h};
    mobile_home_label(a,title,MOBILE_FONT_BODY,1,TEXT,a->media.title,false);
    register_labeled_button(a,(Rect){row.x,row.y,play.x-row.x,row.h},A_QS_MEDIA_OPEN,
        desktop_media_allowed(a,A_QS_MEDIA_OPEN),0,a->media.title);
    mobile_home_button(a,play,A_QS_MEDIA_PLAY,ICON_PAUSE,tr("Pause"),desktop_media_allowed(a,A_QS_MEDIA_PLAY));
    mobile_home_button(a,next,A_QS_MEDIA_NEXT,ICON_NEXT,tr("Next"),desktop_media_allowed(a,A_QS_MEDIA_NEXT));
}

static void mobile_home_draw(App *a,const char *clock,const char *date){
    Rect viewport=mobile_home_viewport(a);
    MobileHomeGrid grid=mobile_home_grid(viewport.w);
    DesktopHomeRows rows=desktop_home_rows(a);
    const int pad=MOBILE_PAGE_MARGIN_LP,w=viewport.w-2*pad,gap=MOBILE_GRID_GAP_LP,hero=84,section=48,resume=56;
    const int continue_count=(rows.files!=NULL)+rows.terminal+rows.recent_count;
    a->home_content=64+hero+gap+(continue_count?32+continue_count*(resume+8):0)+section+gap+
        ((HOME_PIN_COUNT+grid.columns-1)/grid.columns)*grid.step+
        (a->media.playing?resume+gap:0)+MOBILE_CONTROL_LP;
    a->home_scroll=MIN(a->home_scroll,home_max_scroll(a));
    a->clip=viewport;a->clip_active=true;
    int y=viewport.y-(int)a->home_scroll;
    mobile_home_label(a,(Rect){pad,y,w-MOBILE_CONTROL_LP-gap,38},MOBILE_HOME_TITLE_FONT,1,TEXT,tr("Home"),false);
    mobile_home_label(a,(Rect){pad,y+34,w-MOBILE_CONTROL_LP-gap,24},MOBILE_FONT_SECONDARY,1,MUTED,date,false);
    mobile_home_button(a,(Rect){pad+w-MOBILE_CONTROL_LP,y+3,MOBILE_CONTROL_LP,MOBILE_CONTROL_LP},
                       D_SETTINGS,ICON_TUNE,tr("Settings"),true);
    y+=64;
    Rect time_box={pad,y,w,hero};
    mobile_home_neutral_tile(a,time_box,0,18);
    mobile_home_label(a,(Rect){pad+14,y+10,w-28,38},MOBILE_HOME_CLOCK_FONT,1,TEXT,clock,false);
    mobile_home_label(a,(Rect){pad+14,y+49,w-28,26},MOBILE_FONT_SECONDARY,1,MUTED,date,false);
    y+=hero+gap;

    if(continue_count){
        mobile_home_label(a,(Rect){pad,y,w,32},MOBILE_FONT_BODY,1,TEXT,tr("Continue"),false);
        y+=32;
        if(rows.files){
            mobile_home_continue(a,(Rect){pad,y,w,resume},D_RESUME_FILES,A_FILES,0,rows.files,tr("Files"));
            y+=resume+8;
        }
        if(rows.terminal){
            mobile_home_continue(a,(Rect){pad,y,w,resume},A_TERMINAL,ICON_TERMINAL,3,tr("Terminal"),tr("Current user session"));
            y+=resume+8;
        }
        for(int n=0;n<rows.recent_count;n++){
            int index=rows.recent[n];
            desktop_state.task_ids[n]=wayland_window_id(index);
            const char *app_id=wayland_window_app_id(index);
            bool terminal=!strcmp(app_id,mobile_terminal_app_id);
            mobile_home_continue(a,(Rect){pad,y,w,resume},D_ACTIVATE+n,terminal?ICON_TERMINAL:ICON_WINDOWS,n?4:3,
                                 terminal?tr("Terminal"):wayland_window_title(index),
                                 terminal?tr("Current user session"):app_id);
            y+=resume+8;
        }
    }
    int edit_width=MIN(148,w/2);
    mobile_home_label(a,(Rect){pad,y,w-edit_width-gap,section},MOBILE_FONT_BODY,1,TEXT,tr("Favorites"),false);
    mobile_home_button(a,(Rect){pad+w-edit_width,y,edit_width,section},D_EDIT_PINS,0,
                       tr(desktop_state.edit_pins?"Done":"Edit favorites"),true);
    y+=section+gap;
    static const int tones[]={0,3,2,1};
    static const char *notes[]={"Home and mounted storage","Web pages and tabs","Current user session","Media playback"};
    for(unsigned n=0;n<HOME_PIN_COUNT;n++){
        int app=desktop_state.pins[n];
        Rect card=mobile_home_card_rect(grid,(int)n,y);
        mobile_home_card(a,card,D_PIN+(int)n,home_apps[app].icon,tones[app],tr(home_apps[app].label),
                         tr(notes[app]),NULL);
        if(desktop_state.edit_pins&&desktop_state.selected_pin==n+1)
            icon(a,ICON_CHECK,card.x+card.w-37,card.y+14,22,ORANGE);
    }
    y+=((HOME_PIN_COUNT+grid.columns-1)/grid.columns)*grid.step;
    if(a->media.playing){
        mobile_home_media(a,(Rect){pad,y,w,resume});
        y+=resume+gap;
    }
    mobile_home_search(a,(Rect){pad,y,w,MOBILE_CONTROL_LP},D_HOME_FIND,NULL);
    a->clip_active=false;
    scroll_indicator(a,(Rect){viewport.w-8,viewport.y+4,3,MAX(0,viewport.h-8)},
                     a->home_scroll,a->home_content,ORANGE);
}

enum {MOBILE_APPS_BUILTIN_COUNT=HOME_PIN_COUNT+2};

static int mobile_apps_builtins(int indexes[MOBILE_APPS_BUILTIN_COUNT]){
    int count=desktop_builtin_apps(indexes);
    const char *labels[]={"Settings","Windows"};
    for(unsigned n=0;n<G_N_ELEMENTS(labels);n++)
        if(!desktop_state.query[0]||g_str_match_string(desktop_state.query,tr(labels[n]),TRUE))
            indexes[count++]=HOME_PIN_COUNT+(int)n;
    return count;
}

static void mobile_apps_catalog_geometry(const App *a,int *columns,int *step,int *locals){
    MobileHomeGrid grid=mobile_apps_grid(mobile_apps_layout(a));
    int indexes[MOBILE_APPS_BUILTIN_COUNT];
    *columns=grid.columns;
    *step=grid.step;
    *locals=mobile_apps_builtins(indexes);
}

static void mobile_apps_builtin(App *a,Rect r,int index){
    static const int tones[]={0,1,2,3,4,5};
    if(index<(int)HOME_PIN_COUNT)
        mobile_home_card(a,r,D_BUILTIN+index,home_apps[index].icon,tones[index],tr(home_apps[index].label),NULL,NULL);
    else if(index==HOME_PIN_COUNT)
        mobile_home_card(a,r,D_SETTINGS,ICON_TUNE,tones[index],tr("Settings"),NULL,NULL);
    else mobile_home_card(a,r,D_TASKS,ICON_OVERVIEW,tones[index],tr("Windows"),NULL,NULL);
}

static void mobile_draw_keyboard(App *a,Rect panel,int row_height){
    int step=row_height+MOBILE_KEY_GAP;
    if(a->screen==WEB_BROWSER){
        if(ui_effects==FX_OFF)flat_fill(a,panel,16,PANEL);
        else glass_surface(a,panel,16,false);
    }else desktop_settings_tile(a,panel,0,16,-1);
    a->keyboard_count=0;
    const char *rows[4];
    keyboard_layout_rows(rows,a->kb_symbols,a->kb_uk,false);
    for(int n=0;n<4;n++){
        bool address_dot=a->screen==WEB_BROWSER&&n==0;
        int count=(int)g_utf8_strlen(rows[n],-1)+address_dot,row_y=panel.y+4+n*step;
        int inner=panel.w-8;
        const char *text=rows[n];
        for(int k=0;k<count;k++){
            int left=panel.x+4+k*inner/count,right=panel.x+4+(k+1)*inner/count;
            uint32_t cp=address_dot&&k==count-1?'.':utf8_next(&text);
            if(a->kb_shift&&!a->kb_symbols)cp=g_unichar_toupper(cp);
            if(!keyboard_room(a))break;
            char label[5];
            utf8_encode(cp,label);
            int id=A_KB_KEY+a->keyboard_count;
            a->keyboard_keys[a->keyboard_count++]=cp;
            Rect key={left+1,row_y,right-left-2,row_height};
            if(mobile_text_dialog_input(a)&&key.w<30){
                desktop_settings_tile(a,key,id,14,-1);
                mobile_home_label(a,(Rect){key.x+1,key.y,key.w-2,key.h},MOBILE_FONT_BODY,1,TEXT,label,true);
                register_labeled_button(a,key,id,true,0,label);
            }else mobile_home_button(a,key,id,0,label,true);
        }
    }
    int y=panel.y+4+4*step,inner=panel.w-8;
    static const int actions[]={A_KB_LANG,A_KB_SYMBOLS,A_KB_SHIFT,A_KB_SPACE,A_KB_BACKSPACE,A_KB_ENTER};
    const char *labels[]={a->kb_uk?"UK":"EN",a->kb_symbols?"abc":"#+=",tr("Shift"),tr("Space"),
        tr("Backspace"),tr("Enter")};
    static const int glyphs[]={0,0,0,0,ICON_ERASE,ICON_CHECK};
    for(unsigned n=0;n<G_N_ELEMENTS(actions);n++){
        int left=panel.x+4+(int)n*inner/(int)G_N_ELEMENTS(actions);
        int right=panel.x+4+((int)n+1)*inner/(int)G_N_ELEMENTS(actions);
        Rect key={left,y,right-left,MOBILE_CONTROL_LP};
        if(mobile_text_dialog_input(a)&&key.w<48&&n>=1&&n<=3){
            static const char *const compact[]={"#+=","⇧","␣"};
            desktop_settings_tile(a,key,actions[n],14,-1);
            mobile_home_label(a,(Rect){left+2,y,key.w-4,key.h},MOBILE_FONT_BODY,1,TEXT,
                              n==1&&a->kb_symbols?"abc":compact[n-1],true);
            register_labeled_button(a,key,actions[n],true,0,labels[n]);
        }else mobile_home_button(a,key,actions[n],glyphs[n],labels[n],true);
    }
}

static void mobile_apps_draw(App *a,MobileAppsLayout layout){
    static int previous_columns,previous_step;
    static bool previous_keyboard;
    Rect view=layout.view;
    MobileHomeGrid grid=mobile_apps_grid(layout);
    bool keyboard=layout.keyboard.w!=0;
    const int pad=MOBILE_PAGE_MARGIN_LP,w=view.w-2*pad,touch=MOBILE_CONTROL_LP;
    if(!layout.compact)
        mobile_home_label(a,(Rect){pad,MOBILE_HOME_STATUS_HEIGHT,w,38},MOBILE_HOME_TITLE_FONT,1,TEXT,tr("Apps"),false);
    bool query=desktop_state.query[0]!=0;
    Rect search={pad,layout.search_y,w-(query?touch+6:0),touch};
    mobile_home_search(a,search,D_SEARCH,query?desktop_state.query:NULL);
    if(query)mobile_home_button(a,(Rect){search.x+search.w+6,search.y,touch,touch},D_CLEAR_SEARCH,
                               ICON_CLOSE,tr("Clear"),true);
    if(!layout.compact)
        mobile_home_label(a,(Rect){pad,view.y-24,w,24},MOBILE_FONT_SECONDARY,1,MUTED,tr("Applications"),false);

    int builtins[MOBILE_APPS_BUILTIN_COUNT],local=mobile_apps_builtins(builtins),count=local+desktop_state.matched;
    a->home_content=(int64_t)((count+grid.columns-1)/grid.columns)*grid.step;
    /* Preserve the first visible result when the keyboard changes the grid. */
    if((keyboard||previous_keyboard)&&previous_step&&(previous_columns!=grid.columns||previous_step!=grid.step)){
        int64_t first=a->app_list_scroll/previous_step*previous_columns;
        a->app_list_scroll=first/grid.columns*grid.step;
    }
    previous_columns=grid.columns;previous_step=grid.step;previous_keyboard=keyboard;
    a->app_list_scroll=MIN(a->app_list_scroll,home_max_scroll(a));
    memset(desktop_state.visible_apps,0,sizeof(desktop_state.visible_apps));
    int first=(int)(a->app_list_scroll/grid.step)*grid.columns,slots=0;
    a->clip=view;a->clip_active=true;
    for(int index=first;index<count;index++){
        Rect card=mobile_home_card_rect(grid,index,view.y-(int)a->app_list_scroll);
        if(card.y>=view.y+view.h)break;
        if(index<local){
            mobile_apps_builtin(a,card,builtins[index]);
            continue;
        }
        int app=index-local;
        DesktopAppBatch *batch=desktop_batch(app/APP_BATCH);
        if(!desktop_has_batch(app/APP_BATCH)||app%APP_BATCH>=batch->count)continue;
        if(slots==APP_VISIBLE)break;
        DesktopApp *entry=&batch->entries[app%APP_BATCH];
        desktop_state.visible_apps[slots]=entry;
        mobile_home_card(a,card,D_APP+slots,A_OS,-1,entry->name,NULL,entry);
        slots++;
    }
    if(desktop_state.catalog_failed)
        mobile_home_button(a,(Rect){pad,view.y+4,w,touch},D_REFRESH,0,tr("Refresh"),true);
    else if(!count){
        bool waiting=desktop_state.catalog_pending||(desktop_state.pid&&desktop_state.catalog_job);
        mobile_home_label(a,(Rect){pad,view.y+4,w,touch},MOBILE_FONT_BODY,1,MUTED,
                          tr(waiting?"Loading applications...":"No matching applications"),false);
    }
    a->clip_active=false;
    scroll_indicator(a,(Rect){view.w-8,view.y+4,3,MAX(0,view.h-8)},
                     a->app_list_scroll,a->home_content,ORANGE);
    if(keyboard)mobile_draw_keyboard(a,layout.keyboard,layout.key_height);
    desktop_apps_restore_focus(a);
}

#include "mobile_overview.h"

static void render_mobile_home(App *a){
    char clock[24],date[128];
    clock_text(a,clock,sizeof(clock),date,sizeof(date));
    if(desktop_state.view==1){
        MobileAppsLayout layout=mobile_apps_layout(a);
        if(layout.status)mobile_home_status(a,clock);
        mobile_apps_draw(a,layout);
    }else{
        mobile_home_status(a,clock);
        if(desktop_state.view==2)mobile_overview_draw(a);
        else mobile_home_draw(a,clock,date);
    }
    mobile_home_nav(a);
}

#endif

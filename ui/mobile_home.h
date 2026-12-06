/* SPDX-License-Identifier: MIT */
#ifndef MAINLINE_MOBILE_HOME_H
#define MAINLINE_MOBILE_HOME_H
#include "gpu/glass_stroke_contrast.h"

enum {
    MOBILE_HOME_GESTURE = 20,
    MOBILE_HOME_STATUS_HEIGHT = 42, MOBILE_APPS_TOP = 146, MOBILE_OVERVIEW_TOP = 126,
    MOBILE_KEY_ROW = 62, MOBILE_KEY_GAP = 6,
    MOBILE_HOME_TITLE_FONT = 1, MOBILE_HOME_CLOCK_FONT = 2,
    MOBILE_APPS_SIDE_KEYBOARD = 314,
    MOBILE_APPS_MIN_KEY_ROW = 24, MOBILE_APPS_COMPACT_GAP = 4,
    MOBILE_APP_MIN_CELL_LP = 84, MOBILE_APP_MAX_CELL_LP = 120,
    MOBILE_APP_CELL_HEIGHT_LP = 104, MOBILE_APP_LENS_LP = 62,
    MOBILE_APP_GLYPH_LP = 36,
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

static MobileHomeGrid mobile_app_grid(int width_available){
    int inner=width_available-2*MOBILE_PAGE_MARGIN_LP;
    int letters=canvas_units_ceil(desktop_single_line("MMMMM",MOBILE_FONT_SECONDARY,-1)->measured);
    int minimum=MAX(MOBILE_APP_MIN_CELL_LP,MAX(MOBILE_CONTROL_LP,letters+8));
    int capacity=(inner+MOBILE_GRID_GAP_LP)/(minimum+MOBILE_GRID_GAP_LP);
    int columns=MAX(1,capacity);
    int width=MIN(MOBILE_APP_MAX_CELL_LP,(inner-MOBILE_GRID_GAP_LP*(columns-1))/columns);
    int left=(width_available-width*columns-MOBILE_GRID_GAP_LP*(columns-1))/2;
    return (MobileHomeGrid){columns,width,MOBILE_APP_CELL_HEIGHT_LP,left,
                           MOBILE_APP_CELL_HEIGHT_LP+MOBILE_GRID_GAP_LP};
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
    bool short_stack=top-MOBILE_APPS_TOP-MOBILE_GRID_GAP_LP<MOBILE_APP_CELL_HEIGHT_LP;
    if(short_stack&&width-side_reservation>=2*MOBILE_PAGE_MARGIN_LP+MOBILE_APP_MIN_CELL_LP){
        layout.view.w=width-side_reservation;
        keyboard_width=MOBILE_APPS_SIDE_KEYBOARD;
        if(layout.view.h<MOBILE_APP_CELL_HEIGHT_LP){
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
    if(!layout.compact)return mobile_app_grid(layout.view.w);
    return (MobileHomeGrid){1,layout.view.w-2*MOBILE_PAGE_MARGIN_LP,MOBILE_CONTROL_LP,MOBILE_PAGE_MARGIN_LP,
                           MOBILE_CONTROL_LP+MOBILE_APPS_COMPACT_GAP};
}

static Rect mobile_home_viewport(const App *a){
    if(desktop_state.view==1)return mobile_apps_layout(a).view;
    int top=desktop_state.view==2?MOBILE_OVERVIEW_TOP:MOBILE_HOME_STATUS_HEIGHT;
    return (Rect){0,top,mobile_home_width(),MAX(0,mobile_home_nav_top(a)-top-MOBILE_GRID_GAP_LP)};
}

static int mobile_label_step(int font){
    switch(font){
    case MOBILE_FONT_SECONDARY:return 17;
    case MOBILE_FONT_LABEL_BOLD:return 19;
    case MOBILE_HOME_TITLE_FONT:return 30;
    case MOBILE_FONT_SECTION:return 32;
    case MOBILE_HOME_CLOCK_FONT:return 38;
    case 3:return 54;
    case MOBILE_FONT_HERO:return 100;
    case MOBILE_FONT_HERO_DATE:return 28;
    case MOBILE_FONT_TILE:return 27;
    default:return 20;
    }
}

static void mobile_home_label(App *a,Rect r,int font,int lines,uint32_t color,const char *label,bool center){
    desktop_fixed_label(a,r,font,lines,mobile_label_step(font),center,color,label);
}

static void mobile_fixed_icon(App *a,int glyph,int x,int y,int size,uint32_t color){
    /* Maximum's optical pass samples artwork from under each pane before the
       Wayland foreground is painted. Keep its symbols in that optical input. */
    bool refracted=gg_mode&&ui_effects==FX_MAX&&!gg_matte_page();
    if(refracted||!desktop_fixed_queue_symbol(a,glyph,x,y,size,color))icon(a,glyph,x,y,size,color);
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
    canvas_drop_shadow(a->pixels,canvas_bounds(a),nx(r.x),nx(r.y),nx(r.x+r.w),nx(r.y+r.h),(float)radius*canvas_unit,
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
    /* Edit favorites and the overview's Clear all are pills, as in the references */
    int radius=id==D_EDIT_PINS||id==D_CLOSE+WINDOW_ACTION_CAPACITY?r.h/2:14;
    if(id==D_SETTINGS||id==D_EDIT_PINS)mobile_home_neutral_tile(a,r,id,radius);
    else desktop_settings_tile(a,r,id,radius,-1);
    if(glyph)mobile_fixed_icon(a,glyph,r.x+(r.w-MOBILE_ICON_LP)/2,r.y+(r.h-MOBILE_ICON_LP)/2,
                              MOBILE_ICON_LP,enabled?ORANGE:MUTED);
    else mobile_home_label(a,(Rect){r.x+6,r.y,r.w-12,r.h},MOBILE_FONT_BODY,1,enabled?TEXT:MUTED,label,true);
    register_labeled_button(a,r,id,enabled,0,label);
}

#include "mobile_dock.h"

static void mobile_home_battery(App *a,int x){
    bool low=a->battery_percent<20&&!a->battery_charging;
    /* Select artwork by charge band while the controls retain the exact
       percentage. Keep the low art through 19%, even near the next band. */
    int level=CLAMP((a->battery_percent+5)/10,0,10)*10;
    if(low)level=MIN(level,10);
    char name[32];
    snprintf(name,sizeof(name),"battery-%d%s",level,a->battery_charging?"-charging":"");
    if(mainline_material_draw_named(a,name,x,7,24,TEXT))return;

    uint32_t ink=low?RED:a->battery_charging?GREEN:TEXT;
    tile_outline(a,(Rect){x,13,22,12},3,1,ink,255);
    flat_fill(a,(Rect){x+2,15,MAX(1,18*a->battery_percent/100),8},2,ink);
    flat_fill(a,(Rect){x+23,16,2,6},1,ink);
    if(a->battery_charging)icon(a,ICON_FLASH,x+5,13,12,BG);
}

static void mobile_home_wifi(App *a,int x){
    unsigned percent=a->wifi_signal_percent;
    bool known=percent<=100;
    unsigned bands=known?(percent>=10)+(percent>=40)+(percent>=70):0;
    const char *names[]={"wifi-signal-0","wifi-signal-1","wifi-signal-2","wifi-signal-3"};
    int size=24,y=7;
    if(mainline_material_draw_named(a,known?names[bands]:"wifi-none",x,y,size,TEXT))return;

    uint32_t c=known?TEXT:MUTED;
    ICON_PATH(24,40,24,40);
    for(unsigned n=0;n<3;n++)
        icon_arc(a,x,y,size,n<bands?TEXT:MUTED,24,40,8+9*(int)n,225,315);
}

static void mobile_home_bluetooth(App *a,int x){
    bool connected=false;
    for(unsigned n=0;n<a->bt.count;n++)connected|=a->bt.devices[n].connected;
    if(mainline_material_draw_named(a,connected?"bluetooth-connected":"bluetooth-on",x,7,24,TEXT))return;

    if(connected){
        vector_circle(a,x+12,19,10,2,TEXT);
        icon(a,ICON_BLUETOOTH,x+4,11,16,TEXT);
    }else icon(a,ICON_BLUETOOTH,x+2,9,20,TEXT);
}

static void mobile_home_status(App *a,const char *clock){
    int x=MOBILE_PAGE_MARGIN_LP,w=mobile_home_width();
    mobile_home_label(a,(Rect){x,4,94,34},MOBILE_FONT_BODY,1,TEXT,clock,false);
    int right=w-x;
    if(a->battery[0]){
        right-=26;
        mobile_home_battery(a,right);
    }
    if(a->wifi_connected){
        right-=25;
        mobile_home_wifi(a,right);
    }
    if(a->bt.known&&a->bt.available&&a->bt.powered)
        mobile_home_bluetooth(a,right-24);
    /* The Panel has no key in the bar any more: it comes down from the top edge, and the status readings are its
       key for a tap, the keyboard and a screen reader. */
    register_labeled_button(a,(Rect){w-x-112,0,112+x,MOBILE_HOME_STATUS_HEIGHT-4},D_DOCK_PANEL,true,0,desktop_tab_label(TAB_TOOLS));
}

/* The bar: Home, the open applications, Apps (mobile_dock.h). It stands at one place on every page and over an
   external application, and is never drawn a second time. */
static void mobile_home_nav(App *a){
    if(mobile_dock_alone&&mobile_dock.fullscreen_hidden){mobile_dock.body=(Rect){0};return;}
    Rect bar={MOBILE_PAGE_MARGIN_LP,mobile_home_nav_top(a),mobile_home_width()-2*MOBILE_PAGE_MARGIN_LP,MOBILE_BAR_LP};
    mobile_dock_draw(a,bar,false);
    if(a->nav_mode==NAV_GESTURES){
        int width=MIN(126,bar.w/2);
        flat_fill(a,(Rect){(mobile_home_width()-width)/2,mobile_home_height()-9,width,4},2,MUTED);
    }
}

static void mobile_home_search(App *a,Rect field,int action,const char *query){
    mobile_home_neutral_tile(a,field,action,field.h/2);  /* a pill, as in the references */
    mobile_fixed_icon(a,ICON_SEARCH,field.x+12,field.y+(field.h-24)/2,24,ORANGE);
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

static void mobile_app_card(App *a,Rect r,int id,int glyph,const char *title,const DesktopApp *entry){
    bool row=r.h==MOBILE_CONTROL_LP;
    Rect lens=row?(Rect){r.x+9,r.y+5,38,38}:
                  (Rect){r.x+(r.w-MOBILE_APP_LENS_LP)/2,r.y+4,MOBILE_APP_LENS_LP,MOBILE_APP_LENS_LP};
    if(row)mobile_home_neutral_tile(a,r,id,14);
    ml_optical_hit=r;
    mainline_app_lens(a,lens,mainline_app_lens_shape);
    int size=row?MOBILE_ICON_LP:MOBILE_APP_GLYPH_LP;
    int icon_x=row?r.x+16:lens.x+(lens.w-size)/2;
    int icon_y=lens.y+(lens.h-size)/2;
    if(entry&&entry->has_icon){
        if(!desktop_fixed_queue_image(a,glyph,icon_x,icon_y,size,ORANGE,entry->icon_path))
            desktop_app_icon(a,icon_x,icon_y,size,entry);
    }else mobile_fixed_icon(a,glyph,icon_x,icon_y,size,ORANGE);
    ml_optical_hit=(Rect){0};
    Rect label=row?(Rect){r.x+52,r.y,r.w-68,r.h}:(Rect){r.x+2,lens.y+lens.h+2,r.w-4,r.y+r.h-lens.y-lens.h-2};
    mobile_home_label(a,label,row?MOBILE_FONT_BODY:MOBILE_FONT_SECONDARY,2,TEXT,title,!row);
    desktop_app_lens_button(a,r,lens,id,title);
}

static Rect mobile_home_card_rect(MobileHomeGrid grid,int index,int y){
    return (Rect){grid.left+(index%grid.columns)*(grid.width+MOBILE_GRID_GAP_LP),
                  y+(index/grid.columns)*grid.step,grid.width,grid.height};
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

/* Home keeps its primary controls and readings in the leading column.
   Favorites and Continue move to the other column when the viewport allows it. */
enum {
    MOBILE_HOME_CLOCK_LP=144, MOBILE_HOME_CLOCK_SHORT_LP=96, MOBILE_HOME_SEARCH_LP=56,
    MOBILE_HOME_SECTION_LP=48, MOBILE_HOME_ROW_LP=72,
    MOBILE_FAVORITE_WIDE_LP=200, MOBILE_FAVORITE_NARROW_LP=140, MOBILE_FAVORITE_MIN_HEIGHT_LP=140,
    MOBILE_FAVORITE_MAX_HEIGHT_LP=176, MOBILE_FAVORITE_ICON_LP=44, MOBILE_HOME_ROW_ICON_LP=40,
    MOBILE_HOME_SIDE_LP=720, MOBILE_HOME_SECTION_GAP=22,
};

typedef struct {int id,glyph,tone;const char *title,*detail,*name;} MobileHomeRow;

/* Two columns across a phone, four in a row where four fit, one on the narrowest; a tile is 3:2 but tall enough
   for its icon, name and two lines of its note. */
static MobileHomeGrid mobile_favorites_grid(int x,int width){
    const int gap=MOBILE_GRID_GAP_LP;
    int columns=width>=4*MOBILE_FAVORITE_WIDE_LP+3*gap?4:width>=2*MOBILE_FAVORITE_NARROW_LP+gap?2:1;
    int tile=(width-gap*(columns-1))/columns;
    int height=CLAMP(tile*2/3,MOBILE_FAVORITE_MIN_HEIGHT_LP,MOBILE_FAVORITE_MAX_HEIGHT_LP);
    return (MobileHomeGrid){columns,tile,height,x,height+gap};
}

static bool mobile_home_clock_digits(App *a,Rect area,const char *clock)
{
    if(strlen(clock)!=5||clock[2]!=':')return false;
    int advance=4*ML_CLOCK_DIGIT_ADVANCE+ML_CLOCK_COLON_ADVANCE;
    int size=MIN(MIN(area.h,82),area.w*ML_CLOCK_MARK_HEIGHT/advance);
    if(size<1)return false;
    char names[5][GG_ICON_NAME];
    const MlIconGeometry *geometry[5];
    for(int i=0;i<5;i++){
        if(i!=2&&(clock[i]<'0'||clock[i]>'9'))return false;
        if(i==2)copy(names[i],sizeof(names[i]),"clock-mark-colon");
        else snprintf(names[i],sizeof(names[i]),"clock-mark-%c",clock[i]);
        geometry[i]=ml_icon_geometry(names[i],nx(size));
        if(!geometry[i])return false;
    }
    int left=area.x+(area.w-advance*size/ML_CLOCK_MARK_HEIGHT)/2;
    int top=area.y+(area.h-size)/2;
    int cursor=0;
    unsigned recorded=ml_glass_icon_recording?ml_glass_icon_recording->count:0;
    if(ml_glass_icon_recording&&(ml_glass_icon_recording!=&gg_page_icons||gg.masked_clock)){
        bool complete=true;
        for(int i=0;i<5&&complete;i++){
            complete=mainline_record_glass_icon(a,names[i],
                (Rect){left+cursor*size/ML_CLOCK_MARK_HEIGHT,top,size,size},255);
            cursor+=i==2?ML_CLOCK_COLON_ADVANCE:ML_CLOCK_DIGIT_ADVANCE;
        }
        if(complete)return true;
        ml_glass_icon_recording->count=recorded;
    }
    Bounds clip=canvas_bounds(a);
    float angle=glass_live.azimuth*.01745329252f;
    float light_x=sinf(angle),light_y=-cosf(angle);
    float light=fminf(1.f,glass_live.power_exact);
    cursor=0;
    for(int i=0;i<5;i++){
        const MlIconLayer *layer=&geometry[i]->layers[0];
        const GgMask *mask=&layer->mask;
        int x0=nx(left+cursor*size/ML_CLOCK_MARK_HEIGHT),y0=nx(top),pitch=mask->size+2*GG_MASK_GUTTER;
        float bevel=fmaxf(1.f,mask->size*.045f);
        for(int y=MAX(y0,clip.y0);y<MIN(y0+mask->size,clip.y1);y++){
            uint32_t *target=a->pixels+(size_t)y*NW;
            const _Float16 *shape=mask->pixels+2*((size_t)(y-y0+GG_MASK_GUTTER)*pitch+GG_MASK_GUTTER);
            for(int x=MAX(x0,clip.x0);x<MIN(x0+mask->size,clip.x1);x++){
                const _Float16 *field=shape+2*(x-x0);
                float coverage=field[1];
                if(coverage<=0.f)continue;
                uint32_t backing=target[x];
                uint32_t glass=canvas_blend(backing,layer->pigment,(unsigned)(184.f*coverage+.5f));
                float shoulder=1.f-CLAMP((float)field[0]/bevel,0.f,1.f);
                float dx=(float)field[-2]-(float)field[2];
                float dy=(float)field[-2*pitch]-(float)field[2*pitch];
                float facing=(dx*light_x+dy*light_y)/fmaxf(hypotf(dx,dy),.1f);
                float return_light=(facing<0.f||glass_mirror_wanted)?facing:0.f;
                float rim=shoulder*coverage*light*return_light;
                glass=canvas_blend(glass,rim>0.f?0xc0cef1u:0u,(unsigned)(fabsf(rim)*34.f+.5f));
                target[x]=gg_stroke_contrast(backing,glass,coverage);
            }
        }
        cursor+=i==2?ML_CLOCK_COLON_ADVANCE:ML_CLOCK_DIGIT_ADVANCE;
    }
    return true;
}

static void mobile_home_clock(App *a,Rect card,const char *clock,const char *date){
    mobile_home_neutral_tile(a,card,0,26);
    mobile_home_button(a,(Rect){card.x+card.w-MOBILE_CONTROL_LP-8,card.y+8,MOBILE_CONTROL_LP,MOBILE_CONTROL_LP},
                       D_SETTINGS,ICON_TUNE,tr("Settings"),true);
    mobile_home_label(a,(Rect){card.x+12,card.y+6,card.w-MOBILE_CONTROL_LP-32,26},
                      MOBILE_FONT_HERO_DATE,1,TEXT,date,false);
    Rect digits={card.x+12,card.y+40,card.w-24,card.h-46};
    if(!mobile_home_clock_digits(a,digits,clock)){
        int font=card.h==MOBILE_HOME_CLOCK_SHORT_LP?3:MOBILE_FONT_HERO;
        mobile_home_label(a,digits,font,1,TEXT,clock,true);
    }
}

static void mobile_home_favorite(App *a,Rect r,int id,int glyph,int tone,const char *title,const char *detail,
                                 int note_lines){
    int panes_before=gg_count;
    desktop_settings_tile(a,r,id,24,tone);
    if(ui_theme->material==MATERIAL_DAYLIGHT&&gg_mode&&gg_readable()&&gg_count==panes_before+1){
        GgPane *pane=&gg.panes[panes_before];
        if(pane->kind==GG_INLAID_BUTTON&&pane->glow[3]>0.f)mobile_home_card_shadow(a,pane);
    }
    mainline_app_lens(a,(Rect){r.x+11,r.y+9,54,54},mainline_app_lens_shape);
    mobile_fixed_icon(a,glyph,r.x+16,r.y+14,MOBILE_FAVORITE_ICON_LP,ORANGE);
    /* every tile sets its name at the same height: the room the longest note needs */
    int note_y=r.y+r.h-14-note_lines*19,title_y=note_y-29;
    mobile_home_label(a,(Rect){r.x+16,title_y,r.w-32,28},MOBILE_FONT_TILE,1,TEXT,title,false);
    int own=desktop_layout(detail,DESKTOP_FONT_BODY,r.w-32,2,nx(19),false)->lines;  /* set from the top of its room */
    mobile_home_label(a,(Rect){r.x+16,note_y,r.w-32,own*19},DESKTOP_FONT_BODY,2,MUTED,detail,false);
    register_labeled_button(a,r,id,true,0,title);
}

/* Continue: one glass card, a row per thing left open, a hairline between rows; each row is its own target. */
static void mobile_home_continue_card(App *a,Rect card,const MobileHomeRow *rows,int count){
    desktop_settings_tile(a,card,0,24,-1);
    for(int n=0;n<count;n++){
        Rect row={card.x,card.y+n*MOBILE_HOME_ROW_LP,card.w,MOBILE_HOME_ROW_LP};
        const MobileHomeRow *item=&rows[n];
        if(pressed(a,item->id))mobile_touch_face(a,(Rect){row.x+4,row.y+4,row.w-8,row.h-8},20,true);
        if(n)line(a,row.x+72,row.y,row.x+row.w-16,row.y,1,LINE);
        icon(a,item->glyph,row.x+16,row.y+(row.h-MOBILE_HOME_ROW_ICON_LP)/2,MOBILE_HOME_ROW_ICON_LP,ORANGE);
        icon(a,ICON_CHEVRON,row.x+row.w-38,row.y+(row.h-22)/2,22,TEXT);
        Rect label={row.x+72,row.y+10,row.w-118,27};
        raw_text(item->id!=A_TERMINAL);
        mobile_home_label(a,label,MOBILE_FONT_TILE,1,TEXT,item->title,false);
        raw_text(false);
        if(item->detail){
            raw_text(item->id>=D_ACTIVATE&&item->id<D_ACTIVATE+WINDOW_ACTION_CAPACITY);
            mobile_home_label(a,(Rect){label.x,row.y+38,label.w,22},DESKTOP_FONT_BODY,1,MUTED,item->detail,false);
            raw_text(false);
        }
        register_labeled_button(a,row,item->id,true,0,item->name?item->name:item->title);
    }
}

static int mobile_home_rows(MobileHomeRow rows[4],DesktopHomeRows source){
    int count=0;
    if(source.files)rows[count++]=(MobileHomeRow){D_RESUME_FILES,A_FILES,0,source.files,tr("Files"),tr("Resume Files")};
    if(source.terminal)rows[count++]=(MobileHomeRow){A_TERMINAL,ICON_TERMINAL,2,tr("Terminal"),tr("Current user session"),NULL};
    for(int n=0;n<source.recent_count&&count<4;n++){
        int index=source.recent[n];
        desktop_state.task_ids[n]=wayland_window_id(index);
        const char *app_id=wayland_window_app_id(index);
        bool terminal=!strcmp(app_id,mobile_terminal_app_id);
        rows[count++]=(MobileHomeRow){D_ACTIVATE+n,terminal?ICON_TERMINAL:ICON_WINDOWS,n?4:3,
                                      terminal?tr("Terminal"):wayland_window_title(index),
                                      terminal?tr("Current user session"):app_id,NULL};
    }
    return count;
}

/* Lays Home out, drawing it when DRAW; returns the content's height. */
static int mobile_home_layout(App *a,bool draw,const char *clock,const char *date){
    Rect viewport=mobile_home_viewport(a);
    const int pad=MOBILE_PAGE_MARGIN_LP,gap=MOBILE_GRID_GAP_LP,width=viewport.w;
    bool side=width>=MOBILE_HOME_SIDE_LP&&width>mobile_home_height();
    int left_w=side?CLAMP(width*2/5,300,460):width-2*pad;
    int right_x=side?pad+left_w+2*gap:pad,right_w=side?width-right_x-pad:width-2*pad;
    int top=viewport.y-(int)a->home_scroll+4,y=top;
    MobileHomeRow rows[4];
    int count=mobile_home_rows(rows,desktop_home_rows(a));

    /* the clock, the search and what plays: the left pane in landscape */
    int clock_height=mobile_home_height()<700?MOBILE_HOME_CLOCK_SHORT_LP:MOBILE_HOME_CLOCK_LP;
    bool resources_first=side||mobile_home_height()>=560;
    if(draw)mobile_home_clock(a,(Rect){pad,y,left_w,clock_height},clock,date);
    y+=clock_height+gap+2;
    if(draw)mobile_home_search(a,(Rect){pad,y,left_w,MOBILE_HOME_SEARCH_LP},D_HOME_FIND,NULL);
    y+=MOBILE_HOME_SEARCH_LP;
    if(resources_first){
        int resource_height=native_home_resource_height(left_w);
        y+=gap;
        if(draw)native_home_draw_resources(a,(Rect){pad,y,left_w,resource_height});
        y+=resource_height;
    }
    if(a->media.playing){
        y+=gap;
        if(draw)mobile_home_media(a,(Rect){pad,y,left_w,56});
        y+=56;
    }
    int left_bottom=y;
    y=side?top:y+MOBILE_HOME_SECTION_GAP;

    int edit_width=MIN(164,right_w/2);
    if(draw){
        mobile_home_label(a,(Rect){right_x,y,right_w-edit_width-gap,MOBILE_HOME_SECTION_LP},MOBILE_FONT_SECTION,1,TEXT,
                          tr("Favorites"),false);
        mobile_home_button(a,(Rect){right_x+right_w-edit_width,y+2,edit_width,MOBILE_CONTROL_LP-4},D_EDIT_PINS,0,
                           tr(desktop_state.edit_pins?"Done":"Edit favorites"),true);
    }
    y+=MOBILE_HOME_SECTION_LP+gap;
    MobileHomeGrid grid=mobile_favorites_grid(right_x,right_w);
    static const int tones[]={0,3,2,1};
    static const char *notes[]={"Home and mounted storage","Web pages and tabs","Current user session","Media playback"};
    int note_lines=1;
    for(unsigned n=0;draw&&n<HOME_PIN_COUNT;n++)
        note_lines=MAX(note_lines,desktop_layout(tr(notes[desktop_state.pins[n]]),DESKTOP_FONT_BODY,grid.width-32,2,nx(19),false)->lines);
    for(unsigned n=0;draw&&n<HOME_PIN_COUNT;n++){
        int app=desktop_state.pins[n];
        Rect card=mobile_home_card_rect(grid,(int)n,y);
        mobile_home_favorite(a,card,D_PIN+(int)n,home_apps[app].icon==ICON_PLAY?ICON_PLAY:home_apps[app].icon,
                             tones[app],tr(home_apps[app].label),tr(notes[app]),note_lines);
        if(desktop_state.edit_pins&&desktop_state.selected_pin==n+1)
            icon(a,ICON_CHECK,card.x+card.w-38,card.y+14,22,ORANGE);
    }
    y+=((HOME_PIN_COUNT+grid.columns-1)/grid.columns)*grid.step-gap;

    if(!resources_first){
        int resource_height=native_home_resource_height(right_w);
        y+=gap;
        if(draw)native_home_draw_resources(a,(Rect){right_x,y,right_w,resource_height});
        y+=resource_height;
    }
    if(count){
        y+=MOBILE_HOME_SECTION_GAP;
        if(draw)mobile_home_label(a,(Rect){right_x,y,right_w,MOBILE_HOME_SECTION_LP},MOBILE_FONT_SECTION,1,TEXT,
                                  tr("Continue"),false);
        y+=MOBILE_HOME_SECTION_LP;
        if(draw)mobile_home_continue_card(a,(Rect){right_x,y,right_w,count*MOBILE_HOME_ROW_LP},rows,count);
        y+=count*MOBILE_HOME_ROW_LP;
    }
    return MAX(y,left_bottom)-top+16;
}

static void mobile_home_draw(App *a,const char *clock,const char *date){
    Rect viewport=mobile_home_viewport(a);
    a->home_content=mobile_home_layout(a,false,clock,date);
    a->home_scroll=MIN(a->home_scroll,home_max_scroll(a));
    a->clip=viewport;a->clip_active=true;
    (void)mobile_home_layout(a,true,clock,date);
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

static void mobile_apps_reflow(App *a,MobileHomeGrid grid,int count){
    static int previous_columns,previous_step;
    static int64_t first_app,placed_scroll;
    a->home_content=(int64_t)((count+grid.columns-1)/grid.columns)*grid.step;
    /* Keep the scroll anchor across row rounding. A scroll or catalog reset starts a new anchor. */
    if(previous_step){
        if(a->app_list_scroll!=placed_scroll||!desktop_state.matched)
            first_app=a->app_list_scroll/previous_step*previous_columns;
        if(previous_columns!=grid.columns||previous_step!=grid.step)
            a->app_list_scroll=first_app/grid.columns*grid.step;
    }
    previous_columns=grid.columns;previous_step=grid.step;
    a->app_list_scroll=MIN(a->app_list_scroll,home_max_scroll(a));
    placed_scroll=a->app_list_scroll;
}

static void mobile_apps_catalog_geometry(App *a,int *columns,int *step,int *locals){
    MobileHomeGrid grid=mobile_apps_grid(mobile_apps_layout(a));
    int indexes[MOBILE_APPS_BUILTIN_COUNT];
    *columns=grid.columns;
    *step=grid.step;
    *locals=mobile_apps_builtins(indexes);
    /* Prefetch for the reflowed viewport. Mixing old scroll with new columns can evict
       the page that still contains the visible applications. */
    mobile_apps_reflow(a,grid,*locals+desktop_state.matched);
}

static void mobile_apps_builtin(App *a,Rect r,int index){
    if(index<(int)HOME_PIN_COUNT)
        mobile_app_card(a,r,D_BUILTIN+index,home_apps[index].icon,tr(home_apps[index].label),NULL);
    else if(index==HOME_PIN_COUNT)
        mobile_app_card(a,r,D_SETTINGS,ICON_TUNE,tr("Settings"),NULL);
    else mobile_app_card(a,r,D_TASKS,ICON_WINDOWS,tr("Windows"),NULL);
}

/* The Recovery's keyboard (2026-12-04, the owner: «not the one the Recovery had, that one is handier, bring it
   back»), in the shell's glass: five rows of one height — digits, two rows of letters, Shift with the last letters
   and a wide Delete, then the layout, the symbols, a wide Space, the full stop and Enter. The widths keep the
   Recovery's shares of its 664-point rows (render_keyboard); a pressed letter rises in a bubble above the finger
   and a held Delete repeats, as there. ROW_HEIGHT is the page's row: the keys fill the panel it was sized for. */
enum { MOBILE_KEYBOARD_ROWS=5, MOBILE_KEYBOARD_SHARE=664 };

static void mobile_keyboard_key(App *a,Rect key,int id,int glyph,const char *face,const char *name,bool lit){
    int radius=MIN(14,key.h/3);
    desktop_settings_tile(a,key,id,radius,-1);
    if(lit){
        if(ui_effects==FX_OFF)veil(a,key,radius,ui_theme->tile_fill[3],255u);
        else veil(a,key,radius,ui_theme->tile_fill[3],150u);
    }
    if(glyph){
        int size=MIN(MOBILE_ICON_LP,key.h-8);
        icon(a,glyph,key.x+(key.w-size)/2,key.y+(key.h-size)/2,size,ORANGE);
    }else{
        /* a narrow side keyboard sets a word that would not fit in the small face rather than cut it */
        int font=key.h>=44?MOBILE_FONT_TILE:MOBILE_FONT_BODY;
        if(canvas_units(desktop_single_line(face,font,-1)->measured)>key.w-4)font=MOBILE_FONT_SECONDARY;
        mobile_home_label(a,(Rect){key.x+2,key.y,key.w-4,key.h},font,1,TEXT,face,true);
    }
    register_labeled_button(a,key,id,true,0,name);
}

static void mobile_keyboard_letter(App *a,Rect key,uint32_t cp){
    if(!keyboard_room(a))return;
    char label[5];
    utf8_encode(cp,label);
    int id=A_KB_KEY+a->keyboard_count;
    a->keyboard_keys[a->keyboard_count++]=cp;
    raw_text(true);
    mobile_keyboard_key(a,key,id,0,label,label,false);
    raw_text(false);
}

static void mobile_keyboard_letters(App *a,const char *row,int x,int y,int width,int height,int gap){
    int count=(int)g_utf8_strlen(row,-1);
    const char *text=row;
    for(int k=0;k<count;k++){
        int left=x+k*(width+gap)/count,right=x+(k+1)*(width+gap)/count-gap;
        uint32_t cp=utf8_next(&text);
        if(a->kb_shift&&!a->kb_symbols)cp=g_unichar_toupper(cp);
        mobile_keyboard_letter(a,(Rect){left,y,right-left,height},cp);
    }
}

static void mobile_draw_keyboard(App *a,Rect panel,int row_height){
    (void)row_height;
    const int pad=4,inner=panel.w-2*pad,gap=CLAMP(inner*6/MOBILE_KEYBOARD_SHARE,2,6);
    /* a key is never much taller than the Recovery's (70 points on a 61-point letter) once it is a full touch
       target: a side keyboard's panel may be taller than its narrow keys want, and then the rows rest on its
       lower edge */
    int letter=(inner-9*gap)/10;
    int fill=(panel.h-2*pad-(MOBILE_KEYBOARD_ROWS-1)*MOBILE_KEY_GAP)/MOBILE_KEYBOARD_ROWS;
    int height=MAX(16,MIN(fill,MAX(MOBILE_CONTROL_LP,letter*5/4))),step=height+MOBILE_KEY_GAP;
    int used=MOBILE_KEYBOARD_ROWS*step-MOBILE_KEY_GAP+2*pad;
    panel.y+=panel.h-used;panel.h=used;
    if(a->screen==WEB_BROWSER){
        if(ui_effects==FX_OFF)flat_fill(a,panel,16,PANEL);
        else glass_surface(a,panel,16,false);
    }else desktop_settings_tile(a,panel,0,16,-1);
    a->keyboard_count=0;mobile_keys_shown=true;
    const char *rows[4];
    keyboard_layout_rows(rows,a->kb_symbols,a->kb_uk,session_keyboard_active);
    int x=panel.x+pad,y=panel.y+pad;
    for(int n=0;n<3;n++)mobile_keyboard_letters(a,rows[n],x,y+n*step,inner,height,gap);
    /* Shift, the last letters, Delete */
    /* Delete and Enter stay full touch targets on a narrow side keyboard, at their neighbours' cost */
    const int target=MIN(MOBILE_CONTROL_LP,inner/5);
    int shift=inner*74/MOBILE_KEYBOARD_SHARE,erase=MAX(target,inner*102/MOBILE_KEYBOARD_SHARE),row=y+3*step;
    bool tight=shift<56;
    mobile_keyboard_key(a,(Rect){x,row,shift,height},A_KB_SHIFT,0,a->kb_shift?(tight?"⇧":"ABC"):(tight?"⇧":tr("Shift")),
                        tr("Shift"),a->kb_shift);
    mobile_keyboard_letters(a,rows[3],x+shift+gap,row,inner-shift-erase-2*gap,height,gap);
    mobile_keyboard_key(a,(Rect){x+inner-erase,row,erase,height},A_KB_BACKSPACE,ICON_ERASE,NULL,tr("Backspace"),false);
    /* the layout, the symbols, Space, the full stop, Enter */
    int language=inner*88/MOBILE_KEYBOARD_SHARE,symbols=inner*80/MOBILE_KEYBOARD_SHARE;
    int dot=inner*72/MOBILE_KEYBOARD_SHARE,enter=MAX(target,inner*108/MOBILE_KEYBOARD_SHARE);
    int space=inner-language-symbols-dot-enter-4*gap,at=x;
    row=y+4*step;
    raw_text(true);
    mobile_keyboard_key(a,(Rect){at,row,language,height},A_KB_LANG,0,a->kb_uk?"UK":"EN",a->kb_uk?"UK":"EN",false);
    at+=language+gap;
    mobile_keyboard_key(a,(Rect){at,row,symbols,height},A_KB_SYMBOLS,0,a->kb_symbols?"abc":"#+=",
                        a->kb_symbols?"abc":"#+=",false);
    raw_text(false);
    at+=symbols+gap;
    mobile_keyboard_key(a,(Rect){at,row,space,height},A_KB_SPACE,0,space>=96?tr("Space"):"␣",tr("Space"),false);
    at+=space+gap;
    mobile_keyboard_letter(a,(Rect){at,row,dot,height},'.');
    at+=dot+gap;
    bool word=enter>=canvas_units(desktop_single_line(tr("Enter"),MOBILE_FONT_TILE,-1)->measured)+12;
    mobile_keyboard_key(a,(Rect){at,row,x+inner-at,height},A_KB_ENTER,word?0:ICON_CHECK,tr("Enter"),tr("Enter"),false);
}

static void mobile_apps_draw(App *a,MobileAppsLayout layout){
    Rect view=layout.view;
    MobileHomeGrid grid=mobile_apps_grid(layout);
    const int pad=MOBILE_PAGE_MARGIN_LP,w=view.w-2*pad,touch=MOBILE_CONTROL_LP;
    if(!layout.compact)
        mobile_home_label(a,(Rect){pad,MOBILE_HOME_STATUS_HEIGHT,w,38},MOBILE_HOME_TITLE_FONT,1,TEXT,tr("Apps"),false);
    bool query=desktop_state.query[0]!=0;
    Rect search={pad,layout.search_y,w-(query?touch+6:0),touch};
    mobile_home_search(a,search,D_SEARCH,query?desktop_state.query:NULL);
    if(query)mobile_home_button(a,(Rect){search.x+search.w+6,search.y,touch,touch},D_CLEAR_SEARCH,
                               ICON_CLOSE,tr("Clear"),true);
    /* the page's title names it once (2026-12-04, the owner: «why is the word Apps there twice»): no second
       "Applications" caption between the search and its results */
    int builtins[MOBILE_APPS_BUILTIN_COUNT],local=mobile_apps_builtins(builtins),count=local+desktop_state.matched;
    mobile_apps_reflow(a,grid,count);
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
        mobile_app_card(a,card,D_APP+slots,A_OS,entry->name,entry);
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
    if(layout.keyboard.w)mobile_draw_keyboard(a,layout.keyboard,layout.key_height);
    desktop_apps_restore_focus(a);
}

#include "mobile_overview.h"

static void render_mobile_home(App *a){
    char clock[24],date[128];
    mobile_reveal_finish(a);
    /* under an external application the shell shows its bar alone */
    if(mobile_dock_alone){mobile_home_nav(a);return;}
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

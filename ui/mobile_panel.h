/* SPDX-License-Identifier: MIT */
#ifndef MAINLINE_MOBILE_PANEL_H
#define MAINLINE_MOBILE_PANEL_H

/* The phone's Panel is a shade pulled down from the top edge (2026-12-04, the owner, from a live test on the
   phone: "Panel must slide out from the top like a shade"), drawn after the Recovery's Quick Settings: a bold title
   with Settings and Close, Wi-Fi and Bluetooth as large tiles with a round coloured toggle, three square quick tiles,
   thick sliders inside their cards and the media that plays. Compact it holds the tiles, the brightness and the
   player above the page, which shows blurred and dimmed under it; pulled further it fills the page and adds the
   volume. A finger moves its edge either way and a release settles it with the finger's speed.

   qs.height is the sheet's bottom edge in canvas pixels. Below the compact height the whole compact sheet slides in
   with the finger; above it the sheet grows and the rows of the expanded panel open out under the brightness. The
   Notifications tab and the landscape column have one state: the whole height. */

enum {
    MOBILE_PANEL_TITLE_LP=60, MOBILE_PANEL_TABS_LP=MOBILE_CONTROL_LP+MOBILE_GRID_GAP_LP,
    MOBILE_PANEL_BODY_TOP=MOBILE_HOME_STATUS_HEIGHT+MOBILE_PANEL_TITLE_LP+MOBILE_PANEL_TABS_LP,
    MOBILE_PANEL_HANDLE_LP=32, MOBILE_PANEL_RADIUS=28, MOBILE_PANEL_CARD_RADIUS=22, MOBILE_PANEL_DISC_LP=48,
    MOBILE_PANEL_TRACK_LP=14, MOBILE_PANEL_REVEAL_LP=240, MOBILE_PANEL_MIN_STEP_LP=80, MOBILE_PANEL_DENSE_BELOW=760,
    MOBILE_PANEL_WIDE_MEDIA=400, MOBILE_PANEL_SEEK_LP=44,
};

/* Card heights: a short screen (a landscape phone, a small portrait window) takes the dense set so the expanded
   controls still fit without scrolling. */
typedef struct {int radio,quick,slider,media;} MobilePanelSizes;
/* Where the sheet is drawn now: its visible part, how far its content is moved up while it slides in, how far the
   expanded rows are open (0..1) and how far it is in (0..1, for the dimming of the page). */
typedef struct {Rect sheet;int origin;float reveal,shown;} MobilePanelFrame;

static struct {int offset,origin;bool body_touch,dragging;} mobile_panel_scroll;
/* The tracks of the sliders as last drawn, by QS_SLIDER_*: a finger's x maps onto them. */
static struct {int left,right;} mobile_panel_tracks[QS_SLIDER_SEEK+1];
/* A release's glide: its length is matched to the finger's speed (the settle that began at SETTLE_AT only). */
static struct {unsigned ms;uint64_t at;float target;} mobile_panel_glide;
/* The output the blurred page under the shade was taken for: after a turn it is the theme's ground again. */
static int mobile_panel_frost_w,mobile_panel_frost_h;

static bool mobile_panel_fixed(const App *a){
    return desktop_mobile_session&&a->qs.visible&&
        !a->tr.active&&!a->tr.armed&&!a->locked&&!a->soft_blanked&&!a->display_blanked&&
        !a->bt.pairing_kind&&!sound_overlay_active(a)&&desktop_file_output_width>=320&&
        desktop_file_output_height>=320;
}

static bool mobile_panel_side(void){
    return desktop_file_output_width>=600&&desktop_file_output_width>desktop_file_output_height;
}

static MobilePanelSizes mobile_panel_sizes(int width){
    bool dense=mobile_home_height()<MOBILE_PANEL_DENSE_BELOW;
    return (MobilePanelSizes){dense?72:84,dense?84:100,dense?76:84,width>=MOBILE_PANEL_WIDE_MEDIA?(dense?84:96):140};
}

/* Portrait: the shade spans the screen as the reference draws it. Landscape: a column beside the navigation. */
static int mobile_panel_width(void){
    int canvas=mobile_home_width();
    return mobile_panel_side()?MAX(324,canvas*56/100):canvas;
}

static int mobile_panel_x(void){
    return mobile_panel_side()?mobile_home_width()-mobile_panel_width()-MOBILE_PAGE_MARGIN_LP:0;
}

/* The column of the sheet's content. */
static Rect mobile_panel_column(void){
    int inset=mobile_panel_side()?MOBILE_GRID_GAP_LP:MOBILE_PAGE_MARGIN_LP;
    return (Rect){mobile_panel_x()+inset,0,mobile_panel_width()-2*inset,0};
}

/* The bottom edge of the open shade at its full height: above the navigation in portrait. */
static int mobile_panel_full_height(const App *a){
    return (mobile_panel_side()?mobile_home_height():mobile_home_nav_top(a))-MOBILE_GRID_GAP_LP;
}

/* The Controls tab's rows; the expanded ones (the volume) open by REVEAL. */
/* The expanded player's position bar: where the playing has a length. */
static bool mobile_panel_seekable(const App *a){return a->media.playing&&a->media.duration_ms>0;}

/* The Controls tab's rows; the expanded ones (the volume, the player's position) open by REVEAL. */
static int mobile_panel_controls_height(const App *a,float reveal){
    const int gap=MOBILE_GRID_GAP_LP;
    MobilePanelSizes size=mobile_panel_sizes(mobile_panel_column().w);
    int height=size.radio+gap+size.quick+gap+size.slider+(int)lroundf(reveal*(float)(gap+size.slider));
    if(!a->media.playing)return height;
    return height+gap+size.media+(mobile_panel_seekable(a)?(int)lroundf(reveal*MOBILE_PANEL_SEEK_LP):0);
}

/* The compact Controls sheet, or the whole height where the shade has one state. Below it the sheet slides in
   whole, whichever tab it shows, so a change of tab grows the sheet and leaves its header where it is. */
static int mobile_panel_rest_height(const App *a){
    int full=mobile_panel_full_height(a);
    if(mobile_panel_side())return full;
    int compact=MOBILE_PANEL_BODY_TOP+mobile_panel_controls_height(a,0.f)+MOBILE_PANEL_HANDLE_LP;
    /* two states a few pixels apart would only be a nudge: then it has one */
    return compact+MOBILE_PANEL_MIN_STEP_LP>full?full:compact;
}

static int mobile_panel_compact_height(const App *a){
    return desktop_panel_notices?mobile_panel_full_height(a):mobile_panel_rest_height(a);
}

/* Where the open shade settles: compact or the whole page. */
static int mobile_panel_height(const App *a){
    return a->qs.expanded?mobile_panel_full_height(a):mobile_panel_compact_height(a);
}

static MobilePanelFrame mobile_panel_frame(const App *a){
    int compact=mobile_panel_compact_height(a),full=mobile_panel_full_height(a),rest=mobile_panel_rest_height(a);
    int bottom=CLAMP((int)lroundf(a->qs.height),0,mobile_home_height());
    float reveal=1.f;
    if(full>compact){
        float span=(float)MIN(full-compact,MOBILE_PANEL_REVEAL_LP);
        reveal=fminf(1.f,fmaxf(0.f,(a->qs.height-(float)compact)/span));
    }
    return (MobilePanelFrame){(Rect){mobile_panel_x(),0,mobile_panel_width(),bottom},MIN(0,bottom-rest),reveal,
                              rest>0?fminf(1.f,(float)bottom/(float)rest):1.f};
}

/* The content's viewport. It keeps the compact height while the sheet slides in, so nothing reflows under it. */
static Rect mobile_panel_body(const App *a){
    MobilePanelFrame frame=mobile_panel_frame(a);
    Rect column=mobile_panel_column();
    int bottom=MAX(frame.sheet.h,mobile_panel_rest_height(a));
    return (Rect){column.x,frame.origin+MOBILE_PANEL_BODY_TOP,column.w,
                  MAX(0,bottom-MOBILE_PANEL_HANDLE_LP-MOBILE_PANEL_BODY_TOP)};
}

static int mobile_panel_content_height(const App *a){
    if(desktop_panel_notices)
        return mobile_notices_list_height(mobile_panel_column().w,true)+MOBILE_NOTICE_TOOLS_LP;
    return mobile_panel_controls_height(a,mobile_panel_frame(a).reveal);
}

/* The sheet, and what the shade draws beside it (the navigation): a touch anywhere else is on the dimmed page. */
static bool mobile_panel_contains(const App *a,int x,int y){
    if(inside(mobile_panel_frame(a).sheet,x,y))return true;
    for(int n=0;n<a->button_count;n++)if(a->buttons[n].enabled&&inside(a->buttons[n].r,x,y))return true;
    return false;
}

static int mobile_panel_scroll_limit(const App *a){
    return MAX(0,mobile_panel_content_height(a)-mobile_panel_body(a).h);
}

static void mobile_panel_scroll_to(App *a,int offset){
    int scroll=CLAMP(offset,0,mobile_panel_scroll_limit(a));
    if(scroll!=mobile_panel_scroll.offset){mobile_panel_scroll.offset=scroll;a->dirty=true;}
}

static void mobile_panel_scroll_reset(void){mobile_panel_scroll.offset=0;mobile_panel_scroll.body_touch=false;}

static void mobile_panel_begin_touch(const App *a,int x,int y){
    mobile_panel_scroll.origin=mobile_panel_scroll.offset;
    mobile_panel_scroll.body_touch=mobile_panel_scroll_limit(a)>0&&inside(mobile_panel_body(a),x,y);
    mobile_panel_scroll.dragging=false;
}

static bool mobile_panel_scroll_drag(App *a,int x,int y){
    Shade *s=&a->qs;
    int distance=s->down_y-y;
    if(!mobile_panel_scroll.body_touch||s->dragging||s->slider)return false;
    if(!mobile_panel_scroll.dragging){
        int sideways=abs(x-s->down_x);
        if(sideways>QS_TAP_SLOP&&sideways>abs(distance)){
            mobile_panel_scroll.body_touch=false;
            return false;
        }
        if(abs(distance)<=QS_TAP_SLOP)return false;
        mobile_panel_scroll.dragging=true;
    }
    s->moved=true;s->press=0;a->pressed_action=0;
    mobile_panel_scroll_to(a,mobile_panel_scroll.origin+distance);
    return true;
}

static bool mobile_panel_wheel(App *a,int notches){
    if(!mobile_panel_fixed(a))return false;
    mobile_panel_scroll_to(a,mobile_panel_scroll.offset+notches*MOBILE_CONTROL_LP);
    return true;
}

static void mobile_panel_page(App *a,int direction){
    int page=MAX(MOBILE_CONTROL_LP,mobile_panel_body(a).h-MOBILE_CONTROL_LP);
    mobile_panel_scroll_to(a,mobile_panel_scroll.offset+direction*page);
}

static unsigned mobile_panel_slider_value(const App *a,int x){
    int slider=a->qs.slider>=0&&a->qs.slider<=QS_SLIDER_SEEK?a->qs.slider:0;
    int left=mobile_panel_tracks[slider].left,right=mobile_panel_tracks[slider].right;
    if(right<=left)return 0;
    return (unsigned)((CLAMP(x,left,right)-left)*100+(right-left)/2)/(unsigned)(right-left);
}

/* Where a finger let go settles the shade: a fling goes on to the next state its way, a slow release to the nearest
   one. The glide then starts at the finger's speed and eases out (its length is three times distance over speed,
   the ease-out cubic's opening slope), so the sheet carries on as if thrown. */
static void mobile_panel_release(App *a){
    Shade *s=&a->qs;
    float height=s->height,speed=a->now-s->last_at>80?0.f:s->velocity;
    float compact=(float)mobile_panel_compact_height(a),full=(float)mobile_panel_full_height(a),target;
    bool single=full<=compact;
    const float fling=.45f;
    if(speed>fling)target=single||height>=compact-8.f?full:compact;
    else if(speed<-fling)target=!single&&height>compact+40.f?compact:0.f;
    else if(height<compact*.5f)target=0.f;
    else target=single||height<(compact+full)*.5f?compact:full;
    if(!single)s->expanded=target>=full;
    qs_settle(a,target);
    float distance=fabsf(target-height);
    unsigned ms=fabsf(speed)>.25f?(unsigned)(3.f*distance/fabsf(speed)):(unsigned)(180.f+distance*.1f);
    mobile_panel_glide.ms=CLAMP(ms,140u,340u);mobile_panel_glide.at=s->settle_at;mobile_panel_glide.target=target;
}

/* How long a settle of the open shade takes: a release's glide, else by its distance (the Panel key's open from 0
   to the whole page takes about 0.3 s, to compact a little over 0.2 s). */
static unsigned mobile_panel_settle_duration(const App *a){
    if(mobile_panel_glide.ms&&mobile_panel_glide.at==a->qs.settle_at&&mobile_panel_glide.target==a->qs.target)
        return mobile_panel_glide.ms;
    float distance=fabsf(a->qs.target-a->qs.settle_from);
    return (unsigned)fminf(320.f,fmaxf(200.f,180.f+distance*.1f));
}

/* The page under the shade, taken once as it starts to come down: frosted with the effects on, as it is with them
   off (the dimming alone sets it back then). */
static void mobile_panel_capture(App *a,const uint32_t *shown){
    if(ui_effects==FX_OFF)memcpy(a->qs.backdrop,shown,(size_t)NW*NH*sizeof(uint32_t));
    else canvas_blur(a->qs.backdrop,shown);
    mobile_panel_frost_w=desktop_file_output_width;mobile_panel_frost_h=desktop_file_output_height;
}

static bool mobile_panel_touched(const App *a,Rect r,int id){
    return pressed(a,id)||(a->mouse_shown&&inside(r,a->mouse_x,a->mouse_y));
}

static Rect mobile_panel_meet(Rect r,Rect s){
    int x0=MAX(r.x,s.x),y0=MAX(r.y,s.y),x1=MIN(r.x+r.w,s.x+s.w),y1=MIN(r.y+r.h,s.y+s.h);
    return (Rect){x0,y0,MAX(0,x1-x0),MAX(0,y1-y0)};
}

/* The landscape navigation: a column of the four destinations; the Panel's key a raised lavender pill as on the
   bottom bar, each other key glowing under the finger. */
static void mobile_panel_left_nav(App *a){
    if(!mobile_panel_side()){mobile_home_nav(a);return;}
    Rect sheet=mobile_panel_frame(a).sheet;
    int left=MOBILE_PAGE_MARGIN_LP,width=MIN(152,sheet.x-left-MOBILE_GRID_GAP_LP);
    Rect bar={left,mobile_home_height()-231,width,215};
    desktop_settings_tile(a,bar,0,22,-1);
    static const int glyphs[]={ICON_HOME,ICON_LAYERS,ICON_OVERVIEW,ICON_TUNE};
    for(int n=0;n<TAB_COUNT;n++){
        Rect key={bar.x+5,bar.y+5+n*52,bar.w-10,MOBILE_CONTROL_LP};
        const char *label=desktop_tab_label(n);
        if(n==TAB_TOOLS){
            if(ui_effects==FX_OFF)veil(a,key,16,ui_theme->tile_fill[3],255u);
            else{desktop_settings_tile(a,key,0,16,-1);veil(a,key,16,ui_theme->tile_fill[3],60u);}
        }else if(mobile_panel_touched(a,key,A_TAB+n))mobile_touch_glow(a,key,16,3,pressed(a,A_TAB+n));
        icon(a,glyphs[n],key.x+10,key.y+12,MOBILE_ICON_LP,ORANGE);
        mobile_home_label(a,(Rect){key.x+42,key.y,key.w-48,key.h},MOBILE_FONT_LABEL_BOLD,1,TEXT,label,false);
        register_labeled_button(a,key,A_TAB+n,true,0,label);
    }
}

/* Settings and Close: round glass keys beside the title, as the reference's gear. */
static void mobile_panel_round(App *a,Rect r,int id,int glyph,const char *label){
    mobile_home_neutral_tile(a,r,id,r.h/2);
    icon(a,glyph,r.x+(r.w-MOBILE_ICON_LP)/2,r.y+(r.h-MOBILE_ICON_LP)/2,MOBILE_ICON_LP,ORANGE);
    register_labeled_button(a,r,id,true,0,label);
}

/* Controls | Notifications: one glass track; the shown tab is the accent's pill, the other glows under the finger. */
static void mobile_panel_tabs(App *a,Rect track){
    desktop_settings_tile(a,track,0,track.h/2,-1);
    int half=track.w/2;
    for(int n=0;n<2;n++){
        Rect tab={track.x+n*half,track.y,n?track.w-half:half,track.h};
        Rect pill={tab.x+4,tab.y+4,tab.w-8,tab.h-8};
        int id=n?D_PANEL_NOTICES:D_PANEL_CONTROLS;
        bool shown=(n==1)==desktop_panel_notices;
        const char *label=tr(n?"Notifications":"Controls");
        if(shown)gradient(a,pill,pill.h/2,ORANGE,ORANGE);
        else if(mobile_panel_touched(a,tab,id))mobile_touch_glow(a,pill,pill.h/2,3,pressed(a,id));
        mobile_home_label(a,(Rect){pill.x+6,pill.y,pill.w-12,pill.h},MOBILE_FONT_LABEL_BOLD,1,
                          shown?ON_ORANGE:TEXT,label,true);
        register_labeled_button(a,tab,id,true,0,label);
    }
}

static void mobile_panel_header(App *a,int origin){
    Rect column=mobile_panel_column();
    const int touch=MOBILE_CONTROL_LP;
    int y=origin+MOBILE_HOME_STATUS_HEIGHT;
    Rect close={column.x+column.w-touch,y+(MOBILE_PANEL_TITLE_LP-touch)/2,touch,touch};
    Rect gear={close.x-touch-8,close.y,touch,touch};
    /* the reference's large bold title; a longer (localized) one keeps every word in two lines */
    Rect title={column.x+2,y,gear.x-column.x-10,MOBILE_PANEL_TITLE_LP};
    const char *name=desktop_tab_label(TAB_TOOLS);
    if(desktop_layout(name,MOBILE_FONT_SECTION,-1,1,nx(32),false)->measured<=nx(title.w))
        mobile_home_label(a,title,MOBILE_FONT_SECTION,1,TEXT,name,false);
    else mobile_home_label(a,title,DESKTOP_FONT_TITLE,2,TEXT,name,false);
    mobile_panel_round(a,gear,A_QS_GEAR,ICON_GEAR,tr("Settings"));
    mobile_panel_round(a,close,A_NAV_BACK,ICON_CLOSE,tr("Close"));
    mobile_panel_tabs(a,(Rect){column.x,y+MOBILE_PANEL_TITLE_LP,column.w,MOBILE_CONTROL_LP});
}

/* A round toggle as the reference's coloured disc: the accent when on, a quiet glass disc when off. */
static void mobile_panel_disc(App *a,Rect disc,int glyph,int id,bool available,bool on){
    if(available&&on)gradient(a,disc,disc.h/2,ORANGE,ORANGE);
    else veil(a,disc,disc.h/2,TEXT,available?(fx_light()?22u:40u):(fx_light()?12u:22u));
    if(available&&mobile_panel_touched(a,disc,id))
        veil(a,disc,disc.h/2,0xffffffu,pressed(a,id)?(fx_light()?90u:52u):(fx_light()?56u:30u));
    int size=MOBILE_ICON_LP+2;
    icon(a,glyph,disc.x+(disc.w-size)/2,disc.y+(disc.h-size)/2,size,available&&on?ON_ORANGE:available?TEXT:MUTED);
}

/* Wi-Fi and Bluetooth: the disc switches the radio; the rest of the tile, its name and state, opens its page. A
   radio that is on takes its pastel tone. */
static void mobile_panel_radio(App *a,Rect tile,int glyph,int toggle,int details,const char *label,
                               const char *detail,bool available,bool on,int tone){
    bool lit=available&&on;
    desktop_settings_tile(a,tile,available?details:0,MOBILE_PANEL_CARD_RADIUS,lit?tone:-1);
    int pad=tile.w>=200?14:10;
    Rect disc={tile.x+pad,tile.y+(tile.h-MOBILE_PANEL_DISC_LP)/2,MOBILE_PANEL_DISC_LP,MOBILE_PANEL_DISC_LP};
    mobile_panel_disc(a,disc,glyph,toggle,available,on);
    int x=disc.x+disc.w+(pad-2),w=tile.x+tile.w-pad+4-x;
    int font=w>=150?MOBILE_FONT_TILE:MOBILE_FONT_LABEL_BOLD,step=mobile_label_step(font);
    /* a narrow tile gives its state a second line rather than cut it */
    raw_text(true);
    int lines=desktop_layout(detail,MOBILE_FONT_SECONDARY,w,2,nx(17),false)->lines;
    raw_text(false);
    if(lines>1&&step+2*17>tile.h-8)lines=1;
    int top=tile.y+(tile.h-step-17*lines)/2-1;
    mobile_home_label(a,(Rect){x,top,w,step},font,1,available?TEXT:MUTED,tr(label),false);
    raw_text(true);
    mobile_home_label(a,(Rect){x,top+step,w,17*lines},MOBILE_FONT_SECONDARY,lines,MUTED,detail,false);
    raw_text(false);
    int right=disc.x+disc.w+2;
    register_labeled_button(a,(Rect){right,tile.y,tile.x+tile.w-right,tile.h},details,available,0,tr(label));
    char name[144];
    snprintf(name,sizeof(name),"%s, %s",tr(label),available?tr(on?"On":"Off"):detail);
    register_labeled_button(a,disc,toggle,available,0,name);
}

/* Brightness and Volume: a card with the name and the reading, and a thick track along its foot. The track's
   touch band is 48 lp high and reaches 14 lp past each end, where it reads 0 and 100. */
static void mobile_panel_slider(App *a,Rect card,int glyph,int id,int slider,const char *label,
                                unsigned percent,bool available,bool outputs,bool live){
    bool down=live&&pressed(a,id);
    if(down)mobile_touch_halo(a,card,MOBILE_PANEL_CARD_RADIUS,-1,true);
    desktop_settings_tile(a,card,0,MOBILE_PANEL_CARD_RADIUS,-1);
    if(down)mobile_touch_face(a,card,MOBILE_PANEL_CARD_RADIUS,true);
    const int pad=16,touch=MOBILE_CONTROL_LP;
    int center=card.y+card.h-pad-MOBILE_PANEL_TRACK_LP/2-2;
    int head=center-MOBILE_PANEL_TRACK_LP/2-card.y-4;
    icon(a,glyph,card.x+pad,card.y+(head-MOBILE_ICON_LP)/2+2,MOBILE_ICON_LP,available?ORANGE:MUTED);
    char value[24];
    if(available)snprintf(value,sizeof(value),"%u%%",MIN(percent,100u));
    else copy(value,sizeof(value),"—");
    /* the reading is set flush with the card's right edge */
    int reading_w=MIN(64,canvas_units_ceil(desktop_single_line(value,MOBILE_FONT_BODY,-1)->measured)+2);
    Rect reading={card.x+card.w-pad-reading_w,card.y+2,reading_w,head};
    mobile_home_label(a,reading,MOBILE_FONT_BODY,1,available?TEXT:MUTED,value,false);
    int name_right=reading.x-8;
    Rect output={0};
    if(outputs){
        /* the pill fits its (localized) word where the card has room */
        int word=canvas_units_ceil(desktop_single_line(tr("Outputs"),MOBILE_FONT_SECONDARY,-1)->measured);
        int width=CLAMP(word+28,touch,MIN(140,card.w/3));
        output=(Rect){card.x+card.w-pad-52-width,card.y+(head-touch)/2+2,width,touch};
        name_right=output.x-8;
    }
    mobile_home_label(a,(Rect){card.x+pad+MOBILE_ICON_LP+10,card.y+2,name_right-(card.x+pad+MOBILE_ICON_LP+10),head},
                      MOBILE_FONT_LABEL_BOLD,1,available?TEXT:MUTED,tr(label),false);
    Rect track={card.x+pad,center-MOBILE_PANEL_TRACK_LP/2,card.w-2*pad,MOBILE_PANEL_TRACK_LP};
    flat_fill(a,track,track.h/2,fx_light()?mix_rgb(LINE,0xffffffu,40u):mix_rgb(PANEL2,TEXT,40u));
    if(available){
        int fill=track.w*(int)MIN(percent,100u)/100;
        if(fill>0)gradient(a,(Rect){track.x,track.y,MAX(fill,track.h),track.h},track.h/2,ORANGE,ORANGE);
    }
    mobile_panel_tracks[slider].left=track.x;mobile_panel_tracks[slider].right=track.x+track.w;
    if(live)register_labeled_button(a,(Rect){track.x-14,center-touch/2,track.w+28,touch},id,available,0,tr(label));
    if(outputs){
        /* a soft glass pill, glowing under the finger (registered after the track: it takes its own touches) */
        Rect pill={output.x,output.y+4,output.w,output.h-8};
        if(available&&mobile_panel_touched(a,output,A_QS_OUTPUT))
            mobile_touch_glow(a,pill,pill.h/2,-1,pressed(a,A_QS_OUTPUT));
        veil(a,pill,pill.h/2,fx_light()?0xffffffu:PANEL2,fx_light()?170u:150u);
        mobile_home_label(a,(Rect){pill.x+6,pill.y,pill.w-12,pill.h},MOBILE_FONT_SECONDARY,1,
                          available?TEXT:MUTED,tr("Outputs"),true);
        if(live)register_labeled_button(a,output,A_QS_OUTPUT,available,0,tr("Outputs"));
    }
}

/* Do not disturb, Rotation and the keyboard: square tiles, the icon over a bold name and its state; on, a tile takes
   its pastel tone and glows. */
static void mobile_panel_quick(App *a,Rect body,int y,int height){
    const int gap=MOBILE_GRID_GAP_LP;
    const struct {const char *name;int id,glyph,tone;bool available,on,has_state;} quick[]={
        {"Do not disturb",NOTICE_DND,ICON_MUTE,0,notices.ready,notices.dnd,true},
        {"Rotation",D_ROTATION,ICON_ROTATE,2,controls.rotation_available,controls.rotation_enabled,true},
        {"Keyboard",D_PANEL_KEYBOARD,ICON_KEYBOARD,5,desktop_system_keyboard_available(),false,false},
    };
    int w=(body.w-2*gap)/3;
    for(unsigned n=0;n<G_N_ELEMENTS(quick);n++){
        Rect key={body.x+(int)n*(w+gap),y,n==2?body.x+body.w-(body.x+2*(w+gap)):w,height};
        bool available=quick[n].available,on=available&&quick[n].on;
        desktop_settings_tile(a,key,available?quick[n].id:0,MOBILE_PANEL_CARD_RADIUS,on?quick[n].tone:-1);
        if(on)mobile_state_glow(a,key,MOBILE_PANEL_CARD_RADIUS,quick[n].tone);
        int size=MOBILE_ICON_LP+4,top=key.y+(height>=96?16:12);
        icon(a,quick[n].glyph,key.x+(key.w-size)/2,top,size,!available?MUTED:on?ui_theme->tile_ink[quick[n].tone]:ORANGE);
        const char *state=available?(quick[n].has_state?tr(on?"On":"Off"):NULL):tr("Unavailable");
        const char *label=tr(quick[n].name);
        int lines=desktop_layout(label,MOBILE_FONT_LABEL_BOLD,key.w-12,2,nx(19),true)->lines;
        int label_y=top+size+(height>=96?8:4);
        mobile_home_label(a,(Rect){key.x+6,label_y,key.w-12,19*lines},MOBILE_FONT_LABEL_BOLD,2,
                          available?TEXT:MUTED,label,true);
        if(state&&lines==1)
            mobile_home_label(a,(Rect){key.x+6,label_y+19,key.w-12,18},MOBILE_FONT_SECONDARY,1,MUTED,state,true);
        char name[112];
        if(state)snprintf(name,sizeof(name),"%s, %s",label,state);
        register_labeled_button(a,key,quick[n].id,available,0,state?name:label);
    }
}

/* A transport key of the player: Play is the accent's disc, the others glow under the finger. */
static void mobile_panel_transport(App *a,Rect r,int id,int glyph,const char *label){
    bool enabled=desktop_media_allowed(a,id),touched=enabled&&mobile_panel_touched(a,r,id);
    if(id==A_QS_MEDIA_PLAY){
        if(enabled)gradient(a,r,r.h/2,ORANGE,ORANGE);
        else veil(a,r,r.h/2,TEXT,24u);
        if(touched)veil(a,r,r.h/2,0xffffffu,pressed(a,id)?70u:40u);
    }else if(touched)mobile_touch_glow(a,r,r.h/2,-1,pressed(a,id));
    uint32_t ink=id==A_QS_MEDIA_PLAY&&enabled?ON_ORANGE:enabled?TEXT:MUTED;
    icon(a,glyph,r.x+(r.w-MOBILE_ICON_LP)/2,r.y+(r.h-MOBILE_ICON_LP)/2,MOBILE_ICON_LP,ink);
    register_labeled_button(a,r,id,enabled,0,label);
}

/* The expanded player's position: the time played, a track with its knob, the length. The track's touch band is
   48 lp high and reaches 14 lp past each end, as the sliders'. */
static void mobile_panel_seek(App *a,Rect band,bool live){
    const int pad=14,touch=MOBILE_CONTROL_LP;
    uint32_t position=media_card_position(a);
    char played[24],length[24];
    qs_time(played,sizeof(played),MIN(position,a->media.duration_ms));
    qs_time(length,sizeof(length),a->media.duration_ms);
    int word=canvas_units_ceil(desktop_single_line(length,MOBILE_FONT_SECONDARY,-1)->measured)+4;
    int center=band.y+band.h/2;
    raw_text(true);
    mobile_home_label(a,(Rect){band.x+pad,band.y,word,band.h},MOBILE_FONT_SECONDARY,1,MUTED,played,false);
    mobile_home_label(a,(Rect){band.x+band.w-pad-word+4,band.y,word,band.h},MOBILE_FONT_SECONDARY,1,MUTED,length,false);
    raw_text(false);
    Rect track={band.x+pad+word+10,center-3,band.w-2*(pad+word+10),6};
    bool enabled=desktop_media_allowed(a,A_QS_MEDIA_SEEK);
    flat_fill(a,track,3,fx_light()?mix_rgb(LINE,0xffffffu,40u):mix_rgb(PANEL2,TEXT,40u));
    int knob=track.x+(int)((uint64_t)MIN(position,a->media.duration_ms)*(uint64_t)track.w/a->media.duration_ms);
    if(knob>track.x)gradient(a,(Rect){track.x,track.y,MAX(knob-track.x,track.h),track.h},3,ORANGE,ORANGE);
    if(enabled){
        bool down=live&&pressed(a,A_QS_MEDIA_SEEK);
        vector_circle(a,knob,center,down?10:8,down?10:8,ORANGE);
        vector_circle(a,knob,center,down?5:4,down?5:4,ui_theme->knob);
    }
    mobile_panel_tracks[QS_SLIDER_SEEK].left=track.x;mobile_panel_tracks[QS_SLIDER_SEEK].right=track.x+track.w;
    if(live)register_labeled_button(a,(Rect){track.x-14,center-touch/2,track.w+28,touch},A_QS_MEDIA_SEEK,enabled,0,
                                    tr("Playback position"));
}

/* What plays: a cover, its title over its source, and the transport; stacked under the title where the card is
   narrow. The cover and title open the player. Expanded, the card grows by its position bar. */
static void mobile_panel_media(App *a,Rect card,int height,float reveal){
    desktop_settings_tile(a,card,0,MOBILE_PANEL_CARD_RADIUS,-1);
    Rect row={card.x,card.y,card.w,height};
    const int touch=MOBILE_CONTROL_LP,pad=14;
    bool stacked=row.w<MOBILE_PANEL_WIDE_MEDIA;
    int art_size=stacked?56:row.h-2*pad;
    Rect art={row.x+pad,row.y+(stacked?pad:(row.h-art_size)/2),art_size,art_size};
    int keys_y=stacked?row.y+row.h-pad-touch+4:row.y+(row.h-touch)/2;
    int keys_x=stacked?row.x+(row.w-3*touch-16)/2:row.x+row.w-pad+4-3*touch-16;
    Rect opener={row.x,row.y,stacked?row.w:keys_x-row.x-4,stacked?art.y+art.h+6-row.y:row.h};
    bool open=desktop_media_allowed(a,A_QS_MEDIA_OPEN);
    if(open&&mobile_panel_touched(a,opener,A_QS_MEDIA_OPEN))
        mobile_touch_face(a,(Rect){opener.x+4,opener.y+4,opener.w-8,opener.h-8},MOBILE_PANEL_CARD_RADIUS-4,
                          pressed(a,A_QS_MEDIA_OPEN));
    gradient(a,art,14,ui_theme->tile_fill[3],ui_theme->tile_fill[0]);
    int glyph=a->media.video?ICON_VIDEO:ICON_MUSIC,size=art_size/2;
    icon(a,glyph,art.x+(art.w-size)/2,art.y+(art.h-size)/2,size,ui_theme->tile_ink[3]);
    int x=art.x+art.w+12,w=opener.x+opener.w-pad-x;
    bool subtitle=a->media.subtitle[0]!=0;
    int top=art.y+(art.h-(subtitle?40:21))/2;
    raw_text(true);
    mobile_home_label(a,(Rect){x,top,w,21},MOBILE_FONT_LABEL_BOLD,1,TEXT,a->media.title,false);
    if(subtitle)mobile_home_label(a,(Rect){x,top+21,w,19},MOBILE_FONT_SECONDARY,1,MUTED,a->media.subtitle,false);
    raw_text(false);
    register_labeled_button(a,opener,A_QS_MEDIA_OPEN,open,0,a->media.title);
    static const int actions[]={A_QS_MEDIA_PREV,A_QS_MEDIA_PLAY,A_QS_MEDIA_NEXT};
    static const int icons[]={ICON_PREV,ICON_PAUSE,ICON_NEXT};
    static const char *const labels[]={"Previous","Pause","Next"};
    for(int i=0;i<3;i++)
        mobile_panel_transport(a,(Rect){keys_x+i*(touch+8),keys_y,touch,touch},actions[i],icons[i],tr(labels[i]));
    if(card.h>row.h&&reveal>0.f){
        Rect view=a->clip;
        a->clip=mobile_panel_meet(view,card);
        mobile_panel_seek(a,(Rect){card.x,row.y+row.h-8,card.w,MOBILE_PANEL_SEEK_LP},reveal>=1.f);
        a->clip=view;
    }
}

static void mobile_panel_volume(App *a,Rect card,bool live){
    mobile_panel_slider(a,card,controls.muted?ICON_MUTE:ICON_SPEAKER,A_QS_VOLUME,QS_SLIDER_VOLUME,sound_volume_label(),
                        (unsigned)a->sound_volume,a->sound_available,true,live);
}

/* The rows as the reference orders them: the radios, the quick tiles, the brightness, then (expanded) the volume,
   and the player. The landscape column is short and has one state: its sliders follow the radios, where they show
   without scrolling. */
static void mobile_panel_controls(App *a,Rect body,int offset,float reveal){
    const int gap=MOBILE_GRID_GAP_LP;
    MobilePanelSizes size=mobile_panel_sizes(body.w);
    int half=(body.w-gap)/2,y=body.y-offset;
    bool side=mobile_panel_side();
    Rect view=a->clip;
    const char *wifi=!a->wifi_available?tr(controls.android_preview?"Managed in Android":"Unavailable"):
        (a->wifi_connected&&a->wifi_ssid[0]?a->wifi_ssid:tr(a->wifi_on?"Not connected":"Off"));
    char bluetooth[128];bt_tile_status(a,bluetooth,sizeof(bluetooth));
    mobile_panel_radio(a,(Rect){body.x,y,half,size.radio},ICON_WIFI,A_QS_WIFI,A_WIFI,"Wi-Fi",
                       wifi,controls.wifi_hardware,a->wifi_on,0);
    mobile_panel_radio(a,(Rect){body.x+half+gap,y,body.w-half-gap,size.radio},ICON_BLUETOOTH,A_QS_BT,A_BLUETOOTH,
                       "Bluetooth",a->bt.available?bluetooth:tr(controls.android_preview?"Managed in Android":"Unavailable"),
                       a->bt.available&&controls.adapter[0],a->bt.powered,3);
    y+=size.radio+gap;
    if(!side){
        mobile_panel_quick(a,body,y,size.quick);
        y+=size.quick+gap;
    }
    mobile_panel_slider(a,(Rect){body.x,y,body.w,size.slider},ICON_SUN,A_QS_BRIGHTNESS,QS_SLIDER_BRIGHTNESS,
                        "Brightness",display_shown_percent(a),display_slider_ready(a),false,true);
    y+=size.slider;
    if(side){
        mobile_panel_volume(a,(Rect){body.x,y+gap,body.w,size.slider},true);
        y+=gap+size.slider+gap;
        mobile_panel_quick(a,body,y,size.quick);
        y+=size.quick;
    }else if(reveal>0.f){
        /* the volume opens out from under the brightness as the sheet is pulled past compact */
        int open=(int)lroundf(reveal*(float)(gap+size.slider));
        Rect band=reveal>=1.f?view:
            mobile_panel_meet(view,(Rect){body.x-MOBILE_PAGE_MARGIN_LP,y,body.w+2*MOBILE_PAGE_MARGIN_LP,open});
        if(band.h>0){
            a->clip=band;
            mobile_panel_volume(a,(Rect){body.x,y+open-size.slider,body.w,size.slider},reveal>=1.f);
            a->clip=view;
        }
        y+=open;
    }
    if(a->media.playing){
        int seek=mobile_panel_seekable(a)?(int)lroundf(reveal*MOBILE_PANEL_SEEK_LP):0;
        mobile_panel_media(a,(Rect){body.x,y+gap,body.w,size.media+seek},size.media,reveal);
    }
}

/* The page under the shade: its frosted picture, dimmed as the sheet comes in. */
static void mobile_panel_ground(App *a,MobilePanelFrame frame){
    int width=mobile_home_width(),height=mobile_home_height();
    bool frost=a->qs.backdrop&&mobile_panel_frost_w==desktop_file_output_width&&
               mobile_panel_frost_h==desktop_file_output_height;
    if(frost)memcpy(a->pixels,a->qs.backdrop,(size_t)NW*NH*sizeof(uint32_t));
    else backdrop_again(a,(Rect){0,0,CW,CH});
    float strength=ui_effects==FX_OFF?150.f:fx_light()?110.f:140.f;
    unsigned dim=(unsigned)lroundf(frame.shown*strength);
    /* under the portrait sheet the glass covers it: only the page below its edge is dimmed */
    Rect shade=mobile_panel_side()?(Rect){0,0,width,height}:(Rect){0,frame.sheet.h,width,height-frame.sheet.h};
    if(dim&&shade.h>0)veil(a,shade,0,BG,dim);
}

static void render_mobile_panel(App *a){
    MobilePanelFrame frame=mobile_panel_frame(a);
    mobile_panel_ground(a,frame);
    char clock[24],date[128];
    clock_text(a,clock,sizeof(clock),date,sizeof(date));
    Rect sheet=frame.sheet,body=mobile_panel_body(a);
    /* what the sheet holds slides out from under the status bar, which stays where it is over it */
    Rect content=mobile_panel_meet(sheet,(Rect){0,MOBILE_HOME_STATUS_HEIGHT,mobile_home_width(),mobile_home_height()});
    if(sheet.h>0){
        /* the sheet hangs from above the screen: its top corners are out of sight, its shadow falls below it */
        Rect material={sheet.x,-MOBILE_PANEL_RADIUS,sheet.w,sheet.h+MOBILE_PANEL_RADIUS};
        a->clip=(Rect){0,0,mobile_home_width(),MIN(mobile_home_height(),sheet.h+24)};a->clip_active=true;
        if(ui_effects==FX_OFF)flat_fill(a,material,MOBILE_PANEL_RADIUS,PANEL);
        else{
            if(!gg_mode)float_shadow(a,material,MOBILE_PANEL_RADIUS,60);
            glass_surface(a,material,MOBILE_PANEL_RADIUS,false);
        }
        a->clip=content;
        mobile_panel_header(a,frame.origin);
        a->clip_active=false;
    }
    mobile_panel_scroll_to(a,mobile_panel_scroll.offset);
    /* the cards' rounded feet and shadows reach into the handle's margin: they are not cut at the body's edge */
    Rect view=mobile_panel_meet((Rect){body.x-MOBILE_PAGE_MARGIN_LP,body.y,body.w+2*MOBILE_PAGE_MARGIN_LP,
                                       body.h+MOBILE_PANEL_HANDLE_LP-20},content);
    if(view.h>0){
        if(desktop_panel_notices){
            /* the list keeps its own clip: it is given the part of the body inside the sheet */
            mobile_notices_shade(a,body,view,mobile_panel_scroll.offset);
        }else{
            a->clip=view;a->clip_active=true;
            mobile_panel_controls(a,body,mobile_panel_scroll.offset,frame.reveal);
            if(mobile_panel_scroll_limit(a)>0)
                scroll_indicator(a,(Rect){body.x+body.w+4,body.y,3,body.h},mobile_panel_scroll.offset,
                                 mobile_panel_content_height(a),ORANGE);
            a->clip_active=false;
        }
    }
    if(sheet.h>MOBILE_PANEL_HANDLE_LP){
        /* the handle: a tap there opens or folds the compact shade, a pull moves it */
        int width=MIN(56,sheet.w/6);
        flat_fill(a,(Rect){sheet.x+(sheet.w-width)/2,sheet.y+sheet.h-15,width,5},3,MUTED);
    }
    mobile_home_status(a,clock);
    mobile_panel_left_nav(a);
}

#endif

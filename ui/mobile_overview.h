/* SPDX-License-Identifier: MIT */
#ifndef MAINLINE_MOBILE_OVERVIEW_H
#define MAINLINE_MOBILE_OVERVIEW_H

/* Windows as the Recovery's recent screens (recents_ui.h) and Android's recents (2026-12-04, the owner): the open
 * windows stand side by side as cards, the most recent in the middle and older ones to the left. A finger moves
 * them sideways, a card swiped up closes its window, a tap returns to it and Clear all closes them all. Above each
 * card are the window's icon, its title and a Close key, so every action also has a plain button for touch,
 * keyboard (Tab, Enter, Delete, Left/Right, Home/End, Escape) and the screen reader.
 * The compositor places optional live buffers over the fallback icon and description. */
enum {
    MOBILE_OVERVIEW_CLEAR = D_CLOSE + WINDOW_ACTION_CAPACITY,
    MOBILE_OVERVIEW_GAP = 24, MOBILE_OVERVIEW_HEAD = 56, MOBILE_OVERVIEW_BELOW = 20,
    MOBILE_OVERVIEW_CLOSE_DRAG = 120, MOBILE_OVERVIEW_SWIPE = 40, MOBILE_OVERVIEW_SLOP = 12,
    MOBILE_OVERVIEW_SNAP_MS = 200, MOBILE_OVERVIEW_ICON_LP = 44,
};

typedef struct {
    int count, order[WINDOW_ACTION_CAPACITY];
    int width, card_w, card_h, card_y, step;
    Rect band, clear;
} MobileOverview;

static struct {
    struct { uint32_t id; Rect box; } slots[12];
    unsigned count;
} mobile_previews;

static struct {
    int64_t scroll, scroll0;
    float snap_from, snap_speed, touch_speed;
    uint64_t snap_at, touch_at;
    uint32_t window_id;
    int x0, y0, last_x, dy, card, focused;
    bool down, dragging, sideways;
} mobile_carousel = {.card = -1, .focused = -1};

/* The overview grows out of the navigation (2026-12-04, the owner, from the phone): a swipe up from the bar or the
   bottom strip lifts the cards out of it under the finger, and on release they finish rising or sink back with
   the finger's momentum; the Windows key plays the same motion. FROM is the page under the rising cards. */
enum { MOBILE_REVEAL_MS = 260 };
static struct {
    bool active, dragging, armed;
    int from, x0, y0, last_y;
    uint64_t last_t, anim_at;
    float progress, anim_from, anim_to, anim_speed, velocity;
    unsigned duration;
} mobile_reveal = {.from = -1};

static void desktop_show(App *a,int view);
static int desktop_view_from;

static float mobile_overview_motion(uint64_t now,uint64_t start,unsigned duration,
                                    float from,float to,float speed,float *velocity){
    if(velocity)*velocity=0.f;
    if(!duration||now>=start+duration)return to;
    float t=now>start?(float)(now-start)/(float)duration:0.f;
    float rest=1.f-t,delta=to-from;
    if(velocity)*velocity=6.f*delta*t*rest/(float)duration+speed*rest*(1.f-3.f*t);
    return from+delta*t*t*(3.f-2.f*t)+speed*(float)duration*t*rest*rest;
}

static float mobile_reveal_sample(const App *a,float *velocity){
    if(!mobile_reveal.active)return 1.f;
    if(mobile_reveal.dragging)return mobile_reveal.progress;
    float value=mobile_overview_motion(a->now,mobile_reveal.anim_at,mobile_reveal.duration,
        mobile_reveal.anim_from,mobile_reveal.anim_to,mobile_reveal.anim_speed,velocity);
    return CLAMP(value,0.f,1.f);
}

static int mobile_reveal_distance(void){return MAX(160,mobile_home_height()*45/100);}

static void mobile_reveal_settle(App *a,float to,float contact_speed){
    float speed=contact_speed;
    mobile_reveal.anim_from=mobile_reveal_sample(a,&speed);
    mobile_reveal.anim_speed=CLAMP(speed,-.012f,.012f);
    mobile_reveal.duration=a->animation==ANIM_OFF?0:MOBILE_REVEAL_MS;
    mobile_reveal.anim_to=to;mobile_reveal.anim_at=a->now?a->now:1;mobile_reveal.dragging=false;
    a->dirty=true;
}

/* The overview shown at once, the page it rose from kept to draw under it while the cards are on their way. */
static void mobile_reveal_enter(App *a,int from){
    if(mobile_dock_alone)wayland_mobile_raise();  /* a swipe up from the bar under an external application */
    desktop_state.search_keyboard=false;desktop_state.edit_pins=false;desktop_state.selected_pin=0;
    desktop_view_from=from;
    desktop_state.view=2;a->home_scroll=0;a->shell.tab=desktop_selected_tab(a);a->focus=-1;a->dirty=true;
    mobile_reveal.active=true;mobile_reveal.from=from;mobile_reveal.progress=0.f;
}

/* The Windows key and the navigation's Windows route: the same rise, played. */
static bool mobile_overview_reveal_open(App *a){
    if(!desktop_mobile_session||(mobile_home_fixed(a)&&desktop_state.view==2))return false;
    if(mobile_home_fixed(a))mobile_reveal_enter(a,desktop_state.view);
    else{desktop_show(a,2);mobile_reveal.active=true;mobile_reveal.from=-1;mobile_reveal.progress=0.f;}
    mobile_reveal.anim_at=0;mobile_reveal.anim_from=mobile_reveal.anim_to=0.f;
    mobile_reveal.duration=0;
    mobile_reveal_settle(a,1.f,0.f);
    return true;
}

static bool mobile_reveal_animating(const App *a){
    (void)a;
    return mobile_reveal.active&&!mobile_reveal.dragging;
}

/* A finished motion: risen, the overview stays; sunk back, the page it rose from returns. */
static void mobile_reveal_finish(App *a){
    if(!mobile_reveal.active||mobile_reveal.dragging||a->now<mobile_reveal.anim_at+mobile_reveal.duration)return;
    mobile_reveal.active=false;
    if(mobile_reveal.anim_to<.5f&&mobile_reveal.from>=0){
        desktop_state.view=mobile_reveal.from;a->shell.tab=desktop_selected_tab(a);a->focus=-1;
    }
    a->dirty=true;
}

static void mobile_overview_summary(char *label,size_t size){
    if(!wayland_has_window_management()){
        copy(label,size,tr("Window management is unavailable in this session"));
        return;
    }
    int count=wayland_window_count();
    if(!count)copy(label,size,tr("No application windows"));
    else snprintf(label,size,tr("Windows: %d"),count);
}

static bool mobile_overview_shown(const App *a){
    return mobile_home_fixed(a)&&desktop_state.view==2;
}

/* The cards keep the screen's shape, as the windows they stand for; the middle card is about two thirds of the
   width and never taller than the room between the status row, its heading, Clear all and the navigation. */
static MobileOverview mobile_overview_layout(const App *a){
    MobileOverview o={0};
    o.count=wayland_has_window_management()?wayland_recent_windows(o.order,WINDOW_ACTION_CAPACITY):0;
    int width=mobile_home_width(),height=mobile_home_height();
    int top=MOBILE_HOME_STATUS_HEIGHT+8,bottom=mobile_home_nav_top(a)-MOBILE_GRID_GAP_LP;
    int room=bottom-top-MOBILE_OVERVIEW_HEAD-MOBILE_OVERVIEW_BELOW-MOBILE_CONTROL_LP;
    /* A short landscape gives the cards the height and sets Clear all at the top right, beside the headings. */
    bool short_view=room<140;
    if(short_view)room=bottom-top-MOBILE_OVERVIEW_HEAD-8;
    room=MAX(room,96);
    float aspect=(float)width/(float)MAX(1,height);
    int card_w=MIN(width*64/100,(int)((float)room*aspect));
    card_w=MAX(card_w,MIN(160,width-2*MOBILE_PAGE_MARGIN_LP));
    int card_h=MIN(room,(int)lroundf((float)card_w/aspect));
    o.width=width;o.card_w=card_w;o.card_h=card_h;o.step=card_w+MOBILE_OVERVIEW_GAP;
    o.card_y=top+MOBILE_OVERVIEW_HEAD+(room-card_h)/2;
    o.band=(Rect){0,o.card_y,width,card_h};
    int label=canvas_units(desktop_single_line(tr("Clear all"),MOBILE_FONT_BODY,-1)->measured);
    int clear_w=MIN(width-2*MOBILE_PAGE_MARGIN_LP,MAX(160,label+56));
    o.clear=short_view?(Rect){width-MOBILE_PAGE_MARGIN_LP-clear_w,top-4,clear_w,MOBILE_CONTROL_LP}:
                       (Rect){(width-clear_w)/2,bottom-MOBILE_CONTROL_LP,clear_w,MOBILE_CONTROL_LP};
    return o;
}

static int64_t mobile_overview_max(const MobileOverview *o){
    return o->count>1?(int64_t)(o->count-1)*o->step:0;
}

static float mobile_carousel_sample(const App *a,float *velocity){
    if(!mobile_carousel.snap_at)return (float)mobile_carousel.scroll;
    return mobile_overview_motion(a->now,mobile_carousel.snap_at,MOBILE_OVERVIEW_SNAP_MS,
        mobile_carousel.snap_from,(float)mobile_carousel.scroll,mobile_carousel.snap_speed,velocity);
}

static int64_t mobile_overview_offset(const App *a){
    return lroundf(mobile_carousel_sample(a,NULL));
}

static bool mobile_overview_animating(const App *a){
    return mobile_overview_shown(a)&&(mobile_carousel.snap_at||mobile_reveal_animating(a));
}

/* On the way up a card grows out of the navigation: at P=0 it is a third of its size, resting on the bar; at 1
   it stands where the carousel keeps it. */
static Rect mobile_reveal_rect(const App *a,const MobileOverview *o,Rect r,float p){
    if(p>=1.f)return r;
    float s=.32f+.68f*p;
    int base=mobile_home_nav_top(a)+8;
    int cx=o->width/2+(int)lroundf((float)(r.x+r.w/2-o->width/2)*s);
    int bottom=base+(int)lroundf((float)(r.y+r.h-base)*p);
    int w=(int)lroundf((float)r.w*s),h=(int)lroundf((float)r.h*s);
    return (Rect){cx-w/2,bottom-h,w,h};
}

/* The page the cards rise from, still under them, washed out as they rise; its controls are not offered. */
static void mobile_home_draw(App *a,const char *clock,const char *date);
static void mobile_apps_draw(App *a,MobileAppsLayout layout);
static void mobile_reveal_underlay(App *a,float p){
    int buttons=a->button_count,view=desktop_state.view;
    int64_t scroll=a->home_scroll,content=a->home_content;
    Rect clip=a->clip;bool clipped=a->clip_active;
    desktop_state.view=mobile_reveal.from;
    if(mobile_reveal.from==1)mobile_apps_draw(a,mobile_apps_layout(a));
    else{
        char clock[24],date[128];
        clock_text(a,clock,sizeof(clock),date,sizeof(date));
        mobile_home_draw(a,clock,date);
    }
    desktop_state.view=view;a->button_count=buttons;
    a->home_scroll=scroll;a->home_content=content;a->clip=clip;a->clip_active=clipped;
    veil(a,(Rect){0,0,mobile_home_width(),mobile_home_height()},0,BG,(unsigned)lroundf(p*205.f));
}

static Rect mobile_overview_card(const App *a,const MobileOverview *o,int slot){
    Rect r={(o->width-o->card_w)/2-slot*o->step+(int)mobile_overview_offset(a),o->card_y,o->card_w,o->card_h};
    if(slot==mobile_carousel.card&&mobile_carousel.dragging&&!mobile_carousel.sideways)r.y+=mobile_carousel.dy;
    return r;
}

static void mobile_overview_snap(App *a,const MobileOverview *o,int64_t target){
    target=CLAMP(target,0,mobile_overview_max(o));
    float speed=mobile_carousel.dragging&&mobile_carousel.sideways&&a->now-mobile_carousel.touch_at<=80?
        mobile_carousel.touch_speed:0.f;
    mobile_carousel.snap_from=mobile_carousel_sample(a,&speed);
    mobile_carousel.snap_speed=CLAMP(speed,-3.5f,3.5f);
    mobile_carousel.scroll=target;
    mobile_carousel.snap_at=a->animation==ANIM_OFF?0:a->now?a->now:1;
    a->dirty=true;
}

/* The card in the middle, and the card a keyboard focus stands on (its card or its Close key). */
static int mobile_overview_middle(const MobileOverview *o){
    int64_t at=mobile_carousel.scroll;
    return o->count?(int)CLAMP((at+o->step/2)/o->step,0,o->count-1):-1;
}

static int mobile_overview_focus_slot(const App *a){
    if(a->focus<0||a->focus>=(int)G_N_ELEMENTS(a->buttons))return -1;
    int id=a->buttons[a->focus].action;
    if(id>=D_ACTIVATE&&id<D_ACTIVATE+WINDOW_ACTION_CAPACITY)return id-D_ACTIVATE;
    if(id>=D_CLOSE&&id<D_CLOSE+WINDOW_ACTION_CAPACITY)return id-D_CLOSE;
    return -1;
}

static void mobile_overview_clear(App *a){
    MobileOverview o=mobile_overview_layout(a);
    uint32_t ids[WINDOW_ACTION_CAPACITY];
    for(int slot=0;slot<o.count;slot++)ids[slot]=wayland_window_id(o.order[slot]);
    for(int slot=0;slot<o.count;slot++)(void)wayland_window_close_id(ids[slot]);
    mobile_carousel.scroll=mobile_carousel.snap_at=0;
    a->dirty=true;
}

static void mobile_overview_identity(int index,int *glyph,int *tone,const char **detail){
    const char *app=wayland_window_app_id(index);
    static const int tones[]={0,2,3,4,1,5};
    *glyph=ICON_WINDOWS;*tone=tones[g_str_hash(app)%G_N_ELEMENTS(tones)];*detail=app;
    if(!strcmp(app,mobile_terminal_app_id)){*glyph=ICON_TERMINAL;*tone=2;*detail=tr("Current user session");}
    else if(!strcmp(app,"org.dodaskot.MainlineShell.Files")){*glyph=A_FILES;*tone=0;}
    else if(!strcmp(app,"org.dodaskot.MainlineShell.Browser")){*glyph=ICON_BROWSER;*tone=3;}
}

static void mobile_overview_preview(uint32_t id,Rect card){
    const int inset=10;
    if(!id||mobile_previews.count>=G_N_ELEMENTS(mobile_previews.slots)||
       card.w<=2*inset||card.h<=2*inset)return;
    unsigned n=mobile_previews.count++;
    mobile_previews.slots[n].id=id;
    mobile_previews.slots[n].box=(Rect){card.x+inset,card.y+inset,card.w-2*inset,card.h-2*inset};
}

static void mobile_overview_window(App *a,const MobileOverview *o,int slot,float p){
    int index=o->order[slot],glyph,tone;
    const char *title=wayland_window_title(index),*detail;
    mobile_overview_identity(index,&glyph,&tone,&detail);
    desktop_state.task_ids[slot]=wayland_window_id(index);
    Rect card=mobile_reveal_rect(a,o,mobile_overview_card(a,o,slot),p);
    Rect head={card.x,card.y-MOBILE_OVERVIEW_HEAD+2,card.w,MOBILE_CONTROL_LP};
    Rect close={head.x+head.w-MOBILE_CONTROL_LP,head.y,MOBILE_CONTROL_LP,MOBILE_CONTROL_LP};
    char focus_name[320],close_name[320];
    snprintf(focus_name,sizeof(focus_name),"%s: %s",tr("Focus"),title);
    snprintf(close_name,sizeof(close_name),"%s: %s",tr("Close"),title);
    /* A narrower canvas than the output (landscape) would cut a neighbour in the middle of the screen: there
       only whole cards are drawn; a portrait phone's neighbours peek in at the screen's edges. */
    bool visible=card.x+card.w>0&&card.x<o->width&&
                 (o->width>=desktop_file_output_width||(card.x>=0&&card.x+card.w<=o->width));
    /* a card cut by the screen's edge shows its glass only: its heading and Close key belong to a whole card */
    bool whole=card.x>=0&&card.x+card.w<=o->width,risen=p>=1.f;
    if(!risen){  /* on the way up: the glass and its icon only, nothing to press yet */
        if(visible){
            int radius=MAX(8,(int)lroundf(28.f*(.32f+.68f*p))),size=p>.6f?MOBILE_OVERVIEW_ICON_LP:32;
            desktop_settings_tile(a,card,0,radius,tone);
            if(card.h>size+16)desktop_home_card_icon(a,glyph,card.x+(card.w-size)/2,card.y+card.h*30/100-size/2,size,ORANGE);
            if(p>.45f)mobile_overview_preview(desktop_state.task_ids[slot],card);
        }
        return;
    }
    if(whole){
        desktop_home_card_icon(a,glyph,head.x+2,head.y+8,32,ORANGE);
        raw_text(true);
        mobile_home_label(a,(Rect){head.x+42,head.y,head.w-42-MOBILE_CONTROL_LP-6,head.h},MOBILE_FONT_TILE,1,TEXT,title,false);
        raw_text(false);
        mobile_home_button(a,close,D_CLOSE+slot,ICON_CLOSE,close_name,true);
    }else register_labeled_button(a,close,D_CLOSE+slot,true,0,close_name);
    if(visible){
        desktop_settings_tile(a,card,0,28,tone);
        bool held=mobile_carousel.down&&!mobile_carousel.dragging&&mobile_carousel.card==slot;
        if(held)mobile_touch_face(a,card,28,true);
        int icon_y=card.y+MAX(16,card.h*30/100-MOBILE_OVERVIEW_ICON_LP/2);
        desktop_home_card_icon(a,glyph,card.x+(card.w-MOBILE_OVERVIEW_ICON_LP)/2,icon_y,MOBILE_OVERVIEW_ICON_LP,ORANGE);
        int text_y=icon_y+MOBILE_OVERVIEW_ICON_LP+14;
        raw_text(true);
        mobile_home_label(a,(Rect){card.x+16,text_y,card.w-32,60},MOBILE_FONT_SECTION,2,TEXT,title,true);
        if(detail[0]&&strcmp(detail,title))
            mobile_home_label(a,(Rect){card.x+16,text_y+62,card.w-32,22},DESKTOP_FONT_BODY,1,MUTED,detail,true);
        raw_text(false);
        mobile_overview_preview(desktop_state.task_ids[slot],card);
    }
    register_labeled_button(a,card,D_ACTIVATE+slot,true,0,focus_name);
}

static void mobile_overview_draw(App *a){
    mobile_previews.count=0;
    if(mobile_carousel.snap_at&&a->now>=mobile_carousel.snap_at+MOBILE_OVERVIEW_SNAP_MS)
        mobile_carousel.snap_at=0;
    MobileOverview o=mobile_overview_layout(a);
    int focus_slot=mobile_overview_focus_slot(a);  /* read before this frame registers its buttons */
    float p=o.count?mobile_reveal_sample(a,NULL):1.f;
    if(mobile_reveal.active&&mobile_reveal.from>=0&&p<1.f)mobile_reveal_underlay(a,p);
    a->home_content=0;a->home_scroll=0;  /* the cards move sideways; the page does not scroll */
    int64_t most=mobile_overview_max(&o);
    if(!mobile_carousel.down&&mobile_carousel.scroll>most){mobile_carousel.scroll=most;mobile_carousel.snap_at=0;}
    if(!o.count){
        const int pad=MOBILE_PAGE_MARGIN_LP;
        char summary[192];
        mobile_overview_summary(summary,sizeof(summary));
        mobile_home_label(a,(Rect){pad,MOBILE_HOME_STATUS_HEIGHT,o.width-2*pad,42},
                          MOBILE_HOME_TITLE_FONT,1,TEXT,tr("Windows"),false);
        mobile_home_label(a,(Rect){pad,o.band.y+o.band.h/2-30,o.width-2*pad,60},MOBILE_FONT_BODY,2,MUTED,summary,true);
        mobile_carousel.focused=-1;
        return;
    }
    /* A keyboard focus brings its card to the middle. */
    if(focus_slot>=0&&focus_slot<o.count&&focus_slot!=mobile_carousel.focused&&!mobile_carousel.down)
        mobile_overview_snap(a,&o,(int64_t)focus_slot*o.step);
    mobile_carousel.focused=focus_slot;
    /* Left to right, oldest first: the reading and Tab order follow what is seen. */
    for(int slot=o.count-1;slot>=0;slot--)mobile_overview_window(a,&o,slot,p);
    if(p>=1.f)mobile_home_button(a,o.clear,MOBILE_OVERVIEW_CLEAR,0,tr("Clear all"),true);
}

/* A finger on the cards: sideways moves them, up closes the card's window, a tap returns to it. The heading,
   Close keys, Clear all and the navigation are plain buttons. */
static bool mobile_overview_pointer(App *a,bool down,int x,int y){
    if(!mobile_carousel.down&&!mobile_overview_shown(a))return false;
    MobileOverview o=mobile_overview_layout(a);
    if(down&&!a->pointer_down){
        if(!o.count||!inside(o.band,x,y))return false;
        a->pointer_down=true;a->pressed_action=0;
        mobile_carousel.down=true;mobile_carousel.dragging=false;
        mobile_carousel.x0=mobile_carousel.last_x=x;mobile_carousel.y0=y;mobile_carousel.dy=0;
        mobile_carousel.touch_at=a->now;mobile_carousel.touch_speed=0.f;
        mobile_carousel.scroll0=mobile_carousel.scroll=mobile_overview_offset(a);mobile_carousel.snap_at=0;
        mobile_carousel.card=-1;
        mobile_carousel.window_id=0;
        if(mobile_reveal_sample(a,NULL)>=1.f){
            for(int slot=0;slot<o.count;slot++){
                if(!inside(mobile_overview_card(a,&o,slot),x,y))continue;
                mobile_carousel.card=slot;
                mobile_carousel.window_id=wayland_window_id(o.order[slot]);
                break;
            }
        }
        a->dirty=true;
        return true;
    }
    if(!mobile_carousel.down)return false;
    int dx=x-mobile_carousel.x0,dy=y-mobile_carousel.y0;
    if(down){
        if(!mobile_carousel.dragging&&(abs(dx)>MOBILE_OVERVIEW_SLOP||abs(dy)>MOBILE_OVERVIEW_SLOP)){
            mobile_carousel.dragging=true;mobile_carousel.sideways=abs(dx)>=abs(dy);
        }
        if(mobile_carousel.dragging){
            if(mobile_carousel.sideways){
                if(a->now>mobile_carousel.touch_at)
                    mobile_carousel.touch_speed=(float)(x-mobile_carousel.last_x)/(float)(a->now-mobile_carousel.touch_at);
                mobile_carousel.last_x=x;mobile_carousel.touch_at=a->now;
                mobile_carousel.scroll=CLAMP(mobile_carousel.scroll0+dx,-80,mobile_overview_max(&o)+80);
            }else mobile_carousel.dy=dy<0?dy:dy/4;
            a->dirty=true;
        }
        return true;
    }
    a->pointer_down=false;mobile_carousel.down=false;
    uint32_t window=mobile_carousel.window_id;
    if(!mobile_carousel.dragging){
        if(window&&!wayland_window_activate_id(window))toast(a,"This window is no longer available");
    }else if(mobile_carousel.sideways){
        int64_t step=o.step,from=mobile_carousel.scroll0,target=(from+step/2)/step*step;
        /* a short swipe is enough, as in the Recovery's overview */
        if(dx>MOBILE_OVERVIEW_SWIPE)target=(from/step+1)*step;
        else if(dx<-MOBILE_OVERVIEW_SWIPE)target=((from+step-1)/step-1)*step;
        mobile_overview_snap(a,&o,target);
    }else if(window&&mobile_carousel.dy<-MOBILE_OVERVIEW_CLOSE_DRAG&&!wayland_window_close_id(window))
        toast(a,"This window is no longer available");
    mobile_carousel.dragging=false;mobile_carousel.dy=0;mobile_carousel.card=-1;
    mobile_carousel.window_id=0;
    a->dirty=true;
    return true;
}

/* A swipe up that starts on the navigation or the bottom strip of Home or Apps: until it moves up the bar keeps
   the touch (a tap still opens its page); once it does, the overview follows the finger. */
static bool mobile_overview_reveal_pointer(App *a,bool down,int x,int y){
    if(mobile_reveal.dragging){
        int distance=mobile_reveal_distance();
        if(down){
            uint64_t now=a->now;
            if(now>mobile_reveal.last_t)
                mobile_reveal.velocity=(float)(y-mobile_reveal.last_y)/(float)(now-mobile_reveal.last_t);
            mobile_reveal.last_y=y;mobile_reveal.last_t=now;
            mobile_reveal.progress=CLAMP((float)(mobile_reveal.y0-y)/(float)distance,0.f,1.f);
            a->dirty=true;
            return true;
        }
        a->pointer_down=false;
        /* The overview consumed the bottom gesture and its release. */
        if(a->gesture==GESTURE_BOTTOM){
            a->gesture=GESTURE_NONE;
            a->gesture_ready=a->gesture_terminal=false;
        }
        /* the finger's momentum decides: a quick flick up finishes, a quick drop down sinks back */
        float speed=a->now-mobile_reveal.last_t<=80?mobile_reveal.velocity:0.f;
        bool open=speed<-.5f||(speed<.5f&&mobile_reveal.progress>.33f);
        mobile_reveal_settle(a,open?1.f:0.f,-speed/(float)distance);
        return true;
    }
    if(down&&!a->pointer_down){
        mobile_reveal.armed=desktop_mobile_session&&mobile_home_fixed(a)&&desktop_state.view!=2&&!a->qs.visible&&
                            !mobile_reveal.active&&y>=mobile_home_nav_top(a)-4;
        if(mobile_reveal.armed){mobile_reveal.x0=x;mobile_reveal.y0=mobile_reveal.last_y=y;mobile_reveal.last_t=a->now;}
        return false;
    }
    if(!down){
        if(mobile_reveal.armed&&mobile_dock_alone&&
           mobile_reveal.y0>=mobile_home_height()-12&&abs(x-mobile_reveal.x0)<MOBILE_OVERVIEW_SLOP&&
           abs(y-mobile_reveal.y0)<MOBILE_OVERVIEW_SLOP){
            mobile_dock.reveal_until=a->now+5000;
            a->dirty=true;
        }
        mobile_reveal.armed=false;
        return false;
    }
    if(!mobile_reveal.armed||!a->pointer_down)return false;
    int rise=mobile_reveal.y0-y,aside=abs(x-mobile_reveal.x0);
    if(rise>MOBILE_OVERVIEW_SLOP&&rise>aside){
        mobile_reveal.armed=false;a->pressed_action=0;
        mobile_reveal_enter(a,desktop_state.view);
        mobile_reveal.dragging=true;mobile_reveal.velocity=0.f;
        mobile_reveal.progress=CLAMP((float)rise/(float)mobile_reveal_distance(),0.f,1.f);
        mobile_reveal.last_y=y;mobile_reveal.last_t=a->now;
        return true;
    }
    if(aside>2*MOBILE_OVERVIEW_SLOP)mobile_reveal.armed=false;
    return false;
}

static bool mobile_overview_wheel(App *a,int notches){
    if(!mobile_overview_shown(a))return false;
    MobileOverview o=mobile_overview_layout(a);
    if(o.count>1){
        int middle=mobile_overview_middle(&o);
        mobile_overview_snap(a,&o,(int64_t)CLAMP(middle+(notches>0?1:-1),0,o.count-1)*o.step);
    }
    return true;
}

/* Around a rotation or resize: the card in the middle before is the card in the middle after. */
static int mobile_overview_middle_card(const App *a){
    MobileOverview o=mobile_overview_layout(a);
    return mobile_overview_middle(&o);
}

static void mobile_overview_keep_card(App *a,int slot){
    MobileOverview o=mobile_overview_layout(a);
    mobile_carousel.snap_at=0;mobile_carousel.down=mobile_carousel.dragging=false;mobile_carousel.card=-1;
    mobile_carousel.scroll=slot>0?CLAMP((int64_t)slot*o.step,0,mobile_overview_max(&o)):0;
    a->dirty=true;
}

/* Left/Right step through the cards (older lie to the left), Home/End go to the oldest and the newest and
   Delete closes the focused or middle card's window; Tab, Enter and Escape keep the shell's routes. */
static bool mobile_overview_key(App *a,uint32_t key,bool pressed){
    if(!mobile_overview_shown(a))return false;
    if(key!=KEY_LEFT&&key!=KEY_RIGHT&&key!=KEY_HOME&&key!=KEY_END&&key!=KEY_DELETE&&
       key!=KEY_PAGEUP&&key!=KEY_PAGEDOWN)return false;
    MobileOverview o=mobile_overview_layout(a);
    if(!o.count)return key==KEY_DELETE;
    if(!pressed)return true;
    int focused=mobile_overview_focus_slot(a),slot=focused>=0?focused:mobile_overview_middle(&o);
    if(key==KEY_DELETE){action(a,D_CLOSE+slot);return true;}
    int target=key==KEY_LEFT||key==KEY_PAGEDOWN?slot+1:key==KEY_RIGHT||key==KEY_PAGEUP?slot-1:
               key==KEY_HOME?o.count-1:0;
    target=CLAMP(target,0,o.count-1);
    mobile_overview_snap(a,&o,(int64_t)target*o.step);
    for(int n=0;n<a->button_count;n++)if(a->buttons[n].action==D_ACTIVATE+target){a->focus=n;break;}
    mobile_carousel.focused=target;
    desktop_focus_visible=true;
    return true;
}

static void mobile_overview_cancel(App *a){
    mobile_reveal.armed=false;
    bool shown=mobile_overview_shown(a);
    if(!shown){
        mobile_reveal.active=mobile_reveal.dragging=false;
        mobile_carousel.snap_at=0;
    }else if(mobile_reveal.dragging)mobile_reveal_settle(a,0.f,0.f);
    if(!mobile_carousel.down)return;
    mobile_carousel.down=mobile_carousel.dragging=false;
    mobile_carousel.dy=0;mobile_carousel.card=-1;mobile_carousel.window_id=0;
    if(shown){
        MobileOverview o=mobile_overview_layout(a);
        mobile_overview_snap(a,&o,(int64_t)mobile_overview_middle(&o)*o.step);
    }
}

#endif

/* SPDX-License-Identifier: MIT */
#ifndef MAINLINE_MOBILE_PIP_H
#define MAINLINE_MOBILE_PIP_H

enum { MOBILE_PIP_MIN_W=212, MOBILE_PIP_MAX_W=360, MOBILE_PIP_PADDING=6 };

static Rect mobile_pip_workarea(const App *a){
    int margin=MOBILE_PAGE_MARGIN_LP,top=MOBILE_HOME_STATUS_HEIGHT+MOBILE_PIP_PADDING;
    int bottom=mobile_home_nav_top(a)-MOBILE_GRID_GAP_LP;
    if(a->screen==FILE_BROWSER){
        Rect files=mobile_files_viewport(a);
        bottom=MIN(bottom,files.y+files.h);
    }
    return (Rect){margin,top,mobile_home_width()-2*margin,bottom-top};
}

static bool mobile_pip_suppressed(const App *a){
    if(!desktop_mobile_session)return false;
    return (a->screen==HOME&&(desktop_state.view>1||desktop_state.edit_pins||desktop_state.search_keyboard))||
           (a->screen==FILE_BROWSER&&(desktop_files.menu!=FILE_MENU_NONE||a->fs_select||files_picking(a)))||
           ((mobile_home_fixed(a)||mobile_files_fixed(a))&&
            mobile_pip_workarea(a).h<3*MOBILE_CONTROL_LP+2*MOBILE_PIP_PADDING);
}

static bool mobile_pip_fixed(const App *a){
    return pip_shown(a)&&(mobile_home_fixed(a)||mobile_files_fixed(a));
}

static Rect mobile_pip_rect(App *a){
    MobilePipState *position=&a->mu.mobile_pip;
    Rect work=mobile_pip_workarea(a);
    int available=MIN(MOBILE_PIP_MAX_W,work.w),min=MIN(MOBILE_PIP_MIN_W,available);
    int width=CLAMP(position->width?position->width:252,min,available);
    int key=MOBILE_CONTROL_LP,pad=MOBILE_PIP_PADDING;
    int sw=a->mu.src_w>0?a->mu.src_w:16,sh=a->mu.src_h>0?a->mu.src_h:9;
    int wanted=(int)((int64_t)(width-2*pad)*sh/sw);
    int height=CLAMP(wanted+2*pad,3*key+2*pad,work.h);
    if(!position->width){
        position->width=width;
        position->right=true;
        position->y=work.y+MAX(0,work.h-height)/3;
    }
    int right=work.x+work.w-width,bottom=MAX(work.y,work.y+work.h-height);
    if(!position->active||position->screen_width!=work.w)position->x=position->right?right:work.x;
    position->screen_width=work.w;
    position->x=CLAMP(position->x,work.x,right);position->y=CLAMP(position->y,work.y,bottom);
    return (Rect){position->x,position->y,width,height};
}

static bool mobile_pip_at(App *a,int x,int y){
    return mobile_pip_fixed(a)&&inside(mobile_pip_rect(a),x,y);
}

/* The glass helper draws its registered panes after the canvas. Remove the
 * covered area from earlier panes so the Files and Home controls stay behind PiP. */
static void mobile_pip_cover_glass(Rect window){
    if(!gg_mode)return;
    const float left=(float)nx(window.x),right=(float)nx(window.x+window.w);
    const float top=(float)nx(window.y),bottom=(float)nx(window.y+window.h);
    GgPane visible[GG_PANES];
    int count=0;
    for(int n=0;n<gg_count;n++){
        const GgPane pane=gg.panes[n];
        float x0=pane.clip[0],y0=pane.clip[1],x1=pane.clip[2],y1=pane.clip[3];
        int limit=GG_PANES-9-(gg_count-n-1);
        const float shadow=44.f;
        if(right<=x0||left>=x1||bottom<=y0||top>=y1||
           right<=pane.box[0]-shadow||left>=pane.box[2]+shadow||
           bottom<=pane.box[1]-shadow||top>=pane.box[3]+shadow){
            if(count<limit)visible[count++]=pane;
            continue;
        }
        float middle_left=fmaxf(x0,left),middle_right=fminf(x1,right);
        const float pieces[][4]={
            {x0,y0,middle_left,y1},{middle_right,y0,x1,y1},
            {middle_left,y0,middle_right,fmaxf(y0,top)},
            {middle_left,fminf(y1,bottom),middle_right,y1},
        };
        for(unsigned k=0;k<G_N_ELEMENTS(pieces)&&count<limit;k++){
            if(pieces[k][2]<=pieces[k][0]||pieces[k][3]<=pieces[k][1])continue;
            visible[count]=pane;
            memcpy(visible[count++].clip,pieces[k],sizeof(pane.clip));
        }
    }
    memcpy(gg.panes,visible,(size_t)count*sizeof(visible[0]));
    gg_count=count;
}

static void render_mobile_pip(App *a){
    Rect card=mobile_pip_rect(a);
    int key=MOBILE_CONTROL_LP,pad=MOBILE_PIP_PADDING,r=card.x+card.w;
    mobile_pip_cover_glass(card);
    a->mu.mobile_pip.first_control=a->button_count;
    if(a->focus>=0&&a->focus<a->button_count){
        Rect active=a->buttons[a->focus].r;
        if(inside(card,active.x+active.w/2,active.y+active.h/2))a->focus=-1;
    }
    float_shadow(a,card,19,130);
    flat_fill(a,card,19,PANEL);
    if(gg_mode)gg_pane(a,card,19,false,0,0,0);
    else glass_surface(a,card,19,true);
    Rect video={card.x+pad,card.y+pad,card.w-2*pad,card.h-2*pad};
    mobile_media_video(a,video,false);
    Rect caption={video.x+6,video.y+6,video.w-2*key-12,32};
    veil(a,caption,12,PANEL,190);
    mobile_home_label(a,(Rect){caption.x+7,caption.y,caption.w-14,caption.h},MOBILE_FONT_BODY,1,TEXT,
                      a->mu.local.title[0]?a->mu.local.title:tr("Video"),false);
    mobile_media_button(a,(Rect){r-pad-2*key,video.y,key,key},A_PL_PIP_RETURN,ICON_EXPAND,3,
                        tr("Return to Player"),true,false,false);
    mobile_media_button(a,(Rect){r-pad-key,video.y,key,key},A_PL_CLOSE_PIP,ICON_CLOSE,5,
                        tr("Close video"),true,false,false);
    mobile_media_transport(a,(Rect){video.x,video.y+video.h-2*key,video.w,key},false,true);
    Rect seek={video.x,video.y+video.h-key,video.w-key,key};
    mobile_media_slider(a,seek,true,a->mu.local.duration_ms>0);
    mobile_media_button(a,(Rect){seek.x+seek.w,seek.y,key,key},A_PL_PIP_RESIZE,ICON_TUNE,-1,
                        tr("Resize video"),true,false,false);
    a->mu.mobile_pip.last_control=a->button_count;
}

static bool mobile_pip_action(App *a,int id){
    if(id==A_PL_PIP_RETURN){
        a->mu.pip=false;
        a->mu.tab=1;
        a->page_scroll=0;
        screen(a,PLAYER);
    }else{
        MobilePipState *position=&a->mu.mobile_pip;
        int width=mobile_pip_rect(a).w;
        int max=MIN(MOBILE_PIP_MAX_W,mobile_pip_workarea(a).w);
        position->width=width<max?max:MOBILE_PIP_MIN_W;
        a->dirty=true;
    }
    return true;
}

static bool mobile_pip_pointer(App *a,bool down,int x,int y){
    MobilePipState *position=&a->mu.mobile_pip;
    Rect card=mobile_pip_rect(a);
    if(down&&!a->pointer_down){
        if(!inside(card,x,y))return false;
        int action=0;
        for(int i=position->first_control;i<position->last_control;i++){
            const Button *button=&a->buttons[i];
            if(button->enabled&&inside(button->r,x,y))action=button->action;
        }
        position->action=action;
        position->active=true;position->moved=false;
        position->grab_x=x;position->grab_y=y;
        position->start_x=card.x;position->start_y=card.y;position->start_width=card.w;
        stop_inertia(a,"player-pip");
        a->pointer_down=true;a->pressed_action=action?action:-1;
        if(action==A_PL_SEEK){a->mu.slider_drag=2;a->mu.seek_drag_x=x;}
        a->dirty=true;return true;
    }
    if(!position->active)return false;
    int dx=x-position->grab_x,dy=y-position->grab_y,action=position->action;
    if(down){
        position->moved=position->moved||abs(dx)>4||abs(dy)>4;
        if(action==0){
            position->x=position->start_x+dx;position->y=position->start_y+dy;
        }else if(action==A_PL_PIP_RESIZE){
            Rect work=mobile_pip_workarea(a);
            int max=MIN(MOBILE_PIP_MAX_W,work.w);
            position->width=CLAMP(position->start_width+(position->right?-dx:dx),MOBILE_PIP_MIN_W,max);
            if(position->right)position->x=position->start_x+position->start_width-position->width;
        }else if(action==A_PL_SEEK)a->mu.seek_drag_x=x;
        a->dirty=true;return true;
    }
    if(action==0&&position->moved)position->right=card.x+card.w/2>=mobile_home_width()/2;
    position->active=false;
    a->pointer_down=false;a->pressed_action=0;
    a->mu.slider_drag=0;
    if(action==A_PL_SEEK||(!position->moved&&action))tap_action(a,action);
    a->dirty=true;return true;
}
#endif

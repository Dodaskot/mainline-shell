/* SPDX-License-Identifier: MIT */
#ifndef MAINLINE_MOBILE_NOTIFICATIONS_H
#define MAINLINE_MOBILE_NOTIFICATIONS_H

enum {
    MOBILE_NOTICE_ROW_LP=82, MOBILE_NOTICE_TOOLS_LP=MOBILE_CONTROL_LP+MOBILE_GRID_GAP_LP,
    MOBILE_NOTICE_HISTORY_TOP=MOBILE_HOME_STATUS_HEIGHT+MOBILE_NOTICE_TOOLS_LP,
    MOBILE_NOTICE_LINE_LP=21,
};

static bool mobile_notices_history_fixed(const App *a){
    return desktop_mobile_session&&desktop_mode&&a->screen==HOME&&desktop_state.view==4&&
        !desktop_window_page&&!a->locked&&!a->qs.visible&&!a->mu.output_sheet&&!a->bt.pairing_kind&&
        !task_shown(a)&&!w7_on()&&desktop_file_output_width>=320&&desktop_file_output_height>=320;
}

static Rect mobile_notices_history_view(const App *a){
    const int pad=MOBILE_PAGE_MARGIN_LP;
    int width=mobile_home_width()-2*pad;
    return (Rect){pad,MOBILE_NOTICE_HISTORY_TOP,width,
                  MAX(0,mobile_home_nav_top(a)-MOBILE_GRID_GAP_LP-MOBILE_NOTICE_HISTORY_TOP)};
}

static void mobile_notice_key(App *a,Rect key,int id,const char *label,int tone,bool enabled){
    desktop_settings_tile(a,key,id,14,tone);
    mobile_home_label(a,(Rect){key.x+6,key.y,key.w-12,key.h},MOBILE_FONT_BODY,
                      2,enabled?TEXT:MUTED,label,true);
    register_labeled_button(a,key,id,enabled,0,label);
}

/* In the Panel's shade the switch is a quiet card that takes its tone and glows while on, as the quick tiles. */
static void mobile_notice_dnd(App *a,Rect key,bool shade){
    const char *label=tr(notices.dnd?"Do not disturb: on":"Do not disturb: off");
    int tone=shade?(notices.dnd?2:-1):2;
    desktop_settings_tile(a,key,NOTICE_DND,shade?key.h/2:16,tone);
    if(shade&&notices.dnd)mobile_state_glow(a,key,key.h/2,tone);
    icon(a,ICON_MUTE,key.x+10,key.y+(key.h-MOBILE_ICON_LP)/2,MOBILE_ICON_LP,notices.ready?ORANGE:MUTED);
    mobile_home_label(a,(Rect){key.x+42,key.y,key.w-50,key.h},MOBILE_FONT_SECONDARY,
                      2,notices.ready?TEXT:MUTED,label,false);
    register_labeled_button(a,key,NOTICE_DND,notices.ready,0,label);
}

static DesktopText *mobile_notice_paragraph(const char *text,int width,int max_lines){
    /* Rounded pixel advances can add a line and move the action hitboxes
       when only output density changes. Keep the wrap width in Pango units. */
    return desktop_layout_with_metrics(text,MOBILE_FONT_BODY,width,max_lines,nx(MOBILE_NOTICE_LINE_LP),
                                       false,canvas_unit,true);
}

static int mobile_notice_height(const DesktopNotice *row,int width,bool expanded){
    if(!expanded)return MOBILE_NOTICE_ROW_LP;
    const int pitch=MOBILE_CONTROL_LP+8;
    int summary=mobile_notice_paragraph(row->summary,width-24,8)->lines;
    int body=row->body[0]?mobile_notice_paragraph(row->body,width-24,64)->lines:0;
    int actions=(row->action_count+2)/2;
    return MOBILE_CONTROL_LP+MOBILE_NOTICE_LINE_LP*(summary+body)+(body?8:0)+16+actions*pitch;
}

static int mobile_notice_time_width(const char *time,int width){
    DesktopText *layout=desktop_single_line(time,MOBILE_FONT_SECONDARY,-1);
    return MIN(width/2,canvas_units_ceil(layout->measured)+4);
}

static void mobile_notice_disclosure(App *a,int x,int y,bool expanded){
    int edge=y+(expanded?4:-4),center=y+(expanded?-3:3);
    line(a,x-6,edge,x,center,2,ORANGE);
    line(a,x,center,x+6,edge,2,ORANGE);
}

static void mobile_notice_item(App *a,Rect card,const DesktopNotice *row,int index,bool expanded,bool shade){
    int action=NOTICE_ROW+index;
    if(!expanded){
        desktop_settings_tile(a,card,action,16,index%3);
        icon(a,ICON_INFO,card.x+12,card.y+14,MOBILE_ICON_LP,ORANGE);
        int x=card.x+48,w=card.w-60,time=mobile_notice_time_width(row->time,w);
        mobile_home_label(a,(Rect){x,card.y+7,w-time-5,24},MOBILE_FONT_BODY,1,TEXT,row->app,false);
        mobile_home_label(a,(Rect){x+w-time,card.y+7,time,24},MOBILE_FONT_SECONDARY,1,MUTED,row->time,false);
        mobile_home_label(a,(Rect){x,card.y+33,w-(shade?24:0),22},MOBILE_FONT_BODY,1,TEXT,row->summary,false);
        if(shade)mobile_notice_disclosure(a,card.x+card.w-18,card.y+45,false);
        mobile_home_label(a,(Rect){x,card.y+55,w,20},MOBILE_FONT_SECONDARY,1,MUTED,row->body,false);
        register_button(a,card,action,true,0);
        return;
    }

    /* The expanded article is beneath its actions in the glass hierarchy. */
    if(ui_effects==FX_OFF)flat_fill(a,card,18,PANEL);
    else glass_surface(a,card,18,false);
    int x=card.x+12,w=card.w-24,y=card.y;
    int trailing=shade?24:0;
    int timestamp=mobile_notice_time_width(row->time,w-trailing);
    icon(a,ICON_INFO,x,y+12,MOBILE_ICON_LP,ORANGE);
    mobile_home_label(a,(Rect){x+34,y,w-timestamp-trailing-40,MOBILE_CONTROL_LP},MOBILE_FONT_BODY,1,TEXT,row->app,false);
    mobile_home_label(a,(Rect){x+w-timestamp-trailing,y,timestamp,MOBILE_CONTROL_LP},MOBILE_FONT_SECONDARY,1,MUTED,row->time,false);
    if(shade){
        mobile_notice_disclosure(a,card.x+card.w-18,y+MOBILE_CONTROL_LP/2,true);
        register_labeled_button(a,(Rect){card.x,y,card.w,MOBILE_CONTROL_LP},NOTICE_LIST,true,0,tr("Back"));
    }
    y+=MOBILE_CONTROL_LP;
    DesktopText *layout=mobile_notice_paragraph(row->summary,w,8);
    desktop_paint_layout(a,nx(x),nx(y),TEXT,layout);
    y+=layout->lines*MOBILE_NOTICE_LINE_LP;
    if(row->body[0]){
        y+=8;
        layout=mobile_notice_paragraph(row->body,w,64);
        desktop_paint_layout(a,nx(x),nx(y),MUTED,layout);
        y+=layout->lines*MOBILE_NOTICE_LINE_LP;
    }
    y+=8;
    int half=(w-8)/2;
    for(int i=0;i<row->action_count;i++)
        mobile_notice_key(a,(Rect){x+i%2*(half+8),y+i/2*(MOBILE_CONTROL_LP+8),half,MOBILE_CONTROL_LP},
                          NOTICE_INVOKE+i,row->actions[i],2,true);
    int i=row->action_count;
    mobile_notice_key(a,(Rect){x+i%2*(half+8),y+i/2*(MOBILE_CONTROL_LP+8),half,MOBILE_CONTROL_LP},
                      NOTICE_REMOVE,tr("Remove"),1,true);
}

static bool mobile_notices_paginated(void){return notices.total>NOTICE_PAGE_SIZE;}

static int mobile_notices_list_height(int width,bool shade){
    if(!notices.ready)return MOBILE_ROW_MIN_LP;
    DesktopNotice *detail=notice_detail();
    if(detail&&!shade)return mobile_notice_height(detail,width,true);
    int height=MOBILE_NOTICE_TOOLS_LP;
    for(int i=0;i<notices.count;i++)
        height+=mobile_notice_height(&notices.rows[i],width,detail==&notices.rows[i])+MOBILE_GRID_GAP_LP;
    if(!notices.total)height+=MOBILE_ROW_MIN_LP;
    if(mobile_notices_paginated())height+=MOBILE_CONTROL_LP;
    return height;
}

/* VISIBLE bounds what of VIEW is drawn: the part of the Panel's sheet that is in while it slides. */
static void mobile_notices_list(App *a,Rect view,Rect visible,int offset,bool shade){
    if(view.h<=0)return;
    int x0=MAX(view.x,visible.x),y0=MAX(view.y,visible.y);
    int x1=MIN(view.x+view.w,visible.x+visible.w),y1=MIN(view.y+view.h,visible.y+visible.h);
    if(x1<=x0||y1<=y0)return;
    a->clip=(Rect){x0,y0,x1-x0,y1-y0};a->clip_active=true;
    int y=view.y-offset;
    if(!notices.ready){
        mobile_home_label(a,(Rect){view.x,y,view.w,MOBILE_ROW_MIN_LP},MOBILE_FONT_SECONDARY,
                          2,MUTED,tr("Notification history requires the dedicated session service"),false);
    }else{
        DesktopNotice *detail=notice_detail();
        if(detail&&!shade){
            mobile_notice_item(a,(Rect){view.x,y,view.w,mobile_notice_height(detail,view.w,true)},
                               detail,(int)(detail-notices.rows),true,false);
        }else{
            Rect dnd={view.x,y,view.w,MOBILE_CONTROL_LP};
            if(!shade){
                dnd.w=(view.w-MOBILE_GRID_GAP_LP)*3/5;
                int next=dnd.x+dnd.w+MOBILE_GRID_GAP_LP;
                mobile_notice_key(a,(Rect){next,y,view.x+view.w-next,MOBILE_CONTROL_LP},
                                  NOTICE_CLEAR,tr("Clear history"),1,notices.total>0);
            }
            mobile_notice_dnd(a,dnd,shade);
            y+=MOBILE_NOTICE_TOOLS_LP;
            if(!notices.total)
                mobile_home_label(a,(Rect){view.x,y,view.w,MOBILE_ROW_MIN_LP},MOBILE_FONT_BODY,
                                  1,MUTED,tr("No notifications"),true);
            for(int i=0;i<notices.count;i++){
                DesktopNotice *row=&notices.rows[i];
                int height=mobile_notice_height(row,view.w,detail==row);
                if(y+height>view.y&&y<view.y+view.h)
                    mobile_notice_item(a,(Rect){view.x,y,view.w,height},row,i,detail==row,shade);
                y+=height+MOBILE_GRID_GAP_LP;
            }
            if(mobile_notices_paginated()){
                int gap=MOBILE_GRID_GAP_LP,half=(view.w-gap)/2;
                mobile_notice_key(a,(Rect){view.x,y,half,MOBILE_CONTROL_LP},
                                  NOTICE_PREVIOUS,tr("Previous"),-1,notices.page>0);
                mobile_notice_key(a,(Rect){view.x+half+gap,y,view.w-half-gap,MOBILE_CONTROL_LP},
                                  NOTICE_NEXT,tr("Next"),-1,(notices.page+1)*NOTICE_PAGE_SIZE<notices.total);
            }
        }
    }
    a->clip_active=false;
    scroll_indicator(a,(Rect){view.x+view.w+4,view.y,3,view.h},offset,
                     mobile_notices_list_height(view.w,shade),ORANGE);
}

static void mobile_notices_shade(App *a,Rect body,Rect visible,int offset){
    Rect view=body;
    view.h=MIN(MAX(0,view.h-MOBILE_NOTICE_TOOLS_LP),mobile_notices_list_height(view.w,true));
    mobile_notices_list(a,view,visible,offset,true);
    if(body.h<MOBILE_CONTROL_LP||visible.h<=0)return;
    const int gap=MOBILE_GRID_GAP_LP,half=(body.w-gap)/2;
    int y=MIN(body.y+body.h-MOBILE_CONTROL_LP,view.y+view.h+MOBILE_GRID_GAP_LP);
    a->clip=visible;a->clip_active=true;
    mobile_notice_key(a,(Rect){body.x,y,half,MOBILE_CONTROL_LP},
                      NOTICE_CLEAR,tr("Clear history"),-1,notices.ready&&notices.total>0);
    mobile_notice_key(a,(Rect){body.x+half+gap,y,body.w-half-gap,MOBILE_CONTROL_LP},
                      D_NOTIFICATIONS,tr("History"),-1,true);
    a->clip_active=false;
}

static void render_mobile_notices_history(App *a){
    Rect view=mobile_notices_history_view(a);
    char clock[24],date[128];
    clock_text(a,clock,sizeof(clock),date,sizeof(date));
    mobile_home_status(a,clock);
    bool detail=notice_detail()!=NULL;
    Rect head={view.x,MOBILE_HOME_STATUS_HEIGHT,view.w,MOBILE_CONTROL_LP};
    glass_surface(a,head,17,false);
    mobile_home_button(a,(Rect){head.x,head.y,MOBILE_CONTROL_LP,head.h},
                       detail?NOTICE_LIST:D_HOME,ICON_BACK,tr(detail?"History":"Back"),true);
    mobile_home_label(a,(Rect){head.x+MOBILE_CONTROL_LP+6,head.y,head.w-2*MOBILE_CONTROL_LP-12,head.h},
                      MOBILE_FONT_BODY,1,TEXT,tr(detail?"Notification":"Notifications"),false);
    mobile_home_button(a,(Rect){head.x+head.w-MOBILE_CONTROL_LP,head.y,MOBILE_CONTROL_LP,head.h},
                       D_SETTINGS,ICON_TUNE,tr("Settings"),true);
    a->home_content=mobile_notices_list_height(view.w,false);
    a->home_scroll=MIN(a->home_scroll,home_max_scroll(a));
    mobile_notices_list(a,view,view,(int)a->home_scroll,false);
    mobile_home_nav(a);
}

#endif

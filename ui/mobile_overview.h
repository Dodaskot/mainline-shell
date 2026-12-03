/* SPDX-License-Identifier: MIT */
#ifndef MAINLINE_MOBILE_OVERVIEW_H
#define MAINLINE_MOBILE_OVERVIEW_H

enum {
    MOBILE_OVERVIEW_MIN_CARD = 288,
    MOBILE_OVERVIEW_CARD_PAD = 12,
    MOBILE_OVERVIEW_ACTION_GAP = 8,
    MOBILE_OVERVIEW_INLINE_HEIGHT = 96,
    MOBILE_OVERVIEW_STACKED_HEIGHT = 140,
    MOBILE_OVERVIEW_INLINE_LABEL_WIDTH = 208,
};

typedef struct {
    int columns, width, height, step, action_width;
    bool inline_actions;
} MobileOverviewGrid;

static MobileOverviewGrid mobile_overview_grid(void){
    const int gap=MOBILE_GRID_GAP_LP;
    int available=mobile_home_width()-2*MOBILE_PAGE_MARGIN_LP;
    int columns=available>=2*MOBILE_OVERVIEW_MIN_CARD+gap?2:1;
    int width=(available-gap*(columns-1))/columns;
    int focus=desktop_single_line(tr("Focus"),MOBILE_FONT_SECONDARY,-1)->measured;
    int close=desktop_single_line(tr("Close"),MOBILE_FONT_SECONDARY,-1)->measured;
    int action_width=MAX(76,40+(MAX(focus,close)*2+2)/3);
    bool inline_actions=width>=2*MOBILE_OVERVIEW_CARD_PAD+2*action_width+
                               MOBILE_OVERVIEW_ACTION_GAP+MOBILE_OVERVIEW_INLINE_LABEL_WIDTH;
    int height=inline_actions?MOBILE_OVERVIEW_INLINE_HEIGHT:MOBILE_OVERVIEW_STACKED_HEIGHT;
    return (MobileOverviewGrid){columns,width,height,height+gap,action_width,inline_actions};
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

static void mobile_overview_action(App *a,Rect r,int action,bool close,const char *title){
    const char *verb=tr(close?"Close":"Focus");
    /* The card provides live GPU optics. Keep the smaller, raised control in
       the foreground so the card and the button do not share an inlay mask. */
    bool gpu=gg_mode;
    gg_mode=false;
    mobile_home_neutral_tile(a,r,action,17);
    gg_mode=gpu;
    int size=MOBILE_ICON_LP,x=r.x+8,y=r.y+(r.h-size)/2;
    uint32_t c=ORANGE;
    if(close)icon(a,ICON_CLOSE,x,y,size,c);
    else{
        ICON_PATH(7,18,7,7,18,7);
        ICON_PATH(30,7,41,7,41,18);
        ICON_PATH(41,30,41,41,30,41);
        ICON_PATH(18,41,7,41,7,30);
    }
    mobile_home_label(a,(Rect){r.x+34,r.y,r.w-40,r.h},MOBILE_FONT_SECONDARY,1,TEXT,verb,false);
    /* A clipped row can remain visible during a scroll, but only expose its
       actions once the complete touch target fits inside the viewport. */
    if(r.y<a->clip.y||r.y+r.h>a->clip.y+a->clip.h)return;
    char name[320];
    snprintf(name,sizeof(name),"%s: %s",verb,title);
    register_labeled_button(a,r,action,true,0,name);
}

static void mobile_overview_card(App *a,Rect card,MobileOverviewGrid grid,int index){
    const int pad=MOBILE_OVERVIEW_CARD_PAD,gap=MOBILE_OVERVIEW_ACTION_GAP,key=MOBILE_CONTROL_LP;
    const char *app=wayland_window_app_id(index),*title=wayland_window_title(index),*detail=app;
    int glyph=ICON_WINDOWS;
    static const int tones[]={0,2,3};
    int tone=tones[g_str_hash(app)%G_N_ELEMENTS(tones)];
    if(!strcmp(app,mobile_terminal_app_id)){
        glyph=ICON_TERMINAL;tone=3;
        detail=tr("Current user session");
    }else if(!strcmp(app,"org.dodaskot.MainlineShell.Files")){
        glyph=A_FILES;tone=0;
    }else if(!strcmp(app,"org.dodaskot.MainlineShell.Browser")){
        glyph=ICON_BROWSER;tone=2;
    }
    desktop_settings_tile(a,card,0,20,tone);
    int right=card.x+card.w-pad,left=right-2*grid.action_width-gap;
    int row_y=grid.inline_actions?card.y+(card.h-key)/2:card.y+card.h-key-pad;
    int title_height=grid.inline_actions?24:42;
    int name_y=grid.inline_actions?card.y+(card.h-49)/2:card.y+7;
    int name_x=card.x+pad+40,name_right=grid.inline_actions?left-gap:right;
    desktop_home_card_icon(a,glyph,card.x+pad,name_y+9,MOBILE_ICON_LP,ORANGE);
    mobile_home_label(a,(Rect){name_x,name_y,name_right-name_x,title_height},MOBILE_FONT_BODY,
                      grid.inline_actions?1:2,TEXT,title,false);
    if(detail[0]&&strcmp(detail,title))
        mobile_home_label(a,(Rect){name_x,name_y+title_height,name_right-name_x,22},
                          MOBILE_FONT_SECONDARY,1,MUTED,detail,false);

    desktop_state.task_ids[index]=wayland_window_id(index);
    mobile_overview_action(a,(Rect){left,row_y,grid.action_width,key},D_ACTIVATE+index,false,title);
    mobile_overview_action(a,(Rect){right-grid.action_width,row_y,grid.action_width,key},D_CLOSE+index,true,title);
}

static void mobile_overview_draw(App *a){
    const int pad=MOBILE_PAGE_MARGIN_LP,gap=MOBILE_GRID_GAP_LP;
    Rect view=mobile_home_viewport(a);
    mobile_home_label(a,(Rect){pad,MOBILE_HOME_STATUS_HEIGHT,view.w-2*pad,42},
                      MOBILE_HOME_TITLE_FONT,1,TEXT,tr("Windows"),false);
    char summary[192];
    mobile_overview_summary(summary,sizeof(summary));
    mobile_home_label(a,(Rect){pad,MOBILE_HOME_STATUS_HEIGHT+42,view.w-2*pad,30},
                      MOBILE_FONT_SECONDARY,2,MUTED,summary,false);

    MobileOverviewGrid grid=mobile_overview_grid();
    int count=wayland_has_window_management()?wayland_window_count():0;
    int rows=(count+grid.columns-1)/grid.columns;
    a->home_content=rows?rows*grid.step-gap:0;
    a->home_scroll=MIN(a->home_scroll,home_max_scroll(a));

    a->clip_active=true;
    a->clip=view;
    int first=(int)(a->home_scroll/grid.step)*grid.columns;
    for(int index=first;index<count;++index){
        int y=view.y+(index/grid.columns)*grid.step-(int)a->home_scroll;
        if(y>=view.y+view.h)break;
        int x=pad+(index%grid.columns)*(grid.width+gap);
        mobile_overview_card(a,(Rect){x,y,grid.width,grid.height},grid,index);
    }
    a->clip_active=false;
    scroll_indicator(a,(Rect){view.w-8,view.y+4,3,MAX(0,view.h-8)},
                     a->home_scroll,a->home_content,ORANGE);
}

#endif

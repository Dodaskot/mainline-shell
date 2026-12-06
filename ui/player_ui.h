/* SPDX-License-Identifier: MIT — the media player's page, its window over the interface and its full screen
 * (2026-11-22, the owner; the pictures of the request are the reference: "Aurora · music", "Daylight ·
 * music", "Aurora · video over a task"). The queue is the interface's own: files of Files go into it
 * (their page offers Play and Add to the queue), and the player plays one at a time. */
#ifndef A22X_PLAYER_UI_H
#define A22X_PLAYER_UI_H

#define PLAYER_TOP 274
#define PIP_HEAD 64
#define PIP_FOOT 132
#define PIP_GRIP 56   /* the corner a finger grows the window from */
#define PIP_MIN_W 300

static bool player_item_shown(const App*a,int n){return n>=0&&n<a->mu.count&&a->mu.queue[n].video==(a->mu.tab==1);}
static int player_shown_count(const App*a){int c=0;for(int n=0;n<a->mu.count;n++)c+=player_item_shown(a,n);return c;}
static void player_time(char*out,size_t size,uint32_t ms){unsigned int s=ms/1000u;if(s>=3600)snprintf(out,size,"%u:%02u:%02u",s/3600,s/60%60,s%60);else snprintf(out,size,"%u:%02u",s/60,s%60);}
static const char*player_output_label(const App*a){
    if(a->mu.output_name[0])return a->mu.output_name;
#ifdef MAINLINE_SHELL
    if(desktop_mode)return tr("Default output");
#endif
    return tr("Phone speaker");
}

/* The picture the player sent, at native pixels, with its top left at layout point (x,y), clipped to CLIP. */
static bool player_blit(App*a,int x,int y,int w,int h,Rect clip){
    if(!a->mu.shm||!a->mu.frame_seq)return false;
    const uint32_t*head=(const uint32_t*)a->mu.shm;uint32_t fw=head[1],fh=head[2],stride=head[3];
    if(!fw||!fh||fw>(uint32_t)NW||fh>(uint32_t)NATIVE_HEIGHT||stride<fw*4u)return false;
    int dw=(int)fw,dh=(int)fh;
#ifdef MAINLINE_SHELL
    /* A paused decoder may still hold the previous viewport-sized frame. */
    if(desktop_media_fixed(a)||mobile_player_fixed(a)||mobile_pip_fixed(a)){
        const int room_w=nx(w),room_h=nx(h);
        if((int64_t)room_w*fh<=(int64_t)room_h*fw){
            dw=room_w;dh=(int)((int64_t)room_w*fh/fw);
        }else{
            dh=room_h;dw=(int)((int64_t)room_h*fw/fh);
        }
    }
#endif
    if(dw<=0||dh<=0||dw>NW)return false;
    int ox=nx(x)+(nx(w)-dw)/2,oy=nx(y)+(nx(h)-dh)/2;
    int cx0=nx(clip.x),cy0=nx(clip.y),cx1=nx(clip.x+clip.w),cy1=nx(clip.y+clip.h);if(cx0<0)cx0=0;if(cy0<0)cy0=0;if(cx1>NW)cx1=NW;if(cy1>NH)cy1=NH;
    const uint8_t*pixels=a->mu.shm+16;
    int x0=MAX(ox,cx0),x1=MIN(ox+dw,cx1);
    if(x1<=x0)return false;
    int mapping[NW];
    if(dw!=(int)fw)for(int col=x0;col<x1;col++)mapping[col-x0]=(int)((int64_t)(col-ox)*fw/dw);
    for(int py=MAX(oy,cy0);py<MIN(oy+dh,cy1);py++){
        size_t row=(size_t)((int64_t)(py-oy)*fh/dh);
        const uint8_t *source=pixels+row*stride;
        uint32_t *target=&a->pixels[(size_t)py*NW+(size_t)x0];
        if(dw==(int)fw)memcpy(target,source+(size_t)(x0-ox)*4u,(size_t)(x1-x0)*4u);
        else for(int col=0;col<x1-x0;col++)memcpy(&target[col],source+(size_t)mapping[col]*4u,4u);
    }
    return true;
}
/* The size a picture fits into W x H (layout points), as native pixels, keeping its shape. */
static void player_fit(const App*a,int w,int h,int*fw,int*fh){
    int sw=a->mu.src_w>0?a->mu.src_w:16,sh=a->mu.src_h>0?a->mu.src_h:9,nw=nx(w),nh=nx(h);
    if((long)nw*sh<=(long)nh*sw){*fw=nw;*fh=(int)((long)nw*sh/sw);}else{*fh=nh;*fw=(int)((long)nh*sw/sh);}
    *fw&=~1;*fh&=~1;
}
static void player_controls(App*a,int y,int size,bool small){
    const MediaCard*m=&a->mu.local;int gap=small?120:136,c=360;
    if(!small){surface(a,(Rect){c-2*gap-38,y+(size-76)/2,76,76},24,chosen_fill(a->mu.shuffle,PANEL2),A_PL_SHUFFLE);icon(a,ICON_SHUFFLE,c-2*gap-20,y+(size-76)/2+18,40,on_chosen(a->mu.shuffle,a->mu.shuffle?ORANGE:TEXT));register_button(a,(Rect){c-2*gap-44,y,88,size},A_PL_SHUFFLE,true,0);}
    surface(a,(Rect){c-gap-38,y+(size-76)/2,76,76},24,PANEL2,A_PL_PREV);icon(a,ICON_PREV,c-gap-20,y+(size-76)/2+18,40,TEXT);register_button(a,(Rect){c-gap-44,y,88,size},A_PL_PREV,true,0);
    if(fx_aero()&&fx_light()){bool down=pressed(a,A_PL_PLAY);
        /* Windows Media Player's round Play, a sphere of blue glass */
        aero_sphere(a,c,y+size/2,size/2,m->playing?ICON_PAUSE:ICON_PLAY,size/2,down?0x7cc0ffu:0x4f9ee8u,down?0x1258b8u:0x0e4a9cu,0x8fd0ffu,down?140u:70u);}
    else{gradient(a,(Rect){c-size/2,y,size,size},size/2,ORANGE,ORANGE);if(pressed(a,A_PL_PLAY))veil(a,(Rect){c-size/2,y,size,size},size/2,0xffffffu,30);
    icon(a,m->playing?ICON_PAUSE:ICON_PLAY,c-size/4,y+size/4,size/2,ON_ORANGE);}register_button(a,(Rect){c-size/2,y,size,size},A_PL_PLAY,a->mu.count>0,0);
    surface(a,(Rect){c+gap-38,y+(size-76)/2,76,76},24,PANEL2,A_PL_NEXT);icon(a,ICON_NEXT,c+gap-20,y+(size-76)/2+18,40,TEXT);register_button(a,(Rect){c+gap-44,y,88,size},A_PL_NEXT,true,0);
    if(!small){surface(a,(Rect){c+2*gap-38,y+(size-76)/2,76,76},24,chosen_fill(a->mu.repeat,PANEL2),A_PL_REPEAT);icon(a,ICON_REPEAT,c+2*gap-20,y+(size-76)/2+18,40,on_chosen(a->mu.repeat,a->mu.repeat?ORANGE:TEXT));register_button(a,(Rect){c+2*gap-44,y,88,size},A_PL_REPEAT,true,0);}
}
static void player_seekbar(App*a,int x0,int x1,int y,uint32_t color_text){
    uint32_t position=media_position_of(a,&a->mu.local),duration=a->mu.local.duration_ms;
    /* a finger dragging the Player page's bar: where it would go (the file seeks when the finger lifts) */
    if(a->mu.slider_drag==2&&duration&&x0==a->mu.seek_x0&&x1==a->mu.seek_x1){int fx=a->mu.seek_drag_x<x0?x0:(a->mu.seek_drag_x>x1?x1:a->mu.seek_drag_x);position=(uint32_t)((uint64_t)duration*(uint64_t)(fx-x0)/(uint64_t)(x1-x0));}char left[24],right[24];player_time(left,sizeof(left),position);player_time(right,sizeof(right),duration);
    rounded(a,(Rect){x0,y,x1-x0,10},5,PANEL2);
    int k=duration?x0+(int)((uint64_t)position*(uint64_t)(x1-x0)/duration):x0;if(k>x1)k=x1;
    if(duration){rounded(a,(Rect){x0,y,k-x0,10},5,ORANGE);vector_circle(a,k,y+5,14,14,ORANGE);}
    text(a,x0,y+24,0,color_text,left);text(a,x1-text_width(right,0),y+24,0,color_text,right);
    register_button(a,(Rect){x0-16,y-30,x1-x0+32,70},A_PL_SEEK,duration>0,0);a->mu.seek_x0=x0;a->mu.seek_x1=x1;
}
static void render_player_outputs(App*a);
/* The player stands still (2026-11-28, the owner: «the music player must not scroll»: a finger on the page took the
   cover and the buttons away with the queue). Only the list under the player scrolls, in its own part of the page:
   from TOP down to the bars. */
static void player_list_begin(App*a,int top){
    /* the queue reaches down to the gesture handle, as Files' list (#8, 2026-11-30: an empty band under it) */
    int bottom=shell_bottom(a)+(foot_drop(a)>42?foot_drop(a)-42:0);a->mu.list_top=top;a->mu.list_h=bottom-top>60?bottom-top:60;
    a->clip_active=true;a->clip=(Rect){28,top,664,a->mu.list_h};
}
/* ROWS: the height of all the list holds. */
static void player_list_end(App*a,int rows){
    a->page_content=rows;a->clip_active=false;
    if(a->page_scroll>page_max_scroll(a)){a->page_scroll=page_max_scroll(a);a->dirty=true;}
    scroll_indicator(a,(Rect){698,a->mu.list_top,5,a->mu.list_h},a->page_scroll,a->page_content,ORANGE);
}
/* How tall the player's picture may be: MOST when the page has room, less when the list under it (HEAD its heading,
   ROWS the rows that must stay in sight) and what stands around the picture (FIXED) need it, never under LEAST. */
static int player_art(const App*a,int y,int fixed,int head,int rows,int most,int least){
    int room=shell_bottom(a)-y-fixed-20-head-rows;return room>most?most:(room<least?least:room);
}
#ifdef MAINLINE_SHELL
enum { MEDIA_PANEL_Y = 900, MEDIA_PANEL_HEIGHT = 576, MEDIA_CONTENT_Y = 108 };

typedef struct {
    int caption_width, primary_width, primary_bottom;
    int side_width, side_top, side_height;
    bool columns, queue_page;
} DesktopMedia;

static bool desktop_player_queue_open;
static Rect desktop_media_pixels;
static void render_desktop_player_photos(App *a, DesktopMedia layout);

static bool desktop_media_fixed(const App *a){
    if(!desktop_own_glass_frame||!desktop_window_page||a->locked||a->qs.visible||fx_aero())return false;
    bool media_page=desktop_files_own_frame||!strcmp(desktop_window_page,"player");
    return desktop_file_output_width>=180&&desktop_file_output_height>=160&&
        media_page&&(a->screen==PLAYER||a->screen==PHOTO_VIEW);
}

static bool desktop_player_view(const App *a){
    return a->screen==PLAYER&&desktop_media_fixed(a)&&!a->mu.output_sheet&&!a->mu.device_sheet;
}

static DesktopMedia desktop_media_layout(const App *a){
    const int width=desktop_file_output_width,height=desktop_file_output_height;
    bool viewer=a->screen==PHOTO_VIEW;
    bool columns=width>=(viewer?680:624);
    bool queue_page=!viewer&&!columns&&desktop_player_queue_open;
    int side_width=columns?CLAMP(width/3,viewer?220:216,viewer?280:312):0;
    int main_width=MIN(CW,width-(columns?side_width+DESKTOP_GRID_GAP_LP:0));
    int split_top=viewer?64:MEDIA_CONTENT_Y;
    return (DesktopMedia){
        .caption_width=MIN(CW,width), .primary_width=main_width,
        .primary_bottom=queue_page?MEDIA_CONTENT_Y:MIN(height,MEDIA_PANEL_Y-12),
        .side_width=queue_page?main_width:side_width,
        .side_top=split_top, .side_height=CLAMP(height-split_top,0,MEDIA_PANEL_HEIGHT),
        .columns=columns,.queue_page=queue_page,
    };
}

static int desktop_media_caption_controls(DesktopMedia layout){
    return layout.caption_width-DESKTOP_CONTENT_MARGIN_LP-3*DESKTOP_CONTROL_LP-8;
}

static Rect desktop_player_queue_view(const App *a){
    DesktopMedia layout=desktop_media_layout(a);
    if(!layout.columns&&!layout.queue_page)
        return (Rect){12,MEDIA_CONTENT_Y,layout.primary_width-24,MAX(0,layout.primary_bottom-MEDIA_CONTENT_Y-12)};
    int top=MEDIA_PANEL_Y+56;
    return (Rect){12,top,MAX(0,layout.side_width-24),MAX(0,layout.side_height-68)};
}

static void desktop_media_icon(App *a,int glyph,int x,int y,int size,uint32_t ink){
    if(!desktop_fixed_queue_symbol(a,glyph,x,y,size,ink))icon(a,glyph,x,y,size,ink);
}

static void desktop_media_button(App *a, Rect box, int action, int glyph, int tone,
                                 const char *label, bool enabled, bool selected, bool show_label){
    desktop_settings_tile(a,box,action,selected?16:12,tone);
    if(selected)veil(a,box,12,ORANGE,28u);
    if(glyph){
        int x=show_label?box.x+10:box.x+(box.w-22)/2;
        desktop_media_icon(a,glyph,x,box.y+(box.h-22)/2,22,enabled?ORANGE:MUTED);
    }
    if(show_label){
        int inset=glyph?42:10;
        desktop_settings_label(a,(Rect){box.x+inset,box.y,box.w-inset-6,box.h},
                               DESKTOP_FONT_BODY,1,enabled?TEXT:MUTED,label);
    }
    register_labeled_button(a,box,action,enabled,0,label);
}

/* The width a labelled media button needs for its icon and LABEL in the body font, in layout points. */
static int desktop_media_label_width(const char *label){
    const double layout_scale=1.5;
    DesktopText *layout=desktop_layout_scaled(label,DESKTOP_FONT_BODY,-1,1,27,false,layout_scale);
    return 42+(int)lround(layout->measured/layout_scale)+14;
}

static void desktop_media_track(App *a, Rect row, bool seek, bool enabled){
    const int action=seek?A_PL_SEEK:A_PL_VOLUME;
    int x0=row.x+(seek?49:38),x1=row.x+row.w-(seek?49:39),y=row.y+row.h/2;
    if(x1<=x0)return;
    int value=CLAMP(a->mu.volume,0,100),maximum=100;
    char first[24],last[24];
    if(seek){
        maximum=(int)MIN(a->mu.local.duration_ms,(uint32_t)INT_MAX);
        value=(int)MIN(media_position_of(a,&a->mu.local),(uint32_t)maximum);
        if(a->mu.slider_drag==2)
            value=(int)((int64_t)CLAMP(a->mu.seek_drag_x-x0,0,x1-x0)*maximum/(x1-x0));
        player_time(first,sizeof(first),(uint32_t)value);
        player_time(last,sizeof(last),a->mu.local.duration_ms);
        desktop_settings_label(a,(Rect){row.x,row.y,49,row.h},DESKTOP_FONT_SECONDARY,1,MUTED,first);
        a->mu.seek_x0=x0;a->mu.seek_x1=x1;
    }else{
        desktop_media_icon(a,value?ICON_SPEAKER:ICON_MUTE,row.x+8,y-11,22,ORANGE);
        snprintf(last,sizeof(last),"%d%%",value);
        a->mu.drag_dy=x0;a->mu.drag_dx=x1;
    }
    desktop_settings_label(a,(Rect){x1+8,row.y,row.x+row.w-x1-8,row.h},DESKTOP_FONT_SECONDARY,1,MUTED,last);
    int fill=maximum?(int)((int64_t)CLAMP(value,0,maximum)*(x1-x0)/maximum):0;
    rounded(a,(Rect){x0,y-3,x1-x0,6},3,LINE);
    if(fill)rounded(a,(Rect){x0,y-3,fill,6},3,ORANGE);
    if(enabled&&maximum){
        vector_circle(a,x0+fill,y,9,9,ORANGE);
        vector_circle(a,x0+fill,y,7,7,0xfaf8ffu);
    }
    Rect target={x0-9,row.y,x1-x0+18,row.h};
    int *zone=seek?a->mu.seek_zone:a->mu.vol_zone;
    zone[0]=target.x;zone[1]=target.y;zone[2]=target.w;zone[3]=target.h;
    register_labeled_button(a,target,action,enabled&&maximum,0,tr(seek?"Playback position":"Player volume"));
}

#define DESKTOP_PLAYER_TRANSPORT_LARGE_H 48
#define DESKTOP_PLAYER_TRANSPORT_LARGE_W 344
static void desktop_player_transport(App *a, Rect row, bool current){
    static const int actions[]={A_PL_SHUFFLE,A_PL_PREV,A_PL_PLAY,A_PL_NEXT,A_PL_REPEAT};
    const int icons[]={ICON_SHUFFLE,ICON_PREV,a->mu.local.playing?ICON_PAUSE:ICON_PLAY,ICON_NEXT,ICON_REPEAT};
    const char *labels[]={"Shuffle","Previous",a->mu.local.playing?"Pause":"Play","Next","Repeat"};
    const int tones[]={0,3,2,3,4};
    if(row.h>=DESKTOP_PLAYER_TRANSPORT_LARGE_H){
        /* A wide window: the approved player's row of 48 point pills, Play the widest in the middle. */
        int x=row.x+(row.w-(4*56+72+4*12))/2;
        for(int n=0;n<5;n++){
            int w=n==2?72:56;
            bool enabled=current||n==0||n==4;
            bool selected=n==0?a->mu.shuffle:n==4?a->mu.repeat:n==2&&a->mu.local.playing;
            desktop_media_button(a,(Rect){x,row.y,w,row.h},actions[n],icons[n],tones[n],tr(labels[n]),enabled,selected,false);
            x+=w+12;
        }
        return;
    }
    int pitch=row.w>=232?48:44;
    int columns=MAX(1,MIN(5,(row.w+pitch-40)/pitch));
    for(int n=0;n<5;n++){
        int group=n/columns, count=MIN(columns,5-group*columns);
        int first=row.x+MAX(0,(row.w-((count-1)*pitch+40))/2);
        bool enabled=current||n==0||n==4;
        bool selected=n==0?a->mu.shuffle:n==4?a->mu.repeat:n==2&&a->mu.local.playing;
        Rect control={first+(n%columns)*pitch,row.y+group*44,40,40};
        desktop_media_button(a,control,actions[n],icons[n],tones[n],tr(labels[n]),enabled,selected,false);
    }
}

static void desktop_player_queue(App *a, DesktopMedia layout){
    bool photos=a->mu.tab==2;
    const int shown=photos?a->ph.queue_count:player_shown_count(a);
    Rect panel={0,MEDIA_PANEL_Y,layout.side_width,layout.side_height};
    if(panel.h<48||panel.w<80)return;
    rounded(a,(Rect){4,panel.y+1,panel.w-8,panel.h-4},16,PANEL);
    char heading[80];
    snprintf(heading,sizeof(heading),T("Queue (%d)"),shown);
    /* Add files keeps its whole label; the heading takes what is left (the queue count stays short). */
    const char *add_label=tr("Add files");
    int add_w=CLAMP(desktop_media_label_width(add_label),104,MAX(104,panel.w-24-72));
    desktop_settings_label(a,(Rect){12,panel.y+8,panel.w-add_w-36,40},DESKTOP_FONT_TITLE,1,TEXT,heading);
    Rect add={panel.w-12-add_w,panel.y+8,add_w,40};
    desktop_media_button(a,add,A_PL_ADD,A_FILES,1,add_label,true,false,true);
    Rect list=desktop_player_queue_view(a);
    a->mu.list_top=list.y;a->mu.list_h=list.h;
    const int row_height=40,gap=6;
    a->page_content=shown?shown*(row_height+gap)-gap:0;
    if(a->page_scroll>page_max_scroll(a))a->page_scroll=page_max_scroll(a);
    if(!shown){
        desktop_settings_label(a,(Rect){list.x+8,list.y+6,list.w-16,56},DESKTOP_FONT_SECONDARY,2,MUTED,
                               tr(photos?"Add pictures from Files":"Add music or videos from Files"));
        return;
    }
    a->clip_active=true;a->clip=list;
    int top=list.y-(int)a->page_scroll,visible=0;
    for(int n=0;n<(photos?a->ph.queue_count:a->mu.count);n++){
        if(!photos&&!player_item_shown(a,n))continue;
        int y=top+visible++*(row_height+gap);
        if(y+row_height<=list.y)continue;
        if(y>=list.y+list.h)break;
        bool selected=photos?n==a->ph.queue_at:n==a->mu.at;
        const char *title=photos?a->ph.queue[n].name:a->mu.queue[n].name;
        int action=(photos?A_PH_ITEM:A_PL_ITEM)+n,remove=(photos?A_PH_REMOVE:A_PL_REMOVE)+n;
        Rect row={list.x,y,list.w,row_height};
        desktop_settings_tile(a,row,action,12,selected?2:(n&1?5:0));
        int glyph=photos?ICON_IMAGE:a->mu.tab?ICON_VIDEO:ICON_MUSIC;
        desktop_media_icon(a,glyph,row.x+10,row.y+9,22,ORANGE);
        desktop_settings_label(a,(Rect){row.x+42,y,row.w-88,row.h},DESKTOP_FONT_BODY,1,TEXT,title);
        register_labeled_button(a,(Rect){row.x,y,row.w-40,row.h},action,true,0,title);
        Rect end={row.x+row.w-40,y,40,row.h};
        desktop_media_icon(a,ICON_CLOSE,end.x+9,end.y+9,22,TEXT);
        register_labeled_button(a,end,remove,true,0,tr("Remove from queue"));
    }
    a->clip_active=false;
    scroll_indicator(a,(Rect){list.x+list.w+3,list.y,3,list.h},a->page_scroll,a->page_content,ORANGE);
}

static void render_desktop_player(App *a){
    DesktopMedia layout=desktop_media_layout(a);
    const int width=layout.primary_width;
    a->mu.list_h=0;
    desktop_media_pixels=(Rect){0};
    if(a->mu.full)return;
    desktop_fixed_caption(a,"Player",ICON_VIDEO,desktop_media_caption_controls(layout),false);
    static const char *const tab_labels[]={"Music","Video","Photos"};
    const int tab_icons[]={ICON_MUSIC,ICON_VIDEO,ICON_IMAGE};
    const int shades[]={2,0,3};
    int tab_width=MIN(104,(width-24-(layout.columns?0:48)-16)/3);
    for(int n=0;n<3;n++){
        int action=n==2?A_PH_TAB:A_PL_TAB+n;
        Rect tab={12+n*(tab_width+8),56,tab_width,40};
        desktop_media_button(a,tab,action,tab_icons[n],shades[n],tr(tab_labels[n]),true,a->mu.tab==n,tab_width>=87);
    }
    if(!layout.columns)
        desktop_media_button(a,(Rect){width-52,56,40,40},A_PL_DESKTOP_QUEUE,ICON_QUEUE,3,
                             tr("Queue"),true,layout.queue_page,false);
    if(layout.columns||layout.queue_page)desktop_player_queue(a,layout);
    if(layout.queue_page)return;
    if(a->mu.tab==2){render_desktop_player_photos(a,layout);return;}

    const bool video=a->mu.tab==1;
    const bool current=a->mu.count>0&&a->mu.at<a->mu.count&&a->mu.queue[a->mu.at].video==video;
    Rect body={12,MEDIA_CONTENT_Y,width-24,MAX(1,layout.primary_bottom-MEDIA_CONTENT_Y-12)};
    rounded(a,body,16,PANEL);
    const int left=body.x+12,inner=MAX(0,body.w-24);
    const int tight=body.h<246;
    const int transport_rows=inner>=216?1:inner>=128?2:3;
    const bool large_transport=inner>=DESKTOP_PLAYER_TRANSPORT_LARGE_W;
    const int transport_h=large_transport?DESKTOP_PLAYER_TRANSPORT_LARGE_H+8:transport_rows*44;
    const int reserved=44+40+transport_h+64;
    int art_h=CLAMP(body.h-reserved,24,video?520:160);
    if(tight&&!video)art_h=0;
    if(!layout.columns){
        a->mu.list_top=body.y;a->mu.list_h=body.h;
        a->page_content=reserved+(video?art_h+4:MAX(0,art_h-44))+16;
        if(a->page_scroll>page_max_scroll(a))a->page_scroll=page_max_scroll(a);
        a->clip_active=true;a->clip=body;
    }
    int y=body.y+8-(layout.columns?0:(int)a->page_scroll);
    const char *title=current?(a->mu.local.title[0]?a->mu.local.title:a->mu.queue[a->mu.at].name):tr("Nothing plays");
    const char *subtitle=current?(a->mu.local.subtitle[0]?a->mu.local.subtitle:tr("Local file")):
        a->mu.reason[0]?a->mu.reason:tr("Add music or videos from Files");
    if(video){
        Rect area={left,y,inner,art_h};
        rectangle(a,area,0x151825u);
        if(current&&a->mu.video){
            int fw,fh;player_fit(a,area.w,area.h,&fw,&fh);media_frame_size(a,fw,fh);
            Rect clip=area;
            if(!layout.columns){
                int top=MAX(clip.y,body.y),bottom=MIN(clip.y+clip.h,body.y+body.h);
                clip.y=top;clip.h=MAX(0,bottom-top);
            }
            if(player_blit(a,area.x,area.y,area.w,area.h,clip))desktop_media_pixels=clip;
        }else desktop_media_icon(a,ICON_VIDEO,area.x+area.w/2-11,area.y+(area.h-22)/2,22,0xe2e7fbu);
        if(area.h>=48)
            desktop_media_button(a,(Rect){area.x+area.w-44,area.y+4,40,40},A_PL_FULL,ICON_EXPAND,3,
                                 tr("Full screen"),current&&a->mu.video,false,false);
        y+=art_h+4;
    }
    int label_x=left;
    if(!video&&art_h>=60){
        int cover=MIN(art_h,MAX(60,inner/3));
        Rect box={left,y,cover,cover};
        desktop_settings_tile(a,box,0,16,3);
        desktop_media_icon(a,ICON_MUSIC,box.x+(cover-40)/2,box.y+(cover-40)/2,40,ORANGE);
        label_x+=cover+14;
    }
    desktop_settings_label(a,(Rect){label_x,y,inner+left-label_x,26},DESKTOP_FONT_TITLE,1,TEXT,title);
    desktop_settings_label(a,(Rect){label_x,y+26,inner+left-label_x,20},DESKTOP_FONT_SECONDARY,1,MUTED,subtitle);
    y+=video?44:MAX(44,art_h);
    desktop_media_track(a,(Rect){left,y,inner,40},true,current);
    y+=42;
    desktop_player_transport(a,(Rect){left,y,inner,large_transport?DESKTOP_PLAYER_TRANSPORT_LARGE_H:40},
                             player_shown_count(a)>0);
    y+=transport_h+2;
    /* The output keeps its device name readable: as wide as it needs, up to under half the row. */
    int output_w=inner>=320?CLAMP(desktop_media_label_width(player_output_label(a)),148,inner*45/100):40;
    desktop_settings_label(a,(Rect){left,y-2,inner,16},DESKTOP_FONT_SECONDARY,1,MUTED,tr("Player volume"));
    Rect volume={left,y+14,inner-output_w-8,40};
    desktop_settings_tile(a,volume,A_PL_VOLUME,12,3);
    desktop_media_track(a,volume,false,true);
    desktop_media_button(a,(Rect){left+inner-output_w,y+14,output_w,40},A_PL_OUTPUT,ICON_SPEAKER,4,
                         player_output_label(a),true,false,output_w>40);
    a->clip_active=false;
}

/* A native fullscreen video is fitted as one surface-sized viewport, with
 * controls rendered separately at the same logical size as windowed mode. */
static Rect desktop_player_full_picture(const App *a){
    int source_width=a->mu.src_w>0?a->mu.src_w:16;
    int source_height=a->mu.src_h>0?a->mu.src_h:9;
    int height=MEDIA_PANEL_Y-16;
    int width=MIN(CW,(int)MAX(1,(int64_t)height*source_width/source_height));
    height=MIN(height,(int)MAX(1,(int64_t)width*source_height/source_width));
    return (Rect){0,0,width,height};
}

static void render_desktop_player_full(App *a){
    for(int n=0;n<a->button_count;n++)a->buttons[n].enabled=false;
    Rect picture=desktop_player_full_picture(a);
    rectangle(a,picture,0x000000u);
    int fw,fh;
    player_fit(a,picture.w,picture.h,&fw,&fh);
    media_frame_size(a,fw,fh);
    player_blit(a,0,0,picture.w,picture.h,picture);
    if(!a->mu.controls||a->now>=a->mu.controls_until){
        a->mu.controls=false;
        register_labeled_button(a,picture,A_PL_SHOW_CONTROLS,true,0,tr("Show playback controls"));
        return;
    }
    int width=MIN(CW,desktop_file_output_width);
    Rect panel={0,MEDIA_PANEL_Y,width,96};
    gradient(a,panel,16,PANEL2,PANEL);
    desktop_media_track(a,(Rect){12,panel.y+4,width-24,40},true,true);
    desktop_player_transport(a,(Rect){52,panel.y+48,width-104,40},true);
    desktop_media_button(a,(Rect){width-48,panel.y+48,40,40},A_PL_EXIT_FULL,ICON_CLOSE,3,
                         tr("Exit full screen"),true,false,false);
}
#endif

static void w7_render_player(App*a);
static void render_player(App*a){
    memset(a->mu.seek_zone,0,sizeof(a->mu.seek_zone));memset(a->mu.vol_zone,0,sizeof(a->mu.vol_zone));
    /* Windows 7's look: Windows Media Player 12 and Photo Viewer (2026-11-29, the owner's mock-ups) */
    if(w7_on()){w7_render_player(a);return;}
#ifdef MAINLINE_SHELL
    if(desktop_media_fixed(a)){render_desktop_player(a);return;}
    if(mobile_player_fixed(a)){render_mobile_player(a);return;}
#endif
    heading(a,"Player",NULL,true);
    /* Music and video, as two tabs of one queue; photos, a third (2026-11-28, the owner). */
    rounded(a,(Rect){28,184,664,72},36,PANEL);
    static const char*const tabs[3]={"Music","Video","Photos"};
    bool seven=fx_aero()&&fx_light();  /* Windows 7: the tab in use as its default button, the others plain */
    for(int t=0;t<3;t++){Rect r={34+t*218,190,216,60};bool down=pressed(a,t<2?A_PL_TAB+t:A_PH_TAB);
        if(seven){if(a->mu.tab==t)aero_button_blue(a,r,30,down);else if(down)aero_select(a,r,30,true);}
        else if(a->mu.tab==t)rounded(a,r,30,ORANGE);else if(down)veil(a,r,30,TEXT,24);
        centered(a,r,1,a->mu.tab==t&&!seven?ON_ORANGE:TEXT,tabs[t]);register_button(a,r,t<2?A_PL_TAB+t:A_PH_TAB,true,0);}
    int y=PLAYER_TOP;
    if(a->mu.tab==2){render_player_photos(a,y);return;}
    /* the service's progress: at its first start, and when it starts again after a failure */
    if(a->mu.progress[0]&&(!a->mu.known||a->mu.player_fd<0)){wrapped(a,52,y+20,616,0,MUTED,a->mu.progress,3);y+=110;}
    else if(a->mu.known&&!a->mu.available&&a->mu.reason[0]&&a->mu.player_fd<0){y+=text_tile(a,y,0,ORANGE,a->mu.reason,4)+16;}
    bool current=a->mu.count>0&&a->mu.at<a->mu.count&&a->mu.queue[a->mu.at].video==(a->mu.tab==1);
    /* the cover, or the video, as tall as leaves the queue in sight: two songs, or one video */
    int shown_now=player_shown_count(a),keep=a->mu.tab?1:2;if(shown_now<keep)keep=shown_now;
    int fixed=a->mu.tab?624:630,art=player_art(a,y,fixed,100,shown_now?keep*112-12:120,a->mu.tab?346:392,a->mu.tab?180:112);
    Rect card={28,y,664,fixed+art};rounded(a,card,32,PANEL);
    int cy=y+28;
    if(a->mu.tab==0){
        int glyph=art*120/392;if(glyph<56)glyph=56;
        gradient(a,(Rect){360-art/2,cy,art,art},art>=200?40:28,ui_theme->tile_fill[3],ui_theme->tile_fill[0]);icon(a,ICON_MUSIC,360-glyph/2,cy+(art-glyph)/2,glyph,ui_theme->tile_ink[3]);cy+=art+28;
    }else{
        Rect area={52,cy,616,art};rounded(a,area,24,0x000000u);
        if(current&&a->mu.video&&!a->mu.full){int fw,fh;player_fit(a,area.w,area.h,&fw,&fh);media_frame_size(a,fw,fh);
            Rect clip=area;  /* the page stands still: the picture's own place */
            if(!player_blit(a,area.x,area.y,area.w,area.h,clip))icon(a,ICON_VIDEO,area.x+area.w/2-40,area.y+area.h/2-40,80,MUTED);}
        else icon(a,ICON_VIDEO,area.x+area.w/2-40,area.y+area.h/2-40,80,MUTED);
        surface(a,(Rect){area.x+area.w-84,area.y+area.h-84,68,68},34,PANEL,A_PL_FULL);icon(a,ICON_EXPAND,area.x+area.w-70,area.y+area.h-70,40,TEXT);register_button(a,(Rect){area.x+area.w-90,area.y+area.h-90,80,80},A_PL_FULL,current&&a->mu.video,0);
        cy+=art+24;
    }
    /* a file only queued, never played yet, has no title of its own: its name (2026-11-27, on the phone: an empty line) */
    const char*title=current?(a->mu.local.title[0]?a->mu.local.title:a->mu.queue[a->mu.at].name):tr("Nothing plays");  /* tr() keeps raw text as it is */
    raw_text(true);ellipsis(a,52,cy,616,2,TEXT,title);raw_text(false);
    char sub[160];snprintf(sub,sizeof(sub),"%s",current?(a->mu.local.subtitle[0]?a->mu.local.subtitle:tr("Local file")):tr("Add music or videos from Files"));
    raw_text(true);ellipsis(a,52,cy+62,616,0,MUTED,sub);raw_text(false);cy+=124;
    if(current){a->mu.seek_x0=52;a->mu.seek_x1=668;player_seekbar(a,52,668,cy,MUTED);int z[4]={28,cy-44,664,100};memcpy(a->mu.seek_zone,z,sizeof(z));}
    else rounded(a,(Rect){52,cy,616,10},5,PANEL2);
    cy+=76;player_controls(a,cy,112,false);cy+=140;
    /* the recovery's volume, the one of the keys and Quick Settings (2026-11-29, a tester, #19: the two moved apart);
       the player's own gain only where there is no sound card's */
    {int vol=a->sound_available?a->sound_volume:(a->mu.volume?a->mu.volume:80);
     const char *label=sound_volume_label();
#ifdef MAINLINE_SHELL
     if(desktop_mode){vol=a->mu.volume;label="Player volume";}
#endif
     Rect v={48,cy,624,92};rounded(a,v,26,PANEL2);icon(a,vol==0?ICON_MUTE:ICON_SPEAKER,68,cy+24,44,TEXT);ellipsis(a,128,cy+28,186,0,TEXT,label);char p[12];snprintf(p,sizeof(p),"%d%%",vol);text(a,652-text_width(p,0),cy+28,0,MUTED,p);
     int x0=332,x1=560,k=x0+(x1-x0)*vol/100;if(!w7_trackbar(a,x0,x1,cy+45,k,true,false)){rounded(a,(Rect){x0,cy+40,x1-x0,10},5,PANEL);rounded(a,(Rect){x0,cy+40,k-x0,10},5,ORANGE);vector_circle(a,k,cy+45,13,13,ORANGE);}
     register_button(a,(Rect){x0-20,cy,x1-x0+40,92},A_PL_VOLUME,true,0);a->mu.drag_dy=x0;a->mu.drag_dx=x1;
     /* the finger's zone: the row's height and more, from just after the label to the percent */
     int z[4]={x0-60,cy-8,x1-x0+120,108};memcpy(a->mu.vol_zone,z,sizeof(z));}
    cy+=108;
    {glass_inlay=glass_theme_profile()!=0;Rect o={48,cy,624,96};surface(a,o,26,PANEL2,A_PL_OUTPUT);bool bt=media_output_bt(a->mu.output);
     gradient(a,(Rect){64,cy+16,64,64},32,ORANGE_DARK,ORANGE_DARK);icon(a,bt?ICON_HEADPHONES:ICON_SPEAKER,76,cy+28,40,ORANGE);
     glass_close_inlay(a,o,(Rect){64,cy+16,64,64});
     const char*label=player_output_label(a);  /* translated before raw text is on: tr() keeps raw text as it is */
     raw_text(true);ellipsis(a,148,cy+16,460,1,TEXT,label);raw_text(false);text(a,148,cy+60,0,MUTED,bt?"Bluetooth":
#ifdef MAINLINE_SHELL
        desktop_mode?"System audio":
#endif
        "This phone");
     icon(a,ICON_CHEVRON,622,cy+30,32,MUTED);register_button(a,o,A_PL_OUTPUT,true,0);}
    y=card.y+card.h+20;
    /* The queue: what is shown is this tab's part of it. */
    {char head[64];snprintf(head,sizeof(head),T("Queue (%d)"),player_shown_count(a));raw_text(true);text(a,44,y+24,1,TEXT,head);raw_text(false);
     surface(a,(Rect){430,y+8,262,72},24,PANEL,A_PL_ADD);icon(a,A_FILES,448,y+24,38,ORANGE);ellipsis(a,496,y+26,186,0,TEXT,"Add files");register_button(a,(Rect){430,y+8,262,72},A_PL_ADD,true,0);}
    y+=100;
    player_list_begin(a,y);int list_top=y;y-=(int)a->page_scroll;
    int shown=0;
    for(int n=0;n<a->mu.count;n++){
        if(!player_item_shown(a,n))continue;
        glass_inlay=glass_theme_profile()!=0;
        Rect r={28,y,664,100};bool now=n==a->mu.at;surface(a,r,24,chosen_fill(now,PANEL),A_PL_ITEM+n);
        icon(a,a->mu.queue[n].video?ICON_VIDEO:ICON_MUSIC,52,y+28,44,on_chosen(now,now?ORANGE:MUTED));
        glass_close_inlay(a,r,(Rect){52,y+28,44,44});
        raw_text(true);ellipsis(a,116,y+16,470,0,on_chosen(now,TEXT),a->mu.queue[n].name);ellipsis(a,116,y+56,470,0,on_chosen_sub(now,MUTED),a->mu.queue[n].volume);raw_text(false);
        if(chosen_lit(now)){Rect x={600,y+18,72,64};veil(a,x,20,0xffffffu,pressed(a,A_PL_REMOVE+n)?90:46);icon(a,ICON_CLOSE,618,y+32,36,ON_ORANGE);}
        else{surface(a,(Rect){600,y+18,72,64},20,PANEL2,A_PL_REMOVE+n);icon(a,ICON_CLOSE,618,y+32,36,MUTED);}
        register_button(a,(Rect){28,y,560,100},A_PL_ITEM+n,true,0);register_button(a,(Rect){592,y,100,100},A_PL_REMOVE+n,true,0);
        y+=112;shown++;
    }
    if(!shown){wrapped(a,52,y+10,616,0,MUTED,a->mu.tab?"Videos you add from Files show here.":"Music you add from Files shows here. Open a file and choose Play.",3);y+=120;}
    player_list_end(a,y+(int)a->page_scroll-list_top+(shown?-12+8:0));
    if(a->mu.output_sheet)render_player_outputs(a);
    if(a->mu.error[0]&&a->now<a->mu.error_until){text_tile(a,1370,0,ORANGE,a->mu.error,2);}
}
/* Where the sound goes: the phone's speaker, or a Bluetooth audio device that is connected. */
static void render_player_outputs(App*a){
    for(int n=0;n<a->button_count;n++)a->buttons[n].enabled=false;
    veil(a,(Rect){0,0,CW,CH},0,0,110);
    int rows=1;for(unsigned int n=0;n<a->bt.count;n++)rows+=a->bt.devices[n].connected&&!strcmp(a->bt.devices[n].kind,"audio");
    int h=150+rows*112+120;Rect sheet={0,CH-h,CW,h};gg_page_above(sheet.y);
    rounded(a,(Rect){0,sheet.y,CW,h+40},36,BG);rounded(a,(Rect){0,sheet.y,CW,h+40},36,PANEL);
    register_button(a,(Rect){0,0,CW,sheet.y},A_PL_OUT_CLOSE,true,0);  /* a touch above it closes it */
    text(a,40,sheet.y+36,1,TEXT,"Sound output");int y=sheet.y+100;
    bool speaker=!media_output_bt(a->mu.output);
    glass_inlay=glass_theme_profile()!=0;Rect phone={28,y,664,100};
    surface(a,phone,24,chosen_fill(speaker,PANEL2),A_PL_OUT_ITEM);icon(a,ICON_SPEAKER,52,y+28,44,on_chosen(speaker,speaker?ORANGE:TEXT));
    glass_close_inlay(a,phone,(Rect){52,y+28,44,44});
    text(a,116,y+30,1,on_chosen(speaker,TEXT),"Phone speaker");register_button(a,(Rect){28,y,664,100},A_PL_OUT_ITEM,true,0);y+=112;
    for(unsigned int n=0;n<a->bt.count;n++){
        const BtDevice*d=&a->bt.devices[n];if(!d->connected||strcmp(d->kind,"audio"))continue;
        bool on=strstr(a->mu.output,d->address)!=NULL;
        glass_inlay=glass_theme_profile()!=0;Rect device={28,y,664,100};
        surface(a,device,24,chosen_fill(on,PANEL2),A_PL_OUT_ITEM+1+(int)n);icon(a,ICON_HEADPHONES,52,y+28,44,on_chosen(on,on?ORANGE:TEXT));
        glass_close_inlay(a,device,(Rect){52,y+28,44,44});
        raw_text(true);ellipsis(a,116,y+18,540,1,on_chosen(on,TEXT),d->name);raw_text(false);text(a,116,y+62,0,on_chosen_sub(on,MUTED),"Bluetooth");
        register_button(a,(Rect){28,y,664,100},A_PL_OUT_ITEM+1+(int)n,true,0);y+=112;
    }
    button(a,(Rect){28,y+8,664,84},"Bluetooth settings",A_BLUETOOTH,true,false,0);
}

/* --- the window over the interface, and the full screen ----------------------------------------------- */
/* Under the shade and under a sheet of the page it gives way (2026-11-22, the owner: they always win). */
static bool pip_shown(const App*a){
#ifdef MAINLINE_SHELL
    if(mobile_system_fixed(a)||mobile_pip_suppressed(a))return false;
#endif
    return a->mu.video&&a->mu.pip&&!a->mu.full&&a->screen!=PLAYER&&!a->locked&&a->screen!=SPLASH&&a->screen!=LOCKSCREEN&&
           !(a->screen==WEB_BROWSER&&a->web_fullscreen)&&!a->qs.visible&&!page_sheet_open(a);
}
static Rect pip_rect(App*a){
    if(!a->mu.pip_w)a->mu.pip_w=440;
    int w=a->mu.pip_w,vh=a->mu.src_w>0?w*a->mu.src_h/a->mu.src_w:w*9/16;if(vh>w)vh=w;
    int h=PIP_HEAD+vh+PIP_FOOT;
    if(!a->mu.pip_x&&!a->mu.pip_y){a->mu.pip_x=CW-w-20;a->mu.pip_y=CH-h-200;}
    if(a->mu.pip_x<8)a->mu.pip_x=8;
    if(a->mu.pip_x>CW-w-8)a->mu.pip_x=CW-w-8;
    if(a->mu.pip_y<80)a->mu.pip_y=80;
    if(a->mu.pip_y>CH-h-60)a->mu.pip_y=CH-h-60;
    return (Rect){a->mu.pip_x,a->mu.pip_y,w,h};
}
static void render_pip(App*a){
    if(a->mu.full){
#ifdef MAINLINE_SHELL
        if(desktop_media_fixed(a)){render_desktop_player_full(a);return;}
        if(mobile_player_fixed(a)){render_mobile_player_full(a);return;}
#endif
        /* The whole panel: the picture fitted, its controls for a while after a touch. */
        for(int n=0;n<a->button_count;n++)a->buttons[n].enabled=false;  /* the page under it takes no touch */
        rectangle(a,(Rect){0,0,CW,CH},0x000000u);int fw,fh;player_fit(a,CW,CH,&fw,&fh);media_frame_size(a,fw,fh);
        player_blit(a,0,0,CW,CH,(Rect){0,0,CW,CH});
        if(a->mu.controls&&a->now<a->mu.controls_until){
            veil(a,(Rect){0,0,CW,200},0,0,140);veil(a,(Rect){0,CH-330,CW,330},0,0,160);
            raw_text(true);ellipsis(a,100,70,560,1,0xffffffu,a->mu.local.title);raw_text(false);
            surface(a,(Rect){24,56,64,64},32,PANEL,A_PL_EXIT_FULL);icon(a,ICON_CLOSE,38,70,36,0xffffffu);register_button(a,(Rect){16,48,80,80},A_PL_EXIT_FULL,true,0);
            player_seekbar(a,52,668,CH-290,0xddddddu);player_controls(a,CH-210,112,true);
        }else{a->mu.controls=false;register_button(a,(Rect){0,0,CW,CH},A_PL_SHOW_CONTROLS,true,0);}
        return;
    }
    if(!pip_shown(a))return;
#ifdef MAINLINE_SHELL
    if(mobile_pip_fixed(a)){render_mobile_pip(a);return;}
#endif
    Rect r=pip_rect(a);int vh=r.h-PIP_HEAD-PIP_FOOT;
    float_shadow(a,r,28,120);
    rounded(a,r,28,BG);rounded(a,r,28,PANEL);  /* opaque: a panel of a glass theme lets the page show through */
    const char*title=a->mu.local.title[0]?a->mu.local.title:tr("Video");
    icon(a,ICON_VIDEO,r.x+20,r.y+14,36,TEXT);raw_text(true);ellipsis(a,r.x+66,r.y+18,r.w-200,0,TEXT,title);raw_text(false);
    icon(a,ICON_EXPAND,r.x+r.w-118,r.y+14,36,TEXT);register_button(a,(Rect){r.x+r.w-130,r.y,60,PIP_HEAD},A_PL_FULL,true,0);
    icon(a,ICON_CLOSE,r.x+r.w-56,r.y+14,36,TEXT);register_button(a,(Rect){r.x+r.w-66,r.y,62,PIP_HEAD},A_PL_CLOSE_PIP,true,0);
    Rect area={r.x+8,r.y+PIP_HEAD,r.w-16,vh};rounded(a,area,16,0x000000u);
    int fw,fh;player_fit(a,area.w,area.h,&fw,&fh);media_frame_size(a,fw,fh);player_blit(a,area.x,area.y,area.w,area.h,area);
    player_seekbar(a,r.x+24,r.x+r.w-24,r.y+PIP_HEAD+vh+20,MUTED);
    int c=r.x+r.w/2,y=r.y+PIP_HEAD+vh+64;
    surface(a,(Rect){c-130,y,76,56},20,PANEL2,A_PL_PREV);icon(a,ICON_PREV,c-110,y+10,36,TEXT);register_button(a,(Rect){c-136,y-6,88,68},A_PL_PREV,true,0);
    surface(a,(Rect){c-38,y,76,56},20,PANEL2,A_PL_PLAY);icon(a,a->mu.local.playing?ICON_PAUSE:ICON_PLAY,c-18,y+10,36,TEXT);register_button(a,(Rect){c-44,y-6,88,68},A_PL_PLAY,true,0);
    surface(a,(Rect){c+54,y,76,56},20,PANEL2,A_PL_NEXT);icon(a,ICON_NEXT,c+74,y+10,36,TEXT);register_button(a,(Rect){c+48,y-6,88,68},A_PL_NEXT,true,0);
    /* The corner grip: dragged, the window grows or shrinks; its picture keeps its shape. */
    int gx=r.x+r.w-14,gy=r.y+r.h-14;
    for(int k=1;k<=3;k++)line(a,gx-10*k,gy,gx,gy-10*k,3,a->mu.pip_resize?ORANGE:MUTED);
}
/* Touches of the window and of the full screen. Returns whether it took the touch. */
static bool pip_pointer(App*a,bool down,int x,int y){
    if(a->mu.full){
        if(down&&!a->pointer_down){a->pointer_down=true;a->mu.pip_moved=false;a->mu.drag_dx=x;a->mu.drag_dy=y;a->pressed_action=0;
            for(int n=a->button_count-1;n>=0;n--)if(a->buttons[n].enabled&&inside(a->buttons[n].r,x,y)){a->pressed_action=a->buttons[n].action;break;}}
        else if(!down&&a->pointer_down){a->pointer_down=false;int id=a->pressed_action;a->pressed_action=0;
            if(id==A_PL_SEEK){int lo=a->mu.seek_x0,hi=a->mu.seek_x1;
                if(a->mu.local.duration_ms&&hi>lo){uint32_t ms=(uint32_t)((uint64_t)a->mu.local.duration_ms*(uint64_t)CLAMP(x-lo,0,hi-lo)/(uint64_t)(hi-lo));a->media_seek_ms=ms;player_local_control(a,A_QS_MEDIA_SEEK);}}
            else if(id)tap_action(a,id);
            a->mu.controls=true;a->mu.controls_until=a->now+4000;}
        a->dirty=true;return true;
    }
    if(!pip_shown(a))return false;
#ifdef MAINLINE_SHELL
    if(mobile_pip_fixed(a))return mobile_pip_pointer(a,down,x,y);
#endif
    Rect r=pip_rect(a);
    if(down&&!a->pointer_down){
        if(!inside(r,x,y))return false;
        a->pointer_down=true;a->mu.pip_moved=false;a->mu.drag_dx=x-r.x;a->mu.drag_dy=y-r.y;a->pressed_action=0;
        if(x>=r.x+r.w-PIP_GRIP&&y>=r.y+r.h-PIP_GRIP){a->mu.pip_resize=true;a->mu.resize_from_w=r.w;a->mu.resize_from_x=x;a->mu.pip_drag=false;a->dirty=true;return true;}
        for(int n=a->button_count-1;n>=0;n--)if(a->buttons[n].enabled&&inside(a->buttons[n].r,x,y)&&inside(r,x,y)){a->pressed_action=a->buttons[n].action;break;}
        a->mu.pip_drag=a->pressed_action==0||y<r.y+PIP_HEAD;a->dirty=true;return true;
    }
    if(a->mu.pip_resize){
        if(down){int w=a->mu.resize_from_w+(x-a->mu.resize_from_x);a->mu.pip_w=w<PIP_MIN_W?PIP_MIN_W:w>CW-24?CW-24:w;a->mu.asked_w=-1;}
        else{a->pointer_down=false;a->mu.pip_resize=false;Rect now=pip_rect(a);if(now.x+now.w>CW-12)a->mu.pip_x=CW-now.w-12;}
        a->dirty=true;return true;
    }
    if(!a->mu.pip_drag&&!a->pointer_down)return false;
    if(!a->mu.pip_drag&&a->pressed_action==0)return false;
    if(down){
        if(abs(x-(r.x+a->mu.drag_dx))>16||abs(y-(r.y+a->mu.drag_dy))>16)a->mu.pip_moved=true;
        if(a->mu.pip_moved&&a->mu.pip_drag){a->mu.pip_x=x-a->mu.drag_dx;a->mu.pip_y=y-a->mu.drag_dy;a->pressed_action=0;}
        a->dirty=true;return true;
    }
    a->pointer_down=false;int id=a->pressed_action;a->pressed_action=0;bool moved=a->mu.pip_moved;a->mu.pip_drag=false;
    if(!moved&&id){
        if(id==A_PL_SEEK){int x0=r.x+24,x1=r.x+r.w-24;if(a->mu.local.duration_ms){a->media_seek_ms=(uint32_t)((uint64_t)a->mu.local.duration_ms*(uint64_t)(x<x0?0:x>x1?x1-x0:x-x0)/(uint64_t)(x1-x0));player_local_control(a,A_QS_MEDIA_SEEK);}}
        else tap_action(a,id);
    }
    /* Let go near an edge: it snaps to it. */
    if(moved){Rect now=pip_rect(a);if(now.x+now.w/2<CW/2)a->mu.pip_x=12;else a->mu.pip_x=CW-now.w-12;}
    a->dirty=true;return true;
}

static void player_volume(App*a,int x){
    int x0=a->mu.drag_dy,x1=a->mu.drag_dx;if(x1<=x0)return;
    int v=(x-x0)*100/(x1-x0);if(v<0)v=0;if(v>100)v=100;
#ifdef MAINLINE_SHELL
    if(desktop_mode){
        a->mu.volume=v;
        char line[24];snprintf(line,sizeof(line),"volume %d\n",v);media_player_send(a,line);a->dirty=true;return;
    }
#endif
    if(a->sound_available){sound_set(a,v);return;}
    a->mu.volume=v?v:1;
    char line[24];snprintf(line,sizeof(line),"volume %d\n",v);media_player_send(a,line);a->dirty=true;
}
static bool player_action(App*a,int id){
#ifdef MAINLINE_SHELL
    if((id==A_PL_PIP_RETURN||id==A_PL_PIP_RESIZE)&&mobile_pip_fixed(a))return mobile_pip_action(a,id);
#endif
    if(id==A_PLAYER){a->page_scroll=0;media_link(a,true);screen(a,PLAYER);return true;}
    if(id==A_BACK&&a->screen==PLAYER){if(a->mu.output_sheet){a->mu.output_sheet=false;a->dirty=true;return true;}if(a->mu.video&&a->mu.local.playing)a->mu.pip=true;screen(a,came_from(a,HOME));return true;}
#ifdef MAINLINE_SHELL
    if(id==A_PL_DESKTOP_QUEUE&&desktop_media_fixed(a)){
        desktop_player_queue_open=!desktop_player_queue_open;a->page_scroll=0;a->focus=-1;a->dirty=true;return true;
    }
#endif
    if(id==A_PL_TAB||id==A_PL_TAB+1){
#ifdef MAINLINE_SHELL
        if(desktop_media_fixed(a)){desktop_player_queue_open=false;a->focus=-1;}
#endif
        a->mu.tab=id-A_PL_TAB;a->page_scroll=0;a->dirty=true;return true;
    }
    if(id==A_PL_PLAY){player_local_control(a,A_QS_MEDIA_PLAY);return true;}
    if(id==A_PL_PREV){player_local_control(a,A_QS_MEDIA_PREV);return true;}
    if(id==A_PL_NEXT){player_local_control(a,A_QS_MEDIA_NEXT);return true;}
    if(id==A_PL_SHUFFLE){a->mu.shuffle=!a->mu.shuffle;a->dirty=true;return true;}
    if(id==A_PL_REPEAT){a->mu.repeat=!a->mu.repeat;a->dirty=true;return true;}
    if(id==A_PL_SEEK){
        int x0=a->mu.seek_x1>a->mu.seek_x0?a->mu.seek_x0:52,x1=a->mu.seek_x1>a->mu.seek_x0?a->mu.seek_x1:668,x=a->pointer_x;
        if(a->mu.local.duration_ms){a->media_seek_ms=(uint32_t)((uint64_t)a->mu.local.duration_ms*(uint64_t)(x<x0?0:x>x1?x1-x0:x-x0)/(uint64_t)(x1-x0));player_local_control(a,A_QS_MEDIA_SEEK);}
        return true;
    }
    if(id==A_PL_VOLUME){player_volume(a,a->pointer_x);return true;}
    if(id==A_PL_OUTPUT){a->mu.output_sheet=true;media_service_send(a,"{\"op\":\"status\"}");a->dirty=true;return true;}
    if(id==A_PL_OUT_ITEM){media_output(a,"default","");a->mu.output_sheet=false;return true;}
    if(id==A_PL_OUT_CLOSE){a->mu.output_sheet=false;a->dirty=true;return true;}
    if(id>A_PL_OUT_ITEM&&id<=A_PL_OUT_ITEM+BT_DEVICES_MAX){
        unsigned int n=(unsigned int)(id-A_PL_OUT_ITEM-1);
        if(n<a->bt.count){char device[96];media_bt_device(device,sizeof(device),a->bt.devices[n].address);media_output(a,device,a->bt.devices[n].name);}
        a->mu.output_sheet=false;return true;
    }
    if(id==A_PL_ADD){
        /* Files, where music usually is; its file page plays or queues. */
        tap_action(a,A_FILES);return true;
    }
    if(id>=A_PL_ITEM&&id<A_PL_ITEM+MEDIA_QUEUE_MAX){media_play_at(a,id-A_PL_ITEM,false);return true;}
    if(id>=A_PL_REMOVE&&id<A_PL_REMOVE+MEDIA_QUEUE_MAX){
        int n=id-A_PL_REMOVE;if(n>=a->mu.count)return true;
        if(n==a->mu.at){media_player_send(a,"stop\n");a->mu.local.playing=false;a->mu.video=a->mu.pip=false;media_choose(a);}
        memmove(&a->mu.queue[n],&a->mu.queue[n+1],sizeof(MediaItem)*(size_t)(a->mu.count-n-1));a->mu.count--;
        if(a->mu.at>n||(a->mu.at>=a->mu.count&&a->mu.at>0))a->mu.at--;
        if(!a->mu.count){memset(&a->mu.local,0,sizeof(a->mu.local));media_choose(a);}
        a->dirty=true;return true;
    }
    if(id==A_PL_FULL){a->mu.full=true;a->mu.controls=true;a->mu.controls_until=a->now+4000;a->dirty=true;return true;}
    if(id==A_PL_EXIT_FULL){a->mu.full=false;a->dirty=true;return true;}
    if(id==A_PL_SHOW_CONTROLS){a->mu.controls=true;a->mu.controls_until=a->now+4000;a->dirty=true;return true;}
    if(id==A_PL_CLOSE_PIP){media_player_send(a,"stop\n");a->mu.local.playing=false;a->mu.video=a->mu.pip=false;media_frame_size(a,0,0);media_choose(a);a->dirty=true;return true;}
    return false;
}
#endif

/* SPDX-License-Identifier: MIT */
#ifndef MAINLINE_MOBILE_MEDIA_H
#define MAINLINE_MOBILE_MEDIA_H

enum {
    MOBILE_PLAYER_TAB_Y = MOBILE_HOME_STATUS_HEIGHT + MOBILE_CONTROL_LP + 8,
    MOBILE_PLAYER_CONTENT_Y = MOBILE_PLAYER_TAB_Y + MOBILE_CONTROL_LP + MOBILE_GRID_GAP_LP,
    MOBILE_PLAYER_INSET = 12,
    MOBILE_PLAYER_GAP = 6,
    MOBILE_PLAYER_LABEL_H = 52,
    MOBILE_PLAYER_QUEUE_ROW = 56,
};

static bool mobile_player_fixed(const App *a){
    return desktop_mobile_session&&desktop_mode&&a->screen==PLAYER&&!desktop_window_page&&
        !a->locked&&!a->qs.visible&&!a->mu.output_sheet&&!a->bt.pairing_kind&&!w7_on()&&!fx_aero()&&
        desktop_file_output_width>=320&&desktop_file_output_height>=300;
}

static Rect mobile_player_viewport(void){
    return (Rect){0,MOBILE_PLAYER_CONTENT_Y,mobile_home_width(),
        MAX(0,mobile_home_height()-MOBILE_PLAYER_CONTENT_Y-MOBILE_HOME_GESTURE)};
}

static void mobile_media_button(App *a,Rect r,int action,int glyph,int tone,
                                const char *label,bool enabled,bool selected,bool named){
    desktop_settings_tile(a,r,action,selected?18:14,tone);
    if(selected){
        veil(a,r,14,ORANGE,26);
        tile_outline(a,r,14,1,ORANGE,165);
    }
    if(glyph){
        int x=named?r.x+10:r.x+(r.w-MOBILE_ICON_LP)/2;
        icon(a,glyph,x,r.y+(r.h-MOBILE_ICON_LP)/2,MOBILE_ICON_LP,enabled?ORANGE:MUTED);
    }
    if(named){
        int left=glyph?42:7;
        mobile_home_label(a,(Rect){r.x+left,r.y,r.w-left-6,r.h},MOBILE_FONT_BODY,1,
                          enabled?TEXT:MUTED,label,glyph==0);
    }
    register_labeled_button(a,r,action,enabled,0,label);
}

static void mobile_media_transport(App *a,Rect row,bool photos,bool three){
    const int actions[]={A_PL_SHUFFLE,photos?A_PH_PREV:A_PL_PREV,photos?A_PH_SLIDE:A_PL_PLAY,
                         photos?A_PH_NEXT:A_PL_NEXT,A_PL_REPEAT};
    bool playing=photos?a->ph.slideshow:a->mu.local.playing;
    const int glyphs[]={ICON_SHUFFLE,ICON_PREV,playing?ICON_PAUSE:ICON_PLAY,ICON_NEXT,ICON_REPEAT};
    const int tones[]={0,3,2,3,4};
    const char *labels[]={"Shuffle","Previous",playing?"Pause":(photos?"Slideshow":"Play"),"Next","Repeat"};
    int first=three?1:0,last=three?4:5;
    int pitch=MIN(64,(row.w-MOBILE_CONTROL_LP)/(last-first-1));
    int left=row.x+(row.w-MOBILE_CONTROL_LP-pitch*(last-first-1))/2;
    int count=photos?a->ph.queue_count:player_shown_count(a);
    for(int n=first;n<last;n++){
        const bool enabled=n==0||n==4||count>(photos?1:0);
        const bool chosen=n==0?a->mu.shuffle:n==4?a->mu.repeat:n==2&&playing;
        Rect key={left+(n-first)*pitch,row.y,MOBILE_CONTROL_LP,MOBILE_CONTROL_LP};
        mobile_media_button(a,key,actions[n],glyphs[n],tones[n],tr(labels[n]),enabled,chosen,false);
    }
}

static void mobile_media_slider(App *a,Rect row,bool seek,bool enabled){
    desktop_settings_tile(a,row,0,14,seek?-1:2);
    /* This draws the live position/volume and updates the existing seek gesture geometry. */
    desktop_media_track(a,row,seek,enabled);
    int *zone=seek?a->mu.seek_zone:a->mu.vol_zone;
    if(!enabled)zone[3]=0;
    if(a->clip_active&&zone[3]>0){
        int top=MAX(zone[1],a->clip.y),bottom=MIN(zone[1]+zone[3],a->clip.y+a->clip.h);
        zone[1]=top;zone[3]=MAX(0,bottom-top);
    }
}

static void mobile_media_video(App *a,Rect area,bool cinema){
    if(area.w<=0||area.h<=0)return;
    const uint32_t matte=cinema?0x000000u:0x151825u;
    rounded(a,area,cinema?0:14,matte);
    int fw,fh;
    player_fit(a,area.w,area.h,&fw,&fh);
    media_frame_size(a,fw,fh);
    Rect clip=area;
    if(a->clip_active){
        int top=MAX(clip.y,a->clip.y),bottom=MIN(clip.y+clip.h,a->clip.y+a->clip.h);
        clip.y=top;clip.h=MAX(0,bottom-top);
    }
    if(!player_blit(a,area.x,area.y,area.w,area.h,clip))
        icon(a,ICON_VIDEO,area.x+(area.w-24)/2,area.y+(area.h-24)/2,24,0xe2e7fbu);
}

static void mobile_media_photo(App *a,Rect area,const PhotoItem *item){
    const uint32_t matte=0x151825u;
    rounded(a,area,14,matte);
    if(item&&a->ph.pixels&&a->ph.shown[0]){
        float zoom=a->ph.zoom;
        a->ph.zoom=1.0f;
        photo_draw(a,nx(area.x),nx(area.y),nx(area.w),nx(area.h),matte,0,false);
        a->ph.zoom=zoom;
    }else{
        icon(a,ICON_IMAGE,area.x+(area.w-24)/2,area.y+(area.h-24)/2,24,0xe2e7fbu);
    }
    const char *message=item&&a->ph.error[0]?a->ph.error:
                        a->ph.loading[0]?tr("Loading photo…"):NULL;
    if(message)mobile_home_label(a,(Rect){area.x+8,area.y+4,area.w-16,40},MOBILE_FONT_SECONDARY,2,0xfaf8ffu,message,true);
    if(item){
        Rect open={area.x+area.w-MOBILE_CONTROL_LP-6,area.y+area.h-MOBILE_CONTROL_LP-6,
                   MOBILE_CONTROL_LP,MOBILE_CONTROL_LP};
        mobile_media_button(a,open,A_PH_FULL,ICON_EXPAND,3,tr("Open photo"),true,false,false);
    }
}

static void mobile_player_primary(App *a,Rect card,int art_height,bool photos,bool video){
    int pad=MOBILE_PLAYER_INSET,gap=MOBILE_PLAYER_GAP;
    glass_surface(a,card,22,false);
    Rect row={card.x+pad,card.y+pad,card.w-2*pad,art_height};
    bool current=player_item_shown(a,a->mu.at)&&a->mu.local.source==MEDIA_LOCAL;
    const PhotoItem *item=NULL;
    if(photos&&a->ph.queue_count){
        photo_use_queue(a);
        photo_load(a);
        item=photo_item(a);
    }
    if(photos)mobile_media_photo(a,row,item);
    else if(video){
        if(current&&a->mu.video)mobile_media_video(a,row,false);
        else{
            rounded(a,row,14,0x151825u);
            icon(a,ICON_VIDEO,row.x+(row.w-24)/2,row.y+(row.h-24)/2,24,0xe2e7fbu);
        }
        if(current&&a->mu.video){
            Rect full={row.x+row.w-MOBILE_CONTROL_LP-6,row.y+row.h-MOBILE_CONTROL_LP-6,
                       MOBILE_CONTROL_LP,MOBILE_CONTROL_LP};
            mobile_media_button(a,full,A_PL_FULL,ICON_EXPAND,3,tr("Full screen"),true,false,false);
        }
    }else{
        Rect cover={row.x+(row.w-row.h)/2,row.y,row.h,row.h};
        desktop_settings_tile(a,cover,0,18,3);
        icon(a,ICON_MUSIC,cover.x+(cover.w-40)/2,cover.y+(cover.h-40)/2,40,ORANGE);
    }

    const char *title=photos?(item?item->name:tr("No photos yet")):
        current?(a->mu.local.title[0]?a->mu.local.title:a->mu.queue[a->mu.at].name):tr("Nothing plays");
    char picture[64];
    if(item)snprintf(picture,sizeof(picture),"%d / %d",a->ph.at+1,a->ph.count);
    const char *detail=photos?(item?picture:tr("Add pictures from Files")):
        current?(a->mu.local.subtitle[0]?a->mu.local.subtitle:tr("Local file")):
        a->mu.reason[0]?a->mu.reason:tr("Add music or videos from Files");
    if(!photos&&a->mu.error[0]&&a->now<a->mu.error_until)detail=a->mu.error;
    row.y+=row.h+gap;
    mobile_home_label(a,(Rect){row.x,row.y,row.w,30},MOBILE_HOME_TITLE_FONT,1,TEXT,title,!video);
    mobile_home_label(a,(Rect){row.x,row.y+27,row.w,25},MOBILE_FONT_SECONDARY,1,MUTED,detail,!video);
    row.y+=MOBILE_PLAYER_LABEL_H+gap;row.h=MOBILE_CONTROL_LP;
    if(!photos){mobile_media_slider(a,row,true,current);row.y+=row.h+gap;}
    mobile_media_transport(a,row,photos,photos);
    if(photos)return;
    row.y+=row.h+gap;mobile_media_slider(a,row,false,true);
    row.y+=row.h+gap;row.h=MOBILE_ROW_MIN_LP;
    desktop_settings_tile(a,row,A_PL_OUTPUT,14,4);
    icon(a,ICON_SPEAKER,row.x+10,row.y+16,24,ORANGE);
    mobile_home_label(a,(Rect){row.x+44,row.y,row.w-78,30},MOBILE_FONT_BODY,1,TEXT,tr("Sound output"),false);
    mobile_home_label(a,(Rect){row.x+44,row.y+26,row.w-78,25},MOBILE_FONT_SECONDARY,1,MUTED,player_output_label(a),false);
    icon(a,ICON_CHEVRON,row.x+row.w-28,row.y+16,20,MUTED);
    register_labeled_button(a,row,A_PL_OUTPUT,true,0,tr("Sound output"));
}

static void mobile_player_queue(App *a,Rect card,int count,bool photos,bool video){
    int pad=MOBILE_PLAYER_INSET,gap=MOBILE_PLAYER_GAP;
    glass_surface(a,card,22,false);
    char title[80];
    snprintf(title,sizeof(title),T(photos?"Photos (%d)":"Queue (%d)"),count);
    Rect row={card.x+pad,card.y+pad,card.w-2*pad,MOBILE_CONTROL_LP};
    int add_w=row.w>=260?154:122;
    Rect add={row.x+row.w-add_w,row.y,add_w,row.h};
    mobile_home_label(a,(Rect){row.x,row.y,row.w-add_w-gap,row.h},MOBILE_FONT_BODY,1,TEXT,title,false);
    mobile_media_button(a,add,A_PL_ADD,add.w>=154?A_FILES:0,2,tr("Add files"),true,false,true);
    row.y+=row.h+gap;
    if(!count){
        mobile_home_label(a,(Rect){row.x,row.y,row.w,MOBILE_PLAYER_QUEUE_ROW},MOBILE_FONT_SECONDARY,2,
                          MUTED,tr(photos?"Add pictures from Files":"Add music or videos from Files"),false);
        return;
    }
    row.h=MOBILE_PLAYER_QUEUE_ROW;
    for(int n=0;n<(photos?a->ph.queue_count:a->mu.count);n++){
        if(!photos&&!player_item_shown(a,n))continue;
        if(row.y>=a->clip.y+a->clip.h)break;
        int action=(photos?A_PH_ITEM:A_PL_ITEM)+n,remove=(photos?A_PH_REMOVE:A_PL_REMOVE)+n;
        bool active=n==(photos?a->ph.queue_at:a->mu.at);
        if(row.y+row.h>a->clip.y){
            const char *name=photos?a->ph.queue[n].name:a->mu.queue[n].name;
            desktop_settings_tile(a,row,action,12,active?0:(n&1?3:4));
            icon(a,photos?ICON_IMAGE:video?ICON_VIDEO:ICON_MUSIC,row.x+10,row.y+16,24,ORANGE);
            mobile_home_label(a,(Rect){row.x+44,row.y,row.w-100,30},MOBILE_FONT_BODY,1,TEXT,name,false);
            mobile_home_label(a,(Rect){row.x+44,row.y+27,row.w-100,25},MOBILE_FONT_SECONDARY,1,
                              MUTED,tr("Local file"),false);
            register_labeled_button(a,(Rect){row.x,row.y,row.w-MOBILE_CONTROL_LP,row.h},action,true,0,name);
            Rect end={row.x+row.w-MOBILE_CONTROL_LP,row.y+(row.h-MOBILE_CONTROL_LP)/2,
                      MOBILE_CONTROL_LP,MOBILE_CONTROL_LP};
            mobile_media_button(a,end,remove,ICON_CLOSE,-1,tr("Remove from queue"),true,false,false);
        }
        row.y+=row.h+gap;
    }
}

static void render_mobile_player(App *a){
    a->mu.list_h=0;
    if(a->mu.full)return;
    const int pad=MOBILE_PAGE_MARGIN_LP,gap=MOBILE_PLAYER_GAP,control=MOBILE_CONTROL_LP;
    Rect view=mobile_player_viewport();
    int width=view.w-2*pad;
    char clock[24],date[128];
    clock_text(a,clock,sizeof(clock),date,sizeof(date));
    mobile_home_status(a,clock);
    Rect header={pad,MOBILE_HOME_STATUS_HEIGHT,width,control};
    glass_surface(a,header,18,false);
    mobile_media_button(a,(Rect){header.x,header.y,control,control},A_BACK,ICON_BACK,3,tr("Back"),true,false,false);
    mobile_home_label(a,(Rect){header.x+control+12,header.y,header.w-control-24,control},
                      MOBILE_HOME_TITLE_FONT,1,TEXT,tr("Player"),false);
    static const char *names[]={"Music","Video","Photos"};
    static const int glyphs[]={ICON_MUSIC,ICON_VIDEO,ICON_IMAGE},tones[]={0,2,4};
    int span=width+gap;
    for(int n=0;n<3;n++){
        Rect tab={pad+n*span/3,MOBILE_PLAYER_TAB_Y,(n+1)*span/3-n*span/3-gap,control};
        mobile_media_button(a,tab,n==2?A_PH_TAB:A_PL_TAB+n,tab.w>=100?glyphs[n]:0,
                            tones[n],tr(names[n]),true,a->mu.tab==n,true);
    }

    bool photos=a->mu.tab==2,video=a->mu.tab==1,wide=width>=560;
    int side=wide?MAX(250,width/3):width;
    int main=wide?width-side-MOBILE_GRID_GAP_LP:width;
    int art=photos||video?CLAMP((main-2*MOBILE_PLAYER_INSET)*9/16,112,252):(wide?84:120);
    int body=2*MOBILE_PLAYER_INSET+art+MOBILE_PLAYER_LABEL_H+control+2*gap;
    if(!photos)body+=2*control+MOBILE_ROW_MIN_LP+3*gap;
    int count=photos?a->ph.queue_count:player_shown_count(a);
    int queue=2*MOBILE_PLAYER_INSET+control+gap+MAX(1,count)*(MOBILE_PLAYER_QUEUE_ROW+gap)-gap;
    a->page_content=(wide?MAX(body,queue):body+MOBILE_GRID_GAP_LP+queue)+MOBILE_GRID_GAP_LP;
    a->page_scroll=MIN(a->page_scroll,page_max_scroll(a));
    int y=view.y-(int)a->page_scroll;
    a->mu.list_top=view.y;a->mu.list_h=view.h;
    a->clip_active=true;a->clip=view;
    mobile_player_primary(a,(Rect){pad,y,main,body},art,photos,video);
    mobile_player_queue(a,(Rect){wide?pad+main+MOBILE_GRID_GAP_LP:pad,
        y+(wide?0:body+MOBILE_GRID_GAP_LP),side,queue},count,photos,video);
    a->clip_active=false;
    scroll_indicator(a,(Rect){view.w-5,view.y,3,view.h},a->page_scroll,a->page_content,ORANGE);
    if(a->nav_mode==NAV_GESTURES)
        flat_fill(a,(Rect){(view.w-126)/2,mobile_home_height()-9,126,4},2,MUTED);
}

typedef struct {
    Rect picture, picture_on_output, caption, caption_on_output, controls, controls_on_output;
} MobileCinema;

static bool mobile_player_full_reflow(void){
    return desktop_file_output_width>CW||desktop_file_output_height>CH;
}

static MobileCinema mobile_player_cinema(const App *a){
    int width=desktop_file_output_width,height=desktop_file_output_height;
    Rect picture=desktop_player_full_picture(a);
    double scale=fmin((double)width/picture.w,(double)height/picture.h);
    int pw=(int)lround(picture.w*scale),ph=(int)lround(picture.h*scale);
    Rect area={(width-pw)/2,(height-ph)/2,pw,ph};
    int pad=MOBILE_PAGE_MARGIN_LP,control=MOBILE_CONTROL_LP;
    int bar_width=MIN(CW,width-2*pad),bar_height=bar_width>=568?control:2*control+MOBILE_PLAYER_GAP;
    return (MobileCinema){
        .picture=picture,.picture_on_output=area,
        .caption={0,MEDIA_PANEL_Y,MIN(320,width-2*pad),control},
        .caption_on_output={area.x+pad,pad,MIN(320,width-2*pad),control},
        .controls={0,MEDIA_PANEL_Y+80,bar_width,bar_height},
        .controls_on_output={(width-bar_width)/2,height-pad-bar_height,bar_width,bar_height},
    };
}

/* Reuse the fitted decoder pixels behind the fixed-size control panels.
 * The size of the picture may exceed the renderer's backing canvas on a wide output. */
static void mobile_cinema_plate(App *a,MobileCinema cinema,Rect local,Rect output){
    Rect picture=cinema.picture,present=cinema.picture_on_output;
    int sx0=nx(picture.x),sy0=nx(picture.y),sw=nx(picture.w),sh=nx(picture.h);
    int ox=nx(output.x-present.x),oy=nx(output.y-present.y);
    int dw=nx(present.w),dh=nx(present.h),width=nx(local.w),height=nx(local.h);
    for(int y=0;y<height;y++){
        int py=oy+y;
        uint32_t *target=a->pixels+(size_t)(nx(local.y)+y)*NW+nx(local.x);
        const uint32_t *source=py>=0&&py<dh?a->pixels+(size_t)(sy0+(int)((int64_t)py*sh/dh))*NW+sx0:NULL;
        for(int x=0;x<width;x++){
            int px=ox+x;
            target[x]=source&&px>=0&&px<dw?source[(int)((int64_t)px*sw/dw)]:0;
        }
    }
}

static void render_mobile_player_full(App *a){
    const int pad=MOBILE_PAGE_MARGIN_LP,control=MOBILE_CONTROL_LP,gap=MOBILE_PLAYER_GAP;
    const int w=mobile_home_width(),h=mobile_home_height();
    a->mu.seek_x0=a->mu.seek_x1=0;
    bool separate=mobile_player_full_reflow();
    MobileCinema cinema={0};
    if(separate)cinema=mobile_player_cinema(a);
    Rect picture=separate?cinema.picture:(Rect){0,0,w,h};
    mobile_media_video(a,picture,true);
    if(!a->mu.controls||a->now>=a->mu.controls_until){
        a->mu.controls=false;
        register_labeled_button(a,picture,A_PL_SHOW_CONTROLS,true,0,tr("Show controls"));
        return;
    }
    Rect caption=separate?cinema.caption:(Rect){pad,pad,MIN(320,w-2*pad),control};
    bool wide=w>=600;
    Rect bar=separate?cinema.controls:(Rect){pad,h-pad-(wide?control:2*control+gap),
                                           w-2*pad,wide?control:2*control+gap};
    if(separate){
        mobile_cinema_plate(a,cinema,caption,cinema.caption_on_output);
        mobile_cinema_plate(a,cinema,bar,cinema.controls_on_output);
    }
    desktop_settings_tile(a,caption,0,18,3);
    mobile_media_button(a,(Rect){caption.x,caption.y,control,control},A_PL_EXIT_FULL,ICON_BACK,3,
                        tr("Exit full screen"),true,false,false);
    mobile_home_label(a,(Rect){caption.x+control+8,caption.y,caption.w-control-16,caption.h},
                      MOBILE_FONT_BODY,1,TEXT,a->mu.local.title,false);
    bar.h=control;
    Rect track=bar,transport=bar;
    if(wide){
        track.w=bar.w-186;
        transport.x=track.x+track.w+gap;transport.w=bar.w-track.w-gap;
    }else transport.y+=control+gap;
    mobile_media_slider(a,track,true,a->mu.local.duration_ms>0);
    mobile_media_transport(a,transport,false,true);
}
#endif

/* SPDX-License-Identifier: MIT */
#ifndef MAINLINE_MOBILE_PHOTO_H
#define MAINLINE_MOBILE_PHOTO_H

typedef struct {
    Rect image, image_on_output;
    Rect caption, caption_on_output;
    Rect toolbar, toolbar_on_output;
    Rect info, info_on_output;
    Rect wallpaper, wallpaper_on_output;
    bool separate;
} MobilePhoto;

static bool mobile_photo_fixed(const App *a){
    return desktop_mobile_session&&desktop_mode&&a->screen==PHOTO_VIEW&&!desktop_window_page&&
        !a->locked&&!a->qs.visible&&!a->bt.pairing_kind&&!pip_shown(a)&&!w7_on()&&!fx_aero()&&
        desktop_file_output_width>=320&&desktop_file_output_height>=300;
}

static MobilePhoto mobile_photo_layout(const App *a){
    int w=desktop_file_output_width,h=desktop_file_output_height;
    int pad=MOBILE_PAGE_MARGIN_LP,key=MOBILE_CONTROL_LP,gap=MOBILE_GRID_GAP_LP;
    bool side=a->ph.info&&w>=640&&w>h;
    int details_w=side?272:MIN(w-2*pad,456),details_h=side?MIN(h-2*pad,356):MIN(328,h-3*pad-2*key);
    int body_w=w-2*pad-(side?details_w+gap:0);
    int rail_w=MIN(body_w,536),caption_w=MIN(body_w,584);
    int rail_x=pad+(body_w-rail_w)/2;
    Rect caption={pad,pad,caption_w,key};
    Rect toolbar={rail_x,h-pad-key,rail_w,key};
    Rect info={side?w-pad-details_w:(w-details_w)/2,
               side?pad:toolbar.y-gap-details_h,details_w,details_h};
    Rect wallpaper={rail_x,toolbar.y-gap-key,rail_w,key};
    bool separate=w>CW||h>CH;
    double factor=separate?fmax((double)w/CW,(double)h/(MEDIA_PANEL_Y-16)):1.;
    return (MobilePhoto){
        .image={0,0,(int)lround(w/factor),(int)lround(h/factor)},
        .image_on_output={0,0,w,h},
        .caption=separate?(Rect){0,MEDIA_PANEL_Y,caption.w,caption.h}:caption,
        .caption_on_output=caption,
        .toolbar=separate?(Rect){0,MEDIA_PANEL_Y+56,toolbar.w,toolbar.h}:toolbar,
        .toolbar_on_output=toolbar,
        .info=separate?(Rect){0,MEDIA_PANEL_Y+112,info.w,info.h}:info,
        .info_on_output=info,
        .wallpaper=separate?(Rect){0,MEDIA_PANEL_Y+476,wallpaper.w,wallpaper.h}:wallpaper,
        .wallpaper_on_output=wallpaper,
        .separate=separate,
    };
}

static Rect mobile_photo_area(const App *a){
    return mobile_photo_layout(a).image;
}

static Rect mobile_photo_info_viewport(const App *a){
    Rect box=mobile_photo_layout(a).info;
    return (Rect){box.x+8,box.y+52,box.w-16,MAX(0,box.h-108)};
}

static bool mobile_photo_controls_at(const App *a,int x,int y){
    if(!a->ph.bars)return false;
    MobilePhoto layout=mobile_photo_layout(a);
    return inside(layout.caption,x,y)||inside(layout.toolbar,x,y)||
        (a->ph.info&&inside(layout.info,x,y))||(a->bg_pick&&!a->ph.info&&inside(layout.wallpaper,x,y));
}

static void mobile_photo_plate(App *a,MobilePhoto layout,Rect surface,Rect destination){
    if(layout.separate)mobile_media_plate(a,layout.image,layout.image_on_output,surface,destination);
}

static void mobile_photo_glass(App *a,Rect pane,int radius,unsigned int opacity){
    /* Use the decoded photo as the glass input even for a root plate. */
    veil(a,pane,radius,PANEL,opacity);
    if(gg_mode)gg_pane(a,pane,radius,false,0,0,0);
    else glass_surface(a,pane,radius,true);
}

static void mobile_photo_info(App *a,MobilePhoto layout,const PhotoItem *item,bool loaded){
    Rect pane=layout.info;
    mobile_photo_plate(a,layout,pane,layout.info_on_output);
    mobile_photo_glass(a,pane,20,170);
    int key=MOBILE_CONTROL_LP;
    icon(a,ICON_INFO,pane.x+13,pane.y+12,MOBILE_ICON_LP,ORANGE);
    mobile_home_label(a,(Rect){pane.x+46,pane.y,pane.w-100,key},MOBILE_HOME_TITLE_FONT,1,TEXT,tr("Info"),false);
    mobile_media_button(a,(Rect){pane.x+pane.w-key,pane.y,key,key},A_PH_INFO,ICON_CLOSE,3,
                        tr("Close info"),true,false,false);

    bool original=a->ph.original_w>0&&a->ph.original_h>0;
    bool rotated=(a->ph.rot&1)!=0;
    int width=original?(rotated?a->ph.original_h:a->ph.original_w):(rotated?a->ph.h:a->ph.w);
    int height=original?(rotated?a->ph.original_w:a->ph.original_h):(rotated?a->ph.w:a->ph.h);
    char bytes[32],dimensions[72];
    if(loaded){
        human_bytes((uint64_t)a->ph.bytes,bytes,sizeof(bytes));
        snprintf(dimensions,sizeof(dimensions),"%d × %d px",width,height);
    }
    const FileVolume *volume=media_volume(a,item->volume);
    char *full_path=volume?g_build_filename(volume->mountpoint,item->path,NULL):g_strdup(item->path);
    const char *names[]={"Filename","Size","Path",original?"Dimensions":"Preview dimensions","Orientation"};
    const char *values[]={item->name,loaded?bytes:"",full_path,loaded?dimensions:"",
        loaded?tr(width>height?"Landscape":width<height?"Portrait":"Square"):""};
    const int glyphs[]={ICON_INFO,ICON_LAYERS,A_FILES,ICON_EXPAND,ICON_IMAGE};
    Rect view=mobile_photo_info_viewport(a);
    DesktopText *path_text=desktop_layout(full_path,MOBILE_FONT_BODY,view.w-48,3,nx(20),false);
    const int row_heights[]={42,42,MAX(58,18+20*path_text->lines),42,42};
    a->page_content=0;
    for(size_t n=0;n<G_N_ELEMENTS(row_heights);n++)a->page_content+=row_heights[n];
    a->page_scroll=MIN(a->page_scroll,page_max_scroll(a));
    int y=view.y-(int)a->page_scroll;
    a->clip=view;a->clip_active=true;
    for(size_t n=0;n<G_N_ELEMENTS(names);n++){
        if(y+row_heights[n]>view.y&&y<view.y+view.h){
            icon(a,glyphs[n],view.x+7,y+9,MOBILE_ICON_LP,ORANGE);
            mobile_home_label(a,(Rect){view.x+41,y,view.w-45,19},MOBILE_FONT_SECONDARY,1,MUTED,tr(names[n]),false);
            mobile_home_label(a,(Rect){view.x+41,y+18,view.w-48,row_heights[n]-18},
                              MOBILE_FONT_BODY,n==2?3:1,TEXT,values[n],false);
        }
        y+=row_heights[n];
    }
    a->clip_active=false;
    scroll_indicator(a,(Rect){view.x+view.w-3,view.y,3,view.h},a->page_scroll,a->page_content,ORANGE);
    g_free(full_path);
    mobile_media_button(a,(Rect){pane.x+8,pane.y+pane.h-key-4,pane.w-16,key},A_PH_BACKGROUND,
                        pane.w>=292?ICON_IMAGE:0,4,tr("Set as background"),loaded&&!a->job.pid,false,true);
}

static void render_mobile_photo(App *a){
    MobilePhoto layout=mobile_photo_layout(a);
    Rect area=layout.image;
    rectangle(a,area,0x000000u);
    photo_load(a);
    const PhotoItem *item=photo_item(a);
    bool loaded=item&&a->ph.pixels&&a->ph.shown[0]&&!a->ph.loading[0];
    if(a->ph.pixels&&a->ph.shown[0]){
        a->clip=area;a->clip_active=true;
        photo_draw(a,0,0,nx(area.w),nx(area.h),0x000000u,nx(a->ph.swipe_dx),a->ph.dragging||a->ph.swiping);
        if(!loaded)veil(a,area,0,0x000000u,205);
        a->clip_active=false;
    }
    if(a->ph.error[0]){
        int width=MIN(area.w-24,360);
        Rect error={(area.w-width)/2,area.h/2-36,width,72};
        rounded(a,error,16,PANEL);
        mobile_home_label(a,error,MOBILE_FONT_BODY,2,TEXT,a->ph.error,true);
    }else if(a->ph.loading[0])photo_ring(a,area.w/2,area.h/2,0xffffffu);

    if(!a->ph.bars){
        register_labeled_button(a,area,A_PH_TAP,true,0,tr("Show photo controls"));
        return;
    }
    int key=MOBILE_CONTROL_LP;
    Rect header=layout.caption;
    mobile_photo_plate(a,layout,header,layout.caption_on_output);
    mobile_photo_glass(a,header,18,144);
    mobile_media_button(a,(Rect){header.x,header.y,key,key},A_PH_BACK,ICON_BACK,3,tr("Back"),true,false,false);
    mobile_media_button(a,(Rect){header.x+header.w-key,header.y,key,key},A_PH_INFO,ICON_INFO,0,tr("Photo info"),
                        loaded,a->ph.info,false);
    char count[32];
    snprintf(count,sizeof(count),"%d / %d",item?a->ph.at+1:0,a->ph.count);
    /* The place in the folder is whole whatever its length («148 / 150» ended in an ellipsis in the room made for
       «3 / 64»); the name takes what is left. */
    int count_w=(desktop_layout(count,MOBILE_FONT_SECONDARY,-1,1,nx(17),false)->measured*100+nx(100)-1)/nx(100)+8;
    count_w=CLAMP(count_w,56,MAX(56,header.w-2*key-80));
    mobile_home_label(a,(Rect){header.x+key+8,header.y,header.w-2*key-14-count_w,header.h},MOBILE_FONT_BODY,1,
                      TEXT,item?item->name:tr("Photos"),false);
    mobile_home_label(a,(Rect){header.x+header.w-key-4-count_w,header.y,count_w,header.h},MOBILE_FONT_SECONDARY,1,MUTED,count,true);

    Rect bar=layout.toolbar;
    mobile_photo_plate(a,layout,bar,layout.toolbar_on_output);
    mobile_photo_glass(a,bar,18,132);
    const int actions[]={A_PH_PREV,A_PH_ROTATE,A_PH_SLIDE,A_PH_ZOOM,A_PH_NEXT,A_PH_QUEUE};
    const int glyphs[]={ICON_PREV,ICON_ROTATE,a->ph.slideshow?ICON_PAUSE:ICON_PLAY,ICON_ZOOM,ICON_NEXT,ICON_QUEUE};
    const int tones[]={0,1,2,3,5,4};
    const char *labels[]={"Previous","Rotate photo",a->ph.slideshow?"Pause slideshow":"Slideshow",
                         a->ph.zoom>1.01f?"Fit photo":"Zoom photo","Next","Add to the player's photos"};
    int slots=a->ph.from_queue?5:6;
    int pitch=MIN(76,(bar.w-key)/(slots-1));
    int left=bar.x+(bar.w-key-pitch*(slots-1))/2;
    for(int n=0;n<slots;n++){
        bool available=n==0?photo_can_go(a,-1):n==4?photo_can_go(a,1):n==2?a->ph.count>1:n==5?item!=NULL:loaded;
        bool selected=n==2?a->ph.slideshow:n==3&&a->ph.zoom>1.01f;
        mobile_media_button(a,(Rect){left+n*pitch,bar.y,key,key},actions[n],glyphs[n],tones[n],
                            tr(labels[n]),available,selected,false);
    }
    if(a->ph.info&&item)mobile_photo_info(a,layout,item,loaded);
    else if(a->bg_pick){
        mobile_photo_plate(a,layout,layout.wallpaper,layout.wallpaper_on_output);
        mobile_media_button(a,layout.wallpaper,A_PH_BACKGROUND,ICON_IMAGE,4,
                            tr("Set as background"),loaded&&!a->job.pid,false,true);
    }
}
#endif

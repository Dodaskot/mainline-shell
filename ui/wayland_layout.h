/* SPDX-License-Identifier: MIT
 * Reflow groups of existing desktop widgets. Paint can extend past a group's
 * nominal rectangles, which continue to define its interactive area.
 */
#ifndef MAINLINE_WAYLAND_LAYOUT_H
#define MAINLINE_WAYLAND_LAYOUT_H
typedef struct { Rect source, destination; int paint_before, paint_after; } ShellGroup;
typedef struct { ShellGroup groups[20]; unsigned count, background_scrim; bool topmost_first, file_dialog; } ShellLayout;
typedef struct { int surface_width, surface_height, width, height; } ShellRasterGrid;

static int layout_raster_coordinate(int coordinate,int surface_extent,int buffer_extent){
    int64_t numerator=(int64_t)coordinate*buffer_extent;
    return (int)((numerator+(numerator<0?-surface_extent/2:surface_extent/2))/surface_extent);
}

/* Quantize both sides of each group against the same buffer grid. Adjacent
 * groups share a boundary even when their logical widths scale to half pixels. */
static Rect layout_raster_box(const ShellRasterGrid *grid,Rect box){
    int x0=layout_raster_coordinate(box.x,grid->surface_width,grid->width);
    int y0=layout_raster_coordinate(box.y,grid->surface_height,grid->height);
    int x1=layout_raster_coordinate(box.x+box.w,grid->surface_width,grid->width);
    int y1=layout_raster_coordinate(box.y+box.h,grid->surface_height,grid->height);
    return (Rect){x0,y0,x1-x0,y1-y0};
}

static void layout_box(ShellLayout *layout,Rect source,int x,int top,
                       double scale,int ox,int oy){
    ShellGroup *group=&layout->groups[layout->count++];
    group->source=source;
    group->destination=(Rect){ox+(int)lround(x*scale),oy+(int)lround(top*scale),
                              (int)lround(source.w*scale),(int)lround(source.h*scale)};
}

static void layout_group(ShellLayout *layout,int y,int height,int x,int top,
                         double scale,int ox,int oy){
    layout_box(layout,(Rect){0,y,CW,height},x,top,scale,ox,oy);
}

static void layout_file_row(ShellLayout *layout,int rail,int y,int height,int start,int end,
                            int extra,double scale,int ox,int oy){
    int top=DESKTOP_FILE_BODY+y-DESKTOP_FILE_TOOLBAR;
    int left=(int)lround(rail*scale);
    int insert=(int)lround((rail+start)*scale);
    int tail=(int)lround((rail+end)*scale);
    int right=(int)lround((rail+CW)*scale);
    layout_box(layout,(Rect){0,y,start,height},rail,top,scale,ox,oy);
    layout->groups[layout->count-1].destination.w=insert-left;
    if(start<end){
        layout_box(layout,(Rect){start,y,end-start,height},rail+start,top,scale,ox,oy);
        layout->groups[layout->count-1].destination.w=tail-insert+extra;
    }
    layout_box(layout,(Rect){end,y,CW-end,height},rail+end,top,scale,ox+extra,oy);
    layout->groups[layout->count-1].destination.w=right-tail;
}

/* A Files dialog or menu: its own raster, centred over the whole window. */
static void layout_file_dialog_group(const App *a,ShellLayout *layout,int width,int height){
    if(!desktop_file_fixed_dialog(a)&&!desktop_file_fixed_menu(a))return;
    Rect form=desktop_file_fixed_menu(a)?desktop_file_menu_form(a):desktop_file_dialog_form(a);
    form.y=DESKTOP_FILE_DIALOG_Y;
    int x=(width-form.w)/2,y=MAX(0,(height+DESKTOP_CAPTION_LP-form.h)/2);
    if(desktop_file_fixed_menu(a)&&desktop_files.menu_at_pointer){
        x=CLAMP(desktop_files.menu_x,0,MAX(0,width-form.w));
        y=CLAMP(desktop_files.menu_y,0,MAX(0,height-form.h));
    }
    layout_box(layout,form,x,y,1.0,0,0);
    layout->topmost_first=layout->file_dialog=true;
}

static ShellLayout layout_file_window(const App *a,int width,int height){
    ShellLayout layout={0};
    if(width<=18||height<=DESKTOP_FILE_MARGIN)return layout;
    bool sidebar=desktop_file_has_sidebar(a);
    const int rail=sidebar?DESKTOP_FILE_PLACES_WIDTH+20:0, toolbar=DESKTOP_FILE_TOOLBAR;
    const int actions=FILE_ACTIONS_ROW-68,controls=desktop_file_footer_height(a),list_end=file_list_bottom(a);
    bool preview=desktop_file_preview_visible(a);
    const int main_width=rail+CW;
    const int places_top=desktop_file_places_top(a);
    const int canvas_width=desktop_file_canvas_width(a);
    const int canvas_height=list_end+controls+DESKTOP_FILE_BODY-toolbar;
    double scale=desktop_file_width_scale(a,width-18,height-DESKTOP_FILE_MARGIN);
    if(!desktop_files_own_frame)scale=fmin(scale,(double)(height-DESKTOP_FILE_MARGIN)/canvas_height);
    int natural=(int)lround(canvas_width*scale);
    int extra=desktop_files_own_frame&&!desktop_files_grid
        ? MAX(0,width-2*DESKTOP_CONTENT_MARGIN_LP-natural) : 0;
    int ox=(width-natural-extra)/2;
    int oy=NH>NATIVE_HEIGHT?DESKTOP_FILE_MARGIN/2:(height-(int)lround(canvas_height*scale))/2;
    /* Expand the caption's empty center. Title and controls stay anchored. */
    const int left=270, right=250;
    const int caption=desktop_files_own_frame?DESKTOP_FILES_CAPTION_CANVAS:88;
    layout_box(&layout,(Rect){0,0,left,caption},0,0,scale,ox,oy);
    layout_box(&layout,(Rect){left,0,CW-left-right,caption},left,0,scale,ox,oy);
    layout.groups[1].destination.w=(int)lround((canvas_width-right)*scale)-(int)lround(left*scale)+extra;
    layout_box(&layout,(Rect){CW-right,0,right,caption},canvas_width-right,0,scale,ox+extra,oy);
    if(sidebar)
        layout_box(&layout,(Rect){0,places_top,DESKTOP_FILE_PLACES_WIDTH,DESKTOP_FILE_PLACES_HEIGHT},
                   0,DESKTOP_FILE_BODY,scale,ox,oy);
    if(extra&&desktop_file_reflow_list(a)){
        Rect search=desktop_file_search_box(a);
        int search_split=search.x+search.w-54;
        /* Pin the file actions and metadata to the trailing edge. Only
           the empty material in the path, search and name column grows. */
        layout_file_row(&layout,rail,toolbar,196-toolbar,406,406,extra,scale,ox,oy);
        layout_file_row(&layout,rail,196,81,589,595,extra,scale,ox,oy);
        layout_file_row(&layout,rail,277,FILE_LIST_TOP-277,search_split,search_split+8,extra,scale,ox,oy);
        layout_file_row(&layout,rail,FILE_LIST_TOP,list_end-FILE_LIST_TOP,340,346,extra,scale,ox,oy);
    }else layout_group(&layout,toolbar,list_end-toolbar,rail,DESKTOP_FILE_BODY,scale,ox+extra/2,oy);
    if(controls)layout_group(&layout,actions,controls,rail,DESKTOP_FILE_BODY+list_end-toolbar,scale,ox,oy);
    if(preview)
        layout_box(&layout,(Rect){DESKTOP_FILE_PLACES_WIDTH,places_top,
                                  DESKTOP_FILE_PREVIEW_WIDTH,DESKTOP_FILE_PLACES_HEIGHT},
                   main_width+14,DESKTOP_FILE_BODY,scale,ox+extra,oy);
    layout_file_dialog_group(a,&layout,width,height);
    return layout;
}

/* The PC text editor: one band of the page, its middle column stretched to the
 * window's extra width (desktop_text_layout). The text is drawn afterwards. */
static ShellLayout layout_file_text_window(const App *a,int width,int height){
    ShellLayout layout={0};
    DesktopTextLayout t=desktop_text_layout(a);
    int band=MIN(height,CANVAS_ATLAS_LP-1);
    if(t.page<=0||band<=0)return layout;
    if(!t.extra)layout_box(&layout,(Rect){0,0,t.page,band},0,0,1.0,0,0);
    else{
        layout_box(&layout,(Rect){0,0,t.left,band},0,0,1.0,0,0);
        layout_box(&layout,(Rect){t.left,0,t.right-t.left,band},t.left,0,1.0,0,0);
        layout.groups[layout.count-1].destination.w=t.right-t.left+t.extra;
        layout_box(&layout,(Rect){t.right,0,t.page-t.right,band},t.right+t.extra,0,1.0,0,0);
    }
    layout_file_dialog_group(a,&layout,width,height);
    return layout;
}

/* PC properties and volume pages: a column of at most CW logical units in the
 * middle, the caption across the window with its controls at the right. */
static ShellLayout layout_leaf_column_window(const App *a,int width,int height){
    ShellLayout layout={0};
    DesktopLeafColumn o=desktop_leaf_column_geometry();
    int controls=o.page-DESKTOP_CONTENT_MARGIN_LP-3*DESKTOP_CONTROL_LP-8;
    if(o.page<=0||controls<=0)return layout;
    layout_box(&layout,(Rect){0,0,controls,DESKTOP_CAPTION_LP},0,0,1.0,0,0);
    layout_box(&layout,(Rect){controls,0,o.page-controls,DESKTOP_CAPTION_LP},width-o.page+controls,0,1.0,0,0);
    int body=MIN(height,CANVAS_ATLAS_LP-1)-DESKTOP_CAPTION_LP;
    if(body>0)layout_box(&layout,(Rect){0,DESKTOP_CAPTION_LP,o.page,body},o.left,DESKTOP_CAPTION_LP,1.0,0,0);
    layout_file_dialog_group(a,&layout,width,height);
    return layout;
}

/* The Terminal window: the caption with its controls at the right; the grid is painted over the frame
 * (shell_terminal_paint); an open menu is a group of its own where it opened. */
static ShellLayout layout_terminal_window(int width,int height){
    ShellLayout layout={0};
    int page=st_page_width(),controls=st_caption_controls();
    (void)height;
    if(page<=0||controls<=0)return layout;
    layout_box(&layout,(Rect){0,0,controls,DESKTOP_CAPTION_LP},0,0,1.0,0,0);
    layout_box(&layout,(Rect){controls,0,page-controls,DESKTOP_CAPTION_LP},width-page+controls,0,1.0,0,0);
    if(st.menu){
        Rect source=st_menu_canvas();
        layout_box(&layout,source,st.menu_box.x,st.menu_box.y,1.0,0,0);
        layout.topmost_first=true;
    }
    return layout;
}

static int layout_list_height(Rect view,int64_t remaining,int minimum){
    return (int)MIN(view.h,MAX(remaining,minimum));
}

/* The next column starts at a row boundary in the scrolled canvas. */
static int layout_column_break(int height,int stride,int64_t scroll){
    if(height<2*stride)return height;
    int offset=(int)(scroll%stride);
    int split=((height/2+offset+stride/2)/stride)*stride-offset;
    return split>0&&split<height?split:height;
}

static bool shell_reflow_available(const App *a,int width,int height){
    return width>=600&&(int64_t)width*5>=(int64_t)height*4&&!a->qs.visible&&!a->tr.active&&
           !a->tr.armed&&!a->locked&&!a->bt.pairing_kind&&!a->mu.output_sheet&&
           !a->mu.device_sheet&&!task_shown(a);
}

static bool mobile_file_toast_row(const App *a){
    return desktop_mobile_session&&a->screen==FILE_BROWSER&&desktop_files.menu==FILE_MENU_NONE&&
           desktop_file_output_width>desktop_file_output_height&&
           shell_reflow_available(a,desktop_file_output_width,desktop_file_output_height);
}

static ShellLayout layout_settings_window(const App *a,int width,int height){
    ShellLayout layout={0};
    int content_width=desktop_settings_width(),controls=desktop_settings_caption_controls();
    DesktopSettingsFrame frame=desktop_settings_frame(a);
    /* Keep the rounded button's shadow with the right slice. A caption
       button has zero lift, so the GPU penumbra extends 20 atlas pixels. */
    const int shadow_pad=14;
    int split=controls-(width>content_width?shadow_pad:0);
    layout_box(&layout,(Rect){0,0,split,DESKTOP_CAPTION_LP},0,0,1.0,0,0);
    layout_box(&layout,(Rect){split,0,content_width-split,DESKTOP_CAPTION_LP},
               width-content_width+split,0,1.0,0,0);
    int y=DESKTOP_CAPTION_LP;
    int content_height=MAX(0,MIN(height,frame.split?DSETTINGS_RAIL_CANVAS_Y:CH)-y);
    if(content_height>0)
        layout_box(&layout,(Rect){0,y,frame.band_w,content_height},frame.band_x,y,1.0,0,0);
    if(frame.split){
        /* The category column, from its own band below the page band. Drawn last, its glow
           stays whole where it meets the page's margin. */
        int rail_band=DSETTINGS_RAIL_X+DSETTINGS_RAIL_W+DSETTINGS_RAIL_PAD;
        int rail_height=MIN(DSETTINGS_RAIL_H+2*DSETTINGS_RAIL_PAD,MAX(0,height-(SETTINGS_SEARCH_Y-DSETTINGS_RAIL_PAD)));
        if(rail_height>0)
            layout_box(&layout,(Rect){0,DSETTINGS_RAIL_CANVAS_Y,rail_band,rail_height},0,
                       SETTINGS_SEARCH_Y-DSETTINGS_RAIL_PAD,1.0,0,0);
    }
    if(a->screen==TOOLS&&desktop_settings_overview(a)&&desktop_settings.keyboard){
        double scale=desktop_settings_keyboard_scale();
        if(scale>0.)layout_group(&layout,SETTINGS_KEYBOARD_Y,SETTINGS_KEYBOARD_HEIGHT,0,0,scale,
                                 (width-(int)lround(CW*scale))/2,height-(int)lround(SETTINGS_KEYBOARD_HEIGHT*scale));
    }
    return layout;
}

static ShellLayout layout_home_window(int width,int height){
    ShellLayout layout={0};
    int content_width=desktop_home_width(),controls=desktop_home_caption_controls();
    Rect field=desktop_home_search();
    layout_box(&layout,(Rect){0,0,controls,DESKTOP_CAPTION_LP},0,0,1.0,0,0);
    layout_box(&layout,(Rect){controls,0,content_width-controls,DESKTOP_CAPTION_LP},
               width-content_width+controls,0,1.0,0,0);
    int y=DESKTOP_CAPTION_LP,x=(width-content_width)/2;
    if(field.y>y)
        layout_box(&layout,(Rect){0,y,content_width,field.y-y},x,y,1.0,0,0);
    int footer=field.h+DESKTOP_CONTENT_MARGIN_LP;
    layout_box(&layout,(Rect){0,field.y,content_width,footer},x,height-footer,1.0,0,0);
    return layout;
}

static ShellLayout layout_apps_window(int width,int height){
    ShellLayout layout={0};
    const int canvas=desktop_home_width(),left=(width-canvas)/2;
    const int split=desktop_home_caption_controls()-(width>canvas?14:0);
    const int body=MIN(height,CH)-DESKTOP_CAPTION_LP;
    layout_box(&layout,(Rect){0,0,split,DESKTOP_CAPTION_LP},0,0,1.0,0,0);
    layout_box(&layout,(Rect){split,0,canvas-split,DESKTOP_CAPTION_LP},width-canvas+split,0,1.0,0,0);
    if(body>0)
        layout_box(&layout,(Rect){0,DESKTOP_CAPTION_LP,canvas,body},left,DESKTOP_CAPTION_LP,1.0,0,0);
    return layout;
}

/* A band of the canvas with room for its tiles' shadows, at a window position. */
static void layout_photo_band(ShellLayout *layout,Rect band,Rect place){
    const int margin=8;
    if(band.w<=0||band.h<=0)return;
    layout_box(layout,(Rect){band.x-margin,band.y-margin,band.w+2*margin,band.h+2*margin},place.x-margin,place.y-margin,1.,0,0);
}

static ShellLayout layout_photo_window(const App *a,int width,int height){
    ShellLayout layout={0};
    (void)height;
    DesktopPhotoWide o=desktop_photo_wide_layout(a);
    layout_box(&layout,(Rect){0,0,o.controls,DESKTOP_CAPTION_LP},0,0,1.,0,0);
    layout_box(&layout,(Rect){o.controls,0,o.page-o.controls,DESKTOP_CAPTION_LP},width-o.page+o.controls,0,1.,0,0);
    layout.groups[layout.count++]=(ShellGroup){.source=o.band_picture,.destination=o.picture};
    if(o.columns)layout_photo_band(&layout,o.band_side,o.side);
    layout_photo_band(&layout,o.band_toolbar,o.toolbar);
    if(o.band_details.w)layout_photo_band(&layout,o.band_details,o.details);
    if(o.band_toast.w)layout_photo_band(&layout,o.band_toast,o.toast);
    return layout;
}

static void layout_fullscreen_media_controls(ShellLayout *layout,Rect panel,int width,int height){
    /* Keep controls clickable throughout the dock's handle-to-dock transition.
       The picture still uses the full output rectangle. */
    int dock_top=height-DESKTOP_DOCK_HEIGHT_LP-DESKTOP_DOCK_BOTTOM_MARGIN_LP;
    int top=MAX(0,dock_top-panel.h-DESKTOP_GRID_GAP_LP);
    layout_box(layout,panel,(width-panel.w)/2,top,1.,0,0);
}

static ShellLayout layout_media_window(const App *a,int width,int height){
    ShellLayout layout={0};
    if(desktop_photo_wide(a))return layout_photo_window(a,width,height);
    if(a->screen==PHOTO_VIEW&&desktop_photo_expanded){
        layout.topmost_first=true;
        Rect picture=desktop_photo_area(a),toolbar=desktop_photo_full_toolbar(a),info=desktop_photo_full_info(a);
        double scale=fmin((double)width/picture.w,(double)height/picture.h);
        layout_box(&layout,picture,0,0,scale,(width-(int)lround(picture.w*scale))/2,
                   (height-(int)lround(picture.h*scale))/2);
        layout_fullscreen_media_controls(&layout,toolbar,width,height);
        if(info.w>0)layout_box(&layout,info,width-info.w-12,12,1.,0,0);
        return layout;
    }
    if(a->screen==PLAYER&&a->mu.full){
        layout.topmost_first=true;
        Rect picture=desktop_player_full_picture(a);
        double scale=fmin((double)width/picture.w,(double)height/picture.h);
        layout_box(&layout,picture,0,0,scale,(width-(int)lround(picture.w*scale))/2,
                   (height-(int)lround(picture.h*scale))/2);
        if(a->mu.controls){
            int panel_width=MIN(CW,width);
            layout_fullscreen_media_controls(&layout,(Rect){0,MEDIA_PANEL_Y,panel_width,96},width,height);
        }
        return layout;
    }
    DesktopMedia media=desktop_media_layout(a);
    int controls=desktop_media_caption_controls(media);
    layout_box(&layout,(Rect){0,0,controls,DESKTOP_CAPTION_LP},0,0,1.,0,0);
    layout_box(&layout,(Rect){controls,0,media.caption_width-controls,DESKTOP_CAPTION_LP},
               width-media.caption_width+controls,0,1.,0,0);
    const int main_top=DESKTOP_CAPTION_LP;
    int span=media.primary_width+(media.columns?media.side_width+DESKTOP_GRID_GAP_LP:0);
    int left=(width-span)/2;
    if(media.primary_bottom>main_top)
        layout_box(&layout,(Rect){0,main_top,media.primary_width,media.primary_bottom-main_top},left,main_top,1.,0,0);
    if(media.side_height>0&&(media.columns||media.queue_page)){
        int x=media.columns?left+media.primary_width+DESKTOP_GRID_GAP_LP:left;
        layout_box(&layout,(Rect){0,MEDIA_PANEL_Y,media.side_width,media.side_height},x,media.side_top,1.,0,0);
    }
    return layout;
}

static ShellLayout layout_browser_window(const App *a,int width,int height){
    ShellLayout layout={0};
    int canvas=desktop_browser_width(),left=(width-canvas)/2,controls=desktop_browser_caption_controls();
    int title=desktop_browser_compact()?controls:DESKTOP_BROWSER_TITLE_END;
    int tabs=desktop_browser_tabs_top(),top=desktop_browser_body_top();
    layout_box(&layout,(Rect){0,0,title,DESKTOP_CAPTION_LP},0,0,1.0,0,0);
    if(title<controls){
        int counter=desktop_browser_counter_x();
        int slice=counter-8-DESKTOP_BROWSER_ADDRESS_CAP-DESKTOP_BROWSER_ADDRESS_SLICE,extra=width-canvas;
        if(desktop_browser_address_stretches()&&extra>0&&slice>title){
            /* The address field reaches the counter: a narrow slice of its plain body is drawn wider and its end
               follows the counter; its text stops before the slice (desktop_browser_address). */
            layout_box(&layout,(Rect){title,0,slice-title,DESKTOP_CAPTION_LP},title,0,1.0,0,0);
            layout.groups[layout.count++]=(ShellGroup){
                .source=(Rect){slice,0,DESKTOP_BROWSER_ADDRESS_SLICE,DESKTOP_CAPTION_LP},
                .destination=(Rect){slice,0,DESKTOP_BROWSER_ADDRESS_SLICE+extra,DESKTOP_CAPTION_LP}};
            int cap=slice+DESKTOP_BROWSER_ADDRESS_SLICE;
            layout_box(&layout,(Rect){cap,0,counter-cap,DESKTOP_CAPTION_LP},cap+extra,0,1.0,0,0);
        }else
            layout_box(&layout,(Rect){title,0,counter-title,DESKTOP_CAPTION_LP},title,0,1.0,0,0);
        layout_box(&layout,(Rect){counter,0,controls-counter,DESKTOP_CAPTION_LP},width-canvas+counter,0,1.0,0,0);
    }
    layout_box(&layout,(Rect){controls,0,canvas-controls,DESKTOP_CAPTION_LP},width-canvas+controls,0,1.0,0,0);
    layout_box(&layout,(Rect){0,DESKTOP_CAPTION_LP,canvas,tabs-DESKTOP_CAPTION_LP},0,DESKTOP_CAPTION_LP,1.0,0,0);
    layout_box(&layout,(Rect){0,tabs,canvas,top-tabs},0,tabs,1.0,0,0);
    if(web_ntp(a)){
        Rect view=desktop_browser_start_viewport();
        if(view.h>0)layout_box(&layout,view,left,view.y,1.0,0,0);
        int right=desktop_browser_footer_right()-4;
        int footer=height-DESKTOP_CONTROL_LP-DESKTOP_CONTENT_MARGIN_LP;
        layout_box(&layout,(Rect){0,DESKTOP_BROWSER_FOOTER_Y,right,DESKTOP_CONTROL_LP},0,footer,1.0,0,0);
        layout_box(&layout,(Rect){right,DESKTOP_BROWSER_FOOTER_Y,canvas-right,DESKTOP_CONTROL_LP},width-canvas+right,footer,1.0,0,0);
    }else if(desktop_browser_live_frame(a)){
        /* Wayland composites the live WebKit page directly in logical units. */
    }else if(a->web_visible){
        int pad=DESKTOP_CONTENT_MARGIN_LP,room=MAX(0,height-top-pad);
        double scale=fmin(1.0,(double)(width-2*pad)/CW);
        int shown=MIN(WEB_PAGE_BOTTOM-WEB_TOP,(int)floor((double)room/scale));
        if(shown>0)
            layout_group(&layout,WEB_TOP,shown,0,0,scale,(width-(int)lround(CW*scale))/2,top);
    }else if(height>top){
        layout_box(&layout,(Rect){0,top,canvas,MIN(height,CH)-top},left,top,1.0,0,0);
    }
    return layout;
}

/* Fit the shade to the landscape output independently of the portrait page
 * behind it. The status and navigation stay in a neighboring column. */
static ShellLayout layout_mobile_panel(const App *a,int width,int height){
    ShellLayout layout={0};
    const int margin=10,gap=18,status_height=84,min_nav_width=288;
    int bottom=tab_top(a)-12,nav_y=tab_top(a)-6;
    int visible_height=MIN(bottom,(int)a->qs.height);
    int sheet_height=MAX(qs_compact_height(a),visible_height),nav_height=CH-nav_y;
    int available_width=width-2*margin-gap;
    double scale=fmin((double)(available_width-min_nav_width)/CW,(double)(height-2*margin)/sheet_height);
    int panel_width=(int)lround(CW*scale);
    double nav_scale=fmin(scale,(double)(available_width-panel_width)/CW);
    int nav_width=(int)lround(CW*nav_scale);
    int left=(width-panel_width-nav_width-gap)/2;
    int top=(height-(int)lround(sheet_height*scale))/2;
    if(visible_height>0)
        layout_group(&layout,bottom-visible_height,visible_height,0,sheet_height-visible_height,
                     scale,left+nav_width+gap,top);
    layout_group(&layout,0,status_height,0,0,nav_scale,left,top);
    layout_group(&layout,nav_y,nav_height,0,0,nav_scale,left,height-top-(int)lround(nav_height*nav_scale));
    return layout;
}

static ShellLayout layout_mobile_display(const App *a,int width,int height){
    ShellLayout layout={0};
    int content=mobile_display_width();
    layout_box(&layout,(Rect){0,0,content,mobile_display_bottom(a)},(width-content)/2,0,1.0,0,0);
    if(a->nav_mode==NAV_GESTURES){
        /* The existing gesture code still owns the bottom edge sequence. */
        const double scale=.6;
        int span=MIN(CW,(int)floor(width/scale));
        layout_box(&layout,(Rect){(CW-span)/2,1554,span,46},0,0,scale,
                   (width-(int)lround(span*scale))/2,height-28);
    }else if(a->nav_mode==NAV_BUTTONS){
        const double scale=.64;
        int span=MIN(180,(int)floor(width/(3*scale)));
        int draw=(int)lround(span*scale);
        for(int n=0;n<3;n++){
            int center=150+210*n;
            layout_box(&layout,(Rect){center-span/2,1512,span,88},0,0,scale,
                       width*(2*n+1)/6-draw/2,height-58);
        }
    }
    return layout;
}

static ShellLayout layout_home(const App *a,int width,int height,bool home_gutter){
    ShellLayout layout={0};
    if(mobile_photo_fixed(a)){
        MobilePhoto photo=mobile_photo_layout(a);
        layout.topmost_first=true;
        layout.groups[layout.count++]=(ShellGroup){.source=photo.image,.destination=photo.image_on_output};
        if(a->ph.bars&&photo.separate){
            layout.groups[layout.count++]=(ShellGroup){.source=photo.caption,.destination=photo.caption_on_output};
            layout.groups[layout.count++]=(ShellGroup){.source=photo.toolbar,.destination=photo.toolbar_on_output};
            if(a->ph.info)
                layout.groups[layout.count++]=(ShellGroup){.source=photo.info,.destination=photo.info_on_output};
            else if(a->bg_pick)
                layout.groups[layout.count++]=(ShellGroup){.source=photo.wallpaper,.destination=photo.wallpaper_on_output};
        }
        return layout;
    }
    if(mobile_player_fixed(a)&&a->mu.full&&mobile_player_full_reflow()){
        MobileCinema cinema=mobile_player_cinema(a);
        layout.topmost_first=true;
        layout.groups[layout.count++]=(ShellGroup){.source=cinema.picture,.destination=cinema.picture_on_output};
        if(a->mu.controls){
            layout.groups[layout.count++]=(ShellGroup){.source=cinema.caption,.destination=cinema.caption_on_output};
            layout.groups[layout.count++]=(ShellGroup){.source=cinema.controls,.destination=cinema.controls_on_output};
        }
        return layout;
    }
    if(mobile_browser_fullscreen(a)){
        Rect exit=mobile_browser_fullscreen_exit();
        layout_box(&layout,exit,exit.x,exit.y,1.0,0,0);
        return layout;
    }
    if(shell_terminal_fixed(a)&&shell_terminal_window())return layout_terminal_window(width,height);
    if((shell_terminal_fixed(a)&&shell_terminal_mobile())||mobile_bt_pairing_fixed(a)||mobile_home_fixed(a)||mobile_files_fixed(a)||mobile_link_info_fixed(a)||mobile_file_volumes_fixed(a)||mobile_settings_fixed(a)||mobile_notices_history_fixed(a)||mobile_theme_fixed(a)||mobile_panel_fixed(a)||mobile_player_fixed(a)||mobile_text_fixed(a)||mobile_text_dialog_fixed(a)||mobile_browser_reflow(a)||mobile_system_fixed(a)){
        int canvas=mobile_home_width(),content_height=mobile_home_height();
        layout_box(&layout,(Rect){0,0,canvas,content_height},(width-canvas)/2,0,1.0,0,0);
        if(mobile_files_fixed(a)&&desktop_files.menu!=FILE_MENU_NONE)layout.background_scrim=MOBILE_FILES_SCRIM_ALPHA;
        return layout;
    }
    if(desktop_media_fixed(a))return layout_media_window(a,width,height);
    if(desktop_text_page(a))return layout_file_text_window(a,width,height);
    if(desktop_leaf_column(a)||(desktop_leaf_dialog(a)&&desktop_leaf_origin(a)!=LEAF_BROWSER))
        return layout_leaf_column_window(a,width,height);
    if(desktop_file_workspace(a))return layout_file_window(a,width,height);
    if(desktop_settings_window_fixed(a))
        return layout_settings_window(a,width,height);
    if(desktop_home_fixed(a))return layout_home_window(width,height);
    if(desktop_apps_fixed(a))return layout_apps_window(width,height);
    if(desktop_browser_fixed(a))return layout_browser_window(a,width,height);
    if(mobile_display_fixed(a)||mobile_settings_leaf_fixed(a))return layout_mobile_display(a,width,height);
    if(desktop_panel_landscape(a,width,height))
        return layout_mobile_panel(a,width,height);
    /* A Files toast must not move folder rows under an in-flight tap. */
    bool keep_files_layout=desktop_mobile_session&&a->screen==FILE_BROWSER;
    if(!shell_reflow_available(a,width,height)||(!keep_files_layout&&a->toast_until>a->now))return layout;
    bool home=a->screen==HOME;
    bool apps=home&&desktop_state.view==1&&!desktop_state.search_keyboard;
    bool tasks=home&&desktop_state.view==2;
    bool history=home&&desktop_state.view==4;
    bool settings=a->screen==TOOLS,glass=a->screen==GLASS_SETTINGS,display=a->screen==DISPLAY_SETTINGS;
    bool volumes=a->screen==FILE_VOLUMES;
    bool files=volumes||a->screen==FILE_BROWSER;
    if((settings&&desktop_settings_keyboard(a))||(files&&desktop_files.menu!=FILE_MENU_NONE))return layout;
    if(!(home&&desktop_state.view==0)&&!apps&&!tasks&&!history&&!settings&&!glass&&!display&&!files)return layout;
    const int columns=1464;
    int list_top=volumes?VOLUME_LIST_TOP:FILE_LIST_TOP;
    int list_bottom=volumes?VOLUME_LIST_BOTTOM-volume_shift(a):file_list_bottom(a);
    int nav_y=tab_top(a)-6,nav_height=CH-nav_y;
    int favorites=home&&desktop_state.view==0?desktop_home_rows(a).favorites_y:404;
    Rect view={0};
    int content=0,split=0,list_y=0;
    if(apps||settings||tasks){
        view=apps?desktop_apps_viewport(a):tasks?desktop_windows_viewport(a):tools_viewport(a);
        int64_t scroll=apps?a->app_list_scroll:tasks?a->home_scroll:a->tools_scroll;
        int64_t extent=settings?a->tools_content:a->home_content;
        int stride=apps?APP_GRID_STEP:tasks?WINDOW_ROW_STEP:SETTINGS_ROW_STEP;
        content=layout_list_height(view,extent-scroll,stride);
        split=layout_column_break(content,stride,scroll);
        list_y=apps?252:tasks?270:236;
    }
    int total=history?980:glass?880:display?940:files?MAX(1040,list_bottom-list_top+38):
        apps||settings||tasks?list_y+MAX(split,content-split)+nav_height+24:MAX(favorites+346,670)+nav_height;
    double scale=fmin((double)(width-16)/columns,(double)(height-8)/total);
    int ox=(width-(int)lround(columns*scale))/2,oy=(height-(int)lround(total*scale))/2;
    if(history){
        if(notice_detail()){
            /* Sender and subject on the left, message body on the right. */
            layout_group(&layout,0,224,0,0,scale,ox,oy);
            layout_group(&layout,260,280,0,224,scale,ox,oy);
            layout_group(&layout,550,456,744,110,scale,ox,oy);
            layout_group(&layout,1014,260,0,506,scale,ox,oy);
            layout_group(&layout,1298,102,744,596,scale,ox,oy);
        }else{
            layout_group(&layout,0,224,0,0,scale,ox,oy);
            layout_group(&layout,224,108,744,106,scale,ox,oy);
            for(int i=0;i<NOTICE_PAGE_SIZE;i++)
                layout_group(&layout,338+i*216,216,(i%2)*744,224+(i/2)*216,scale,ox,oy);
            layout_group(&layout,1260,108,372,662,scale,ox,oy);
        }
        layout_group(&layout,1400,200,372,total-200,scale,ox,oy);
        return layout;
    }
    if(files){
        layout_group(&layout,0,list_top,0,0,scale,ox,oy);
        layout_group(&layout,list_top,list_bottom-list_top,744,18,scale,ox,oy);
        layout_group(&layout,list_bottom,CH-list_bottom,0,total-(CH-list_bottom)-20,scale,ox,oy);
        return layout;
    }
    if(display){
        layout_group(&layout,0,740,0,0,scale,ox,oy);
        layout_group(&layout,740,652,744,40,scale,ox,oy);
        layout_group(&layout,1400,200,0,740,scale,ox,oy);
        return layout;
    }
    if(glass){
        /* Split between complete adjustment rows; keep the system navigation
           separately centered below both columns. */
        layout_group(&layout,0,DESKTOP_GLASS_SPLIT_Y,0,0,scale,ox,oy);
        layout_group(&layout,DESKTOP_GLASS_SPLIT_Y,1510-DESKTOP_GLASS_SPLIT_Y,744,54,scale,ox,oy);
        layout_group(&layout,1510,CH-1510,372,total-(CH-1510),scale,ox,oy);
        return layout;
    }
    if(tasks){
        layout_group(&layout,0,view.y,0,0,scale,ox,oy);
        if (a->home_content > 0) {
            layout_box(&layout, (Rect){0, view.y, WINDOW_SCROLL_RAIL_X, split},
                       0, list_y, scale, ox, oy);
            if (content > split)
                layout_box(&layout, (Rect){0, view.y+split, WINDOW_SCROLL_RAIL_X, content-split},
                           744, list_y, scale, ox, oy);
            if (a->home_content > view.h) {
                /* The columns share one scroll offset and one scroll indicator. */
                int last_column = content > split ? 744 : 0;
                layout_box(&layout, (Rect){WINDOW_SCROLL_RAIL_X, view.y, WINDOW_SCROLL_RAIL_WIDTH, view.h},
                           last_column + WINDOW_SCROLL_RAIL_X, list_y, scale, ox, oy);
                layout.groups[layout.count-1].destination.h =
                    (int)lround(MAX(split, content-split)*scale);
            }
        } else {
            layout_group(&layout,view.y,140,744,82,scale,ox,oy);
        }
        layout_group(&layout,nav_y,nav_height,372,total-nav_height,scale,ox,oy);
        return layout;
    }
    if(apps||settings){
        int search_top=apps?224:184;
        layout_group(&layout,0,search_top,0,0,scale,ox,oy);
        layout_group(&layout,search_top,view.y-search_top,744,104,scale,ox,oy);
        layout_group(&layout,view.y,split,0,list_y,scale,ox,oy);
        if(content>split)
            layout_group(&layout,view.y+split,content-split,744,list_y,scale,ox,oy);
        if(apps&&desktop_state.catalog_failed)
            layout_group(&layout,view.y+view.h-84,84,744,list_y+MAX(split,content-split)-84,scale,ox,oy);
    }else{
        layout_group(&layout,0,favorites,0,0,scale,ox,oy);
        layout_group(&layout,favorites+(home_gutter?HOME_COLUMN_GUTTER:0),458,744,106,scale,ox,oy);
        if(home_gutter){
            layout.groups[0].paint_after=HOME_COLUMN_PAINT_PAD;
            layout.groups[1].paint_before=HOME_COLUMN_PAINT_PAD;
        }
        int bottom=shell_bottom(a),controls=96+(a->media.playing?112:0);
        layout_group(&layout,bottom-controls,controls,0,favorites+44,scale,ox,oy);
    }
    layout_group(&layout,nav_y,nav_height,372,total-nav_height,scale,ox,oy);
    return layout;
}

static bool layout_position(const ShellLayout *layout,double x,double y,int *sx,int *sy){
    desktop_logical_pointer_x=x;desktop_logical_pointer_y=y;
    for(unsigned n=0;n<layout->count;n++){
        unsigned i=layout->topmost_first?layout->count-1-n:n;
        ShellGroup g=layout->groups[i];Rect d=g.destination;
        if(x<d.x||y<d.y||x>=d.x+d.w||y>=d.y+d.h)continue;
        *sx=g.source.x+(int)((x-d.x)*g.source.w/d.w);
        *sy=g.source.y+(int)((y-d.y)*g.source.h/d.h);
        return true;
    }
    *sx=*sy=0;
    return false;
}

/* Translate a canvas control to the same compositor-local rectangle used by
 * presentation and pointer hit testing, including truncated scroll rows. */
static bool layout_control(const ShellLayout *layout,Rect control,Rect *out){
    for(unsigned i=0;i<layout->count;i++){
        ShellGroup g=layout->groups[i];Rect s=g.source,d=g.destination;
        int left=MAX(control.x,s.x),top=MAX(control.y,s.y);
        int right=MIN(control.x+control.w,s.x+s.w),bottom=MIN(control.y+control.h,s.y+s.h);
        if(left>=right||top>=bottom)continue;
        *out=(Rect){d.x+(int)lround((double)(left-s.x)*d.w/s.w),d.y+(int)lround((double)(top-s.y)*d.h/s.h),
                    MAX(1,(int)lround((double)(right-left)*d.w/s.w)),MAX(1,(int)lround((double)(bottom-top)*d.h/s.h))};
        /* A Files row can span the name column, gap and metadata in the same viewport. */
        if(desktop_files_own_frame){
            for(unsigned j=i+1;j<layout->count;j++){
                ShellGroup next=layout->groups[j];
                if(next.source.y!=s.y||next.source.h!=s.h||next.source.x!=s.x+s.w||
                   next.destination.y!=d.y||next.destination.h!=d.h||next.source.x>=control.x+control.w)break;
                int last=MIN(next.source.x+next.source.w,control.x+control.w);
                int right_edge=next.destination.x+(int)lround((double)(last-next.source.x)*next.destination.w/next.source.w);
                out->w=MAX(out->w,right_edge-out->x);
                s=next.source;d=next.destination;
            }
        }
        return true;
    }
    return false;
}

static void layout_file_text(cairo_t *cr,PangoLayout *layout,Rect box,const char *label,
                             uint32_t ink,PangoAlignment alignment){
    if(box.w<1||box.h<1)return;
    char *valid=g_utf8_validate(label,-1,NULL)?NULL:g_utf8_make_valid(label,-1);
    pango_layout_set_text(layout,valid?valid:label,-1);
    g_free(valid);
    pango_layout_set_width(layout,box.w*PANGO_SCALE);
    pango_layout_set_alignment(layout,alignment);
    int height=0;
    pango_layout_get_pixel_size(layout,NULL,&height);
    cairo_set_source_rgb(cr,((ink>>16)&255u)/255.,((ink>>8)&255u)/255.,(ink&255u)/255.);
    cairo_move_to(cr,box.x,box.y+(box.h-height)/2.);
    pango_cairo_show_layout(cr,layout);
}

static void layout_file_foreground(const App *a,const ShellLayout *layout,uint32_t *pixels,
                                   const ShellRasterGrid *grid){
    Rect view=browser_viewport(a),names;
    const Rect field=desktop_file_search_box(a);
    cairo_surface_t *surface=cairo_image_surface_create_for_data((unsigned char *)pixels,CAIRO_FORMAT_RGB24,
                                                               grid->width,grid->height,grid->width*4);
    cairo_t *cr=cairo_create(surface);
    cairo_scale(cr,(double)grid->width/grid->surface_width,(double)grid->height/grid->surface_height);
    PangoLayout *text=pango_cairo_create_layout(cr);
    pango_layout_set_single_paragraph_mode(text,TRUE);
    pango_layout_set_ellipsize(text,PANGO_ELLIPSIZE_END);
    pango_layout_set_height(text,-1);
    PangoFontDescription *font=pango_font_description_new();
    pango_font_description_set_family(font,"sans-serif");
    pango_font_description_set_absolute_size(font,15*PANGO_SCALE);
    pango_layout_set_font_description(text,font);
    pango_font_description_free(font);
    Rect bounds;
    if(layout_control(layout,(Rect){99,field.y,field.x+field.w-117,field.h},&bounds)){
        bool query=a->fs_query[0];
        layout_file_text(cr,text,bounds,query?a->fs_query:tr("Search in folder"),query?TEXT:MUTED,PANGO_ALIGN_LEFT);
    }
    if(!a->file_total&&layout_control(layout,(Rect){view.x,view.y+16,view.w,86},&bounds))
        layout_file_text(cr,text,bounds,desktop_file_empty_label(a),MUTED,PANGO_ALIGN_CENTER);
    if(view.h>0&&layout_control(layout,(Rect){90,view.y,257,view.h},&names)){
        names.w=MAX(0,names.w-8);
        cairo_rectangle(cr,names.x,names.y,names.w,names.h);
        cairo_clip(cr);
        int stride=file_list_stride(a);
        double row_scale=(double)names.h/view.h;
        int row_height=(int)lround(stride*row_scale);
        for(int i=0;i<a->file_count;i++){
            int64_t y=(int64_t)(a->file_offset+(unsigned)i)*stride-a->browser_scroll;
            if(y>=view.h)break;
            if(y+stride<=0)continue;
            Rect row={names.x,names.y+(int)lround(y*row_scale),names.w,row_height};
            layout_file_text(cr,text,row,a->files[i].name,TEXT,PANGO_ALIGN_LEFT);
        }
    }
    g_object_unref(text);
    cairo_destroy(cr);
    cairo_surface_flush(surface);
    cairo_surface_destroy(surface);
}

static void layout_file_ink_path(cairo_t *cr,const double *points,unsigned count){
    cairo_move_to(cr,points[0],points[1]);
    for(unsigned n=1;n<count;n++)cairo_line_to(cr,points[n*2],points[n*2+1]);
    cairo_stroke(cr);
}

/* Recovery's outline vocabulary, for an output size with no matching glass export. */
static void layout_file_type_vector(cairo_t *cr,const char *artwork){
    if(!strcmp(artwork,"files")){
        layout_file_ink_path(cr,(const double[]){6,38,6,11,19,11,24,17,42,17,42,38,6,38},7);
    }else if(!strcmp(artwork,"terminal")){
        layout_file_ink_path(cr,(const double[]){5,9,43,9,43,39,5,39,5,9},5);
        layout_file_ink_path(cr,(const double[]){12,18,19,24,12,30},3);
        layout_file_ink_path(cr,(const double[]){23,29,34,29},2);
    }else if(!strcmp(artwork,"symlink")){
        cairo_arc(cr,15,16,10,0,2*M_PI);
        cairo_new_sub_path(cr);
        cairo_arc(cr,32,32,10,0,2*M_PI);
        cairo_stroke(cr);
        layout_file_ink_path(cr,(const double[]){15,16,32,32},2);
    }else if(!strcmp(artwork,"blocked")){
        cairo_arc(cr,24,24,19,0,2*M_PI);
        cairo_stroke(cr);
        layout_file_ink_path(cr,(const double[]){11,37,37,11},2);
    }else if(!strcmp(artwork,"image")){
        layout_file_ink_path(cr,(const double[]){6,9,42,9,42,39,6,39,6,9},5);
        layout_file_ink_path(cr,(const double[]){6,33,17,22,26,31,31,26,42,37},5);
        cairo_arc(cr,31,18,4,0,2*M_PI);
        cairo_stroke(cr);
    }else if(!strcmp(artwork,"video")){
        layout_file_ink_path(cr,(const double[]){5,13,31,13,31,35,5,35,5,13},5);
        layout_file_ink_path(cr,(const double[]){31,20,43,13,43,35,31,28},4);
    }else if(!strcmp(artwork,"music")){
        layout_file_ink_path(cr,(const double[]){17,33,17,13,37,7,37,28},4);
        layout_file_ink_path(cr,(const double[]){17,19,37,13},2);
        cairo_arc(cr,11,34,6,0,2*M_PI);
        cairo_new_sub_path(cr);
        cairo_arc(cr,31,29,6,0,2*M_PI);
        cairo_stroke(cr);
    }else{
        layout_file_ink_path(cr,(const double[]){10,6,29,6,39,16,39,42,10,42,10,6},6);
        layout_file_ink_path(cr,(const double[]){29,6,29,16,39,16},3);
        layout_file_ink_path(cr,(const double[]){17,24,32,24},2);
        layout_file_ink_path(cr,(const double[]){17,32,32,32},2);
    }
}

static void layout_file_ink_vector(cairo_t *cr,Bounds clip,Rect box,int glyph,const char *artwork,uint32_t color){
    cairo_save(cr);
    cairo_rectangle(cr,clip.x0,clip.y0,clip.x1-clip.x0,clip.y1-clip.y0);
    cairo_clip(cr);
    cairo_translate(cr,box.x,box.y);
    cairo_scale(cr,box.w/48.,box.h/48.);
    cairo_set_source_rgb(cr,((color>>16)&255u)/255.,((color>>8)&255u)/255.,(color&255u)/255.);
    cairo_set_line_width(cr,3.7);
    cairo_set_line_cap(cr,CAIRO_LINE_CAP_ROUND);
    cairo_set_line_join(cr,CAIRO_LINE_JOIN_ROUND);
    switch(glyph){
    case A_FILES:
        layout_file_type_vector(cr,"files");
        break;
    case ICON_DRIVE:
    case ICON_DRIVE_SYSTEM:
    case ICON_DRIVE_SD:
    case ICON_DRIVE_ERROR:
        layout_file_ink_path(cr,(const double[]){12,6,31,6,40,15,40,42,12,42,12,6},6);
        layout_file_ink_path(cr,(const double[]){20,14,20,20},2);
        layout_file_ink_path(cr,(const double[]){27,14,27,20},2);
        break;
    case ICON_DRIVE_USB:
        layout_file_ink_path(cr,(const double[]){18,17,18,5,30,5,30,17},4);
        layout_file_ink_path(cr,(const double[]){13,17,35,17,35,37,29,43,19,43,13,37,13,17},7);
        layout_file_ink_path(cr,(const double[]){22,10,22,12},2);
        layout_file_ink_path(cr,(const double[]){26,10,26,12},2);
        layout_file_ink_path(cr,(const double[]){24,27,24,29},2);
        break;
    case ICON_DRIVE_LOCKED:
        layout_file_ink_path(cr,(const double[]){10,22,38,22,38,42,10,42,10,22},5);
        cairo_move_to(cr,14,22);
        cairo_line_to(cr,14,17);
        cairo_arc(cr,24,17,10,M_PI,2*M_PI);
        cairo_line_to(cr,34,22);
        cairo_stroke(cr);
        break;
    case ICON_HOME:
        layout_file_ink_path(cr,(const double[]){5,23,24,7,43,23},3);
        layout_file_ink_path(cr,(const double[]){10,21,10,42,38,42,38,21},4);
        break;
    case ICON_DOWNLOAD:
        layout_file_ink_path(cr,(const double[]){24,7,24,33},2);
        layout_file_ink_path(cr,(const double[]){15,24,24,33,33,24},3);
        layout_file_ink_path(cr,(const double[]){8,41,40,41},2);
        break;
    case ICON_EXPAND:
        layout_file_ink_path(cr,(const double[]){28,8,40,8,40,20},3);
        layout_file_ink_path(cr,(const double[]){40,8,27,21},2);
        layout_file_ink_path(cr,(const double[]){20,40,8,40,8,28},3);
        layout_file_ink_path(cr,(const double[]){8,40,21,27},2);
        break;
    case FIXED_BROWSER_ADD:
        layout_file_ink_path(cr,(const double[]){7,24,41,24},2);
        layout_file_ink_path(cr,(const double[]){24,7,24,41},2);
        break;
    case FIXED_BROWSER_RELOAD:
        cairo_arc(cr,24,24,15,0,1.56*M_PI);
        cairo_stroke(cr);
        layout_file_ink_path(cr,(const double[]){19,5,29,9,24,17},3);
        break;
    case FIXED_BROWSER_DARK:
        cairo_arc(cr,24,24,18,.2,4.4);
        cairo_stroke(cr);
        cairo_arc(cr,31,16,14,1.2,3.8);
        cairo_stroke(cr);
        break;
    case FIXED_BROWSER_SHORTCUT:
        layout_file_ink_path(cr,(const double[]){5,11,43,11,43,37,5,37,5,11},5);
        layout_file_ink_path(cr,(const double[]){20,16,33,24,20,32,20,16},4);
        break;
    case FIXED_BROWSER_SHORTCUT+1:
        layout_file_ink_path(cr,(const double[]){5,9,13,39,23,17,31,39,43,9},5);
        break;
    case FIXED_BROWSER_SHORTCUT+2:
        cairo_arc(cr,24,24,19,0,2*M_PI);
        cairo_stroke(cr);
        layout_file_ink_path(cr,(const double[]){14,32,14,24,17,21,17,14,22,17,26,17,31,14,31,21,34,24,34,32},10);
        break;
    case FIXED_BROWSER_SHORTCUT+3:
        cairo_arc(cr,24,24,18,0,2*M_PI);
        cairo_stroke(cr);
        layout_file_ink_path(cr,(const double[]){23,23,42,23,42,29,39,34,35,38},5);
        break;
    case ICON_BROWSER:
        for(unsigned layer=0;layer<sizeof(browser_portal_layers)/sizeof(browser_portal_layers[0]);layer++){
            const BrowserPortalCommand *path=browser_portal_layers[layer].path;
            if(mainline_material_level(color)==255){
                uint32_t pigment=browser_portal_layers[layer].pigment;
                cairo_set_source_rgb(cr,((pigment>>16)&255u)/255.,((pigment>>8)&255u)/255.,(pigment&255u)/255.);
            }
            cairo_set_line_width(cr,fmax(browser_portal_layers[layer].width,1.15*48./MIN(box.w,box.h)));
            cairo_move_to(cr,path[0].points[0],path[0].points[1]);
            for(int i=1;i<6&&path[i].type;i++){
                const float *p=path[i].points;
                if(path[i].type=='L')cairo_line_to(cr,p[0],p[1]);
                else cairo_curve_to(cr,p[0],p[1],p[2],p[3],p[4],p[5]);
            }
            cairo_stroke(cr);
        }
        break;
    case ICON_PLAY_OUTLINE:
        layout_file_ink_path(cr,(const double[]){12,7,40,24,12,41,12,7},4);
        break;
    case ICON_PLAY:
        cairo_move_to(cr,12,7);cairo_line_to(cr,40,24);cairo_line_to(cr,12,41);
        cairo_close_path(cr);
        cairo_fill(cr);
        break;
    case ICON_PAUSE:
        layout_file_ink_path(cr,(const double[]){16,9,16,39},2);
        layout_file_ink_path(cr,(const double[]){32,9,32,39},2);
        break;
    case ICON_PREV:
        layout_file_ink_path(cr,(const double[]){11,9,11,39},2);
        layout_file_ink_path(cr,(const double[]){38,9,16,24,38,39,38,9},4);
        break;
    case ICON_NEXT:
        layout_file_ink_path(cr,(const double[]){37,9,37,39},2);
        layout_file_ink_path(cr,(const double[]){10,9,32,24,10,39,10,9},4);
        break;
    case ICON_SHUFFLE:
        layout_file_ink_path(cr,(const double[]){6,14,15,14,31,34,40,34},4);
        layout_file_ink_path(cr,(const double[]){6,34,15,34,31,14,40,14},4);
        layout_file_ink_path(cr,(const double[]){35,9,40,14,35,19},3);
        layout_file_ink_path(cr,(const double[]){35,29,40,34,35,39},3);
        break;
    case ICON_REPEAT:
        layout_file_ink_path(cr,(const double[]){9,26,9,14,37,14},3);
        layout_file_ink_path(cr,(const double[]){32,9,37,14,32,19},3);
        layout_file_ink_path(cr,(const double[]){39,22,39,34,11,34},3);
        layout_file_ink_path(cr,(const double[]){16,29,11,34,16,39},3);
        break;
    case ICON_INFO:
        cairo_arc(cr,24,24,18,0,2*M_PI);
        cairo_stroke(cr);
        layout_file_ink_path(cr,(const double[]){24,21,24,33},2);
        layout_file_ink_path(cr,(const double[]){24,14,24,15},2);
        break;
    case ICON_QUEUE:
        layout_file_ink_path(cr,(const double[]){6,12,30,12},2);
        layout_file_ink_path(cr,(const double[]){6,22,30,22},2);
        layout_file_ink_path(cr,(const double[]){6,32,20,32},2);
        layout_file_ink_path(cr,(const double[]){36,10,36,35},2);
        cairo_arc(cr,31,35,5,0,2*M_PI);
        cairo_stroke(cr);
        break;
    case ICON_LAYERS:
    case A_OS:
        layout_file_ink_path(cr,(const double[]){5,15,24,5,43,15,24,25,5,15},5);
        layout_file_ink_path(cr,(const double[]){5,24,24,34,43,24},3);
        layout_file_ink_path(cr,(const double[]){5,33,24,43,43,33},3);
        break;
    case FIXED_HOME_CAPTION:
        for(int i=0;i<4;i++)cairo_rectangle(cr,5+(i%2)*24,5+(i/2)*24,14,14);
        cairo_stroke(cr);
        break;
    case ICON_WINDOWS:
        layout_file_ink_path(cr,(const double[]){15,9,43,9,43,30,37,30},4);
        layout_file_ink_path(cr,(const double[]){6,17,36,17,36,40,6,40,6,17},5);
        break;
    case ICON_ROTATE:
        cairo_arc(cr,24,25,14,11*M_PI/6,10*M_PI/3);
        cairo_stroke(cr);
        layout_file_ink_path(cr,(const double[]){8,11,17,13,14,22},3);
        break;
    case ICON_BACK:
        layout_file_ink_path(cr,(const double[]){30,10,16,24,30,38},3);
        break;
    case ICON_TERMINAL:
        layout_file_type_vector(cr,"terminal");
        break;
    case ICON_DOCUMENT:
        layout_file_type_vector(cr,"document");
        break;
    case ICON_IMAGE:
        layout_file_type_vector(cr,"image");
        break;
    case ICON_MUSIC:
        layout_file_type_vector(cr,"music");
        break;
    case ICON_VIDEO:
        layout_file_type_vector(cr,"video");
        break;
    case FILE_INK_TYPE:
        layout_file_type_vector(cr,artwork);
        break;
    case ICON_SEARCH:
        cairo_arc(cr,19,19,13,0,2*M_PI);
        cairo_stroke(cr);
        layout_file_ink_path(cr,(const double[]){28,28,41,41},2);
        break;
    case ICON_ZOOM:
    case ICON_ZOOM_OUT:
        cairo_arc(cr,21,21,13,0,2*M_PI);
        cairo_stroke(cr);
        layout_file_ink_path(cr,(const double[]){31,31,41,41},2);
        layout_file_ink_path(cr,(const double[]){15,21,27,21},2);
        if(glyph==ICON_ZOOM)layout_file_ink_path(cr,(const double[]){21,15,21,27},2);
        break;
    case ICON_CLOSE:
        layout_file_ink_path(cr,(const double[]){11,11,37,37},2);
        layout_file_ink_path(cr,(const double[]){37,11,11,37},2);
        break;
    case ICON_CHECK:
        layout_file_ink_path(cr,(const double[]){9,25,19,35,39,13},3);
        break;
    case ICON_WIFI:
        for(int r=8;r<=26;r+=9){
            cairo_new_sub_path(cr);
            cairo_arc(cr,24,40,r,5*M_PI/4,7*M_PI/4);
        }
        cairo_stroke(cr);
        cairo_arc(cr,24,40,1.85,0,2*M_PI);
        cairo_fill(cr);
        break;
    case ICON_THEME: /* The Settings Appearance cube. */
        layout_file_ink_path(cr,(const double[]){24,5,41,15,41,34,24,44,7,34,7,15,24,5},7);
        layout_file_ink_path(cr,(const double[]){7,15,24,25,41,15},3);
        layout_file_ink_path(cr,(const double[]){24,25,24,44},2);
        break;
    case ICON_DISPLAY:
    case ICON_SUN:
        cairo_arc(cr,24,24,8,0,2*M_PI);
        cairo_stroke(cr);
        for(int n=0;n<8;n++){
            double angle=n*M_PI/4,x=cos(angle),y=sin(angle);
            layout_file_ink_path(cr,(const double[]){24+14*x,24+14*y,24+19*x,24+19*y},2);
        }
        break;
    case ICON_SPEAKER:
    case ICON_MUTE:
        layout_file_ink_path(cr,(const double[]){8,19,16,19,26,10,26,38,16,29,8,29,8,19},7);
        if(glyph==ICON_MUTE){
            layout_file_ink_path(cr,(const double[]){32,18,42,30},2);
            layout_file_ink_path(cr,(const double[]){42,18,32,30},2);
            break;
        }
        cairo_arc(cr,26,24,8,-5*M_PI/18,5*M_PI/18);
        cairo_stroke(cr);
        cairo_arc(cr,26,24,15,-5*M_PI/18,5*M_PI/18);
        cairo_stroke(cr);
        break;
    case ICON_NAV:
        layout_file_ink_path(cr,(const double[]){10,40,38,40},2);
        layout_file_ink_path(cr,(const double[]){24,30,24,8},2);
        layout_file_ink_path(cr,(const double[]){15,17,24,8,33,17},3);
        break;
    case ICON_TUNE:
        layout_file_ink_path(cr,(const double[]){6,14,24,14},2);
        layout_file_ink_path(cr,(const double[]){34,14,42,14},2);
        cairo_arc(cr,29,14,4,0,2*M_PI);
        cairo_stroke(cr);
        layout_file_ink_path(cr,(const double[]){6,34,14,34},2);
        layout_file_ink_path(cr,(const double[]){24,34,42,34},2);
        cairo_arc(cr,19,34,4,0,2*M_PI);
        cairo_stroke(cr);
        break;
    case ICON_CHEVRON:
        layout_file_ink_path(cr,(const double[]){18,10,32,24,18,38},3);
        break;
    case FILE_INK_SORT_CHEVRON:
        cairo_set_line_width(cr,6);
        layout_file_ink_path(cr,(const double[]){6,15,24,33,42,15},3);
        break;
    case FILE_INK_NEW_FOLDER:
        layout_file_ink_path(cr,(const double[]){5,36,5,10,18,10,23,16,40,16,40,36,5,36},7);
        cairo_set_line_width(cr,2.8);
        layout_file_ink_path(cr,(const double[]){37,25,37,42},2);
        layout_file_ink_path(cr,(const double[]){28,34,45,34},2);
        break;
    case FILE_INK_MORE:
    case FILE_INK_ROW_MORE:
        for(int i=-1;i<=1;i++){
            cairo_new_sub_path(cr);
            cairo_arc(cr,24+i*(52./3.),24,4,0,2*M_PI);
        }
        cairo_fill(cr);
        break;
    case FIXED_BROWSER_MENU:
        for(int i=-1;i<=1;i++){
            cairo_new_sub_path(cr);
            cairo_arc(cr,24+i*(48./22.*5),24,2.9,0,2*M_PI);
        }
        cairo_fill(cr);
        break;
    case FILE_INK_GRID:
        for(int i=0;i<4;i++)cairo_rectangle(cr,2+(i%2)*26,3+(i/2)*26,18,17);
        cairo_stroke(cr);
        break;
    case FILE_INK_LIST:
        for(int i=0;i<3;i++)layout_file_ink_path(cr,(const double[]){2,6+i*18,46,6+i*18},2);
        break;
    case FILE_INK_CAPTION_MIN:
        layout_file_ink_path(cr,(const double[]){24,10,24,28},2);
        layout_file_ink_path(cr,(const double[]){16,22,24,30,32,22},3);
        layout_file_ink_path(cr,(const double[]){12,39,36,39},2);
        break;
    case FILE_INK_CAPTION_MAX:
        layout_file_ink_path(cr,(const double[]){28,10,38,10,38,20},3);
        layout_file_ink_path(cr,(const double[]){38,10,28,20},2);
        layout_file_ink_path(cr,(const double[]){20,38,10,38,10,28},3);
        layout_file_ink_path(cr,(const double[]){10,38,20,28},2);
        break;
    case FILE_INK_CAPTION_RESTORE:
        layout_file_ink_path(cr,(const double[]){10,10,20,20},2);
        layout_file_ink_path(cr,(const double[]){12,20,20,20,20,12},3);
        layout_file_ink_path(cr,(const double[]){38,38,28,28},2);
        layout_file_ink_path(cr,(const double[]){36,28,28,28,28,36},3);
        break;
    case FILE_INK_CAPTION_CLOSE:
        layout_file_ink_path(cr,(const double[]){13,13,35,35},2);
        layout_file_ink_path(cr,(const double[]){35,13,13,35},2);
        break;
    }
    cairo_restore(cr);
}

static void layout_file_ink_text(uint32_t *pixels,const ShellRasterGrid *grid,Rect box,Bounds clip,
                                 const DesktopFileInk *part){
    const int font=part->font;
    const double scale=(double)box.h/part->box.h;
    bool strong=desktop_text_strong_use(part->strong);
    DesktopText *item=desktop_layout_scaled(part->label,font,part->box.w,1,box.h,part->centered,scale);
    desktop_text_strong_use(strong);
    int dx=font==0?text_fonts.small_dx:font==1?text_fonts.title_dx:0;
    int dy=font==0?text_fonts.small_dy:font==1?text_fonts.title_dy:0;
    int x0=box.x+(int)lround(dx*scale/1.5);
    int y0=box.y+(int)lround(dy*scale/1.5);
    bool ceramic=mainline_material_ceramic(font);
    desktop_paint_raster_text(pixels,grid->width,clip,x0,y0,box.w,part->color,item,ceramic);
    FILE *trace=mainline_material_trace();
    if(trace&&part->role&&item->mask){
        const uint8_t *alpha=cairo_image_surface_get_data(item->mask);
        gsize bytes=(gsize)cairo_image_surface_get_stride(item->mask)*cairo_image_surface_get_height(item->mask);
        char *digest=g_compute_checksum_for_data(G_CHECKSUM_SHA256,alpha,bytes);
        fprintf(trace,"files-foreground %s %d %d %s %s\n",part->role,box.w,box.h,ceramic?"ceramic":"normal",digest);
        g_free(digest);
    }
}

static bool layout_fixed_raster(const ShellLayout *layout,const ShellRasterGrid *grid,Rect box,Rect clip,
                                   Rect *ink,Bounds *bounds)
{
    for(unsigned n=0;n<layout->count;n++){
        ShellGroup group=layout->groups[n];
        Rect src=group.source,dst=group.destination;
        /* The page and the category rail are translated between fixed-size bands. */
        if(src.w!=dst.w||src.h!=dst.h)continue;
        int left=MAX(clip.x,src.x),top=MAX(clip.y,src.y);
        int right=MIN(clip.x+clip.w,src.x+src.w),bottom=MIN(clip.y+clip.h,src.y+src.h);
        if(MAX(left,box.x)>=MIN(right,box.x+box.w)||MAX(top,box.y)>=MIN(bottom,box.y+box.h))continue;
        int dx=dst.x-src.x,dy=dst.y-src.y;
        Rect cut=layout_raster_box(grid,(Rect){left+dx,top+dy,right-left,bottom-top});
        *bounds=(Bounds){MAX(0,cut.x),MAX(0,cut.y),MIN(grid->width,cut.x+cut.w),MIN(grid->height,cut.y+cut.h)};
        box.x+=dx;
        box.y+=dy;
        *ink=layout_raster_box(grid,box);
        return true;
    }
    return false;
}

static void layout_fixed_labels(const ShellLayout *layout,uint32_t *pixels,const ShellRasterGrid *grid,
                                double scale,const char *role)
{
    for(unsigned i=0;i<fixed_label_count;i++){
        const FixedPageLabel *label=&fixed_labels[i];
        Rect ink;
        Bounds bounds;
        if(!layout_fixed_raster(layout,grid,label->box,label->clip,&ink,&bounds))continue;
        DesktopText *item=desktop_fixed_paint_label(label,pixels,grid->width,bounds,ink.x,ink.y,ink.w,ink.h,scale);
        FILE *trace=mainline_material_trace();
        if(trace&&item->mask){
            const uint8_t *alpha=cairo_image_surface_get_data(item->mask);
            gsize bytes=(gsize)cairo_image_surface_get_stride(item->mask)*cairo_image_surface_get_height(item->mask);
            char *digest=g_compute_checksum_for_data(G_CHECKSUM_SHA256,alpha,bytes);
            fprintf(trace,"%s-foreground %d %d %d %d %.4f %s %s\n",role,ink.x,ink.y,ink.w,ink.h,
                    scale,label->ceramic?"ceramic":"normal",digest);
            g_free(digest);
        }
    }
}

static void layout_browser_address_ink(const ShellLayout *layout,uint32_t *pixels,const ShellRasterGrid *grid,
                                       double scale,bool live)
{
    if(!desktop_browser_entry_ink.pending)return;
    Rect box;
    Bounds clip;
    if(!layout_fixed_raster(layout,grid,desktop_browser_entry_ink.box,desktop_browser_entry_ink.clip,&box,&clip))return;
    clip=(Bounds){MAX(clip.x0,box.x),MAX(clip.y0,box.y),MIN(clip.x1,box.x+box.w),MIN(clip.y1,box.y+box.h)};
    if(clip.x0>=clip.x1||clip.y0>=clip.y1)return;
    const char *entry=desktop_browser_entry_ink.text;
    size_t length=strlen(entry);
    DesktopText *item=desktop_layout_scaled(entry,DESKTOP_FONT_BODY,-1,1,(int)lround(18*scale),false,scale);
    int caret=desktop_browser_address_cursor(item,MIN(length,desktop_browser_entry_ink.caret));
    int anchor=desktop_browser_address_cursor(item,MIN(length,desktop_browser_entry_ink.anchor));
    int origin=box.x-MAX(0,caret-box.w+(int)ceil(scale));
    int y=box.y+(int)lround(10*scale),height=(int)lround(20*scale);
    const uint32_t accent=desktop_browser_entry_ink.accent;
    if(caret!=anchor){
        int left=origin+MIN(anchor,caret),right=origin+MAX(anchor,caret);
        double radius=MIN(5*scale,MIN((right-left)/2.,height/2.));
        cairo_surface_t *surface=cairo_image_surface_create_for_data((unsigned char *)pixels,CAIRO_FORMAT_RGB24,
                                                                   grid->width,grid->height,grid->width*4);
        cairo_t *cr=cairo_create(surface);
        cairo_rectangle(cr,clip.x0,clip.y0,clip.x1-clip.x0,clip.y1-clip.y0);
        cairo_clip(cr);
        cairo_new_sub_path(cr);
        cairo_arc(cr,right-radius,y+radius,radius,-M_PI/2,0);
        cairo_arc(cr,right-radius,y+height-radius,radius,0,M_PI/2);
        cairo_arc(cr,left+radius,y+height-radius,radius,M_PI/2,M_PI);
        cairo_arc(cr,left+radius,y+radius,radius,M_PI,3*M_PI/2);
        cairo_close_path(cr);
        cairo_set_source_rgba(cr,(accent>>16&255u)/255.,(accent>>8&255u)/255.,(accent&255u)/255.,70./255.);
        cairo_fill(cr);
        cairo_destroy(cr);
        cairo_surface_flush(surface);
        cairo_surface_destroy(surface);
    }
    desktop_paint_raster_text(pixels,grid->width,clip,origin,box.y+(int)lround(11*scale),item->measured+4,
                              desktop_browser_entry_ink.ink,item,mainline_material_ceramic(DESKTOP_FONT_BODY));
    const int caret_width=MAX(1,(int)lround(scale));
    if(caret==anchor&&desktop_browser_entry_ink.show_caret){
        int x=origin+caret;
        for(int py=MAX(y,clip.y0);py<MIN(y+height,clip.y1);py++)
            for(int px=MAX(x,clip.x0);px<MIN(x+caret_width,clip.x1);px++)
                pixels[(size_t)py*grid->width+px]=accent;
    }
    FILE *trace=mainline_material_trace();
    if(live&&trace&&item->mask){
        const uint8_t *alpha=cairo_image_surface_get_data(item->mask);
        gsize bytes=(gsize)cairo_image_surface_get_stride(item->mask)*cairo_image_surface_get_height(item->mask);
        char *digest=g_compute_checksum_for_data(G_CHECKSUM_SHA256,alpha,bytes);
        fprintf(trace,"browser-entry %d %d %d %d %.4f %d %d %d %d %s\n",box.x,box.y,box.w,box.h,scale,
                origin-box.x,caret,anchor,caret_width,digest);
        g_free(digest);
    }
}

static void desktop_browser_snapshot_entry(uint32_t *pixels)
{
    ShellLayout layout={0};
    layout_box(&layout,(Rect){0,0,CW,CH},0,0,1.0,0,0);
    ShellRasterGrid grid={.surface_width=CW,.surface_height=CH,.width=NW,.height=NH};
    layout_browser_address_ink(&layout,pixels,&grid,canvas_unit,false);
}

static void layout_fixed_symbols(const ShellLayout *layout,uint32_t *pixels,const ShellRasterGrid *grid,const char *role)
{
    if(!fixed_symbol_count)return;
    cairo_surface_t *surface=cairo_image_surface_create_for_data((unsigned char *)pixels,CAIRO_FORMAT_RGB24,
                                                               grid->width,grid->height,grid->width*4);
    cairo_t *cr=cairo_create(surface);
    for(unsigned i=0;i<fixed_symbol_count;i++){
        const FixedPageSymbol *symbol=&fixed_symbols[i];
        Rect box;
        Bounds clip;
        if(!layout_fixed_raster(layout,grid,symbol->box,symbol->clip,&box,&clip))continue;
        int glyph=symbol->glyph;
        const char *name=mainline_material_icon_name(glyph);
        switch(glyph){
        case FIXED_BROWSER_MENU: name="more-horizontal"; break;
        case FIXED_BROWSER_RELOAD: name="reload"; break;
        case FIXED_BROWSER_ADD: name="plus"; break;
        case FIXED_BROWSER_DARK: name="gtk-moon"; break;
        case FIXED_HOME_CAPTION: name="home-grid-caption"; break;
        case ICON_THEME: name="appearance-cube"; break;
        case FILE_INK_CAPTION_MIN: name="gtk-caption-minimize"; break;
        case FILE_INK_CAPTION_MAX: name="gtk-caption-maximize"; break;
        case FILE_INK_CAPTION_RESTORE: name="gtk-caption-restore"; break;
        }
        int size=MIN(box.w,box.h);
        box=(Rect){box.x+(box.w-size)/2,box.y+(box.h-size)/2,size,size};
        unsigned level=mainline_material_level(symbol->color);
        const uint8_t *image=symbol->image[0]?icon_raster(symbol->image,size):NULL;
        const MlMaterialIcon *asset=!image&&level&&name?
            mainline_material_icon(name,symbol->box.w,size,ML_MATERIAL_MAX_PX,true):NULL;
        if(image){
            cairo_surface_flush(surface);
            icon_raster_blit(pixels,grid->width,clip,box.x,box.y,image,size);
            cairo_surface_mark_dirty(surface);
        }else if(asset){
            cairo_surface_flush(surface);
            mainline_material_blit(pixels,grid->width,clip,box.x,box.y,asset,level,false,symbol->cover);
            cairo_surface_mark_dirty(surface);
        }else{
            uint32_t color=symbol->cover?mix_rgb(symbol->color,symbol->cover,26):symbol->color;
            layout_file_ink_vector(cr,clip,box,glyph,NULL,color);
        }
        FILE *trace=mainline_material_trace();
        if(trace&&role){
            const char *label=image?"app-icon":name?name:glyph==ICON_ZOOM_OUT?"zoom-out":"caption-close";
            fprintf(trace,"%s-symbol %d %d %d %s %s\n",role,box.x,box.y,size,label,image?"xdg":asset?"exact":"vector");
        }
    }
    cairo_destroy(cr);
    cairo_surface_flush(surface);
    cairo_surface_destroy(surface);
}

static void desktop_fixed_snapshot_symbols(uint32_t *pixels)
{
    ShellLayout layout={0};
    layout_box(&layout,(Rect){0,0,CW,CH},0,0,1.0,0,0);
    ShellRasterGrid grid={.surface_width=CW,.surface_height=CH,.width=NW,.height=NH};
    layout_fixed_symbols(&layout,pixels,&grid,NULL);
}

/* Anchor scrolled foreground to the table's column. Mapping a partially visible cell by itself
 * would put its top in the previous layout band and distort its metrics as it crosses the header. */
static bool layout_file_ink_position(const ShellLayout *layout,const DesktopFileInk *part,
                                     const ShellRasterGrid *grid,Rect *logical,Bounds *clip){
    if(part->clip.h<=0)return layout_control(layout,part->box,logical);
    Rect column={part->box.x,part->clip.y,part->box.w,part->clip.h};
    Rect band;
    if(!layout_control(layout,column,&band))return false;
    double scale=(double)band.h/column.h;
    *logical=(Rect){band.x,band.y+(int)lround((part->box.y-column.y)*scale),band.w,
                    (int)lround(part->box.h*scale)};
    Rect raster_band=layout_raster_box(grid,band);
    clip->y0=MAX(clip->y0,raster_band.y);
    clip->y1=MIN(clip->y1,raster_band.y+raster_band.h);
    return clip->y1>clip->y0;
}

/* Stamp Files ink after reflow and framebuffer resampling. The source rectangles
 * still drive pointer and AT-SPI geometry through the same logical layout. */
static void layout_files_ink(const ShellLayout *layout,uint32_t *pixels,const ShellRasterGrid *grid){
    if(!desktop_file_ink_count)return;
    Bounds bounds={0,0,grid->width,grid->height};
    cairo_surface_t *surface=cairo_image_surface_create_for_data((unsigned char *)pixels,CAIRO_FORMAT_RGB24,
                                                               grid->width,grid->height,grid->width*4);
    cairo_t *cr=cairo_create(surface);
    for(unsigned i=0;i<desktop_file_ink_count;i++){
        const DesktopFileInk *part=&desktop_file_ink[i];
        Rect logical;
        Bounds clip=bounds;
        if(!layout_file_ink_position(layout,part,grid,&logical,&clip))continue;
        Rect box=layout_raster_box(grid,logical);
        if(box.w<1||box.h<1)continue;
        cairo_surface_flush(surface);
        if(part->glyph==FILE_INK_TEXT){
            layout_file_ink_text(pixels,grid,box,clip,part);
            cairo_surface_mark_dirty(surface);
            continue;
        }
        const int glyph=part->glyph;
        const bool flat=glyph==FILE_INK_SORT_CHEVRON||glyph==FILE_INK_MORE||glyph==FILE_INK_NEW_FOLDER||
                        glyph==FILE_INK_ROW_MORE||glyph==FILE_INK_CAPTION_CLOSE;
        const char *name=part->glyph==FILE_INK_TYPE?part->artwork:mainline_material_icon_name(glyph);
        switch(glyph){
        case FILE_INK_LIST: name="list-view"; break;
        case FILE_INK_GRID: name="grid-view"; break;
        case FILE_INK_SORT_CHEVRON: name="sort-chevron"; break;
        case FILE_INK_MORE: name="folder-actions"; break;
        case FILE_INK_ROW_MORE: name="row-actions"; break;
        case FILE_INK_NEW_FOLDER: name="new-folder-icon"; break;
        case FILE_INK_CAPTION_MIN: name="gtk-caption-minimize"; break;
        case FILE_INK_CAPTION_MAX: name="gtk-caption-maximize"; break;
        case FILE_INK_CAPTION_RESTORE: name="gtk-caption-restore"; break;
        case FILE_INK_CAPTION_CLOSE: name="caption-close"; break;
        }
        const int size=MIN(box.w,box.h);
        const Rect icon_box={box.x+(box.w-size)/2,box.y+(box.h-size)/2,size,size};
        unsigned level=mainline_material_level(glyph==FILE_INK_TYPE?ORANGE:part->color);
        const MlMaterialIcon *asset=level&&!flat?
            mainline_material_icon(name,MIN(logical.w,logical.h),size,ML_MATERIAL_MAX_PX,true):NULL;
        uint32_t cover=desktop_pc_glass()&&!flat?PANEL2:0;
        if(asset){
            mainline_material_blit(pixels,grid->width,clip,icon_box.x,icon_box.y,asset,level,false,cover);
            cairo_surface_mark_dirty(surface);
        }else layout_file_ink_vector(cr,clip,icon_box,glyph,part->artwork,cover?mix_rgb(part->color,cover,32u):part->color);
        FILE *trace=mainline_material_trace();
        if(trace)fprintf(trace,"files-foreground %s %d %d %s\n",name,box.w,box.h,asset?"exact":"vector");
    }
    cairo_destroy(cr);
    cairo_surface_flush(surface);
    cairo_surface_destroy(surface);
}

/* Extend the same sampling transform through the penumbra above a group. */
static int layout_floor_ratio(int64_t numerator,int denominator){
    if(numerator<0)return (int)((numerator+1)/denominator)-1;
    return (int)(numerator/denominator);
}

/* Paint each movable group over the wallpaper it will actually cover.
 * The native canvas and its glass helpers flatten shadow and refraction into
 * RGB, so composing them over a different wallpaper would paste old color.
 * GRID is the buffer layout_compose will fill: at a fractional scale it is
 * not the surface times an integer. A group that reaches past the buffer
 * takes the nearest wallpaper pixel there. */
static bool layout_rebase_valid(const ShellGroup *g,const ShellRasterGrid *grid){
    Rect s=g->source,d=layout_raster_box(grid,g->destination);
    return s.x>=0&&s.y>=g->paint_before&&s.w>0&&s.h>0&&s.x<=CW-s.w&&s.y<=CH-s.h-g->paint_after&&d.w>0&&d.h>0;
}

/* Fractional destination endpoints round to the nearest pixel while the
 * source canvas floors them. Copy matching mobile grids pixel for pixel;
 * a one-pixel difference belongs at the edge, never across the whole pane. */
static bool layout_native_mobile_group(const ShellGroup *g,Rect raster,const ShellRasterGrid *grid){
    return desktop_mobile_session&&g->source.w==g->destination.w&&g->source.h==g->destination.h&&
           abs(grid->width-nx(grid->surface_width))<=1&&abs(grid->height-nx(grid->surface_height))<=1&&
           abs(raster.w-nx(g->source.w))<=1&&abs(raster.h-nx(g->source.h))<=1;
}

static void layout_rebase_group(const ShellGroup *group,const uint32_t *wall,uint32_t *mapped,
                                const ShellRasterGrid *grid){
    const int width=grid->width,height=grid->height;
    Rect d=layout_raster_box(grid,group->destination),s=group->source;
    int sx=nx(s.x),sy=nx(s.y),sw=nx(s.w),sh=nx(s.h),xmap[CANVAS_MAX_WIDTH];
    bool native=layout_native_mobile_group(group,d,grid);
    for(int x=0;x<sw;x++){
        int dx=d.x+(native?MIN(x,d.w-1):(int)((int64_t)(2*x+1)*d.w/(2*sw)));
        xmap[x]=CLAMP(dx,0,width-1)*NW/width;
    }
    for(int y=-nx(group->paint_before);y<sh+nx(group->paint_after);y++){
        int dy=d.y+(native?y:layout_floor_ratio((int64_t)(2*y+1)*d.h,2*sh));
        dy=CLAMP(dy,0,height-1);
        const uint32_t *row=wall+(size_t)(dy*NATIVE_HEIGHT/height)*NW;
        uint32_t *target=mapped+(size_t)(sy+y)*NW+sx;
        for(int x=0;x<sw;x++)target[x]=row[xmap[x]];
    }
}

static bool layout_rebase_backdrop(const ShellLayout *layout,const uint32_t *wall,
                                       uint32_t *mapped,const ShellRasterGrid *grid){
    if(grid->width<=0||grid->height<=0||grid->surface_width<=0||grid->surface_height<=0||
       layout->count>G_N_ELEMENTS(layout->groups))return false;
    for(unsigned i=0;i<layout->count;i++)
        if(!layout_rebase_valid(&layout->groups[i],grid))return false;
    memcpy(mapped,wall,(size_t)NW*NH*sizeof(*mapped));
    for(unsigned i=0;i<layout->count;i++)layout_rebase_group(&layout->groups[i],wall,mapped,grid);
    return true;
}

/* The pages of one session mostly lay the same column in the same place: Home and Settings one group down the
 * whole output, a settings leaf the same group a little shorter with the navigation's handle beside it. A
 * backdrop rebased for one of them serves the next as it is, or after only the new part is laid; rebasing it
 * whole for each page change also cut the frost again, some tens of milliseconds at the start of every
 * transition. HAVE lists what the copy already covers. Returns false where a group of WANT lies over a part laid
 * for another place (a rotated or resized layout): the copy is made again. Otherwise ADDED lists the groups of
 * WANT still to lay and HAVE takes them in. */
static Rect layout_rebase_area(const ShellGroup *g){
    return (Rect){g->source.x,g->source.y-g->paint_before,g->source.w,g->source.h+g->paint_before+g->paint_after};
}
/* A group shown as it is drawn, one layout unit to one: its place alone tells where its backdrop comes from. */
static bool layout_rebase_plain(const ShellGroup *g){
    return g->destination.w==g->source.w&&g->destination.h==g->source.h;
}
static bool layout_rebase_extend(ShellLayout *have,const ShellLayout *want,unsigned *added,unsigned *added_count){
    ShellLayout merged=*have;
    *added_count=0;
    for(unsigned i=0;i<want->count;i++){
        const ShellGroup *g=&want->groups[i];Rect ga=layout_rebase_area(g);
        bool covered=false;
        for(unsigned n=0;n<merged.count&&!covered;n++){
            const ShellGroup *h=&merged.groups[n];Rect ha=layout_rebase_area(h);
            if(!memcmp(g,h,sizeof(*g))){covered=true;break;}
            bool same_place=layout_rebase_plain(g)&&layout_rebase_plain(h)&&
                g->destination.x-g->source.x==h->destination.x-h->source.x&&
                g->destination.y-g->source.y==h->destination.y-h->source.y;
            if(same_place){
                covered=ga.x>=ha.x&&ga.y>=ha.y&&ga.x+ga.w<=ha.x+ha.w&&ga.y+ga.h<=ha.y+ha.h;
                continue;
            }
            if(ga.x<ha.x+ha.w&&ha.x<ga.x+ga.w&&ga.y<ha.y+ha.h&&ha.y<ga.y+ga.h)return false;
        }
        if(covered)continue;
        if(merged.count>=G_N_ELEMENTS(merged.groups))return false;
        merged.groups[merged.count++]=*g;
        added[(*added_count)++]=i;
    }
    have->count=merged.count;
    memcpy(have->groups,merged.groups,sizeof(merged.groups));
    return true;
}

/* Fixed controls are drawn in a 1.5x canvas. Sample their pixel centers when
 * projecting them to the desktop buffer so fine strokes keep their coverage. */
typedef struct { int low,high; unsigned weight; } ShellRasterSample;

static ShellRasterSample layout_sample(int position,int offset,int size,int extent,int minimum,int maximum){
    int64_t numerator=(int64_t)(2*position+1)*size*128;
    int coordinate=offset*256+layout_floor_ratio(numerator,extent)-128;
    coordinate=CLAMP(coordinate,minimum*256,maximum*256);
    int a=coordinate/256;
    return (ShellRasterSample){a,MIN(a+1,maximum),(unsigned)coordinate%256};
}

static inline uint32_t layout_lerp(uint32_t a,uint32_t b,unsigned weight){
    const uint32_t red_blue=0xff00ffu, green=0x00ff00u, complement=256u-weight;
    uint32_t rb=((a&red_blue)*complement+(b&red_blue)*weight+0x800080u)>>8;
    uint32_t g=((a&green)*complement+(b&green)*weight+0x8000u)>>8;
    return (rb&red_blue)|(g&green);
}

static void layout_compose_desktop_group(const uint32_t *source,const uint32_t *wall,size_t stride,
                                         uint32_t *frame,int width,ShellGroup group,Rect d,
                                         int left,int right,int first,int limit){
    Rect s=group.source;
    int sx=nx(s.x),sy=nx(s.y),sw=nx(s.w),sh=nx(s.h);
    int end_x=MIN(sx+sw-1,NW-1),start_y=MAX(0,sy-nx(group.paint_before));
    int end_y=MIN(NH-1,sy+sh+nx(group.paint_after)-1);
    ShellRasterSample columns[8192];
    for(int x=left;x<right;x++)columns[x]=layout_sample(x-d.x,sx,sw,d.w,sx,end_x);
    for(int y=first;y<limit;y++){
        ShellRasterSample sample=layout_sample(y,sy,sh,d.h,start_y,end_y);
        const uint32_t *upper=source+(size_t)sample.low*stride,*lower=source+(size_t)sample.high*stride;
        const uint32_t *upper_wall=wall?wall+(size_t)sample.low*NW:NULL,*lower_wall=wall?wall+(size_t)sample.high*NW:NULL;
        uint32_t *target=frame+(size_t)(d.y+y)*width;
        for(int x=left;x<right;x++){
            ShellRasterSample col=columns[x];
            uint32_t top_left=upper[col.low],top_right=upper[col.high];
            uint32_t bottom_left=lower[col.low],bottom_right=lower[col.high];
            uint32_t wall_top_left=upper_wall?upper_wall[col.low]:BG,wall_top_right=upper_wall?upper_wall[col.high]:BG;
            uint32_t wall_bottom_left=lower_wall?lower_wall[col.low]:BG,wall_bottom_right=lower_wall?lower_wall[col.high]:BG;
            uint32_t changed=(top_left^wall_top_left)|(top_right^wall_top_right)|
                             (bottom_left^wall_bottom_left)|(bottom_right^wall_bottom_right);
            if(!(changed&0xffffffu))continue;
            uint32_t spread=(top_left^top_right)|(top_left^bottom_left)|(top_left^bottom_right);
            uint32_t wall_spread=(wall_top_left^wall_top_right)|(wall_top_left^wall_bottom_left)|
                                 (wall_top_left^wall_bottom_right);
            /* Nearby samples in a smooth gradient need no edge filtering. */
            if(!((spread|wall_spread)&0xf8f8f8u)){
                if(((top_left^wall_top_left)&0xffffffu)!=0)target[x]=top_left;
                continue;
            }
            uint32_t top=layout_lerp(top_left,top_right,col.weight),bottom=layout_lerp(bottom_left,bottom_right,col.weight);
            uint32_t wall_top=layout_lerp(wall_top_left,wall_top_right,col.weight);
            uint32_t wall_bottom=layout_lerp(wall_bottom_left,wall_bottom_right,col.weight);
            uint32_t color=layout_lerp(top,bottom,sample.weight),background=layout_lerp(wall_top,wall_bottom,sample.weight);
            if(((color^background)&0xffffffu)!=0)target[x]=color;
        }
    }
}

static void layout_compose(const App *a,const ShellLayout *layout,const uint32_t *source,const uint32_t *source_wall,
                           size_t stride,uint32_t *frame,const ShellRasterGrid *grid){
    const int width=grid->width,height=grid->height;
    const uint32_t *wall=theme_frame_backdrop(a);
    bool cinema=mobile_photo_fixed(a)||((desktop_media_fixed(a)||mobile_player_fixed(a))&&a->screen==PLAYER&&a->mu.full)||
        (a->screen==PHOTO_VIEW&&desktop_photo_expanded&&desktop_media_fixed(a));
    if(!source_wall)source_wall=wall;
    int xmap[8192];
    for(int x=0;x<width;x++)xmap[x]=x*NW/width;
    for(int y=0;y<height;y++){
        const uint32_t *line=wall?wall+(size_t)(y*NATIVE_HEIGHT/height)*NW:NULL;
        uint32_t *target=frame+(size_t)y*width;
        for(int x=0;x<width;x++){
            uint32_t color=cinema?0x000000u:line?line[xmap[x]]:BG;
            target[x]=layout->background_scrim?mix_rgb(color,0x000000u,layout->background_scrim):color;
        }
    }
    for(unsigned i=0;i<layout->count-(unsigned)layout->file_dialog;i++){
        ShellGroup g=layout->groups[i];Rect d=layout_raster_box(grid,g.destination),s=g.source;
        if(d.w<=0||d.h<=0)continue;
        int left=MAX(0,d.x),right=MIN(width,d.x+d.w);
        if(left>=right)continue;
        int sw=nx(s.w),sh=nx(s.h),sy0=nx(s.y);
        bool native=layout_native_mobile_group(&g,d,grid);
        int first=-MIN(d.y,(int)((int64_t)nx(g.paint_before)*d.h/sh));
        int limit=MIN(height-d.y,d.h+(int)(((int64_t)nx(g.paint_after)*d.h+sh-1)/sh));
        if(desktop_own_glass_frame&&s.w>0&&(d.w!=nx(s.w)||d.h!=sh)){
            layout_compose_desktop_group(source,source_wall,stride,frame,width,g,d,left,right,first,limit);
            continue;
        }
        for(int x=left;x<right;x++)xmap[x]=nx(s.x)+(native?MIN(x-d.x,sw-1):(int)((int64_t)(x-d.x)*sw/d.w));
        for(int y=first;y<limit;y++){
            int sy=sy0+(native?MIN(y,sh+nx(g.paint_after)-1):layout_floor_ratio((int64_t)y*sh,d.h));
            const uint32_t *row=source+(size_t)sy*stride;
            const uint32_t *background=source_wall?source_wall+(size_t)sy*NW:NULL;
            uint32_t *target=frame+(size_t)(d.y+y)*width;
            for(int x=left;x<right;x++){
                int sx=xmap[x];uint32_t color=row[sx];
                if(((color^(background?background[sx]:BG))&0xffffffu)!=0)target[x]=color;
            }
        }
    }
}
#endif

/* SPDX-License-Identifier: MIT
 * Reflow groups of existing desktop widgets. Paint can extend past a group's
 * nominal rectangles, which continue to define its interactive area.
 */
#ifndef MAINLINE_WAYLAND_LAYOUT_H
#define MAINLINE_WAYLAND_LAYOUT_H
typedef struct { Rect source, destination; int paint_before, paint_after; } ShellGroup;
typedef struct { ShellGroup groups[12]; unsigned count; } ShellLayout;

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
        ? CLAMP(width-2*DESKTOP_CONTENT_MARGIN_LP-natural,0,320) : 0;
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
    if(extra&&desktop_files.menu==FILE_MENU_NONE&&a->screen==FILE_BROWSER){
        /* Grow the gap after the name column. The date/size columns, glyphs and hit targets keep their size. */
        const int split=FILE_LIST_TOP, start=340, end=346;
        const int top=DESKTOP_FILE_BODY+split-toolbar,rows=list_end-split;
        layout_group(&layout,toolbar,split-toolbar,rail,DESKTOP_FILE_BODY,scale,ox,oy);
        layout_box(&layout,(Rect){0,split,start,rows},rail,top,scale,ox,oy);
        layout_box(&layout,(Rect){start,split,end-start,rows},rail+start,top,scale,ox,oy);
        ShellGroup *gap=&layout.groups[layout.count-1];
        gap->destination.w=(int)lround((rail+end)*scale)-(int)lround((rail+start)*scale)+extra;
        layout_box(&layout,(Rect){end,split,CW-end,rows},rail+end,top,scale,ox+extra,oy);
    }else layout_group(&layout,toolbar,list_end-toolbar,rail,DESKTOP_FILE_BODY,scale,ox,oy);
    if(controls)layout_group(&layout,actions,controls,rail,DESKTOP_FILE_BODY+list_end-toolbar,scale,ox,oy);
    if(preview)
        layout_box(&layout,(Rect){DESKTOP_FILE_PLACES_WIDTH,places_top,
                                  DESKTOP_FILE_PREVIEW_WIDTH,DESKTOP_FILE_PLACES_HEIGHT},
                   main_width+14,DESKTOP_FILE_BODY,scale,ox+extra,oy);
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
    Rect view=desktop_settings_viewport(a);
    layout_box(&layout,(Rect){0,0,controls,DESKTOP_CAPTION_LP},0,0,1.0,0,0);
    layout_box(&layout,(Rect){controls,0,content_width-controls,DESKTOP_CAPTION_LP},
               width-content_width+controls,0,1.0,0,0);
    int y=DESKTOP_CAPTION_LP;
    int content_height=view.y+view.h-y;
    if(content_height>0)
        layout_box(&layout,(Rect){0,y,content_width,content_height},
                   (width-content_width)/2,y,1.0,0,0);
    if(desktop_settings.keyboard){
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

static ShellLayout layout_home(const App *a,int width,int height,bool home_gutter){
    ShellLayout layout={0};
    if(desktop_file_workspace(a))return layout_file_window(a,width,height);
    if(desktop_settings_fixed(a))return layout_settings_window(a,width,height);
    if(desktop_home_fixed(a))return layout_home_window(width,height);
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
    for(unsigned i=0;i<layout->count;i++){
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

/* Extend the same sampling transform through the penumbra above a group. */
static int layout_floor_ratio(int64_t numerator,int denominator){
    if(numerator<0)return (int)((numerator+1)/denominator)-1;
    return (int)(numerator/denominator);
}

/* Paint each movable group over the wallpaper it will actually cover.
 * The native canvas and its glass helpers flatten shadow and refraction into
 * RGB, so composing them over a different wallpaper would paste old color. */
static bool layout_rebase_backdrop(const ShellLayout *layout,const uint32_t *wall,
                                       uint32_t *mapped,int width,int height,int scale){
    if(width<=0||height<=0||scale<=0||layout->count>G_N_ELEMENTS(layout->groups))return false;
    for(unsigned i=0;i<layout->count;i++){
        ShellGroup g=layout->groups[i];
        Rect s=g.source,d=g.destination;
        if(s.x<0||s.y<g.paint_before||s.w<=0||s.h<=0||s.x>CW-s.w||s.y>CH-s.h-g.paint_after||
           d.x<0||d.y<0||d.w<=0||d.h<=0||d.x>width/scale-d.w||d.y>height/scale-d.h)return false;
    }
    memcpy(mapped,wall,(size_t)NW*NH*sizeof(*mapped));
    for(unsigned i=0;i<layout->count;i++){
        ShellGroup group=layout->groups[i];
        Rect d=group.destination,s=group.source;
        d.x*=scale;d.y*=scale;d.w*=scale;d.h*=scale;
        int sx=nx(s.x),sy=nx(s.y),sw=nx(s.w),sh=nx(s.h),xmap[NW];
        for(int x=0;x<sw;x++){
            int dx=d.x+(int)((int64_t)(2*x+1)*d.w/(2*sw));
            xmap[x]=dx*NW/width;
        }
        for(int y=-nx(group.paint_before);y<sh+nx(group.paint_after);y++){
            int dy=d.y+layout_floor_ratio((int64_t)(2*y+1)*d.h,2*sh);
            dy=CLAMP(dy,0,height-1);
            const uint32_t *row=wall+(size_t)(dy*NATIVE_HEIGHT/height)*NW;
            uint32_t *target=mapped+(size_t)(sy+y)*NW+sx;
            for(int x=0;x<sw;x++)target[x]=row[xmap[x]];
        }
    }
    return true;
}

static void layout_compose(const App *a,const ShellLayout *layout,const uint32_t *source,const uint32_t *source_wall,
                           size_t stride,uint32_t *frame,int width,int height,int scale){
    const uint32_t *wall=theme_frame_backdrop(a);
    if(!source_wall)source_wall=wall;
    int xmap[8192];
    for(int x=0;x<width;x++)xmap[x]=x*NW/width;
    for(int y=0;y<height;y++){
        const uint32_t *line=wall?wall+(size_t)(y*NATIVE_HEIGHT/height)*NW:NULL;
        uint32_t *target=frame+(size_t)y*width;
        for(int x=0;x<width;x++)target[x]=line?line[xmap[x]]:BG;
    }
    for(unsigned i=0;i<layout->count;i++){
        ShellGroup g=layout->groups[i];Rect d=g.destination,s=g.source;
        d.x*=scale;d.y*=scale;d.w*=scale;d.h*=scale;
        if(d.w<=0||d.h<=0)continue;
        int sh=nx(s.h),sy0=nx(s.y);
        int first=-MIN(d.y,(int)((int64_t)nx(g.paint_before)*d.h/sh));
        int limit=MIN(height-d.y,d.h+(int)(((int64_t)nx(g.paint_after)*d.h+sh-1)/sh));
        for(int x=0;x<d.w;x++)xmap[x]=nx(s.x)+(int)((int64_t)x*nx(s.w)/d.w);
        for(int y=first;y<limit;y++){
            int sy=sy0+layout_floor_ratio((int64_t)y*sh,d.h);
            const uint32_t *row=source+(size_t)sy*stride;
            const uint32_t *background=source_wall?source_wall+(size_t)sy*NW:NULL;
            uint32_t *target=frame+(size_t)(d.y+y)*width+d.x;
            for(int x=0;x<d.w;x++){
                int sx=xmap[x];uint32_t color=row[sx];
                if(((color^(background?background[sx]:BG))&0xffffffu)!=0)target[x]=color;
            }
        }
    }
}
#endif

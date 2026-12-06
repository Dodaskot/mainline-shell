/* SPDX-License-Identifier: MIT */
enum { CHROME_PREV=56401,CHROME_NEXT,CHROME_WINDOWS,CHROME_HANDLE,
       CHROME_DOCK_HEIGHT=DESKTOP_DOCK_HEIGHT_LP,CHROME_CUE=28 };
typedef struct {int width,slot,room,count,first,x,windows;bool overflow;} ChromeDockLayout;
typedef struct {
    bool down,cancel,moved,overview,preview,drag,overview_preview;
    double x,y,anchor,lift;
    int scroll;
    uint64_t still;
} ChromeDockContact;
static ChromeDockContact chrome_contact;
static struct {
    uint64_t began;
    double from,target,progress;
} chrome_morph;
static void chrome_dock_animate(double target);
static void chrome_dock_overview(bool show,bool commit);

static int chrome_dock_extent(void){
    return chrome.gesture?chrome_dock_edge_height():CHROME_DOCK_HEIGHT+CHROME_DOCK_GAP;
}

static ChromeDockLayout chrome_dock_layout(int width){
    int slot=chrome.item_width+CHROME_DOCK_PAD;
    int windows=chrome.item_width;
    int natural=chrome.item_count*slot+windows+3*CHROME_DOCK_PAD;
    width=width>0?width:MIN(natural,MAX(1,chrome.width-24));
    bool overflow=natural>width;
    windows=MIN(windows,MAX(18,width/5));
    int cue=overflow?MIN(CHROME_CUE,MAX(0,(width-windows-chrome.item_width-3*CHROME_DOCK_PAD)/2)):0;
    int x=CHROME_DOCK_PAD+cue;
    int room=MAX(0,width-x-windows-2*CHROME_DOCK_PAD-cue);
    int count=MIN(chrome.item_count,MAX(1,(room+CHROME_DOCK_PAD)/slot));
    return (ChromeDockLayout){.width=width,.slot=slot,.room=room,.count=count,.first=CLAMP(chrome.scroll,0,MAX(0,chrome.item_count-count)),
                             .x=x,.windows=windows,.overflow=cue>=10};
}

static void chrome_reveal(int item){
    ChromeDockLayout d=chrome_dock_layout(0);
    chrome.scroll=CLAMP(d.first,MAX(0,item-d.count+1),item);
}
static void chrome_scroll_items(int step){
    ChromeDockLayout d=chrome_dock_layout(0);
    chrome.scroll=CLAMP(d.first+step,0,MAX(0,chrome.item_count-d.count));
    shell_wl_surface_damage(chrome.dock);shell_wl_surface_damage(chrome.raised);
}
static void chrome_dock_close(void);
static void chrome_dock_open(void);
static void chrome_dock_preview(double progress);

static void chrome_dock_tile(App *a,Rect key,int id,const ChromeItem *item,bool enabled){
    bool down=pressed(a,id),hover=desktop_pointer_over(a,key);
    if(hover||down)mobile_touch_halo(a,key,16,item->tone,down);
    if(hover||down)mobile_touch_face(a,key,16,down);
    if(desktop_focus_visible&&a->focus==a->button_count)tile_outline(a,key,16,2,TEXT,180u);
    int size=MIN(CHROME_ICON,key.w-4),ix=key.x+(key.w-size)/2,iy=key.y+(key.h-size)/2;
    if(size>0){
        Rect saved=ml_optical_hit;
        ml_optical_hit=key;
        bool drawn=false;
        if(item->glyph==ICON_OVERVIEW)drawn=mainline_material_draw_named(a,"gtk-home-grid",ix,iy,size,ORANGE);
        else if(!item->glyph&&item->icon[0])drawn=icon_raster_draw(a,ix,iy,size,item->icon);
        if(!drawn)icon(a,item->glyph?item->glyph:ICON_WINDOWS,ix,iy,size,ORANGE);
        ml_optical_hit=saved;
    }
    if(item->running){
        int mark=item->focused?16:5;
        veil(a,(Rect){key.x+(key.w-mark)/2,key.y+key.h-5,mark,3},2,item->focused?ORANGE:TEXT,220);
    }
    register_labeled_button(a,key,id,enabled,0,item->name);
}
static void chrome_dock_control(ShellWlSurface *s,App *a,int x,int w,int id,int glyph,const char *label,bool enabled){
    if(w<6)return;
    Rect strip=shell_wl_surface_strip(s,x,0,w,s->height);
    if(!strip.w)return;
    Rect key={strip.x,strip.y+(strip.h-44)/2,w,44};
    desktop_settings_tile(a,key,id,16,id==CHROME_WINDOWS?3:-1);
    const char *accessible=tr(label);
    if(ui_language==1){
        if(id==CHROME_PREV)accessible="Попередні елементи дока";
        if(id==CHROME_NEXT)accessible="Більше елементів дока";
    }
    int size=MIN(24,w-4);icon(a,glyph,key.x+(w-size)/2,key.y+(44-size)/2,size,enabled?ORANGE:MUTED);
    register_labeled_button(a,key,id,enabled,0,accessible);
}
static bool chrome_collapsed(const ShellWlSurface *s){return s==chrome.dock&&chrome.gesture;}
static void chrome_dock_render(ShellWlSurface *s,App *a){
    if(s==chrome.dock&&!chrome.keyboard&&!s->keyboard_focused){
        s->focus=-1;
        a->focus=-1;
    }
    if(chrome_collapsed(s)||(s==chrome.raised&&s->height<48)){
        Rect strip=shell_wl_surface_strip(s,0,0,s->width,s->height);
        int w=MIN(65,strip.w);
        veil(a,(Rect){strip.x+(strip.w-w)/2,strip.y+strip.h/2-2,w,4},2,TEXT,210u);
        register_labeled_button(a,strip,CHROME_HANDLE,true,0,ui_language==1?"Відкрити док":tr("Open dock"));
        return;
    }
    ChromeDockLayout d=chrome_dock_layout(s->width);
    int cue=d.x-CHROME_DOCK_PAD;
    if(d.overflow)chrome_dock_control(s,a,CHROME_DOCK_PAD,cue-4,CHROME_PREV,ICON_BACK,"Previous dock items",d.first>0);
    int per_strip=MAX(1,CW/d.slot);
    for(int i=0;i<d.count;i+=per_strip){
        int n=MIN(per_strip,d.count-i),space=MIN(d.room-i*d.slot,n*d.slot);
        if(space<=0)break;
        Rect strip=shell_wl_surface_strip(s,d.x+i*d.slot,0,space,s->height);
        if(!strip.w)break;
        for(int k=0;k<n;k++){
            int idx=d.first+i+k,w=MIN(chrome.item_width,strip.w-k*d.slot);
            if(w<8||idx>=chrome.item_count)break;
            Rect key={strip.x+k*d.slot,strip.y+(strip.h-CHROME_ITEM_H)/2,w,CHROME_ITEM_H};
            const ChromeItem *item=&chrome.items[idx];
            chrome_dock_tile(a,key,CHROME_ITEM+idx,item,item->running||item->page[0]||
                             !strcmp(item->key,"apps")||(item->launchable&&getenv("MAINLINE_CHROME_FD")!=NULL));
        }
    }
    int wx=s->width-CHROME_DOCK_PAD-d.windows;
    if(d.overflow)chrome_dock_control(s,a,wx-cue-2,cue-4,CHROME_NEXT,ICON_CHEVRON,"More dock items",d.first+d.count<chrome.item_count);
    Rect overview=shell_wl_surface_strip(s,wx,0,d.windows,s->height);
    if(overview.w>=8){
        ChromeItem item={.glyph=ICON_WINDOWS,.tone=3};copy(item.name,sizeof(item.name),tr("Windows"));
        Rect key={overview.x,overview.y+(s->height-CHROME_ITEM_H)/2,d.windows,CHROME_ITEM_H};
        chrome_dock_tile(a,key,CHROME_WINDOWS,&item,true);
        if(a->button_count>0)copy(a->accessible_labels[a->button_count-1],sizeof(a->accessible_labels[0]),ui_language==1?"Вікна (Super+Tab)":tr("Windows (Super+Tab)"));
    }
}

static void chrome_dock_finish(ShellWlSurface *s,App *a,ShellWlBuffer *b,const ShellRasterGrid *grid){
    (void)a;
    if(chrome_collapsed(s)){
        /* Only the grip is painted. The full logical handle remains a touch target. */
        int left=(b->width-(int)(65.0*b->width/s->width))/2,top=(b->height-(int)(4.0*b->height/s->height))/2;
        memset(b->pixels,0,(size_t)b->width*b->height*4);
        if(chrome_dock_fullscreen_hidden())return;
        cairo_surface_t *dst=cairo_image_surface_create_for_data((unsigned char*)b->pixels,CAIRO_FORMAT_ARGB32,b->width,b->height,b->width*4);
        cairo_t *cr=cairo_create(dst);
        cairo_set_source_rgba(cr,((TEXT>>16)&255)/255.,((TEXT>>8)&255)/255.,(TEXT&255)/255.,.82);
        cairo_set_line_width(cr,MAX(1,b->height-2*top));cairo_set_line_cap(cr,CAIRO_LINE_CAP_ROUND);
        cairo_move_to(cr,left+2,b->height/2.);cairo_line_to(cr,b->width-left-2,b->height/2.);cairo_stroke(cr);
        cairo_destroy(cr);cairo_surface_destroy(dst);
        return;
    }
    ChromeDockLayout d=chrome_dock_layout(s->width);
    if(desktop_client.proxy&&desktop_client.version>=MAINLINE_DESKTOP_V1_SET_DOCK_ANCHOR_SINCE_VERSION){
        for(int i=0;i<s->button_count;i++){
            int item=s->buttons[i].action-CHROME_ITEM;
            Rect r;
            if(item<0||item>=chrome.item_count||!shell_wl_surface_control(s,i,&r))continue;
            int size=MIN(CHROME_ICON,MIN(r.w,r.h)-4);
            if(size<12)continue;
            for(int j=0;j<desktop_client.now.window_count;j++)if(chrome.window_items[j]==item)
                mainline_desktop_v1_set_dock_anchor(desktop_client.proxy,desktop_client.now.windows[j].id,
                    s->surface,r.x+(r.w-size)/2,r.y+(r.h-size)/2,size,size);
        }
    }
    if(d.overflow){
        float unit=(float)b->width/(float)s->width;
        int start=d.x,end=d.x+MIN(d.room,d.count*d.slot-CHROME_DOCK_PAD);
        bool before=d.first>0,after=d.first+d.count<chrome.item_count;
        for(int x=(int)(start*unit);x<MIN(b->width,(int)ceilf(end*unit));x++){
            float fade=mobile_dock_fade((x+.5f)/unit,start,end,before,after);
            if(fade>=1.f)continue;
            for(int y=0;y<b->height;y++){
                uint32_t *pixel=&b->pixels[(size_t)y*b->width+x];
                *pixel=canvas_blend(BG,*pixel,(unsigned)(255.f*fade));
            }
        }
    }
    shell_wl_surface_glass_body(s,b,grid,26);
    /* The panel floats over arbitrary clients. Give the frame sufficient transmission to
       keep a moving backdrop visible, including for the darker Recovery themes. */
    if(ui_effects!=FX_OFF&&g_strcmp0(getenv("MAINLINE_SCENE_GLASS"),"0")&&!fx_aero()){
        unsigned coverage=ui_theme->material==MATERIAL_DAYLIGHT?235u:207u;
        for(size_t i=0,n=(size_t)b->width*b->height;i<n;i++)
            b->pixels[i]=shell_wl_frame_coverage(b->pixels[i],coverage);
    }
}
static void chrome_dock_menu(ShellWlSurface *s,int id){
    const char *key=NULL;
    if(id==CHROME_WINDOWS)key="windows";
    else if(id>=CHROME_ITEM&&id<CHROME_ITEM+chrome.item_count)key=chrome.items[id-CHROME_ITEM].key;
    if(!key)return;
    copy(chrome_context_key,sizeof(chrome_context_key),key);
    chrome_anchor_x=(chrome.width-s->width)/2+(int)s->pointer_x;
    chrome_anchor_y=chrome.height-CHROME_DOCK_HEIGHT-CHROME_DOCK_GAP;
    chrome_popup_open("dock-menu");
}
static bool chrome_dock_action(ShellWlSurface *s,App *a,int action){
    (void)a;
    if(action==CHROME_HANDLE){chrome_popup_open("dock");return true;}
    if(action==CHROME_WINDOWS){chrome_anchor_x=chrome_anchor_y=-1;chrome_popup_open("overview");return true;}
    if(action==CHROME_PREV||action==CHROME_NEXT){chrome_scroll_items(action==CHROME_PREV?-1:1);return true;}
    int index=action-CHROME_ITEM;
    if(index<0||index>=chrome.item_count)return false;
    ChromeItem item=chrome.items[index];
    if(!strcmp(item.key,"home")){
        if(chrome_popup_shown("home"))chrome_popup_close();
        else chrome_popup_open("home");
        return true;
    }
    if(chrome.group_windows[index]>1){chrome_dock_menu(s,action);return true;}
    if(!strcmp(item.key,"apps")){chrome_popup_open("launcher");return true;}
    chrome_popup_close();
    if(item.window)return desktop_client_manage(item.window,MAINLINE_DESKTOP_V1_WINDOW_ACTION_FOCUS,chrome.output);
    if(getenv("MAINLINE_CHROME_FD")){chrome_ipc_action("launch",item.key);return true;}
    if(!item.page[0])return false;
    char *argv[]={"/proc/self/exe","--desktop-page",item.page,NULL};
    return g_spawn_async(NULL,argv,NULL,G_SPAWN_STDIN_FROM_DEV_NULL,NULL,NULL,NULL,NULL);
}
static bool chrome_dock_key(ShellWlSurface *s,App *a,uint32_t code,xkb_keysym_t key,bool down){
    (void)code;
    if(!down)return false;
    if(key==XKB_KEY_Escape){
        if(s==chrome.raised&&a->animation!=ANIM_OFF&&chrome.motion_ms)chrome_dock_animate(0.);
        else chrome_popup_close();
        return true;
    }
    int id=s->focus>=0&&s->focus<s->button_count?s->buttons[s->focus].action:0;
    if(key==XKB_KEY_Menu||(key==XKB_KEY_F10&&(a->hw_mods&HW_SHIFT))){chrome_dock_menu(s,id);return true;}
    if(key!=XKB_KEY_Right&&key!=XKB_KEY_Left)return false;
    int i=id-CHROME_ITEM,step=key==XKB_KEY_Left?-1:1;
    if(i<0||i>=chrome.item_count||chrome.item_count<2)return false;
    int next=(i+step+chrome.item_count)%chrome.item_count;
    chrome_reveal(next);
    ChromeDockLayout layout=chrome_dock_layout(s->width);
    s->focus=(int)layout.overflow+next-layout.first;
    desktop_focus_visible=true;s->dirty=true;
    return true;
}
static double chrome_hold_progress(uint64_t now){
    if(chrome_contact.cancel)return 0;
    double ratio=CLAMP(chrome_contact.lift/(chrome.dock_mm*chrome.dots),0.,1.);
    if(chrome_contact.overview||(chrome_contact.still&&now>=chrome_contact.still+(uint64_t)chrome.hold_ms))return 1.;
    return .82*ratio;
}
static bool chrome_dock_pointer(ShellWlSurface *s,App *a,ShellWlPointerEvent ev,double x,double y,uint32_t button){
    if(ev==SHELL_WL_PRESS&&button==BTN_RIGHT){
        int hit=shell_wl_surface_hit(s,x,y);
        if(hit>=0)chrome_dock_menu(s,s->buttons[hit].action);
        return true;
    }
    if(ev==SHELL_WL_AXIS&&x!=0&&!chrome_collapsed(s)){chrome_scroll_items(x>0?1:-1);return true;}
    if(button&&button!=BTN_LEFT)return false;
    if(ev==SHELL_WL_PRESS){
        chrome_contact=(ChromeDockContact){.down=true,.x=x,.y=y,.scroll=chrome.scroll};
        return chrome_collapsed(s);
    }
    if(ev==SHELL_WL_CANCEL){
        chrome_contact.down=false;chrome_dock_overview(false,false);
        if(chrome_contact.preview)chrome_dock_close();
        return false;
    }
    if(!chrome_contact.down)return false;
    double dx=x-chrome_contact.x,dy=y-chrome_contact.y;
    if(chrome_collapsed(s)){
        double slop=MAX(4.,chrome.dots*1.7);
        if(ev==SHELL_WL_MOTION||ev==SHELL_WL_RELEASE){
            if(fabs(dx)>=8||fabs(dy)>=8)chrome_contact.moved=true;
            if(dy>slop||(fabs(dx)>2*slop&&fabs(dx)>MAX(0.,-dy)))chrome_contact.cancel=true;
            chrome_contact.lift=MAX(0.,-dy);
            double threshold=chrome.overview_mm*chrome.dots;
            if(-dy>=threshold)chrome_contact.overview=true;
            else if(-dy<threshold-slop)chrome_contact.overview=false;
            if(-dy<chrome.dock_mm*chrome.dots)chrome_contact.still=0;
            else if(!chrome_contact.still||fabs(-dy-chrome_contact.anchor)>slop){
                chrome_contact.still=a->now;chrome_contact.anchor=-dy;
            }
            if(ev==SHELL_WL_RELEASE){
                bool reveal=!chrome_contact.cancel&&(!chrome_contact.moved||chrome_hold_progress(a->now)>=1.);
                bool overview=chrome_contact.overview;
                chrome_contact.down=false;
                if(reveal&&overview)chrome_dock_overview(true,true);
                else{
                    chrome_dock_overview(false,false);
                    if(reveal)chrome_popup_open("dock");
                    else if(chrome_contact.preview)chrome_dock_close();
                }
            }else if(chrome_contact.overview&&!chrome_contact.cancel&&chrome.motion_ms&&a->animation!=ANIM_OFF){
                chrome_dock_overview(true,false);
            }else{
                chrome_dock_overview(false,false);
                chrome_dock_preview(chrome_hold_progress(a->now));
            }
        }
        return true;
    }
    if(ev==SHELL_WL_MOTION&&fabs(dx)>8&&fabs(dx)>fabs(dy)){
        chrome_contact.drag=true;
        ChromeDockLayout d=chrome_dock_layout(s->width);
        chrome.scroll=CLAMP(chrome_contact.scroll-(int)round(dx/d.slot),0,MAX(0,chrome.item_count-d.count));
        s->pressed=-1;
        return true;
    }
    if(ev==SHELL_WL_RELEASE){chrome_contact.down=false;return chrome_contact.drag;}
    return false;
}
static void chrome_raised_closed(ShellWlSurface *s,App *a){
    (void)a;if(chrome.raised==s){chrome.raised=NULL;chrome_contact.preview=false;}
}
static const ShellWlSurfaceOps chrome_dock_ops={
    .render=chrome_dock_render,.finish=chrome_dock_finish,.pointer=chrome_dock_pointer,.key=chrome_dock_key,
    .action=chrome_dock_action,.closed=chrome_raised_closed
};

static struct {
    ShellWlSurface *surface;
    char label[192];
    uint64_t since;
    int item_x;
} chrome_dock_tip;

static void chrome_dock_tip_hide(void){
    if(chrome_dock_tip.surface)shell_wl_surface_destroy(chrome_dock_tip.surface);
    chrome_dock_tip.surface=NULL;
}

static void chrome_dock_tip_closed(ShellWlSurface *s,App *a){
    (void)s;(void)a;
    chrome_dock_tip.surface=NULL;
}

static void chrome_dock_tip_render(ShellWlSurface *s,App *a){
    Rect body=shell_wl_surface_strip(s,0,0,s->width,s->height);
    desktop_settings_tile(a,body,0,12,-1);
    chrome_label(a,(Rect){body.x+10,body.y,body.w-20,body.h},DESKTOP_FONT_SECONDARY,TEXT,chrome_dock_tip.label);
}

static void chrome_dock_tip_finish(ShellWlSurface *s,App *a,ShellWlBuffer *b,const ShellRasterGrid *grid){
    (void)a;
    shell_wl_surface_glass_body(s,b,grid,12);
}

static const ShellWlSurfaceOps chrome_dock_tip_ops={
    .render=chrome_dock_tip_render,.finish=chrome_dock_tip_finish,.closed=chrome_dock_tip_closed,
};

static void chrome_dock_tip_tick(App *a,bool popup){
    ShellWlSurface *dock=chrome.raised?chrome.raised:chrome.dock;
    Rect control;
    int hover=dock&&dock->pointer_inside?dock->hover:-1;
    bool focus=dock&&dock->keyboard_focused&&dock->focus>=0&&desktop_focus_visible;
    int index=focus?dock->focus:hover;
    if(!dock||popup||chrome_collapsed(dock)||dock->animating||dock->pressed>=0||
       !shell_wl_surface_control(dock,index,&control)){
        chrome_dock_tip_hide();
        chrome_dock_tip.label[0]=0;
        return;
    }
    const char *label=dock->labels[index];
    int x=(chrome.width-dock->width)/2+control.x+control.w/2;
    if(strcmp(chrome_dock_tip.label,label)||chrome_dock_tip.item_x!=x){
        chrome_dock_tip_hide();
        copy(chrome_dock_tip.label,sizeof(chrome_dock_tip.label),label);
        chrome_dock_tip.item_x=x;
        chrome_dock_tip.since=a->now;
    }
    if(!label[0]||chrome_dock_tip.surface||(!focus&&a->now<chrome_dock_tip.since+480))return;
    int limit=MIN(chrome.width-24,300);
    if(limit<48)return;
    int width=CLAMP(canvas_units_ceil(desktop_single_line(label,DESKTOP_FONT_SECONDARY,limit-20)->measured)+20,48,limit);
    int left=CLAMP(x-width/2,12,chrome.width-width-12);
    ShellWlSurfaceSpec spec={.role=SHELL_WL_LAYER,.name="mainline-dock-tooltip",.title=tr("Dock tooltip"),
        .output=chrome.output,.layer=SHELL_WL_LAYER_OVERLAY,
        .anchor=SHELL_WL_ANCHOR_LEFT|SHELL_WL_ANCHOR_BOTTOM,.width=width,.height=30,.exclusive_zone=-1,
        .margin={0,0,CHROME_DOCK_HEIGHT+CHROME_DOCK_GAP+8,left},.ops=&chrome_dock_tip_ops};
    chrome_dock_tip.surface=shell_wl_surface_create(&spec);
    if(chrome_dock_tip.surface)shell_wl_surface_set_input(chrome_dock_tip.surface,NULL,0);
}

static ShellWlSurface *chrome_raise_dock(int w,int h,bool preview){
    ShellWlSurfaceSpec spec={.role=SHELL_WL_LAYER,.name="mainline-dock",.title=tr("Dock"),.output=chrome.output,
        .layer=SHELL_WL_LAYER_OVERLAY,.anchor=SHELL_WL_ANCHOR_BOTTOM,.width=w,.height=h,.exclusive_zone=-1,
        .margin={0,0,CHROME_DOCK_GAP,0},.keyboard=preview?SHELL_WL_KEYBOARD_NONE:SHELL_WL_KEYBOARD_EXCLUSIVE,
        .ops=&chrome_dock_ops};
    ShellWlSurface *s=shell_wl_surface_create(&spec);
    if(s){
        Rect input={0,0,w,h};shell_wl_surface_set_input(s,&input,preview?0:1);
        if(!preview)s->focus=0;
    }
    return s;
}
static void chrome_dock_close(void){
    bool visible=chrome.keyboard||(chrome.raised&&!chrome_contact.preview);
    if(chrome.raised){shell_wl_surface_destroy(chrome.raised);chrome.raised=NULL;}
    chrome_contact.preview=false;chrome_morph.began=0;chrome_morph.progress=0.;
    if(chrome.keyboard){
        chrome.keyboard=false;
        shell_wl_surface_set_layer(chrome.dock,SHELL_WL_LAYER_TOP);
        shell_wl_surface_set_keyboard(chrome.dock,SHELL_WL_KEYBOARD_ON_DEMAND);
        /* Release the seat without waiting for a frame. Keep the focused item
           until wl_keyboard.leave so AT-SPI observes the same handoff. */
        wl_surface_commit(chrome.dock->surface);
        wl_display_flush(shell_wl.display);
    }
    if(visible)chrome_send_packet("{\"op\":\"popup-closed\"}");
}
static void chrome_dock_open(void){
    if(chrome.raised&&!chrome_contact.preview){
        if(shell_wl.app->animation!=ANIM_OFF&&chrome.motion_ms)chrome_dock_animate(chrome_morph.began&&chrome_morph.target==0.?1.:0.);
        else chrome_dock_close();
        return;
    }
    if(chrome.keyboard){chrome_dock_close();return;}
    if(chrome.fullscreen&&!chrome.gesture){chrome_popup_open("launcher");return;}
    int w=chrome_dock_layout(0).width;
    if(chrome_contact.preview&&chrome.raised){
        /* The held tile already occupies its final rectangle. Enable the very same
           layer when the finger lifts so its contents never collapse and re-expand. */
        chrome_contact.preview=false;chrome_morph.progress=1.;
        shell_wl_surface_set_size(chrome.raised,w,CHROME_DOCK_HEIGHT);
        shell_wl_surface_set_input(chrome.raised,NULL,-1);
        shell_wl_surface_set_keyboard(chrome.raised,SHELL_WL_KEYBOARD_EXCLUSIVE);
        chrome.raised->focus=(int)chrome_dock_layout(w).overflow;
    }else if(chrome.gesture){
        chrome_dock_close();chrome.scroll=0;
        if(shell_wl.app->animation!=ANIM_OFF&&chrome.motion_ms){
            chrome.raised=chrome_raise_dock(MIN(w,144),chrome_dock_edge_height(),false);
            chrome_dock_animate(1.);
        }else chrome.raised=chrome_raise_dock(w,CHROME_DOCK_HEIGHT,false);
    }else{
        chrome.keyboard=true;chrome.dock->focus=(int)chrome_dock_layout(chrome.dock->width).overflow;
        shell_wl_surface_set_layer(chrome.dock,SHELL_WL_LAYER_OVERLAY);
        shell_wl_surface_set_keyboard(chrome.dock,SHELL_WL_KEYBOARD_EXCLUSIVE);
    }
    if(chrome.keyboard||chrome.raised)chrome_send_packet("{\"op\":\"popup-opened\"}");
    desktop_focus_visible=true;
}
static void chrome_dock_preview(double fraction){
    if(!chrome.motion_ms||shell_wl.app->animation==ANIM_OFF||!chrome.gesture)return;
    if(fraction<=0){if(chrome_contact.preview)chrome_dock_close();return;}
    int target=chrome_dock_layout(0).width,minw=MIN(144,target);
    int edge=chrome_dock_edge_height();
    int w=minw+(int)lround((target-minw)*fraction),h=edge+(int)lround((CHROME_DOCK_HEIGHT-edge)*fraction);
    if(!chrome.raised){chrome_contact.preview=true;chrome.raised=chrome_raise_dock(w,h,true);}
    else if(chrome_contact.preview)shell_wl_surface_set_size(chrome.raised,w,h);
}


/* Motion changes the layer's actual size. During the morph it has no input region, so a
   partially revealed tile cannot take a click intended for the window underneath. */
static void chrome_dock_animate(double target){
    if(!chrome.raised)return;
    if(!chrome_morph.began&&target==0.)chrome_morph.progress=1.;
    chrome_morph.began=milliseconds();chrome_morph.from=chrome_morph.progress;chrome_morph.target=target;
    chrome.raised->animating=true;
    shell_wl_surface_set_input(chrome.raised,NULL,0);
}
static void chrome_dock_motion(App *a){
    if(!chrome.raised||!chrome_morph.began)return;
    double duration=MAX(1.,chrome.motion_ms*fabs(chrome_morph.target-chrome_morph.from));
    double t=a->now<=chrome_morph.began?0.:MIN(1.,(a->now-chrome_morph.began)/duration);
    if(a->animation==ANIM_OFF)t=1.;
    double progress=chrome_morph.from+(chrome_morph.target-chrome_morph.from)*t*t*(3.-2.*t);
    int target=chrome_dock_layout(0).width,base=MIN(144,target);
    int w=base+(int)lround((target-base)*progress);
    int edge=chrome_dock_edge_height();
    int h=edge+(int)lround((CHROME_DOCK_HEIGHT-edge)*progress);
    chrome_morph.progress=progress;
    if(t>=1.){
        chrome_morph.began=0;
        chrome.raised->animating=false;
        if(progress<=0.){chrome_dock_close();return;}
        chrome.raised->focus=(int)chrome_dock_layout(w).overflow;
        Rect input={0,0,w,h};shell_wl_surface_set_input(chrome.raised,&input,1);
    }
    shell_wl_surface_set_size(chrome.raised,w,h);
}

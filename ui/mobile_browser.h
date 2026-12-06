/* SPDX-License-Identifier: MIT */
#ifndef MAINLINE_MOBILE_BROWSER_H
#define MAINLINE_MOBILE_BROWSER_H

enum { MOBILE_BROWSER_RADIUS=16, MOBILE_BROWSER_GAP=8, MOBILE_BROWSER_CARD_HEIGHT=196,
       MOBILE_BROWSER_SHORTCUTS=4, MOBILE_BROWSER_SHORTCUT_HEIGHT=98,
       /* The start page's most visited sites: the ids after the shortcuts' and the catalog's. */
       MOBILE_BROWSER_TOP_SITES=4, A_WEB_TOP_SITE=A_WEB_SHORTCUT+5 };

/* The sites the user opens most (2026-12-04, the owner: «at the bottom, the sites you use most»), as the page
   engine counted them from finished loads (shell/browser_history.py writes top-sites.json into the Browser's
   private profile). Nothing is made up: with no visit yet there is no list and the start page has no such
   block. A site already among the shortcuts above is not shown twice. */
typedef struct { char url[200], host[96]; } MobileBrowserSite;
static struct {
    MobileBrowserSite sites[MOBILE_BROWSER_TOP_SITES];
    int count;
    uint64_t checked;
    bool known;
    struct timespec changed;
    off_t size;
} mobile_browser_top;

/* A host as the start page compares and names it: no "www." (web_host) and no mobile "m.". */
static void mobile_browser_site_host(const char *url,char *out,size_t size){
    web_host(url,out,size);
    if(!strncmp(out,"m.",2))memmove(out,out+2,strlen(out+2)+1);
}

static void mobile_browser_top_load(const char *path){
    mobile_browser_top.count=0;
    char *data=desktop_read_json(path);
    if(!data)return;
    JsonToken tokens[160];Json j;
    int list=json_parse(&j,data,tokens,160)>0?json_get(&j,0,"sites"):-1;
    if(list>=0&&j.tokens[list].type==J_ARRAY){
        for(int item=list+1;item<j.count&&mobile_browser_top.count<MOBILE_BROWSER_TOP_SITES;item++){
            if(j.tokens[item].parent!=list||j.tokens[item].type!=J_OBJECT)continue;
            MobileBrowserSite site={0};
            if(json_string(&j,json_get(&j,item,"url"),site.url,sizeof(site.url))<0||!json_uint(&j,json_get(&j,item,"visits"),0))continue;
            if(strncmp(site.url,"https://",8)&&strncmp(site.url,"http://",7))continue;
            mobile_browser_site_host(site.url,site.host,sizeof(site.host));
            bool shortcut=!site.host[0];
            for(int n=0;n<MOBILE_BROWSER_SHORTCUTS&&!shortcut;n++){
                char host[96];
                mobile_browser_site_host(web_shortcuts[n].url,host,sizeof(host));
                shortcut=!strcmp(host,site.host);
            }
            if(!shortcut)mobile_browser_top.sites[mobile_browser_top.count++]=site;
        }
    }
    free(data);
}

/* Read again when the engine has rewritten the list: looked for at most once a second. */
static void mobile_browser_top_refresh(const App *a){
    if(mobile_browser_top.known&&a->now<mobile_browser_top.checked+1000)return;
    mobile_browser_top.checked=a->now;
    char *path=g_build_filename(g_get_user_data_dir(),"mainline-shell","browser","top-sites.json",NULL);
    struct stat st;
    bool present=!lstat(path,&st)&&S_ISREG(st.st_mode);
    if(!present){mobile_browser_top.count=0;mobile_browser_top.size=-1;}
    else if(!mobile_browser_top.known||st.st_size!=mobile_browser_top.size||
            st.st_mtim.tv_sec!=mobile_browser_top.changed.tv_sec||st.st_mtim.tv_nsec!=mobile_browser_top.changed.tv_nsec){
        mobile_browser_top_load(path);
        mobile_browser_top.size=st.st_size;mobile_browser_top.changed=st.st_mtim;
    }
    mobile_browser_top.known=true;
    g_free(path);
}

static bool mobile_browser_fullscreen(const App *a){
    return desktop_mobile_session&&a->screen==WEB_BROWSER&&a->web_fullscreen=='N'&&
           !a->qs.visible&&!a->locked&&!a->soft_blanked&&!a->mu.output_sheet&&!a->bt.pairing_kind;
}

static Rect mobile_browser_fullscreen_exit(void){
    return (Rect){MOBILE_PAGE_MARGIN_LP,MOBILE_PAGE_MARGIN_LP,MOBILE_CONTROL_LP,MOBILE_CONTROL_LP};
}

static bool mobile_browser_reflow(const App *a){
    return desktop_mobile_session&&desktop_mode&&!desktop_window_page&&a->screen==WEB_BROWSER&&
        a->web_page>=0&&a->web_page<=2&&!a->web_fullscreen&&!a->qs.visible&&!a->locked&&!a->mu.output_sheet&&
        !a->bt.pairing_kind&&!pip_shown(a)&&!task_shown(a)&&!w7_on()&&
        desktop_file_output_width>=320&&desktop_file_output_height>=320;
}

static bool mobile_browser_fixed(const App *a){
    return mobile_browser_reflow(a)&&!a->web_page;
}

static bool mobile_browser_leaf_fixed(const App *a){
    return mobile_browser_reflow(a)&&a->web_page;
}

static Rect mobile_browser_leaf_viewport(const App *a);

static bool mobile_browser_keyboard(const App *a){
    return a->web_mode&&!a->web_grid&&!a->web_menu;
}

static bool mobile_browser_scrolls(const App *a){
    return mobile_browser_leaf_fixed(a)||(mobile_browser_fixed(a)&&(a->web_menu||a->web_grid||web_ntp(a)));
}

typedef struct {
    Rect header, address, body, menu, keyboard;
    int key_height;
    bool compact;
} MobileBrowserLayout;

static MobileBrowserLayout mobile_browser_layout(const App *a){
    int pad=MOBILE_PAGE_MARGIN_LP,gap=MOBILE_BROWSER_GAP,touch=MOBILE_CONTROL_LP;
    int width=mobile_home_width(),height=mobile_home_height(),inner=width-2*pad;
    int bottom=height-(a->nav_mode==NAV_BUTTONS?touch+6:22);
    bool keyboard=mobile_browser_keyboard(a),side=keyboard&&width>=560&&width>height;
    MobileBrowserLayout out={0};
    out.compact=width<370&&!a->web_grid;
    int y=keyboard&&!side&&height<430?4:MOBILE_HOME_STATUS_HEIGHT;
    out.header=(Rect){pad,y,inner,touch};
    if(out.compact)out.address=(Rect){pad,y+touch+gap,inner,touch};
    else out.address=(Rect){pad+2*touch+2*gap,y,inner-4*touch-4*gap,touch};
    y+=touch+gap+(out.compact?touch+gap:0);
    int body_width=inner;
    if(keyboard){
        out.key_height=side?MOBILE_KEY_ROW:CLAMP((bottom-y-60-touch-8)/4-MOBILE_KEY_GAP,24,MOBILE_KEY_ROW);
        int keyboard_height=4*(out.key_height+MOBILE_KEY_GAP)+touch+8;
        int keyboard_width=side?MIN(352,inner/2):inner;
        out.keyboard=(Rect){pad+inner-keyboard_width,bottom-keyboard_height,keyboard_width,keyboard_height};
        if(side)body_width-=keyboard_width+MOBILE_GRID_GAP_LP;
        else bottom=out.keyboard.y-gap;
    }
    out.body=(Rect){pad,y,body_width,MAX(0,bottom-y)};
    int menu_width=MIN(344,inner);
    out.menu=(Rect){pad+inner-menu_width,y,menu_width,MIN(out.body.h,10*(touch+gap)+gap)};
    return out;
}

static int mobile_browser_status_height(const App *a){
    if(mobile_browser_leaf_fixed(a))return MOBILE_HOME_STATUS_HEIGHT;
    MobileBrowserLayout layout=mobile_browser_layout(a);
    return layout.header.y>=MOBILE_HOME_STATUS_HEIGHT?MOBILE_HOME_STATUS_HEIGHT:0;
}

static Rect mobile_browser_scroll_view(const App *a){
    if(mobile_browser_leaf_fixed(a))return mobile_browser_leaf_viewport(a);
    MobileBrowserLayout box=mobile_browser_layout(a);
    if(!a->web_menu)return box.body;
    return (Rect){box.menu.x+8,box.menu.y+MOBILE_CONTROL_LP+16,box.menu.w-16,
                  MAX(0,box.menu.h-MOBILE_CONTROL_LP-24)};
}

static Rect mobile_browser_page_viewport(const App *a){
    if(mobile_browser_fullscreen(a)){
        int width=desktop_file_output_width,height=desktop_file_output_height;
        if(width<=0||height<=0)return (Rect){0};
        double fit=MIN(1.,MIN((double)WEB_DESKTOP_SLOT_EDGE/MAX(width,height),
                             sqrt((double)web_slot_pixels(a)/((double)width*height))));
        return (Rect){0,0,MAX(1,(int)(width*fit)),MAX(1,(int)(height*fit))};
    }
    MobileBrowserLayout layout=mobile_browser_layout(a);
    Rect view=layout.body;
    int margin=(desktop_file_output_width-mobile_home_width())/2;
    bool side=layout.keyboard.h&&layout.keyboard.x>layout.body.x;
    view.w=CLAMP(view.w+(side?margin:2*margin),0,WEB_DESKTOP_SLOT_EDGE);
    if(view.w>0)view.h=MIN(view.h,(int)(web_slot_pixels(a)/(size_t)view.w));
    return view;
}

static bool mobile_browser_frame_ready(const App *a,Rect view){
    return (mobile_browser_fixed(a)||mobile_browser_fullscreen(a))&&a->web_visible&&a->web_frame_generation&&
        a->web_frame_generation==a->web_viewport_generation&&
        a->web_css_width==view.w&&a->web_css_height==view.h&&web_page_shown(a);
}

static bool mobile_browser_notice_active(const App *a){
    return a->now<a->web_snack_until&&a->web_note[0];
}

static bool mobile_browser_live_frame(const App *a){
    return !a->web_menu&&mobile_browser_fixed(a)&&mobile_browser_frame_ready(a,mobile_browser_page_viewport(a));
}

static void mobile_browser_request_viewport(App *a){
    if(a->web_fd<0||(!mobile_browser_fixed(a)&&!mobile_browser_fullscreen(a))||a->web_menu||a->web_grid)return;
    Rect view=mobile_browser_page_viewport(a);
    int pixel_width,pixel_height;
    shell_wl_browser_pixels(a,view,&pixel_width,&pixel_height);
    if(!view.w||!view.h||(view.w==a->web_css_width&&view.h==a->web_css_height&&
                          pixel_width==a->web_viewport_width&&pixel_height==a->web_viewport_height))return;
    unsigned next=a->web_viewport_generation+1u;
    if(!next)next=1;
    char message[80];
    snprintf(message,sizeof(message),"v%u %d %d %d %d",next,view.w,view.h,pixel_width,pixel_height);
    if(web_send(a,message)){
        a->web_viewport_generation=next;
        a->web_css_width=view.w;a->web_css_height=view.h;
        a->web_viewport_width=pixel_width;
        a->web_viewport_height=pixel_height;
        a->web_x=a->web_y=-1;
    }
}

static void mobile_browser_plate(App *a,Rect rect,int radius){
    if(ui_effects==FX_OFF)flat_fill(a,rect,radius,PANEL);
    else glass_surface(a,rect,radius,false);
}

static void mobile_browser_nav(App *a){
    int width=mobile_home_width(),height=mobile_home_height(),touch=MOBILE_CONTROL_LP;
    if(a->nav_mode==NAV_GESTURES){
        int handle=MIN(126,width/2);
        flat_fill(a,(Rect){(width-handle)/2,height-9,handle,4},2,MUTED);
    }else if(a->nav_mode==NAV_BUTTONS){
        mobile_home_button(a,(Rect){width/6-touch/2,height-touch,touch,touch},A_NAV_BACK,ICON_BACK,tr("Back"),true);
        mobile_home_button(a,(Rect){width/2-touch/2,height-touch,touch,touch},A_NAV_HOME,ICON_HOME,tr("Home"),true);
        mobile_home_button(a,(Rect){5*width/6-touch/2,height-touch,touch,touch},A_NAV_TERMINAL,ICON_OVERVIEW,tr("Windows"),true);
    }
}

static void mobile_browser_register(App *a,Rect rect,int action,bool enabled,const char *label){
    if(a->clip_active&&(rect.y<a->clip.y||rect.y+rect.h>a->clip.y+a->clip.h))return;
    register_labeled_button(a,rect,action,enabled,0,label);
}

static void mobile_browser_key(App *a,Rect rect,int action,int glyph,const char *label,bool enabled){
    desktop_settings_tile(a,rect,action,14,-1);
    int x=rect.x+rect.w/2,y=rect.y+rect.h/2;
    uint32_t ink=enabled?ORANGE:MUTED;
    const char *glass=action==A_WEB_NEW_TAB?"plus":action==A_WEB_RELOAD?"reload":action==A_WEB_FORWARD?"arrow-right":
        action==A_WEB_HISTORY?"arrow-left":action==A_WEB_MENU?"more-horizontal":NULL;
    if(glass&&mainline_material_draw_named(a,glass,x-MOBILE_ICON_LP/2,y-MOBILE_ICON_LP/2,MOBILE_ICON_LP,ink));
    else if(action==A_WEB_NEW_TAB)web_glyph_plus(a,x,y,10,ink);
    else if(action==A_WEB_RELOAD)web_glyph_reload(a,x,y,ink);
    else if(action==A_WEB_FORWARD||action==A_WEB_HISTORY){
        int direction=action==A_WEB_FORWARD?1:-1;
        vector_line(a,x-9*direction,y,x+9*direction,y,2,ink);
        vector_line(a,x+9*direction,y,x+2*direction,y-6,2,ink);
        vector_line(a,x+9*direction,y,x+2*direction,y+6,2,ink);
    }
    else if(action==A_WEB_MENU){
        for(int n=-1;n<=1;n++)vector_circle(a,x+n*6,y,1.5f,1.5f,ink);
    }else if(glyph)icon(a,glyph,x-MOBILE_ICON_LP/2,y-MOBILE_ICON_LP/2,MOBILE_ICON_LP,ink);
    else mobile_home_label(a,(Rect){rect.x+5,rect.y,rect.w-10,rect.h},MOBILE_FONT_BODY,1,enabled?TEXT:MUTED,label,true);
    mobile_browser_register(a,rect,action,enabled,label);
}

static void mobile_browser_address(App *a,Rect field,int action,bool enabled){
    const char *placeholder=tr("Search or type an address");
    bool editing=a->web_mode==1&&desktop_browser_address_target==action;
    desktop_settings_tile(a,field,action,18,-1);
    if(editing)tile_outline(a,field,18,1,ORANGE,174);
    icon(a,ICON_SEARCH,field.x+10,field.y+(field.h-24)/2,24,ORANGE);
    Rect text_box={field.x+42,field.y+4,MAX(1,field.w-52),field.h-8};
    if(editing&&a->web_entry[0]&&field.w>=142){
        int key=MOBILE_CONTROL_LP;
        Rect clear={field.x+field.w-key,field.y,key,key};
        icon(a,ICON_CLOSE,clear.x+12,clear.y+12,MOBILE_ICON_LP,MUTED);
        mobile_browser_register(a,clear,A_WEB_CLEAR,enabled,tr("Clear"));
        text_box.w-=key;
    }
    if(editing){
        if(!a->web_entry[0])mobile_home_label(a,text_box,MOBILE_FONT_BODY,1,MUTED,placeholder,false);
        desktop_browser_draw_entry(a,text_box);
    }else{
        char host[192]="";
        if(!web_ntp(a))web_host(a->web_url,host,sizeof(host));
        mobile_home_label(a,text_box,MOBILE_FONT_BODY,1,host[0]?TEXT:MUTED,host[0]?host:placeholder,false);
    }
    mobile_browser_register(a,field,action,enabled,placeholder);
}

static void mobile_browser_toolbar(App *a,MobileBrowserLayout page){
    Rect head=page.header;
    int gap=MOBILE_BROWSER_GAP,touch=MOBILE_CONTROL_LP;
    /* The keys and the address field are tiles of their own, the row's full height. A plate under the whole row
       showed only in the gaps between them, as bright bars above and below (2026-12-04, the owner: «strange
       squares or bars between the tiles at the top»). */
    bool allowed=!a->web_menu;
    int back=a->web_can_back&&!a->web_mode?A_WEB_HISTORY:A_BACK;
    mobile_browser_key(a,(Rect){head.x,head.y,touch,touch},back,ICON_BACK,tr("Back"),allowed);
    mobile_browser_key(a,(Rect){head.x+touch+gap,head.y,touch,touch},A_WEB_HOME,ICON_HOME,tr("Start page"),allowed);
    mobile_browser_address(a,page.address,A_WEB_ADDRESS,allowed);
    Rect tabs={head.x+head.w-2*touch-gap,head.y,touch,touch};
    desktop_settings_tile(a,tabs,A_WEB_TABS,14,3);
    if(allowed)mainline_tab_counter_icon(a,tabs);
    char count[24],label[64];
    snprintf(count,sizeof(count),"%d",a->web_tab_count);
    snprintf(label,sizeof(label),tr("Tabs: %d"),a->web_tab_count);
    mobile_home_label(a,tabs,MOBILE_FONT_BODY,1,TEXT,count,true);
    mobile_browser_register(a,tabs,A_WEB_TABS,allowed,label);
    mobile_browser_key(a,(Rect){head.x+head.w-touch,head.y,touch,touch},
                       allowed?A_WEB_MENU:A_WEB_MENU_CLOSE,allowed?0:ICON_CLOSE,tr(allowed?"Browser menu":"Close"),true);
}

/* A card of the start page's grid: COLUMNS of them span the view edge to edge with the grid's gap between. */
static Rect mobile_browser_start_card(Rect view,int columns,int index,int top){
    int gap=MOBILE_GRID_GAP_LP,column=index%columns,span=view.w-gap*(columns-1);
    int left=view.x+span*column/columns+gap*column,width=span*(column+1)/columns-span*column/columns;
    return (Rect){left,top+index/columns*(MOBILE_BROWSER_SHORTCUT_HEIGHT+gap),width,MOBILE_BROWSER_SHORTCUT_HEIGHT};
}

static void mobile_browser_start(App *a,Rect view){
    int gap=MOBILE_GRID_GAP_LP,touch=MOBILE_CONTROL_LP,height=MOBILE_BROWSER_SHORTCUT_HEIGHT;
    /* One axis for the whole page (2026-12-04, the owner: «the tiles are not centred on the search field and the
       buttons»): the search field and both grids run from the toolbar's left edge to its right one. */
    int columns=view.w>=632?4:2;
    int rows=(MOBILE_BROWSER_SHORTCUTS+columns-1)/columns;
    mobile_browser_top_refresh(a);
    int visited=mobile_browser_top.count,visited_rows=(visited+columns-1)/columns;
    const int heading=44;
    a->page_content=140+rows*(height+gap)+(visited?heading+visited_rows*(height+gap):0);
    if(!a->web_menu)a->page_scroll=MIN(a->page_scroll,page_max_scroll(a));
    int y=view.y+12-(a->web_menu?0:(int)a->page_scroll);
    bool old_clip=a->clip_active;
    Rect clip=a->clip;
    a->clip_active=true;a->clip=view;
    /* What the open menu covers is not drawn: the GPU lays every tile's glass after the menu's root plate, so a
       covered shortcut showed through the menu's rows (2026-12-04). */
    if(a->web_menu){Rect menu=mobile_browser_layout(a).menu;if(menu.x>view.x)a->clip.w=MIN(view.w,menu.x-view.x);}
    mobile_home_label(a,(Rect){view.x+4,y,view.w-8,34},MOBILE_HOME_TITLE_FONT,1,TEXT,tr("Browser"),false);
    y+=46;
    mobile_browser_address(a,(Rect){view.x,y,view.w,touch},D_BROWSER_START_ADDRESS,!a->web_menu);
    y+=touch+20;
    static const int tones[]={0,1,2,3};
    for(int n=0;n<MOBILE_BROWSER_SHORTCUTS;n++){
        Rect card=mobile_browser_start_card(view,columns,n,y);
        int id=A_WEB_SHORTCUT+n;
        desktop_settings_tile(a,card,id,18,tones[n]);
        desktop_browser_shortcut_icon(a,n,card.x+12,card.y+12,30,ORANGE);
        mobile_home_label(a,(Rect){card.x+12,card.y+47,card.w-24,38},MOBILE_FONT_BODY,1,TEXT,web_shortcuts[n].name,false);
        mobile_browser_register(a,card,id,!a->web_menu,web_shortcuts[n].name);
    }
    if(visited){
        static const char *const titles[LANGUAGE_COUNT]={"Most visited","Найчастіше відвідувані","Am häufigsten besucht",
            "Más visitados","Les plus visités","Najczęściej odwiedzane"};
        static const int visited_tones[]={4,5,3,0};
        y+=rows*(height+gap);
        mobile_home_label(a,(Rect){view.x+4,y,view.w-8,heading-gap},MOBILE_FONT_LABEL_BOLD,1,MUTED,
                          mobile_files_label(titles),false);
        y+=heading;
        for(int n=0;n<visited;n++){
            Rect card=mobile_browser_start_card(view,columns,n,y);
            int id=A_WEB_TOP_SITE+n;
            desktop_settings_tile(a,card,id,18,visited_tones[n]);
            icon(a,ICON_BROWSER,card.x+12,card.y+12,30,ORANGE);
            mobile_home_label(a,(Rect){card.x+12,card.y+47,card.w-24,38},MOBILE_FONT_BODY,1,TEXT,
                              mobile_browser_top.sites[n].host,false);
            mobile_browser_register(a,card,id,!a->web_menu,mobile_browser_top.sites[n].host);
        }
    }
    a->clip_active=old_clip;a->clip=clip;
}

static void mobile_browser_grid(App *a,MobileBrowserLayout page){
    int touch=MOBILE_CONTROL_LP,gap=MOBILE_GRID_GAP_LP;
    Rect head=page.header,view=page.body;
    mobile_browser_plate(a,head,MOBILE_BROWSER_RADIUS);
    mobile_home_label(a,(Rect){head.x+12,head.y,head.w-150,head.h},MOBILE_HOME_TITLE_FONT,1,TEXT,tr("Tabs"),false);
    mobile_browser_key(a,(Rect){head.x+head.w-136,head.y,touch,touch},A_WEB_NEW_TAB,0,tr("New tab"),a->web_tab_count<WEB_TABS);
    mobile_browser_key(a,(Rect){head.x+head.w-80,head.y,80,touch},A_WEB_GRID_DONE,0,tr("Done"),true);
    int columns=CLAMP((view.w+gap)/(136+gap),2,4),width=(view.w-gap*(columns-1))/columns;
    int count=a->web_tab_count+(a->web_tab_count<WEB_TABS),height=MOBILE_BROWSER_CARD_HEIGHT;
    a->page_content=((count+columns-1)/columns)*(height+gap)-gap;
    a->page_scroll=MIN(a->page_scroll,page_max_scroll(a));
    a->clip_active=true;a->clip=view;
    for(int n=0;n<count;n++){
        Rect card={view.x+(n%columns)*(width+gap),view.y+(n/columns)*(height+gap)-(int)a->page_scroll,width,height};
        if(card.y>=view.y+view.h||card.y+card.h<=view.y)continue;
        int id=n==a->web_tab_count?A_WEB_NEW_TAB:A_WEB_TAB+n;
        mobile_browser_plate(a,card,18);
        if(n==a->web_tab)mobile_state_glow(a,card,18,3);
        if(id==A_WEB_NEW_TAB){
            Rect key={card.x+(card.w-touch)/2,card.y+49,touch,touch};
            mobile_browser_key(a,key,id,0,tr("New tab"),true);
            mobile_home_label(a,(Rect){card.x+6,key.y+touch+9,card.w-12,32},MOBILE_FONT_BODY,1,TEXT,tr("New tab"),true);
            mobile_browser_register(a,(Rect){card.x,card.y+touch,card.w,card.h-touch},id,true,tr("New tab"));
            continue;
        }
        const char *title=a->web_tabs[n].title[0]?a->web_tabs[n].title:
                          web_blank(a->web_tabs[n].url)?tr("Start page"):a->web_tabs[n].url;
        Rect close={card.x+card.w-touch,card.y,touch,touch};
        mobile_browser_key(a,close,A_WEB_TAB_CLOSE+n,ICON_CLOSE,tr("Close tab"),true);
        mobile_home_label(a,(Rect){card.x+10,card.y,card.w-touch-15,touch},MOBILE_FONT_BODY,1,TEXT,title,false);
        Rect thumb={card.x+6,card.y+touch+2,card.w-12,card.h-touch-8};
        flat_fill(a,thumb,13,PANEL);
        if(a->web_tabs[n].thumb)web_blit_smooth(a,a->web_tabs[n].thumb,WEB_THUMB_W,WEB_THUMB_H,thumb,13);
        else{
            icon(a,ICON_BROWSER,thumb.x+(thumb.w-24)/2,thumb.y+28,24,ORANGE);
            mobile_home_label(a,(Rect){thumb.x+5,thumb.y+64,thumb.w-10,32},MOBILE_FONT_SECONDARY,1,MUTED,
                              web_blank(a->web_tabs[n].url)?tr("Start page"):title,true);
        }
        mobile_browser_register(a,(Rect){card.x,card.y+touch,card.w,card.h-touch},id,true,title);
    }
    a->clip_active=false;
    scroll_indicator(a,(Rect){view.x+view.w-3,view.y,3,view.h},a->page_scroll,a->page_content,ORANGE);
}

static void mobile_browser_menu(App *a,Rect menu){
    int touch=MOBILE_CONTROL_LP,gap=MOBILE_BROWSER_GAP;
    mobile_browser_plate(a,menu,20);
    int segment=(menu.w-16-2*gap)/3;
    Rect key={menu.x+8,menu.y+8,segment,touch};
    mobile_browser_key(a,key,A_WEB_HISTORY,0,tr("Back"),a->web_can_back);
    key.x+=segment+gap;
    mobile_browser_key(a,key,A_WEB_FORWARD,0,tr("Forward"),a->web_can_forward);
    key.x+=segment+gap;
    mobile_browser_key(a,key,A_WEB_RELOAD,0,tr("Reload"),!web_ntp(a));
    const struct {int action,glyph,tone;const char *name;bool enabled,checked;} items[]={
        {A_WEB_NEW_TAB,ICON_DOCUMENT,0,"New tab",a->web_tab_count<WEB_TABS,false},
        {A_WEB_DESKTOP,ICON_MONITOR,3,"Desktop site",!web_ntp(a),a->web_desktop},
        {A_WEB_DARK,0,3,"Dark sites",true,a->web_dark},
        {A_WEB_KEYBOARD,ICON_KEYBOARD,3,"Keyboard",!web_ntp(a),false},
        {A_WEB_DOWNLOADS,ICON_DOWNLOAD,0,"Downloads",true,false},
        {A_WEB_SETTINGS,ICON_TUNE,2,"Browser settings",true,false},
        {D_SYSTEM_BROWSER,ICON_BROWSER,1,"Open in system browser",true,false},
        {A_WEB_CLOSE_TABS,ICON_OVERVIEW,0,"Close all tabs",true,false},
        {A_WEB_QUIT,ICON_CLOSE,5,"Quit browser",true,false},
    };
    Rect view=mobile_browser_scroll_view(a);
    a->page_content=(int)G_N_ELEMENTS(items)*(touch+gap)-gap;
    a->page_scroll=MIN(a->page_scroll,page_max_scroll(a));
    a->clip_active=true;a->clip=view;
    for(unsigned n=0;n<G_N_ELEMENTS(items);n++){
        Rect row={view.x,view.y+(int)n*(touch+gap)-(int)a->page_scroll,view.w,touch};
        int id=items[n].action;
        bool checked=items[n].checked,enabled=items[n].enabled,check=id==A_WEB_DARK||id==A_WEB_DESKTOP;
        if(row.y>=view.y+view.h||row.y+row.h<=view.y)continue;
        desktop_settings_tile(a,row,id,14,items[n].tone);
        if(id==A_WEB_DARK){
            vector_arc(a,row.x+22,row.y+24,9,2,0.2f,4.2f,ORANGE);
            vector_arc(a,row.x+25,row.y+21,7,2,1.1f,2.4f,ORANGE);
        }else icon(a,items[n].glyph,row.x+10,row.y+12,MOBILE_ICON_LP,enabled?ORANGE:MUTED);
        mobile_home_label(a,(Rect){row.x+42,row.y,row.w-(check?76:52),touch},MOBILE_FONT_BODY,2,
                          enabled?TEXT:MUTED,tr(items[n].name),false);
        if(check){
            Rect box={row.x+row.w-30,row.y+14,20,20};
            tile_outline(a,box,5,1,checked?ORANGE:MUTED,210);
            if(checked)icon(a,ICON_CHECK,box.x,box.y,20,ORANGE);
        }
        mobile_browser_register(a,row,id,enabled,tr(items[n].name));
    }
    a->clip_active=false;
    scroll_indicator(a,(Rect){view.x+view.w-2,view.y,2,view.h},a->page_scroll,a->page_content,ORANGE);
}

static void mobile_browser_notice(App *a,Rect body){
    if(!mobile_browser_notice_active(a)||body.h<MOBILE_CONTROL_LP)return;
    Rect notice={body.x,body.y+body.h-MOBILE_CONTROL_LP,body.w,MOBILE_CONTROL_LP};
    mobile_browser_plate(a,notice,14);
    mobile_home_label(a,(Rect){notice.x+8,notice.y,notice.w-98,notice.h},MOBILE_FONT_SECONDARY,1,TEXT,
                      a->web_snack_download&&a->web_done_name[0]?a->web_done_name:a->web_note,false);
    if(a->web_snack_download)mobile_browser_key(a,(Rect){notice.x+notice.w-84,notice.y,84,notice.h},
                                              A_WEB_SNACK_OPEN,0,tr("Open"),true);
}

static void mobile_browser_unavailable(App *a,Rect body){
    int width=MIN(body.w,400);
    Rect card={body.x+(body.w-width)/2,body.y+MAX(0,(body.h-156)/2),width,156};
    if(body.h<card.h){
        mobile_home_label(a,body,MOBILE_FONT_BODY,2,MUTED,tr(a->web_note),true);
        return;
    }
    mobile_browser_plate(a,card,18);
    mobile_home_label(a,(Rect){card.x+12,card.y+6,card.w-24,38},MOBILE_FONT_BODY,2,TEXT,tr(a->web_note),true);
    Rect key={card.x+10,card.y+46,card.w-20,MOBILE_CONTROL_LP};
    mobile_browser_key(a,key,A_WEB_RELOAD,ICON_ROTATE,tr("Try again"),!a->web_pid);
    key.y+=MOBILE_CONTROL_LP+6;
    mobile_browser_key(a,key,D_SYSTEM_BROWSER,ICON_BROWSER,tr("Open in system browser"),true);
}

static void render_mobile_browser_fullscreen(App *a){
    Rect exit=mobile_browser_fullscreen_exit();
    Rect viewport=mobile_browser_page_viewport(a);
    const uint32_t *frame=mobile_browser_frame_ready(a,viewport)?web_current_frame(a):NULL;
    if(frame&&a->web_fw>0&&a->web_fh>0){
        /* The frame is packed in device pixels. The viewport above only
         * describes its size in CSS pixels. */
        int width=nx(desktop_file_output_width),height=nx(desktop_file_output_height);
        int x0=nx(exit.x),y0=nx(exit.y),w=nx(exit.w),h=nx(exit.h);
        for(int y=0;y<h;y++){
            int y_source=MIN(a->web_fh-1,(int)((int64_t)(y+y0)*a->web_fh/height));
            const uint32_t *source=frame+(size_t)y_source*a->web_fw;
            uint32_t *target=a->pixels+(size_t)(y+y0)*NW+x0;
            for(int x=0;x<w;x++){
                int x_source=MIN(a->web_fw-1,(int)((int64_t)(x+x0)*a->web_fw/width));
                target[x]=source[x_source];
            }
        }
    }else rectangle(a,exit,BG);
    desktop_settings_tile(a,exit,A_BACK,14,3);
    int inset=(MOBILE_CONTROL_LP-MOBILE_ICON_LP)/2;
    icon(a,ICON_BACK,exit.x+inset,exit.y+inset,MOBILE_ICON_LP,ORANGE);
    mobile_browser_register(a,exit,A_BACK,true,tr("Exit full screen"));
    a->web_frame_changed=false;
}

static void render_mobile_browser(App *a){
    MobileBrowserLayout page=mobile_browser_layout(a);
    char clock[64],date[64];
    clock_text(a,clock,sizeof(clock),date,sizeof(date));
    if(page.header.y>=MOBILE_HOME_STATUS_HEIGHT)mobile_home_status(a,clock);
    if(a->web_grid)mobile_browser_grid(a,page);
    else{
        mobile_browser_toolbar(a,page);
        if(web_ntp(a))mobile_browser_start(a,page.body);
        else if(a->web_menu||mobile_browser_notice_active(a)){
            const uint32_t *frame=web_current_frame(a);
            Rect box=page.body;
            if(frame&&a->web_visible&&a->web_fw>0&&a->web_fh>0){
                Rect dst={nx(box.x),nx(box.y),nx(box.w),nx(box.h)};
                web_copy_picture(a->pixels,NW,NH,frame,a->web_fw,a->web_fh,dst,false);
            }
        }else if(!mobile_browser_live_frame(a)){
            if(a->web_fd<0&&a->web_note[0])mobile_browser_unavailable(a,page.body);
            else mobile_home_label(a,page.body,MOBILE_FONT_BODY,1,MUTED,tr(a->web_note[0]?a->web_note:"Loading page"),true);
        }
        if(a->web_menu)mobile_browser_menu(a,page.menu);
        else mobile_browser_notice(a,page.body);
        if(page.keyboard.h){
            a->kb_drawn=true;
            mobile_draw_keyboard(a,page.keyboard,page.key_height);
        }
    }
    mobile_browser_nav(a);
}
#endif

/* SPDX-License-Identifier: MIT */
#ifndef MAINLINE_MOBILE_BROWSER_LEAVES_H
#define MAINLINE_MOBILE_BROWSER_LEAVES_H

enum {
    MOBILE_BROWSER_LEAF_TOP=MOBILE_HOME_STATUS_HEIGHT+MOBILE_CONTROL_LP+MOBILE_GRID_GAP_LP,
    MOBILE_BROWSER_DOWNLOAD_ROW=70,
    MOBILE_BROWSER_DOWNLOAD_DAY=31,
    MOBILE_BROWSER_DOWNLOAD_GAP=9,
    MOBILE_BROWSER_DOWNLOAD_ACTIONS=118,
};

static bool mobile_browser_show_download_actions;

static void mobile_browser_reveal_download(App *a){
    if(mobile_browser_leaf_fixed(a)&&a->web_page==1&&a->web_file_sheet>=0)
        mobile_browser_show_download_actions=true;
}

static Rect mobile_browser_leaf_viewport(const App *a){
    int pad=MOBILE_PAGE_MARGIN_LP;
    int bottom=mobile_home_height()-(a->nav_mode==NAV_BUTTONS?MOBILE_CONTROL_LP+6:22);
    return (Rect){pad,MOBILE_BROWSER_LEAF_TOP,mobile_home_width()-2*pad,MAX(0,bottom-MOBILE_BROWSER_LEAF_TOP)};
}

static void mobile_browser_leaf_header(App *a,const char *label,bool downloads){
    int pad=MOBILE_PAGE_MARGIN_LP,key=MOBILE_CONTROL_LP;
    Rect head={pad,MOBILE_HOME_STATUS_HEIGHT,mobile_home_width()-2*pad,key};
    char clock[64],date[64];
    clock_text(a,clock,sizeof(clock),date,sizeof(date));
    mobile_home_status(a,clock);
    mobile_browser_plate(a,head,MOBILE_BROWSER_RADIUS);
    mobile_browser_key(a,(Rect){head.x,head.y,key,key},A_WEB_PAGE_BACK,ICON_BACK,tr("Back"),true);
    int trailing=0;
    if(downloads){
        int preferred=144;
        int measured=desktop_layout(label,MOBILE_HOME_TITLE_FONT,-1,1,nx(30),false)->measured;
        trailing=measured<=nx(head.w-key-preferred-16)?preferred:key;
    }
    mobile_home_label(a,(Rect){head.x+key+8,head.y,head.w-key-trailing-16,key},
                      MOBILE_HOME_TITLE_FONT,1,TEXT,label,false);
    if(downloads){
        Rect open={head.x+head.w-trailing,head.y,trailing,key};
        desktop_settings_tile(a,open,A_WEB_OPEN_FILES,14,1);
        icon(a,A_FILES,open.x+(trailing==key?12:10),open.y+12,MOBILE_ICON_LP,ORANGE);
        if(trailing>key)mobile_home_label(a,(Rect){open.x+40,open.y,open.w-47,key},
                                          MOBILE_FONT_SECONDARY,2,TEXT,tr("Open in Files"),false);
        register_labeled_button(a,open,A_WEB_OPEN_FILES,true,0,tr("Open in Files"));
    }
}

static void mobile_download_date(const App *a,int64_t stamp,char *label,size_t capacity){
    struct tm today,date;
    recovery_time(a,time(NULL),&today);
    recovery_time(a,(time_t)stamp,&date);
    if(today.tm_year==date.tm_year&&today.tm_yday==date.tm_yday)copy(label,capacity,tr("Today"));
    else strftime(label,capacity,"%d.%m.%Y",&date);
}

static int mobile_download_icon(const char *name){
    bool video=false;
    if(picture_file_name(name))return ICON_IMAGE;
    if(media_name(name,&video))return video?ICON_VIDEO:ICON_MUSIC;
    if(tar_archive_name(name))return ICON_LAYERS;
    return ICON_DOCUMENT;
}

static void mobile_download_label(App *a,Rect row,const struct WebFile *file,int title_width){
    icon(a,mobile_download_icon(file->name),row.x+13,row.y+(row.h-MOBILE_ICON_LP)/2,MOBILE_ICON_LP,ORANGE);
    mobile_home_label(a,(Rect){row.x+49,row.y+7,title_width-56,30},MOBILE_FONT_BODY,1,TEXT,file->name,false);
    char size[24],detail[100];
    human_bytes(file->size,size,sizeof(size));
    snprintf(detail,sizeof(detail),"%s · %s",size,tr("Completed"));
    mobile_home_label(a,(Rect){row.x+49,row.y+37,title_width-56,23},MOBILE_FONT_SECONDARY,1,MUTED,detail,false);
}

static void mobile_download_button(App *a,Rect row,int action,int glyph,const char *label,int tone){
    desktop_settings_tile(a,row,action,14,tone);
    icon(a,glyph,row.x+10,row.y+(row.h-MOBILE_ICON_LP)/2,MOBILE_ICON_LP,ORANGE);
    mobile_home_label(a,(Rect){row.x+42,row.y,row.w-51,row.h},MOBILE_FONT_BODY,2,TEXT,label,false);
    mobile_browser_register(a,row,action,true,label);
}

static void mobile_download_actions(App *a,Rect sheet,const struct WebFile *file){
    int key=MOBILE_CONTROL_LP,gap=8;
    mobile_browser_plate(a,sheet,18);
    Rect head={sheet.x,sheet.y,sheet.w,57};
    mobile_download_label(a,head,file,head.w-key-8);
    mobile_browser_key(a,(Rect){head.x+head.w-key-5,head.y+5,key,key},A_WEB_FILE_CLOSE,ICON_CLOSE,tr("Close"),true);
    Rect open={sheet.x+8,sheet.y+62,(sheet.w-gap-16)/2,key};
    Rect show={open.x+open.w+gap,open.y,sheet.x+sheet.w-open.x-open.w-gap-8,key};
    mobile_download_button(a,open,A_WEB_FILE_OPEN,ICON_DOCUMENT,tr("Open it"),0);
    mobile_download_button(a,show,A_WEB_FILE_SHOW,A_FILES,tr("Show in Files"),1);
}

static void mobile_download_progress(App *a,Rect row){
    desktop_settings_tile(a,row,0,16,2);
    icon(a,ICON_DOWNLOAD,row.x+13,row.y+(row.h-MOBILE_ICON_LP)/2,MOBILE_ICON_LP,ORANGE);
    int width=row.w-62;
    mobile_home_label(a,(Rect){row.x+49,row.y+7,width,row.h/2},MOBILE_FONT_BODY,1,TEXT,tr("Downloading…"),false);
    if(a->web_download<0)return;
    int progress=CLAMP(a->web_download,0,100);
    char percent[20];
    snprintf(percent,sizeof(percent),"%d%%",progress);
    mobile_home_label(a,(Rect){row.x+row.w-60,row.y+7,49,row.h/2},MOBILE_FONT_SECONDARY,1,MUTED,percent,true);
    Rect track={row.x+49,row.y+row.h-19,width,6};
    flat_fill(a,track,3,LINE);
    track.w=track.w*progress/100;
    if(track.w>0)flat_fill(a,track,3,ORANGE);
}

static int mobile_download_list(App *a,Rect view,bool paint,int *actions_top){
    int y=0;
    if(a->web_download>=-1){
        if(paint&&a->page_scroll<MOBILE_BROWSER_DOWNLOAD_ROW)
            mobile_download_progress(a,(Rect){view.x,view.y-(int)a->page_scroll,view.w,MOBILE_BROWSER_DOWNLOAD_ROW});
        y+=MOBILE_BROWSER_DOWNLOAD_ROW+MOBILE_BROWSER_DOWNLOAD_GAP;
    }
    char previous[64]="";
    static const int tones[]={0,1,2,3};
    for(int n=0;n<a->web_file_count;n++){
        const struct WebFile *file=&a->web_files[n];
        char day[64];
        mobile_download_date(a,file->mtime,day,sizeof(day));
        if(strcmp(day,previous)){
            if(paint)mobile_home_label(a,(Rect){view.x+4,view.y+y-(int)a->page_scroll,view.w-8,MOBILE_BROWSER_DOWNLOAD_DAY},
                                       MOBILE_FONT_SECONDARY,1,MUTED,day,false);
            copy(previous,sizeof(previous),day);
            y+=MOBILE_BROWSER_DOWNLOAD_DAY;
        }
        Rect row={view.x,view.y+y-(int)a->page_scroll,view.w,MOBILE_BROWSER_DOWNLOAD_ROW};
        bool visible=row.y<view.y+view.h&&row.y+row.h>view.y;
        if(paint&&visible){
            desktop_settings_tile(a,row,A_WEB_FILE+n,17,tones[n%4]);
            mobile_download_label(a,row,file,row.w);
            mobile_browser_register(a,row,A_WEB_FILE+n,true,file->name);
        }
        y+=row.h+MOBILE_BROWSER_DOWNLOAD_GAP;
        if(a->web_file_sheet==n){
            if(actions_top)*actions_top=y;
            Rect sheet={view.x,view.y+y-(int)a->page_scroll,view.w,MOBILE_BROWSER_DOWNLOAD_ACTIONS};
            if(paint&&sheet.y<view.y+view.h&&sheet.y+sheet.h>view.y)mobile_download_actions(a,sheet,file);
            y+=sheet.h+MOBILE_BROWSER_DOWNLOAD_GAP;
        }
    }
    return y;
}

static void mobile_browser_downloads(App *a){
    mobile_browser_leaf_header(a,tr("Downloads"),true);
    Rect view=mobile_browser_leaf_viewport(a);
    int actions=-1;
    a->page_content=mobile_download_list(a,view,false,&actions);
    if(mobile_browser_show_download_actions&&actions>=0){
        int reveal=MAX(0,actions+MOBILE_BROWSER_DOWNLOAD_ACTIONS-view.h);
        a->page_scroll=CLAMP(a->page_scroll,MIN(reveal,actions),actions);
    }
    mobile_browser_show_download_actions=false;
    a->page_scroll=CLAMP(a->page_scroll,0,page_max_scroll(a));
    a->clip_active=true;a->clip=view;
    if(!a->page_content)
        mobile_home_label(a,(Rect){view.x+10,view.y+12,view.w-20,48},MOBILE_FONT_BODY,2,MUTED,tr("No downloads yet"),false);
    else mobile_download_list(a,view,true,NULL);
    a->clip_active=false;
    scroll_indicator(a,(Rect){view.x+view.w-3,view.y,3,view.h},a->page_scroll,a->page_content,ORANGE);
}

static void mobile_browser_settings_row(App *a,Rect row,int action,int glyph,int tone,const char *title,const char *detail){
    desktop_settings_tile(a,row,action,17,tone);
    icon(a,glyph,row.x+14,row.y+(row.h-MOBILE_ICON_LP)/2,MOBILE_ICON_LP,ORANGE);
    icon(a,ICON_CHEVRON,row.x+row.w-29,row.y+(row.h-17)/2,17,MUTED);
    mobile_home_label(a,(Rect){row.x+52,row.y+5,row.w-87,31},MOBILE_FONT_BODY,1,TEXT,title,false);
    mobile_home_label(a,(Rect){row.x+52,row.y+35,row.w-87,29},MOBILE_FONT_SECONDARY,2,MUTED,detail,false);
    mobile_browser_register(a,row,action,true,title);
}

static void mobile_browser_settings(App *a){
    mobile_browser_leaf_header(a,tr("Browser settings"),false);
    Rect view=mobile_browser_leaf_viewport(a);
    bool side=view.w>=430;
    bool cleared=a->now<a->web_snack_until&&!strcmp(a->web_note,"Browsing data cleared");
    int y=view.y+8,width=view.w,x=view.x;
    a->page_content=(side?0:112)+160+(cleared?48:0);
    a->page_scroll=CLAMP(a->page_scroll,0,page_max_scroll(a));
    y-=(int)a->page_scroll;
    Rect hero={side?x:x+(width-96)/2,y,96,96};
    if(side){x+=112;width-=112;}
    else y+=112;
    a->clip_active=true;a->clip=view;
    desktop_settings_tile(a,hero,0,22,3);
    icon(a,ICON_BROWSER,hero.x+23,hero.y+23,50,ORANGE);
    mobile_browser_settings_row(a,(Rect){x,y,width,72},A_WEB_CLEAR_DATA,ICON_TRASH,0,
                                tr("Clear browsing data"),tr("Cookies and other site data"));
    y+=80;
    mobile_browser_settings_row(a,(Rect){x,y,width,72},A_WEB_DOWNLOADS,ICON_DOWNLOAD,1,
                                tr("Open downloads"),tr("View downloaded files"));
    if(cleared)mobile_home_label(a,(Rect){x+8,y+80,width-16,40},MOBILE_FONT_SECONDARY,1,ORANGE,
                                tr("Browsing data cleared"),false);
    a->clip_active=false;
    scroll_indicator(a,(Rect){view.x+view.w-3,view.y,3,view.h},a->page_scroll,a->page_content,ORANGE);
}

static void render_mobile_browser_leaf(App *a){
    if(a->web_page==1)mobile_browser_downloads(a);
    else mobile_browser_settings(a);
    mobile_browser_nav(a);
}
#endif

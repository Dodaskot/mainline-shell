/* SPDX-License-Identifier: MIT */
#ifndef MAINLINE_MOBILE_TEXT_DIALOG_H
#define MAINLINE_MOBILE_TEXT_DIALOG_H

static bool mobile_text_dialog_keyboard = true;
static int mobile_wifi_prompt_status_height(void);

static bool mobile_wifi_prompt(const App *a){
    return a->screen==FILE_PROMPT&&(a->fs_prompt_kind==J_WIFI_SSID||a->fs_prompt_kind==J_WIFI_PASS);
}

static void mobile_text_dialog_open(int kind){
    if(kind==A_FS_SAVE_AS||kind==D_FILE_PATH||kind==J_WIFI_SSID||kind==J_WIFI_PASS)
        mobile_text_dialog_keyboard=true;
}

static bool mobile_text_write_error(const App *a){
    if(a->screen!=RESULT||a->successful)return false;
    if(a->result_return==FILE_PROMPT)return a->fs_prompt_kind==A_FS_SAVE_AS;
    return a->result_return==FILE_EDIT&&(a->fs_request.kind==J_FS_WRITE||
                                        (a->fs_request.save_as&&a->fs_request.kind==J_FS_READ));
}

static bool mobile_text_dialog_fixed(const App *a){
    bool prompt=a->screen==FILE_PROMPT&&(a->fs_prompt_kind==A_FS_SAVE_AS||a->fs_prompt_kind==D_FILE_PATH);
    bool review=a->screen==FILE_CONFIRM&&a->fs_pending.kind==J_FS_WRITE&&
                (a->fs_pending.save_as||a->fs_confirm_from==FILE_EDIT);
    return (prompt||review||mobile_text_write_error(a)||mobile_wifi_prompt(a))&&desktop_mobile_session&&desktop_mode&&!desktop_window_page&&
        !a->locked&&!a->qs.visible&&!a->mu.output_sheet&&!a->bt.pairing_kind&&
        !pip_shown(a)&&!task_shown(a)&&!w7_on()&&
        desktop_file_output_width>=320&&desktop_file_output_height>=320;
}

static bool mobile_text_dialog_input(const App *a){
    return a->screen==FILE_PROMPT&&mobile_text_dialog_fixed(a);
}

static bool mobile_text_dialog_key(App *a,unsigned int key,bool down){
    if(!mobile_text_dialog_input(a)||(key!=KEY_HOME&&key!=KEY_END&&key!=KEY_DELETE))return false;
    if(down){
        size_t length=strlen(a->fs_prompt);
        if(key==KEY_HOME||key==KEY_END)a->prompt_cursor=key==KEY_HOME?0:length;
        else if(a->prompt_cursor<length){
            char *at=a->fs_prompt+a->prompt_cursor;
            const char *next=at;
            (void)utf8_next(&next);
            memmove(at,next,length-(size_t)(next-a->fs_prompt)+1);
        }
        a->dirty=true;
    }
    return true;
}

static bool mobile_text_dialog_action(App *a,int id){
    if(!mobile_text_dialog_input(a))return false;
    if(id==A_SECRET_SHOW&&mobile_wifi_prompt(a)&&a->fs_prompt_kind==J_WIFI_PASS){
        a->secret_show=!a->secret_show;a->dirty=true;return true;
    }
    if(id==A_KB_ENTER){
        if(mobile_wifi_prompt(a))return false;
        if(ui_free(a)&&a->fs_prompt[0])tap_action(a,A_FS_PROMPT_NEXT);
        return true;
    }
    if(id!=D_TEXT_KEYBOARD)return false;
    mobile_text_dialog_keyboard=!mobile_text_dialog_keyboard;
    a->dirty=true;
    return true;
}

static int mobile_text_dialog_bottom(const App *a){
    return mobile_home_height()-(a->nav_mode==NAV_BUTTONS?MOBILE_CONTROL_LP+6:24);
}

typedef struct {
    Rect panel, field, target, buttons, keyboard;
    int key_height;
    bool show_status, show_title, show_source;
} MobileTextPrompt;

static MobileTextPrompt mobile_text_prompt_layout(const App *a){
    int w=mobile_home_width(),h=mobile_home_height(),pad=MOBILE_PAGE_MARGIN_LP,key=MOBILE_CONTROL_LP;
    int bottom=mobile_text_dialog_bottom(a),gap=8;
    bool save_as=a->fs_prompt_kind==A_FS_SAVE_AS;
    bool keyboard=mobile_text_dialog_keyboard,side=keyboard&&w>=500&&w>h;
    bool compact=keyboard&&!side&&h<480;
    int top=compact?5:MOBILE_HOME_STATUS_HEIGHT+4,available=bottom-top;
    int key_width=side?MIN(350,(w-2*pad)/2):w-2*pad;
    int panel_w=side?w-2*pad-key_width-gap:MIN(520,w-2*pad);
    int panel_h=save_as?272:176;
    MobileTextPrompt out={.show_status=!compact,.show_title=true,.show_source=save_as};
    if(keyboard){
        out.key_height=side?MIN(MOBILE_KEY_ROW,(available-key-8)/4-MOBILE_KEY_GAP):
                            CLAMP((available-panel_h-gap-key-8)/4-MOBILE_KEY_GAP,24,MOBILE_KEY_ROW);
        int key_h=4*(out.key_height+MOBILE_KEY_GAP)+key+8;
        out.keyboard=(Rect){side?w-pad-key_width:pad,bottom-key_h,key_width,key_h};
        if(!side)available=out.keyboard.y-gap-top;
    }
    if(available<panel_h&&save_as){panel_h-=36;out.show_source=false;}
    if(available<panel_h)panel_h=available;
    int x=side?pad:(w-panel_w)/2,y=top+MAX(0,(available-panel_h)/2);
    out.panel=(Rect){x,y,panel_w,panel_h};
    out.show_title=panel_h>=113;
    out.field=(Rect){x+12,y+(out.show_source?99:out.show_title?62:6),panel_w-(out.show_title?24:key+20),key};
    out.buttons=(Rect){x+12,y+panel_h-60,panel_w-24,key};
    if(save_as&&panel_h>=out.field.y-y+2*key+14)
        out.target=(Rect){x+12,out.field.y+key+6,panel_w-24,key};
    /* Near-square outputs keep the editor and keyboard usable together.
       Enter is also Review, and hiding the keyboard reveals every action. */
    if(out.buttons.y<MAX(out.target.y+out.target.h,out.field.y+out.field.h)+4)out.buttons.h=0;
    return out;
}

static int mobile_text_dialog_status_height(const App *a){
    if(mobile_wifi_prompt(a))return mobile_wifi_prompt_status_height();
    return !mobile_text_dialog_input(a)||mobile_text_prompt_layout(a).show_status?MOBILE_HOME_STATUS_HEIGHT:0;
}

static DesktopText *mobile_text_prompt_path(const App *a,Rect field,int *origin,int *caret){
    DesktopText *text=desktop_single_line(a->fs_prompt,MOBILE_FONT_BODY,-1);
    *caret=desktop_browser_address_cursor(text,MIN(strlen(a->fs_prompt),a->prompt_cursor));
    *origin=nx(field.x+12)-MAX(0,*caret-nx(field.w-24)+2);
    return text;
}

static void mobile_text_prompt_caret_at(App *a){
    Rect field=mobile_text_prompt_layout(a).field;
    if(!inside(field,a->pointer_x,a->pointer_y))return;
    int origin,caret,index=0,trailing=0;
    DesktopText *layout=mobile_text_prompt_path(a,field,&origin,&caret);
    pango_layout_xy_to_index(layout->layout,(nx(a->pointer_x)-origin)*PANGO_SCALE,0,&index,&trailing);
    if(index>=0&&(size_t)index<=strlen(a->fs_prompt))
        a->prompt_cursor=(size_t)(g_utf8_offset_to_pointer(a->fs_prompt+index,trailing)-a->fs_prompt);
    a->dirty=true;
}

static void mobile_text_dialog_ink(cairo_t *cr){
    cairo_set_source_rgb(cr,((TEXT>>16)&255u)/255.,((TEXT>>8)&255u)/255.,(TEXT&255u)/255.);
}

static void mobile_text_prompt_entry(App *a,Rect field,const char *label){
    desktop_settings_tile(a,field,A_FS_CARET,14,-1);
    tile_outline(a,field,14,2,ORANGE,190);
    fx_flush(a);
    int origin,caret,height;
    DesktopText *layout=mobile_text_prompt_path(a,field,&origin,&caret);
    pango_layout_get_pixel_size(layout->layout,NULL,&height);
    cairo_surface_t *surface=cairo_image_surface_create_for_data((unsigned char *)a->pixels,CAIRO_FORMAT_RGB24,NW,NH,NW*4);
    cairo_t *cr=cairo_create(surface);
    cairo_rectangle(cr,nx(field.x+10),nx(field.y+4),nx(field.w-20),nx(field.h-8));
    cairo_clip(cr);
    mobile_text_dialog_ink(cr);
    cairo_move_to(cr,origin,nx(field.y)+(nx(field.h)-height)/2.);
    pango_cairo_show_layout(cr,layout->layout);
    cairo_set_line_width(cr,1.5);
    cairo_move_to(cr,origin+caret+.5,nx(field.y+12));
    cairo_line_to(cr,origin+caret+.5,nx(field.y+field.h-12));
    cairo_stroke(cr);
    cairo_destroy(cr);
    cairo_surface_flush(surface);
    cairo_surface_destroy(surface);
    register_labeled_button(a,field,A_FS_CARET,ui_free(a),0,tr(label));
}

static void mobile_text_dialog_pair(App *a,Rect row,int action,const char *label,bool enabled,int hold){
    int gap=8,left=(row.w-gap)*2/5;
    Rect cancel={row.x,row.y,left,row.h},apply={row.x+left+gap,row.y,row.w-left-gap,row.h};
    mobile_files_action_button(a,cancel,A_BACK,0,tr("Cancel"),ui_free(a),-1);
    desktop_settings_tile(a,apply,action,14,3);
    mobile_home_label(a,(Rect){apply.x+6,apply.y,apply.w-12,apply.h},MOBILE_FONT_BODY,2,enabled?TEXT:MUTED,tr(label),true);
    register_labeled_button(a,apply,action,enabled,hold,tr(label));
}

#include "mobile_wifi_prompt.h"

static void render_mobile_text_prompt(App *a){
    if(mobile_wifi_prompt(a)){render_mobile_wifi_prompt(a);return;}
    MobileTextPrompt layout=mobile_text_prompt_layout(a);
    Rect panel=layout.panel,field=layout.field;
    int touch=MOBILE_CONTROL_LP;
    bool save_as=a->fs_prompt_kind==A_FS_SAVE_AS;
    if(layout.show_status){char clock[64],date[64];clock_text(a,clock,sizeof(clock),date,sizeof(date));mobile_home_status(a,clock);}
    mobile_text_surface(a,panel,20);
    if(layout.show_title){
        icon(a,save_as?ICON_DOCUMENT:A_FILES,panel.x+14,panel.y+12,MOBILE_ICON_LP,ORANGE);
        mobile_home_label(a,(Rect){panel.x+49,panel.y,panel.w-touch-62,touch},MOBILE_HOME_TITLE_FONT,1,TEXT,
                          tr(save_as?"Save as":"Folder path"),false);
    }
    mobile_home_button(a,(Rect){panel.x+panel.w-touch-6,panel.y+(layout.show_title?4:6),touch,touch},
                       D_TEXT_KEYBOARD,ICON_KEYBOARD,tr("Keyboard"),true);
    if(layout.show_source)
        mobile_home_label(a,(Rect){field.x,panel.y+48,field.w,24},MOBILE_FONT_SECONDARY,1,MUTED,a->fs_file,false);
    const char *path_label=save_as?"NEW PATH":"Folder path";
    if(layout.show_title)
        mobile_home_label(a,(Rect){field.x+2,field.y-25,field.w-4,23},MOBILE_FONT_SECONDARY,1,MUTED,tr(path_label),false);
    mobile_text_prompt_entry(a,field,path_label);
    if(layout.target.h){
        int index=a->fs_destination_index;
        FileVolume *volume=index>=0&&index<a->volume_count?&a->volumes[index]:NULL;
        char label[240];
        snprintf(label,sizeof(label),tr("To: %.170s"),volume?(volume->label[0]?volume->label:volume->id):tr("No writable volume"));
        mobile_files_action_button(a,layout.target,A_FS_DEST_NEXT,A_FILES,label,ui_free(a)&&volume,-1);
    }
    if(layout.buttons.h)mobile_text_dialog_pair(a,layout.buttons,A_FS_PROMPT_NEXT,save_as?"Review":"Open folder",
                                               ui_free(a)&&a->fs_prompt[0]&&(!save_as||a->fs_destination_index>=0),0);
    if(layout.keyboard.h){a->kb_drawn=true;mobile_draw_keyboard(a,layout.keyboard,layout.key_height);}
    mobile_text_navigation(a);
}

typedef struct {
    Rect panel, path, buttons;
    PangoLayout *text;
    int rows;
    unsigned pages;
} MobileWriteReview;

static MobileWriteReview mobile_text_review_layout(const App *a){
    int w=MIN(560,mobile_home_width()-2*MOBILE_PAGE_MARGIN_LP);
    int available=mobile_text_dialog_bottom(a)-MOBILE_HOME_STATUS_HEIGHT-8;
    int capacity=CLAMP((available-194)/20,1,8);
    PangoLayout *text=desktop_literal_path_layout(a->fs_pending.path,MOBILE_FONT_BODY,w-46);
    int lines=pango_layout_get_line_count(text);
    int rows=CLAMP(lines,1,capacity),h=194+rows*20;
    int x=(mobile_home_width()-w)/2,y=MOBILE_HOME_STATUS_HEIGHT+MAX(4,(available-h)/2);
    return (MobileWriteReview){.panel={x,y,w,h},.path={x+12,y+86,w-24,rows*20+10},
                               .buttons={x+12,y+h-60,w-24,MOBILE_CONTROL_LP},.text=text,
                               .rows=rows,.pages=MAX(1,(lines+rows-1)/rows)};
}

static unsigned int mobile_text_review_pages(const App *a){
    MobileWriteReview review=mobile_text_review_layout(a);
    g_object_unref(review.text);
    return review.pages;
}

static void mobile_text_review_draw_path(App *a,MobileWriteReview review){
    Rect box=review.path;
    desktop_settings_tile(a,box,0,13,-1);
    fx_flush(a);
    cairo_surface_t *surface=cairo_image_surface_create_for_data((unsigned char *)a->pixels,CAIRO_FORMAT_RGB24,NW,NH,NW*4);
    cairo_t *cr=cairo_create(surface);
    cairo_rectangle(cr,nx(box.x+9),nx(box.y+2),nx(box.w-18),nx(box.h-4));
    cairo_clip(cr);
    mobile_text_dialog_ink(cr);
    unsigned int start=a->fs_confirm_page*review.rows;
    for(int row=0;row<review.rows;row++){
        PangoLayoutLine *line=pango_layout_get_line_readonly(review.text,(int)start+row);
        if(!line)break;
        cairo_move_to(cr,nx(box.x+11),nx(box.y+21+row*20));
        pango_cairo_show_layout_line(cr,line);
    }
    cairo_destroy(cr);
    cairo_surface_flush(surface);
    cairo_surface_destroy(surface);
}

static void render_mobile_text_review(App *a){
    MobileWriteReview review=mobile_text_review_layout(a);
    Rect panel=review.panel,path=review.path;
    unsigned int pages=review.pages;
    a->fs_confirm_page=MIN(a->fs_confirm_page,pages-1);
    char clock[64],date[64];
    clock_text(a,clock,sizeof(clock),date,sizeof(date));
    mobile_home_status(a,clock);
    mobile_text_surface(a,panel,20);
    icon(a,ICON_DOCUMENT,panel.x+14,panel.y+12,MOBILE_ICON_LP,ORANGE);
    int room=panel.w-64;
    if(pages>1){
        int key=MOBILE_CONTROL_LP,x=panel.x+panel.w-2*key-10;
        room-=2*key;
        mobile_home_button(a,(Rect){x,panel.y+4,key,key},A_FS_CONFIRM_PREV,ICON_BACK,tr("Previous"),a->fs_confirm_page>0);
        mobile_home_button(a,(Rect){x+key+4,panel.y+4,key,key},A_FS_CONFIRM_NEXT,ICON_CHEVRON,tr("Next"),a->fs_confirm_page+1<pages);
    }
    mobile_home_label(a,(Rect){panel.x+49,panel.y,room,48},MOBILE_HOME_TITLE_FONT,1,TEXT,
                      tr(a->fs_pending.save_as?"Save as":"Write text"),false);
    const char *volume=a->fs_pending.volume;
    for(int n=0;n<a->volume_count;n++)
        if(!strcmp(a->volumes[n].id,a->fs_pending.volume)&&a->volumes[n].label[0]){volume=a->volumes[n].label;break;}
    char target[200];
    if(pages>1)snprintf(target,sizeof(target),"%s · %u / %u",volume,a->fs_confirm_page+1,pages);
    else snprintf(target,sizeof(target),tr("To: %.170s"),volume);
    mobile_home_label(a,(Rect){path.x+2,path.y-31,path.w-4,26},MOBILE_FONT_SECONDARY,1,MUTED,target,false);
    mobile_text_review_draw_path(a,review);
    g_object_unref(review.text);
    const char *note=a->fs_pending.create?"Create this text file. An existing file will not be overwritten.":
                      "Replace this file only if its contents still match the version you opened.";
    mobile_home_label(a,(Rect){path.x+2,path.y+path.h+1,path.w-4,36},MOBILE_FONT_SECONDARY,2,MUTED,tr(note),false);
    mobile_text_dialog_pair(a,review.buttons,A_FS_CONFIRM,"Hold to save",
                            ui_free(a)&&a->fs_confirm_page+1>=pages,2000);
    mobile_text_navigation(a);
}

static void render_mobile_text_write_error(App *a){
    int w=MIN(480,mobile_home_width()-2*MOBILE_PAGE_MARGIN_LP);
    int x=(mobile_home_width()-w)/2,available=mobile_text_dialog_bottom(a)-MOBILE_HOME_STATUS_HEIGHT;
    DesktopText *message=desktop_layout(a->message,MOBILE_FONT_BODY,w-32,5,nx(20),false);
    int h=134+20*message->lines,y=MOBILE_HOME_STATUS_HEIGHT+MAX(3,(available-h)/2);
    Rect panel={x,y,w,h};
    char clock[64],date[64];
    clock_text(a,clock,sizeof(clock),date,sizeof(date));
    mobile_home_status(a,clock);
    mobile_text_surface(a,panel,20);
    icon(a,A_SYSTEM,x+16,y+12,MOBILE_ICON_LP,RED);
    mobile_home_label(a,(Rect){x+49,y,w-65,48},MOBILE_HOME_TITLE_FONT,1,TEXT,tr("Not completed"),false);
    mobile_home_label(a,(Rect){x+16,y+48,w-32,24},MOBILE_FONT_SECONDARY,1,RED,a->status,false);
    mobile_home_label(a,(Rect){x+16,y+72,w-32,20*message->lines},MOBILE_FONT_BODY,5,TEXT,a->message,false);
    mobile_files_action_button(a,(Rect){x+16,y+h-60,w-32,MOBILE_CONTROL_LP},A_DONE,0,
                               tr(a->result_return==FILE_EDIT?"Keep editing":"Back"),true,1);
    mobile_text_navigation(a);
}
#endif

/* SPDX-License-Identifier: MIT */
#ifndef MAINLINE_MOBILE_WIFI_PROMPT_H
#define MAINLINE_MOBILE_WIFI_PROMPT_H

typedef struct {
    Rect card, name, password, actions, keyboard;
    int key_height;
    bool title, hint;
} MobileWifiPrompt;

static int mobile_wifi_prompt_status_height(void){
    return mobile_text_dialog_keyboard&&mobile_home_height()<390?0:MOBILE_HOME_STATUS_HEIGHT;
}

static MobileWifiPrompt mobile_wifi_layout(const App *a){
    int width=mobile_home_width(),height=mobile_home_height(),pad=MOBILE_PAGE_MARGIN_LP,touch=MOBILE_CONTROL_LP;
    int top=mobile_wifi_prompt_status_height()+4,bottom=mobile_text_dialog_bottom(a);
    int available=bottom-top,gap=8;
    bool keyboard=mobile_text_dialog_keyboard,side=keyboard&&width>=360&&width>height&&height<560;
    int keyboard_width=side?MIN(350,(width-2*pad-gap)/2):width-2*pad;
    int form_width=side?width-2*pad-keyboard_width-gap:MIN(560,width-2*pad);
    MobileWifiPrompt out={0};
    if(keyboard){
        int reserve=side?0:4*touch+30;
        out.key_height=CLAMP((available-reserve-touch-8)/4-MOBILE_KEY_GAP,18,MOBILE_KEY_ROW);
        int keyboard_height=4*(out.key_height+MOBILE_KEY_GAP)+touch+8;
        out.keyboard=(Rect){side?width-pad-keyboard_width:pad,bottom-keyboard_height,keyboard_width,keyboard_height};
        if(!side)available=out.keyboard.y-gap-top;
    }
    bool short_form=available<3*touch+24;
    out.title=available>=4*touch+32;
    out.hint=available>=4*touch+70;
    int hint_height=out.hint?38:0;
    int card_height=(short_form?2*touch+22:3*touch+28)+(out.title?touch+4:0)+hint_height;
    int x=side?pad:(width-form_width)/2,y=top+MAX(0,(available-card_height)/2);
    if(side)out.keyboard.y=top+MAX(0,(available-out.keyboard.h)/2);
    out.card=(Rect){x,y,form_width,card_height};
    int left=x+10,inner=form_width-20;
    y+=out.title?touch+10:6;
    if(!short_form){
        out.name=(Rect){left,y,inner,touch};
        out.password=(Rect){left,y+touch+6,inner,touch};
        y+=touch+6;
    }else if(a->fs_prompt_kind==J_WIFI_SSID)out.name=(Rect){left,y,inner,touch};
    else out.password=(Rect){left,y,inner,touch};
    out.actions=(Rect){left,y+touch+6+hint_height,inner,touch};
    return out;
}

static void mobile_wifi_value(App *a,Rect field,const char *label,const char *value,bool focused,bool password){
    char bullets[3*64+1];
    size_t cursor=focused?MIN(strlen(value),a->prompt_cursor):strlen(value);
    if(password&&!a->secret_show){
        const char *part=value;
        size_t used=0,masked_cursor=0;
        while(*part&&used+3<sizeof(bullets)){
            if((size_t)(part-value)<cursor)masked_cursor+=3;
            utf8_next(&part);
            memcpy(bullets+used,"•",3);
            used+=3;
        }
        bullets[used]=0;
        value=bullets;cursor=masked_cursor;
    }
    int title_y=field.y+3,value_y=field.y+20;
    mobile_home_label(a,(Rect){field.x+10,title_y,field.w-20,16},MOBILE_FONT_SECONDARY,1,
                      focused?ORANGE:MUTED,label,false);
    DesktopText *sample=desktop_single_line("",MOBILE_FONT_BODY,-1);
    /* Avoid putting credential text into the reusable label cache, even when
       the user explicitly reveals the password in the current form. */
    PangoLayout *layout=pango_layout_copy(sample->layout);
    pango_layout_set_text(layout,value,-1);
    PangoRectangle position;
    pango_layout_get_cursor_pos(layout,(int)cursor,&position,NULL);
    int caret=position.x/PANGO_SCALE;
    int origin=nx(field.x+10)-MAX(0,caret-nx(field.w-23));
    cairo_surface_t *surface=cairo_image_surface_create_for_data((unsigned char *)a->pixels,CAIRO_FORMAT_RGB24,NW,NH,NW*4);
    cairo_t *cr=cairo_create(surface);
    cairo_rectangle(cr,nx(field.x+9),nx(value_y),nx(field.w-19),nx(field.y+field.h-value_y-3));
    cairo_clip(cr);
    cairo_move_to(cr,origin,nx(value_y));
    mobile_text_dialog_ink(cr);
    pango_cairo_show_layout(cr,layout);
    if(focused) {
        cairo_set_line_width(cr,1.5);
        cairo_move_to(cr,origin+caret+.5,nx(value_y+2));
        cairo_line_to(cr,origin+caret+.5,nx(field.y+field.h-6));
        cairo_stroke(cr);
    }
    cairo_destroy(cr);
    cairo_surface_flush(surface);
    cairo_surface_destroy(surface);
    g_object_unref(layout);
}

static void render_mobile_wifi_prompt(App *a){
    MobileWifiPrompt prompt=mobile_wifi_layout(a);
    const int touch=MOBILE_CONTROL_LP;
    bool naming=a->fs_prompt_kind==J_WIFI_SSID;
    const char *name=naming?a->fs_prompt:a->wifi_edit_ssid;
    const char *password=naming?a->wifi_edit_password:a->fs_prompt;
    if(mobile_wifi_prompt_status_height()){
        char clock[64],date[64];
        clock_text(a,clock,sizeof(clock),date,sizeof(date));
        mobile_home_status(a,clock);
    }
    mobile_text_surface(a,prompt.card,20);
    Rect toggle={prompt.card.x+prompt.card.w-touch-7,prompt.card.y+7,touch,touch};
    if(prompt.title){
        icon(a,ICON_WIFI,prompt.card.x+12,prompt.card.y+16,MOBILE_ICON_LP,ORANGE);
        mobile_home_label(a,(Rect){prompt.card.x+43,prompt.card.y+5,prompt.card.w-touch-56,touch},
                          MOBILE_HOME_TITLE_FONT,1,TEXT,tr("Join a network"),false);
    }else{
        /* On a very short viewport, the keyboard toggle shares the name row. */
        Rect *field=prompt.name.h?&prompt.name:&prompt.password;
        toggle.y=field->y;
        field->w-=touch+4;
    }
    mobile_home_button(a,toggle,D_TEXT_KEYBOARD,ICON_KEYBOARD,tr("Keyboard"),true);
    if(prompt.name.h){
        desktop_settings_tile(a,prompt.name,A_WIFI_FIELD_SSID,14,-1);
        if(naming)tile_outline(a,prompt.name,14,2,ORANGE,190);
    }
    if(prompt.password.h){
        desktop_settings_tile(a,prompt.password,A_WIFI_FIELD_PASS,14,-1);
        if(!naming)tile_outline(a,prompt.password,14,2,ORANGE,190);
    }
    Rect secret=prompt.password,reveal={secret.x+secret.w-touch,secret.y,touch,touch};
    if(!naming)secret.w-=touch;
    fx_flush(a);
    if(prompt.name.h){
        mobile_wifi_value(a,prompt.name,tr("NETWORK NAME"),name,naming,false);
        if(!a->wifi_edit_fixed)register_labeled_button(a,prompt.name,A_WIFI_FIELD_SSID,true,0,tr("NETWORK NAME"));
    }
    if(secret.h){
        mobile_wifi_value(a,secret,tr("PASSWORD"),password,!naming,true);
        register_labeled_button(a,secret,A_WIFI_FIELD_PASS,true,0,tr("PASSWORD"));
    }
    if(!naming){
        int x=reveal.x+touch/2,y=reveal.y+touch/2;
        vector_arc(a,x,y+8,14,2,3.75f,1.92f,ORANGE);
        vector_arc(a,x,y-8,14,2,.61f,1.92f,ORANGE);
        vector_circle(a,x,y,4,2,ORANGE);
        if(!a->secret_show)vector_line(a,x-11,y+10,x+11,y-10,2,ORANGE);
        register_labeled_button(a,reveal,A_SECRET_SHOW,true,0,tr(a->secret_show?"Hide":"Show"));
    }
    const char *problem=mobile_wifi_join_problem(a);
    if(prompt.hint){
        const char *note=problem;
        if(!note&&!naming&&!a->wifi_edit_fixed)note="Leave the password empty for an open network.";
        if(note)mobile_home_label(a,(Rect){prompt.password.x+5,prompt.password.y+touch,prompt.password.w-10,38},
                                  MOBILE_FONT_SECONDARY,2,problem?RED:MUTED,tr(note),false);
    }
    Rect cancel=prompt.actions,confirm=prompt.actions;
    cancel.w=(cancel.w-8)*2/5;
    confirm.x+=cancel.w+8;confirm.w-=cancel.w+8;
    mobile_files_action_button(a,cancel,A_BACK,0,tr("Cancel"),ui_free(a),0);
    mobile_files_action_button(a,confirm,A_FS_PROMPT_NEXT,0,tr(naming?"Next":"Connect"),ui_free(a)&&!problem,1);
    if(prompt.keyboard.h){a->kb_drawn=true;mobile_draw_keyboard(a,prompt.keyboard,prompt.key_height);}
    mobile_text_navigation(a);
}
#endif

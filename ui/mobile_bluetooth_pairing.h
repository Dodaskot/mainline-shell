/* SPDX-License-Identifier: MIT */
#ifndef MAINLINE_MOBILE_BLUETOOTH_PAIRING_H
#define MAINLINE_MOBILE_BLUETOOTH_PAIRING_H

static bool mobile_bt_keyboard(const App *a){
    return a->bt.pairing_kind==2;
}

static bool mobile_bt_pairing_fixed(const App *a){
    return desktop_mobile_session&&desktop_mode&&!desktop_window_page&&a->screen==BT_PAGE&&
           a->bt.pairing_kind&&!a->locked&&!a->qs.visible&&!a->soft_blanked&&
           desktop_file_output_width>=320&&desktop_file_output_height>=320;
}

static const char *mobile_bt_pairing_title(const App *a){
    return mobile_bt_keyboard(a)?"Connect the keyboard?":"Pair this device?";
}

static const char *mobile_bt_pairing_instruction(const App *a){
    if(mobile_bt_keyboard(a))return "Type this code on the keyboard and press Enter";
    return a->bt.pairing_kind==3?"Allow this device to pair?":"Check that the device shows the same code";
}

static void mobile_bt_pairing_code(const App *a,char *code,size_t size){
    const char *raw=a->bt.pairing_passkey;
    if(strlen(raw)==6&&strspn(raw,"0123456789")==6)snprintf(code,size,"%.3s %.3s",raw,raw+3);
    else copy(code,size,raw);
}

static void render_mobile_bt_pairing(App *a){
    const int width=mobile_home_width(),height=mobile_home_height(),touch=MOBILE_CONTROL_LP;
    const int pad=MOBILE_PAGE_MARGIN_LP,gap=8,code_height=56,label_step=20;
    bool keyboard=mobile_bt_keyboard(a),show_code=a->bt.pairing_kind!=3&&a->bt.pairing_passkey[0];
    int card_width=MIN(480,width-2*pad),inner=card_width-2*pad;
    DesktopText *heading=desktop_layout(tr(mobile_bt_pairing_title(a)),MOBILE_FONT_BODY,inner-52,2,nx(label_step),false);
    DesktopText *instructions=desktop_layout(tr(mobile_bt_pairing_instruction(a)),MOBILE_FONT_BODY,inner,3,nx(label_step),false);
    int heading_height=MAX(touch,heading->lines*label_step+6),instruction_height=instructions->lines*label_step;
    int card_height=2*pad+heading_height+24+gap+instruction_height+gap+touch+(show_code?code_height+gap:0);
    int x=(width-card_width)/2,y=MAX(pad,(height-card_height)/2);
    Rect card={x,y,card_width,card_height};
    /* Start the modal from this frame's wallpaper. Drawing the legacy list
       first would also submit its deferred pane shapes over the new dialog. */
    mobile_text_surface(a,card,20);
    Rect mark={x+pad,y+pad,touch,touch};
    desktop_settings_tile(a,mark,0,14,3);
    icon(a,keyboard?ICON_KEYBOARD_BT:ICON_BLUETOOTH,mark.x+12,mark.y+12,MOBILE_ICON_LP,ORANGE);
    desktop_paint_layout(a,nx(mark.x+52),nx(mark.y+(heading_height-heading->lines*label_step)/2),TEXT,heading);
    Rect body={x+pad,y+pad+heading_height,inner,24};
    mobile_home_label(a,body,MOBILE_FONT_SECONDARY,1,MUTED,a->bt.pairing_name,false);
    body.y+=body.h+gap;
    desktop_paint_layout(a,nx(body.x),nx(body.y),TEXT,instructions);
    body.y+=instruction_height+gap;
    if(show_code){
        char code[sizeof(a->bt.pairing_passkey)+2];
        mobile_bt_pairing_code(a,code,sizeof(code));
        body.h=code_height;
        desktop_settings_tile(a,body,0,16,4);
        mobile_home_label(a,body,MOBILE_HOME_TITLE_FONT,1,TEXT,code,true);
        body.y+=code_height+gap;
    }
    int left=(inner-gap)/2;
    Rect cancel={body.x,body.y,left,touch},confirm={body.x+left+gap,body.y,inner-left-gap,touch};
    bool pending=desktop_bt_pair_pending(a);
    mobile_files_action_button(a,cancel,A_BT_PAIR_NO,0,tr("Cancel"),!pending,3);
    if(keyboard||pending)
        mobile_home_label(a,confirm,MOBILE_FONT_BODY,1,MUTED,tr("Waiting..."),true);
    else mobile_files_action_button(a,confirm,A_BT_PAIR_YES,0,tr("Pair"),true,1);
}
#endif

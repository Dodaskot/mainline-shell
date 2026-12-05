/* SPDX-License-Identifier: MIT — user-session backends for the existing radio pages. */
#ifndef MAINLINE_DESKTOP_RADIOS_H
#define MAINLINE_DESKTOP_RADIOS_H
static struct {
    int page;
    char wlan[128], bt_adapter[128], hidden_wlan[128], selected[65], active[65], pair_token[33], answer_token[33];
} desktop_radios;

static int desktop_radio_page(const App *a){
    if(chrome_audio.visible)return 3;
    if(a->screen==BT_PAGE)return 2;
    if(a->screen==WIFI||(a->screen==FILE_PROMPT&&(a->fs_prompt_kind==J_WIFI_SSID||a->fs_prompt_kind==J_WIFI_PASS)))return 1;
    return 0;
}
static bool desktop_radio_visible(const App*a){return desktop_radio_page(a)!=0;}
static bool desktop_bt_pair_pending(const App *a){
    return desktop_mobile_session&&a->bt.pairing_kind&&desktop_radios.answer_token[0]&&
           !strcmp(desktop_radios.pair_token,desktop_radios.answer_token);
}
static void desktop_radio_tick(App *a){
    int page=desktop_radio_page(a);
    if(page!=desktop_radios.page&&controls_send(a,page==1?"radio-page wifi":page==2?"radio-page bluetooth":page==3?"radio-page audio":"radio-page home")){
        desktop_radios.page=page;controls.read_at=a->now;
        if(page!=2){
            a->bt.pairing_kind=0;a->mu.device_sheet=false;
            desktop_radios.pair_token[0]=desktop_radios.answer_token[0]=0;
        }
    }
}
static void desktop_radio_accept(App *a,const Json *j){
    int obj=json_get(j,0,"radio_page");
    if(!control_object(j,obj)){
        if(desktop_mobile_session&&controls.fd<0&&a->screen==BT_PAGE){
            a->bt.pairing_kind=0;
            desktop_radios.pair_token[0]=desktop_radios.answer_token[0]=0;
        }
        return;
    }
    if(a->pointer_down)return;
    char page[16],error[256];jstring(j,obj,"page",page,sizeof(page));jstring(j,obj,"error",error,sizeof(error));
    int rows=json_get(j,obj,"rows");
    if(!strcmp(page,"wifi")&&desktop_radio_page(a)==1){
        jstring(j,obj,"adapter",desktop_radios.wlan,sizeof(desktop_radios.wlan));
        jstring(j,obj,"address",a->wifi_address,sizeof(a->wifi_address));
        copy(a->wifi_error,sizeof(a->wifi_error),error);
        wifi_read_network_list(a,j,rows);
        desktop_radios.active[0]=0;
        for(unsigned n=0;n<a->wifi_count;n++)
            if(a->wifi_nets[n].connected)copy(desktop_radios.active,sizeof(desktop_radios.active),a->wifi_nets[n].target);
    }else if(!strcmp(page,"bluetooth")&&a->screen==BT_PAGE){
        /* An open action sheet follows the selected address across refreshes. */
        char selected[18]="";
        if(a->mu.device_sheet&&a->mu.device_index>=0&&(unsigned)a->mu.device_index<a->bt.count)
            copy(selected,sizeof(selected),a->bt.devices[a->mu.device_index].address);
        char adapter[128];jstring(j,obj,"adapter",adapter,sizeof(adapter));
        if(strcmp(adapter,desktop_radios.bt_adapter))selected[0]=0;
        copy(desktop_radios.bt_adapter,sizeof(desktop_radios.bt_adapter),adapter);
        a->mu.device_sheet=false;a->bt.count=0;a->bt.scanning=json_bool(j,json_get(j,obj,"scanning"),false);
        if(rows>=0)for(int i=rows+1;i<json_next(j,rows)&&a->bt.count<BT_DEVICES_MAX;i=json_next(j,i)){
            BtDevice *d=&a->bt.devices[a->bt.count];memset(d,0,sizeof(*d));
            jstring(j,i,"address",d->address,sizeof(d->address));jstring(j,i,"name",d->name,sizeof(d->name));
            jstring(j,i,"kind",d->kind,sizeof(d->kind));d->paired=json_bool(j,json_get(j,i,"paired"),false);
            d->connected=json_bool(j,json_get(j,i,"connected"),false);unsigned battery=json_uint(j,json_get(j,i,"battery"),101);
            d->battery=battery<=100?(int)battery:-1;
            if(!d->address[0])continue;
            if(selected[0]&&!strcmp(selected,d->address)){a->mu.device_sheet=true;a->mu.device_index=(int)a->bt.count;}
            a->bt.count++;
        }
        int prompt=json_get(j,obj,"prompt");
        int previous_kind=a->bt.pairing_kind;
        a->bt.pairing_kind=(int)json_uint(j,json_get(j,prompt,"kind"),0);
        if(desktop_mobile_session&&previous_kind!=a->bt.pairing_kind){a->focus=-1;page_changed(a);}
        jstring(j,prompt,"name",a->bt.pairing_name,sizeof(a->bt.pairing_name));
        jstring(j,prompt,"code",a->bt.pairing_passkey,sizeof(a->bt.pairing_passkey));
        jstring(j,prompt,"token",desktop_radios.pair_token,sizeof(desktop_radios.pair_token));
        char control_error[256];
        jstring(j,0,"error",control_error,sizeof(control_error));
        if(control_error[0]||strcmp(desktop_radios.answer_token,desktop_radios.pair_token))
            desktop_radios.answer_token[0]=0;
        if(!a->bt.available)copy(a->bt.reason,sizeof(a->bt.reason),"No Bluetooth adapter");
        else if(error[0])toast(a,error);
    }
}
static void radio_hex(char *output,const char *input,size_t size){
    static const char digits[]="0123456789abcdef";
    size_t i=0;
    for(;input[i]&&i*2+2<size;i++){
        unsigned ch=(unsigned char)input[i];
        output[i*2]=digits[ch>>4];output[i*2+1]=digits[ch&15];
    }
    output[i*2]=0;
}
static bool desktop_wifi_request(App *a,int kind){
    if(kind==J_WIFI_SCAN)return controls_send(a,a->wifi_on?"wlan scan":"wifi on");
    char command[512];
    if(kind==J_WIFI_CONNECT){
        char secret[sizeof(a->wifi_edit_password)*2+1],ssid[sizeof(a->wifi_edit_ssid)*2+1];
        radio_hex(secret,a->wifi_edit_password,sizeof(secret));
        if(a->wifi_edit_fixed)
            snprintf(command,sizeof(command),"wlan join %s %s",desktop_radios.selected,secret[0]?secret:"-");
        else{
            radio_hex(ssid,a->wifi_edit_ssid,sizeof(ssid));
            snprintf(command,sizeof(command),"wlan hidden %s %s %s",desktop_radios.hidden_wlan,ssid,secret[0]?secret:"-");
        }
        explicit_bzero(secret,sizeof(secret));explicit_bzero(a->wifi_edit_password,sizeof(a->wifi_edit_password));
    }else if(kind==J_WIFI_DISCONNECT||kind==J_WIFI_FORGET)
        snprintf(command,sizeof(command),"wlan %s %s",kind==J_WIFI_DISCONNECT?"disconnect":"forget",desktop_radios.active);
    else return false;
    bool ok=controls_send(a,command);explicit_bzero(command,sizeof(command));return ok;
}
static bool desktop_bt_command(App*a,const char*verb,const char*value){
    char request[256];snprintf(request,sizeof(request),"bluez %s %s %s",verb,desktop_radios.bt_adapter,value?value:"");
    return controls_send(a,request);
}

static bool desktop_bt_pair_action(App *a,int id){
    if(!a->bt.pairing_kind||!desktop_radios.pair_token[0]||desktop_bt_pair_pending(a)||
       (a->bt.pairing_kind==2&&id==A_BT_PAIR_YES))return true;
    char answer[48];
    snprintf(answer,sizeof(answer),"%s %s",desktop_radios.pair_token,id==A_BT_PAIR_YES?"yes":"no");
    if(desktop_bt_command(a,"answer",answer))
        copy(desktop_radios.answer_token,sizeof(desktop_radios.answer_token),desktop_radios.pair_token);
    a->dirty=true;
    return true;
}
static bool desktop_radio_action(App *a,int id){
    if(id==A_WIFI||id==D_NETWORK||id==A_QS_WIFI||id==A_BLUETOOTH||id==D_BLUETOOTH||id==A_QS_BT){
        bool wifi=id==A_WIFI||id==D_NETWORK||id==A_QS_WIFI;
        a->qs.visible=false;a->page_scroll=0;a->wifi_page=0;a->wifi_count=0;a->wifi_error[0]=0;a->mu.device_sheet=false;
        screen(a,wifi?WIFI:BT_PAGE);desktop_radio_tick(a);return true;
    }
    if(desktop_radio_page(a)==1){
        if(a->screen==WIFI&&id==A_BACK){screen(a,came_from(a,TOOLS));return true;}
        if(id>=A_WIFI_NET&&id<A_WIFI_NET+(int)a->wifi_count)
            copy(desktop_radios.selected,sizeof(desktop_radios.selected),a->wifi_nets[id-A_WIFI_NET].target);
        if(id==A_WIFI_HIDDEN)copy(desktop_radios.hidden_wlan,sizeof(desktop_radios.hidden_wlan),desktop_radios.wlan);
        return wifi_action(a,id);
    }
    if(a->screen!=BT_PAGE)return false;
    if(desktop_mobile_session&&a->bt.pairing_kind&&
       (id==A_BACK||id==A_BT_PAIR_NO||id==A_BT_PAIR_YES))return desktop_bt_pair_action(a,id);
    if(id==A_BACK){if(a->mu.device_sheet)a->mu.device_sheet=false;else screen(a,came_from(a,TOOLS));a->dirty=true;return true;}
    if(id==A_BT_TOGGLE){char msg[192];snprintf(msg,sizeof(msg),"bluetooth %s %s",a->bt.powered?"off":"on",desktop_radios.bt_adapter);controls_send(a,msg);return true;}
    if(id==A_BT_SCAN){desktop_bt_command(a,a->bt.scanning?"stop":"scan",NULL);return true;}
    if(id>=A_BT_DEVICE&&id<A_BT_DEVICE+(int)a->bt.count){
        a->mu.device_index=id-A_BT_DEVICE;a->mu.device_sheet=true;a->dirty=true;return true;
    }
    if(id>=A_BT_DISCONNECT&&id<A_BT_DISCONNECT+(int)a->bt.count){
        desktop_bt_command(a,"disconnect",a->bt.devices[id-A_BT_DISCONNECT].address);a->mu.device_sheet=false;return true;
    }
    if(id>=D_BT_CONNECT&&id<D_BT_CONNECT+(int)a->bt.count){
        const BtDevice *d=&a->bt.devices[id-D_BT_CONNECT];
        desktop_bt_command(a,d->paired?"connect":"pair",d->address);
        toast(a,d->paired?"Connecting...":"Pairing...");
        return true;
    }
    if(id>=D_BT_FORGET&&id<D_BT_FORGET+(int)a->bt.count){
        desktop_bt_command(a,"remove",a->bt.devices[id-D_BT_FORGET].address);
        return true;
    }
    if(id==A_BT_CONNECT||id==A_BT_FORGET){
        if(a->mu.device_sheet&&a->mu.device_index>=0&&(unsigned)a->mu.device_index<a->bt.count){
            const BtDevice*d=&a->bt.devices[a->mu.device_index];
            desktop_bt_command(a,id==A_BT_FORGET?"remove":d->paired?"connect":"pair",d->address);
        }
        a->mu.device_sheet=false;return true;
    }
    if(id==A_BT_SHEET_CLOSE){a->mu.device_sheet=false;a->dirty=true;return true;}
    if(id==A_BT_PAIR_YES||id==A_BT_PAIR_NO){
        char answer[48];snprintf(answer,sizeof(answer),"%s %s",desktop_radios.pair_token,id==A_BT_PAIR_YES?"yes":"no");
        desktop_bt_command(a,"answer",answer);a->bt.pairing_kind=0;return true;
    }
    return false;
}
/* ---- Wi-Fi and Bluetooth of the PC Settings window (references 11 and 12). Every action goes to the
 * same session services as the panel; a missing adapter is said as it is. */
static void desktop_radio_bars(App *a,int x,int y,unsigned bars,bool strong){
    for(unsigned n=0;n<4;n++){
        int h=6+(int)n*4;
        flat_fill(a,(Rect){x+(int)n*6,y+18-h,4,h},2,n<bars?(strong?ORANGE:TEXT):LINE);
    }
}

static int desktop_radio_text_width(const char *label){
    DesktopText *layout=desktop_layout(tr(label),DESKTOP_FONT_BODY,-1,1,0,false);
    return (int)lround((double)layout->measured/nx(100)*100);
}

static void desktop_radio_button_named(App *a,Rect r,int id,const char *label,const char *spoken,bool usable,
                                       bool accent,int offset){
    if(r.y+r.h>a->clip.y&&r.y<a->clip.y+a->clip.h){
        desktop_settings_tile(a,r,id,12,usable&&accent?3:-1);
        if(usable&&accent)veil(a,r,12,ORANGE,200);
        int inset=MAX(10,(r.w-desktop_radio_text_width(label))/2);
        desktop_settings_label(a,(Rect){r.x+inset,r.y,r.w-inset-6,r.h},DESKTOP_FONT_BODY,1,
                               !usable?MUTED:accent?ON_ORANGE:TEXT,tr(label));
    }
    raw_text(true);
    desktop_settings_control(a,r,id,usable,spoken,offset);
    raw_text(false);
}

static void desktop_radio_button(App *a,Rect r,int id,const char *label,bool usable,bool accent,int offset){
    if(r.y+r.h>a->clip.y&&r.y<a->clip.y+a->clip.h){
        desktop_settings_tile(a,r,id,12,usable&&accent?3:-1);
        if(usable&&accent)veil(a,r,12,ORANGE,200);
        int inset=MAX(10,(r.w-desktop_radio_text_width(label))/2);
        desktop_settings_label(a,(Rect){r.x+inset,r.y,r.w-inset-6,r.h},DESKTOP_FONT_BODY,1,
                               !usable?MUTED:accent?ON_ORANGE:TEXT,tr(label));
    }
    desktop_settings_control(a,r,id,usable,label,offset);
}

static int desktop_radio_button_width(const char *label){return MAX(96,desktop_radio_text_width(label)+32);}

/* The adapter card: the radio's name, its state in words, and its switch. */
static void desktop_radio_card(App *a,Rect card,int glyph,const char *title,const char *state,int toggle,bool on,
                               bool enabled,int offset){
    if(card.y+card.h>a->clip.y&&card.y<a->clip.y+a->clip.h){
        if(on&&enabled)desktop_settings_glow(a,card,16,0);
        desktop_settings_tile(a,card,0,16,enabled?0:-1);
        icon(a,glyph,card.x+16,card.y+(card.h-22)/2,22,enabled?ORANGE:MUTED);
        desktop_settings_label(a,(Rect){card.x+52,card.y+8,card.w-130,24},DESKTOP_FONT_BODY,1,TEXT,tr(title));
        raw_text(true);
        desktop_settings_label(a,(Rect){card.x+52,card.y+32,card.w-130,22},DESKTOP_FONT_SECONDARY,1,MUTED,state);
        raw_text(false);
        desktop_settings_switch(a,(Rect){card.x+card.w-64,card.y+(card.h-24)/2,48,24},on,enabled);
    }
    desktop_settings_control(a,card,toggle,enabled,title,offset);
}

static void desktop_wifi_fixed(App *a){
    Rect body=desktop_settings_page_begin(a,"Wi-Fi",ICON_WIFI);
    Rect view=desktop_settings_column(body,desktop_settings_page_width(a));
    const int gap=DESKTOP_GRID_GAP_LP,row_h=DSETTINGS_ROW_H,step=row_h+8;
    bool busy=wifi_busy(a),free_ui=ui_free(a)&&!busy,usable=wifi_usable(a);
    Rect previous=a->clip;bool clipped=a->clip_active;
    desktop_settings_clip(a,body);
    int origin=view.y-(int)a->page_scroll,y=origin;
    char state[192];
    if(a->wifi_connected&&a->wifi_ssid[0])snprintf(state,sizeof(state),"%s %s",tr("Connected to"),a->wifi_ssid);
    else copy(state,sizeof(state),tr(busy?wifi_busy_text(a):!usable?"No managed Wi-Fi adapter":a->wifi_on?"Not connected":"Off"));
    desktop_radio_card(a,(Rect){view.x,y,view.w,64},ICON_WIFI,"Wi-Fi",state,A_QS_WIFI,a->wifi_on,usable,0);
    y+=64+gap;
    if(a->wifi_connected){
        Rect card={view.x,y,view.w,row_h};
        if(card.y+card.h>a->clip.y&&card.y<a->clip.y+a->clip.h){
            desktop_settings_tile(a,card,0,16,2);
            desktop_radio_bars(a,card.x+16,card.y+19,wifi_joined_bars(a),true);
            raw_text(true);
            desktop_settings_label(a,(Rect){card.x+52,card.y+8,card.w-280,22},DESKTOP_FONT_BODY,1,TEXT,a->wifi_ssid);
            raw_text(false);
            char line_text[96];
            snprintf(line_text,sizeof(line_text),T("Address %s"),a->wifi_address[0]?a->wifi_address:"—");
            raw_text(true);
            desktop_settings_label(a,(Rect){card.x+52,card.y+30,card.w-280,20},DESKTOP_FONT_SECONDARY,1,MUTED,line_text);
            raw_text(false);
        }
        bool kept=false;
        for(unsigned n=0;n<a->wifi_count;n++)if(a->wifi_nets[n].connected&&a->wifi_nets[n].saved)kept=true;
        int w=desktop_radio_button_width("Disconnect"),x=card.x+card.w-12-w;
        desktop_radio_button(a,(Rect){x,card.y+8,w,DESKTOP_CONTROL_LP},A_WIFI_DISCONNECT,"Disconnect",free_ui,false,y-origin);
        if(kept){
            int fw=desktop_radio_button_width("Forget");
            desktop_radio_button(a,(Rect){x-8-fw,card.y+8,fw,DESKTOP_CONTROL_LP},A_WIFI_FORGET,"Forget",free_ui,false,y-origin);
        }
        y+=step;
    }
    desktop_settings_label(a,(Rect){view.x+4,y,view.w-200,DESKTOP_CONTROL_LP},DESKTOP_FONT_BODY,1,TEXT,tr("Available networks"));
    const char *scan=busy&&a->job.kind==J_WIFI_SCAN?"Searching…":a->wifi_on?"Search again":"Turn on";
    int sw=desktop_radio_button_width(scan);
    desktop_radio_button(a,(Rect){view.x+view.w-sw,y,sw,DESKTOP_CONTROL_LP},A_WIFI_SCAN,scan,free_ui&&usable,false,y-origin);
    y+=DESKTOP_CONTROL_LP+8;
    if(!a->wifi_count){
        const char *empty=!usable?"Wi-Fi needs a wireless adapter managed by NetworkManager.":
            busy?"Searching for networks...":a->wifi_on?"No networks found. Search again, or join a hidden network.":
            "Turn Wi-Fi on to see networks.";
        desktop_settings_label(a,(Rect){view.x+4,y,view.w-8,44},DESKTOP_FONT_SECONDARY,2,MUTED,tr(empty));
        y+=48;
    }
    for(unsigned i=0;i<a->wifi_count;i++,y+=step){
        const WifiNet *w=&a->wifi_nets[i];
        Rect row={view.x,y,view.w,row_h};
        bool can=free_ui&&w->supported&&!w->connected;
        char note[96];
        if(w->connected)copy(note,sizeof(note),tr("Connected"));
        else if(!w->supported)snprintf(note,sizeof(note),T("%s is not supported"),w->security);
        else if(w->saved)snprintf(note,sizeof(note),"%s  ·  %s",tr("Saved"),w->band);
        else snprintf(note,sizeof(note),"%s  ·  %s",w->secure?w->security:tr("Open network"),w->band);
        const char *label=w->connected?"Connected":w->saved?"Connect":w->secure?"Join":"Connect";
        int bw=desktop_radio_button_width(label);
        if(row.y+row.h>a->clip.y&&row.y<a->clip.y+a->clip.h){
            desktop_settings_tile(a,row,0,16,w->connected?2:w->supported?(int)(i%6):-1);
            desktop_radio_bars(a,row.x+16,row.y+19,w->bars,w->connected);
            raw_text(true);
            desktop_settings_label(a,(Rect){row.x+52,row.y+8,row.w-bw-100,22},DESKTOP_FONT_BODY,1,w->supported?TEXT:MUTED,w->ssid);
            raw_text(false);
            raw_text(true);
            desktop_settings_label(a,(Rect){row.x+52,row.y+30,row.w-bw-100,20},DESKTOP_FONT_SECONDARY,1,MUTED,note);
            raw_text(false);
            if(w->secure)icon(a,ICON_LOCK,row.x+row.w-bw-46,row.y+18,20,MUTED);
        }
        if(w->connected)desktop_settings_label(a,(Rect){row.x+row.w-bw-12,row.y,bw,row.h},DESKTOP_FONT_SECONDARY,1,MUTED,tr("Connected"));
        else{
            char name[192];
            snprintf(name,sizeof(name),"%s %s",tr(label),w->ssid);
            desktop_radio_button_named(a,(Rect){row.x+row.w-bw-12,row.y+8,bw,DESKTOP_CONTROL_LP},A_WIFI_NET+(int)i,label,
                                       name,can,false,y-origin);
        }
    }
    int hw=desktop_radio_button_width("Join a hidden network");
    desktop_radio_button(a,(Rect){view.x,y,MIN(view.w,hw),DESKTOP_CONTROL_LP},A_WIFI_HIDDEN,"Join a hidden network",
                         free_ui&&usable,false,y-origin);
    y+=DESKTOP_CONTROL_LP+gap;
    if(a->wifi_error[0]){
        desktop_settings_label(a,(Rect){view.x+4,y,view.w-8,44},DESKTOP_FONT_SECONDARY,2,RED,tr(a->wifi_error));
        y+=48;
    }
    a->page_content=y-origin;
    a->page_scroll=MIN(a->page_scroll,page_max_scroll(a));
    a->clip=previous;a->clip_active=clipped;
    desktop_settings_scrollbar(a,view,a->page_scroll,a->page_content);
}

static void desktop_bluetooth_fixed(App *a){
    Rect body=desktop_settings_page_begin(a,"Bluetooth",ICON_BLUETOOTH);
    Rect view=desktop_settings_column(body,desktop_settings_page_width(a));
    const int gap=DESKTOP_GRID_GAP_LP,row_h=64,step=row_h+8;
    bool ready=a->bt.known&&a->bt.available;
    Rect previous=a->clip;bool clipped=a->clip_active;
    desktop_settings_clip(a,body);
    int origin=view.y-(int)a->page_scroll,y=origin;
    const char *state=!ready?(a->bt.reason[0]?a->bt.reason:"No Bluetooth adapter"):
        !a->bt.powered?"Off":a->bt.scanning?"On  ·  searching for devices":"On";
    char shown[256];
    copy(shown,sizeof(shown),tr(state));
    desktop_radio_card(a,(Rect){view.x,y,view.w,64},ICON_BLUETOOTH,"Bluetooth",shown,A_BT_TOGGLE,ready&&a->bt.powered,ready,0);
    y+=64+gap;
    if(a->bt.pairing_kind){
        /* The device asks: a number to compare, or one to type on its keyboard. */
        Rect card={view.x,y,view.w,96};
        bool keyboard=a->bt.pairing_kind==2;
        char code[16];
        size_t len=strlen(a->bt.pairing_passkey);
        if(len==6)snprintf(code,sizeof(code),"%.3s %.3s",a->bt.pairing_passkey,a->bt.pairing_passkey+3);
        else copy(code,sizeof(code),a->bt.pairing_passkey);
        if(card.y+card.h>a->clip.y&&card.y<a->clip.y+a->clip.h){
            desktop_settings_glow(a,card,16,3);
            desktop_settings_tile(a,card,0,16,3);
            icon(a,keyboard?ICON_KEYBOARD_BT:ICON_BLUETOOTH,card.x+16,card.y+18,22,ORANGE);
            char title[160];
            snprintf(title,sizeof(title),"%s %s?",tr("Pair with"),a->bt.pairing_name[0]?a->bt.pairing_name:tr("this device"));
            raw_text(true);
            desktop_settings_label(a,(Rect){card.x+52,card.y+8,card.w-300,30},DESKTOP_FONT_TITLE,1,TEXT,title);
            raw_text(false);
            char line_text[96];
            if(code[0]&&a->bt.pairing_kind!=3)snprintf(line_text,sizeof(line_text),"%s  %s",tr(keyboard?"Type on the keyboard:":"Code:"),code);
            else copy(line_text,sizeof(line_text),tr("Allow this device to pair?"));
            raw_text(true);
            desktop_settings_label(a,(Rect){card.x+52,card.y+40,card.w-300,26},DESKTOP_FONT_BODY,1,TEXT,line_text);
            raw_text(false);
        }
        int w=120;
        Rect no={card.x+card.w-2*w-20,card.y+card.h-DESKTOP_CONTROL_LP-12,w,DESKTOP_CONTROL_LP};
        desktop_radio_button(a,no,A_BT_PAIR_NO,"Cancel",true,false,y-origin);
        no.x+=w+8;
        desktop_radio_button(a,no,A_BT_PAIR_YES,keyboard?"Waiting...":"Pair",!keyboard,true,y-origin);
        y+=card.h+gap;
    }
    if(ready&&a->bt.powered){
        desktop_settings_label(a,(Rect){view.x+4,y,view.w-200,DESKTOP_CONTROL_LP},DESKTOP_FONT_BODY,1,TEXT,tr("Devices"));
        const char *scan=a->bt.scanning?"Stop scanning":"Search for devices";
        int sw=desktop_radio_button_width(scan);
        desktop_radio_button(a,(Rect){view.x+view.w-sw,y,sw,DESKTOP_CONTROL_LP},A_BT_SCAN,scan,true,false,y-origin);
        y+=DESKTOP_CONTROL_LP+8;
        int shown_rows=0;
        /* Connected first, then paired, then the devices found nearby. */
        for(int pass=0;pass<3;pass++)for(unsigned n=0;n<a->bt.count;n++){
            const BtDevice *d=&a->bt.devices[n];
            int kind=d->connected?0:d->paired?1:2;
            if(kind!=pass)continue;
            Rect row={view.x,y,view.w,row_h};
            const char *action=kind==0?"Disconnect":kind==1?"Connect":"Pair";
            int id=kind==0?A_BT_DISCONNECT+(int)n:D_BT_CONNECT+(int)n;
            int bw=desktop_radio_button_width(action),forget=kind==1?DESKTOP_CONTROL_LP+8:0;
            char status[96];
            const char *word=kind==0?"Connected":kind==1?"Paired":"Available";
            if(d->battery>=0)snprintf(status,sizeof(status),"%s  ·  %d%%",tr(word),d->battery);
            else snprintf(status,sizeof(status),"%s  ·  %s",tr(word),tr(bt_kind_label(d)));
            if(row.y+row.h>a->clip.y&&row.y<a->clip.y+a->clip.h){
                desktop_settings_tile(a,row,0,16,kind==0?2:kind==1?1:0);
                icon(a,bt_glyph(d),row.x+16,row.y+(row.h-24)/2,24,ORANGE);
                raw_text(true);
                desktop_settings_label(a,(Rect){row.x+56,row.y+10,row.w-bw-forget-84,24},DESKTOP_FONT_BODY,1,TEXT,
                                       d->name[0]?d->name:d->address);
                raw_text(false);
                raw_text(true);
                desktop_settings_label(a,(Rect){row.x+56,row.y+34,row.w-bw-forget-84,20},DESKTOP_FONT_SECONDARY,1,MUTED,status);
                raw_text(false);
            }
            Rect key={row.x+row.w-12-bw,row.y+(row.h-DESKTOP_CONTROL_LP)/2,bw,DESKTOP_CONTROL_LP};
            char spoken[192];
            snprintf(spoken,sizeof(spoken),"%s %s",tr(action),d->name[0]?d->name:d->address);
            desktop_radio_button_named(a,key,id,action,spoken,true,kind==2,y-origin);
            if(forget){
                Rect trash={key.x-8-DESKTOP_CONTROL_LP,key.y,DESKTOP_CONTROL_LP,DESKTOP_CONTROL_LP};
                if(trash.y+trash.h>a->clip.y&&trash.y<a->clip.y+a->clip.h){
                    desktop_settings_tile(a,trash,D_BT_FORGET+(int)n,12,-1);
                    icon(a,ICON_TRASH,trash.x+10,trash.y+10,20,ORANGE);
                }
                desktop_settings_control(a,trash,D_BT_FORGET+(int)n,true,"Forget this device",y-origin);
            }
            y+=step;shown_rows++;
        }
        if(!shown_rows){
            desktop_settings_label(a,(Rect){view.x+4,y,view.w-8,44},DESKTOP_FONT_SECONDARY,2,MUTED,
                tr(a->bt.scanning?"Looking for devices. Put a device into pairing mode.":
                   "Search, and put a device into pairing mode."));
            y+=48;
        }
    }else{
        desktop_settings_label(a,(Rect){view.x+4,y,view.w-8,44},DESKTOP_FONT_SECONDARY,2,MUTED,
            tr(ready?"Turn Bluetooth on to use headphones, keyboards and mice.":
               "Bluetooth needs an adapter and the BlueZ service."));
        y+=48;
    }
    a->page_content=y-origin;
    a->page_scroll=MIN(a->page_scroll,page_max_scroll(a));
    a->clip=previous;a->clip_active=clipped;
    desktop_settings_scrollbar(a,view,a->page_scroll,a->page_content);
}
#endif

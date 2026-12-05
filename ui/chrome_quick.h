/* SPDX-License-Identifier: MIT */
static char chrome_wifi_target[128],chrome_wifi_secret[128];
static bool chrome_wifi_reveal;
static const char *chrome_update_state(void);
static void chrome_slider(const char *name,const char *command,int percent,bool enabled){
    chrome_row_named(name,name,NULL,0,4,"level",command,SHELL_WL_ROLE_SLIDER,percent,enabled);
}
static void chrome_quick_radio(App *a,bool wifi){
    Rect box=chrome_next_row(52);
    if(!chrome_row_visible(box))return;
    const char *name=wifi?"Wi-Fi":"Bluetooth",*service=wifi?"wifi":"bluetooth";
    bool on=wifi?a->wifi_on:a->bt.powered,enabled=wifi?controls.wifi_hardware:a->bt.available;
    const char *status=wifi&&a->wifi_ssid[0]?a->wifi_ssid:tr(on?(wifi?"Not connected":"On"):"Off");
    Rect link={box.x,box.y,box.w-64,box.h},toggle={box.x+box.w-60,box.y,60,box.h};
    chrome_control_tile(link,name,name,status,wifi?ICON_WIFI:ICON_BLUETOOTH,wifi?0:2,"open",service,SHELL_WL_ROLE_BUTTON,-1,true);
    chrome_control_tile(toggle,tr(on?"On":"Off"),name,NULL,0,on?2:0,"toggle",service,
                        on?SHELL_WL_ROLE_TOGGLE_ON:SHELL_WL_ROLE_TOGGLE,-1,enabled);
}
static void chrome_quick(void){
    App *a=sheet.app;
    if(a->wifi_available)chrome_quick_radio(a,true);
    if(a->bt.available)chrome_quick_radio(a,false);
    Rect tools=chrome_next_row(40);
    if(chrome_row_visible(tools)){
        int width=(tools.w-6)/2;
        chrome_control_tile((Rect){tools.x,tools.y,width,tools.h},tr("Do not disturb"),tr("Do not disturb"),NULL,NOTICE_DND,3,
                            "notice",notices.dnd?"dnd 0":"dnd 1",notices.dnd?SHELL_WL_ROLE_TOGGLE_ON:SHELL_WL_ROLE_TOGGLE,-1,notices.ready);
        chrome_control_tile((Rect){tools.x+width+6,tools.y,tools.w-width-6,tools.h},tr("Displays"),tr("Displays"),NULL,
                            ICON_MONITOR,4,"open","editor",SHELL_WL_ROLE_BUTTON,-1,true);
    }
    if(display_slider_ready(a))chrome_slider(tr("Brightness"),"brightness",display_shown_percent(a),true);
    if(a->sound_available)chrome_slider(tr("Volume"),"volume",a->sound_volume,true);
    if(a->sound_available){
        Rect row=chrome_next_row(40);
        if(chrome_row_visible(row)){
            int w=(row.w-6)/2;
            chrome_control_tile((Rect){row.x,row.y,w,row.h},tr("Audio"),tr("Audio"),NULL,ICON_SPEAKER,3,
                                "open","audio",SHELL_WL_ROLE_BUTTON,-1,true);
            chrome_control_tile((Rect){row.x+w+6,row.y,row.w-w-6,row.h},tr("Notifications"),tr("Notifications"),NULL,
                                D_NOTIFICATIONS,4,"open","notifications",SHELL_WL_ROLE_BUTTON,-1,true);
        }
    }else chrome_link("Notifications",D_NOTIFICATIONS,"notifications");
    if(a->media.playing||a->media.title[0]){
        chrome_note(a->media.title);
        chrome_pair("Previous","media","prev",controls.media_previous,"Play / Pause","media","play",controls.media_play||controls.media_pause);
        chrome_row("Next",NULL,ICON_PLAY,3,"media","next",controls.media_next);
    }
    chrome_row("Updates",chrome_update_state(),ICON_ROTATE,4,"open","updates",true);
}
static void chrome_radio_header(App *a,bool wifi){
    Rect row=chrome_next_row(54);
    bool on=wifi?a->wifi_on:a->bt.powered,enabled=wifi?controls.wifi_hardware:a->bt.available;
    bool inline_filter=!wifi&&row.w>=318;
    Rect scan={row.x+row.w-MIN(88,row.w/3),row.y,MIN(88,row.w/3),row.h};
    Rect toggle={row.x,row.y,inline_filter?98:scan.x-row.x-6,row.h};
    const char *name=wifi?"Wi-Fi":"Bluetooth";
    if(chrome_row_visible(row)){
        ChromeControl *c=chrome_control(toggle,"toggle",wifi?"wifi":"bluetooth",on?SHELL_WL_ROLE_TOGGLE_ON:SHELL_WL_ROLE_TOGGLE,-1);
        if(c){
            desktop_settings_tile(a,toggle,c->id,14,on?2:0);
            icon(a,wifi?ICON_WIFI:ICON_BLUETOOTH,toggle.x+12,toggle.y+15,24,on?ORANGE:MUTED);
            if(toggle.w>160)desktop_settings_label(a,(Rect){toggle.x+42,toggle.y,toggle.w-108,toggle.h},DESKTOP_FONT_BODY,1,TEXT,name);
            desktop_settings_switch(a,(Rect){toggle.x+toggle.w-55,toggle.y+15,44,24},on,enabled);
            register_labeled_button(a,toggle,c->id,enabled,0,name);
        }
        bool stopping=!wifi&&a->bt.scanning;
        const char *action=tr(stopping?"Stop":"Scan");
        chrome_control_tile(scan,action,action,NULL,0,0,wifi?"control":"bluez",wifi?"wlan scan":stopping?"stop":"scan",SHELL_WL_ROLE_BUTTON,-1,on);
    }
    if(!wifi){
        Rect field=inline_filter?(Rect){toggle.x+toggle.w+6,row.y,scan.x-toggle.x-toggle.w-12,row.h}:chrome_next_row(44);
        if(chrome_row_visible(field))chrome_control_tile(field,cp.query[0]?cp.query:tr("Search for devices"),tr("Search for devices"),
                                  NULL,0,3,"filter","",SHELL_WL_ROLE_SEARCH,-1,on);
    }
}
static void chrome_radio_entry(const char *name,const char *state,const char *label,const char *verb,
                               const char *command,const char *value,const char *forget,int glyph,int tone,bool enabled){
    Rect row=chrome_next_row(54);
    if(!chrome_row_visible(row))return;
    Rect body=row;
    if(forget)body.w-=50;
    ChromeControl *c=chrome_control(body,command,value,SHELL_WL_ROLE_BUTTON,-1);
    if(!c)return;
    App *a=sheet.app;
    copy(c->description,sizeof(c->description),state);
    desktop_settings_tile(a,body,c->id,14,tone);
    icon(a,glyph,body.x+11,body.y+15,24,enabled?ORANGE:MUTED);
    int tag=MIN(112,body.w/3);
    Rect words={body.x+43,body.y+2,MAX(1,body.w-tag-49),26};
    desktop_settings_label(a,words,DESKTOP_FONT_BODY,1,TEXT,name);
    words.y+=25;words.h=24;desktop_settings_label(a,words,DESKTOP_FONT_SECONDARY,1,MUTED,state);
    desktop_settings_label(a,(Rect){body.x+body.w-tag,body.y+4,tag-5,body.h-8},DESKTOP_FONT_SECONDARY,2,enabled?TEXT:MUTED,verb);
    register_labeled_button(a,body,c->id,enabled,0,label);
    if(forget)chrome_control_tile((Rect){row.x+row.w-44,row.y,44,row.h},"",tr("Forget"),name,ICON_CLOSE,1,
                                  "control",forget,SHELL_WL_ROLE_BUTTON,-1,true);
}
static void chrome_wifi(void){
    App *a=sheet.app;
    if(!a->wifi_available){chrome_note(tr("Wi-Fi is unavailable"));return;}
    chrome_radio_header(a,true);
    if(!a->wifi_on)return;
    if(!a->wifi_count)chrome_note(tr(a->wifi_available?"No networks found":"No managed Wi-Fi adapter"));
    for(unsigned n=0;n<a->wifi_count;n++){
        const WifiNet *w=&a->wifi_nets[n];
        const char *verb=w->connected?"Disconnect":!strcmp(chrome_wifi_target,w->target)?"Collapse password form":"Connect";
        char label[192];snprintf(label,sizeof(label),"%s · %s",tr(verb),w->ssid);
        char forget[180];snprintf(forget,sizeof(forget),"wlan forget %s",w->target);
        chrome_radio_entry(w->ssid,w->connected?tr("Connected"):w->security,label,tr(verb),
                           w->connected?"disconnect":w->saved||!w->secure?"join":!strcmp(chrome_wifi_target,w->target)?"cancel-join":"ask-join",
                           w->target,w->saved?forget:NULL,ICON_WIFI,2,w->supported||w->connected);
        if(chrome_wifi_target[0]&&!strcmp(chrome_wifi_target,w->target)){
            char mask[3*sizeof(chrome_wifi_secret)]={0};
            glong length=g_utf8_strlen(chrome_wifi_secret,-1);
            for(glong k=0;k<length;k++)memcpy(mask+k*3,"•",3);
            const char *shown=!length?tr("Wi-Fi password"):chrome_wifi_reveal?chrome_wifi_secret:mask;
            chrome_row_named(shown,tr("Wi-Fi password"),NULL,ICON_LOCK,3,"secret","",SHELL_WL_ROLE_SEARCH,-1,true);
            chrome_pair(chrome_wifi_reveal?"Hide password":"Show password","secret-reveal","",true,
                        "Connect","join",chrome_wifi_target,length>0);
            chrome_row("Cancel",NULL,ICON_BACK,0,"cancel-join","",true);
        }
    }
}
static void chrome_bluetooth(void){
    App *a=sheet.app;
    if(!a->bt.available){chrome_note(tr("Bluetooth is unavailable"));return;}
    chrome_radio_header(a,false);
    if(!a->bt.powered)return;
    if(a->bt.pairing_kind){
        chrome_note(a->bt.pairing_name);chrome_note(a->bt.pairing_passkey);
        chrome_pair("Cancel","pair-answer","no",true,"Confirm","pair-answer","yes",a->bt.pairing_kind!=2);
    }
    int matched=0;
    if(!a->bt.count)chrome_note(tr(a->bt.available?"No devices found":"No Bluetooth adapter"));
    for(unsigned n=0;n<a->bt.count;n++){
        const BtDevice *d=&a->bt.devices[n];
        if(cp.query[0]){
            char *term=g_utf8_casefold(cp.query,-1);
            char *name=g_utf8_casefold(d->name,-1);
            char *address=g_utf8_casefold(d->address,-1);
            bool match=strstr(name,term)||strstr(address,term);
            g_free(term);g_free(name);g_free(address);
            if(!match)continue;
        }
        matched++;
        const char *action=d->connected?"disconnect":d->paired?"connect":"pair";
        char cmd[128],label[192];
        snprintf(cmd,sizeof(cmd),"%s %s %s",action,desktop_radios.bt_adapter,d->address);
        snprintf(label,sizeof(label),"%s · %s",tr(d->connected?"Disconnect":d->paired?"Connect":"Pair"),d->name);
        char request[256];snprintf(request,sizeof(request),"bluez %s",cmd);
        char forget[256];snprintf(forget,sizeof(forget),"bluez remove %s %s",desktop_radios.bt_adapter,d->address);
        chrome_radio_entry(d->name,tr(d->connected?"Connected":d->paired?"Paired":"Available"),label,
                           tr(d->connected?"Disconnect":d->paired?"Connect":"Pair"),"control",request,d->paired?forget:NULL,
                           ICON_BLUETOOTH,3,true);
    }
    if(cp.query[0]&&!matched)chrome_note(tr("No matching devices"));
}
static void chrome_audio_sheet(void){
    if(!chrome_audio.output_count)chrome_note(tr("No audio outputs found"));
    for(int n=0;n<chrome_audio.output_count;n++){
        ChromeAudioNode *node=&chrome_audio.outputs[n];
        char cmd[96];snprintf(cmd,sizeof(cmd),"audio output %s %s",node->id,node->serial);
        chrome_row_named(node->name,node->name,tr("Output device"),ICON_SPEAKER,node->selected?2:0,"control",cmd,
                         node->selected?SHELL_WL_ROLE_TOGGLE_ON:SHELL_WL_ROLE_TOGGLE,-1,true);
    }
    if(sheet.app->sound_available)chrome_slider(tr("Output volume"),"volume",sheet.app->sound_volume,true);
    chrome_note(tr("Applications"));
    if(!chrome_audio.stream_count)chrome_note(tr("No applications are playing audio"));
    for(int n=0;n<chrome_audio.stream_count;n++){
        ChromeAudioNode *node=&chrome_audio.streams[n];
        Rect row=chrome_next_row(52);
        if(!chrome_row_visible(row))continue;
        int mute_width=MIN(46,row.w/3);
        Rect volume={row.x,row.y,MAX(1,row.w-mute_width-6),row.h};
        Rect mute={row.x+row.w-mute_width,row.y+3,mute_width,row.h-6};
        char cmd[96],label[256];
        snprintf(cmd,sizeof(cmd),"audio stream %s %s",node->id,node->serial);
        chrome_control_tile(volume,node->name,node->name,NULL,0,4,"level",cmd,SHELL_WL_ROLE_SLIDER,node->percent,true);
        snprintf(cmd,sizeof(cmd),"audio mute %s %s %d",node->id,node->serial,!node->muted);
        snprintf(label,sizeof(label),"%s · %s",tr(node->muted?"Unmute":"Mute"),node->name);
        chrome_control_tile(mute,"",label,NULL,node->muted?ICON_MUTE:ICON_SPEAKER,3,"control",cmd,SHELL_WL_ROLE_BUTTON,-1,true);
    }
}
static void chrome_notice_sheet(void){
    chrome_pair("Do not disturb","notice",notices.dnd?"dnd 0":"dnd 1",notices.ready,"Clear history","notice","clear",notices.ready&&notices.total);
    if(!notices.ready){chrome_note(tr("Notifications are unavailable"));return;}
    if(!notices.total)chrome_note(tr("No notifications"));
    else{
        char newer[48],older[48];
        snprintf(newer,sizeof(newer),"page %d",MAX(0,notices.page-1));
        snprintf(older,sizeof(older),"page %d",notices.page+1);
        chrome_pair("Newer","notice",newer,notices.page>0,"Older","notice",older,(notices.page+1)*NOTICE_PAGE_SIZE<notices.total);
    }
    for(int n=0;n<notices.count;n++){
        DesktopNotice *row=&notices.rows[n];
        Rect r=chrome_next_row(80);
        if(chrome_row_visible(r)){
            char id[32];snprintf(id,sizeof(id),"%u",row->id);
            ChromeControl *c=chrome_control(r,"notice-expand",id,SHELL_WL_ROLE_LIST_ITEM,-1);
            if(c){
                mobile_notice_item(sheet.app,r,row,n,false,false);
                if(sheet.app->button_count>0){
                    int last=sheet.app->button_count-1;
                    sheet.app->buttons[last].action=c->id;
                    copy(sheet.app->accessible_labels[last],sizeof(sheet.app->accessible_labels[last]),row->summary);
                    Rect source={r.x+42,r.y+5,r.w-52,20};
                    ChromeControl *app=chrome_control(source,"notice-source",id,SHELL_WL_ROLE_LABEL,-1);
                    if(app)register_labeled_button(sheet.app,source,app->id,false,0,row->app);
                }
            }
        }
        if(notices.selected==row->id&&row->body[0])chrome_note(row->body);
        if(n==0||notices.selected==row->id||row->action_count){
            for(int k=0;k<row->action_count;k++){
                char cmd[96];snprintf(cmd,sizeof(cmd),"action %u %d %u",row->id,k,row->revision);
                chrome_row(row->actions[k],NULL,ICON_PLAY,2,"notice",cmd,true);
            }
            char cmd[80];snprintf(cmd,sizeof(cmd),"remove %u",row->id);
            chrome_row("Dismiss notification",row->app,ICON_CLOSE,1,"notice",cmd,true);
        }
    }

}
static void chrome_power_sheet(void){
    const struct {const char *label,*value; int glyph,tone;bool enabled,ask;} choices[]={
        {"Lock session","lock",ICON_LOCK,0,true,false},{"Suspend","suspend",ICON_CLOCK,4,controls.suspend_available,false},
        {"Log out","logout",D_LOGOUT,1,controls.logout_available,true},{"Restart","reboot",ICON_ROTATE,2,controls.restart_available,true},
        {"Power off","poweroff",A_POWER,3,controls.poweroff_available,true}};
    for(unsigned n=0;n<G_N_ELEMENTS(choices);n++){
        const char *detail=choices[n].enabled?NULL:tr("Unavailable in this session");
        Rect r=chrome_next_row(detail?55:48);
        if(chrome_row_visible(r)){
            ChromeControl *c=chrome_control(r,choices[n].ask?"ask-power":"power",choices[n].value,SHELL_WL_ROLE_BUTTON,-1);
            if(c){
                if(detail)copy(c->description,sizeof(c->description),detail);
                mobile_power_row(sheet.app,r,tr(choices[n].label),c->id,choices[n].glyph,choices[n].tone,choices[n].enabled,detail);
            }
        }
        if(cp.confirm[0]&&!strcmp(cp.confirm,choices[n].value)){
            chrome_note(tr(desktop_power_warning));
            char label[96];snprintf(label,sizeof(label),"%s: %s",tr("Confirm"),tr(choices[n].label));
            chrome_pair("Cancel","ask-power","",true,label,"power",choices[n].value,choices[n].enabled);
        }
    }
}
static void chrome_clear_secret(void){
    explicit_bzero(chrome_wifi_secret,sizeof(chrome_wifi_secret));chrome_wifi_target[0]=0;chrome_wifi_reveal=false;
}
static bool chrome_quick_action(const char *cmd,const char *value){
    App *a=shell_wl.app;
    if(!strcmp(cmd,"notice")){
        if(notices.fd>=0&&send(notices.fd,value,strlen(value),MSG_NOSIGNAL|MSG_DONTWAIT)<0)
            copy(cp.feedback,sizeof(cp.feedback),tr("Notification service is unavailable"));
        cp.scroll=0;
    }else if(!strcmp(cmd,"notice-expand"))notices.selected=(uint32_t)strtoul(value,NULL,10);
    else if(!strcmp(cmd,"toggle"))desktop_shade_tap(a,!strcmp(value,"wifi")?A_QS_WIFI:A_QS_BT);
    else if(!strcmp(cmd,"media"))desktop_media_control(a,!strcmp(value,"prev")?A_QS_MEDIA_PREV:!strcmp(value,"next")?A_QS_MEDIA_NEXT:A_QS_MEDIA_PLAY);
    else if(!strcmp(cmd,"control"))controls_send(a,value);
    else if(!strcmp(cmd,"bluez"))desktop_bt_command(a,value,NULL);
    else if(!strcmp(cmd,"pair-answer"))desktop_bt_pair_action(a,!strcmp(value,"yes")?A_BT_PAIR_YES:A_BT_PAIR_NO);
    else if(!strcmp(cmd,"ask-join")){chrome_clear_secret();copy(chrome_wifi_target,sizeof(chrome_wifi_target),value);cp.search=true;}
    else if(!strcmp(cmd,"secret"))cp.search=true;
    else if(!strcmp(cmd,"secret-reveal"))chrome_wifi_reveal=!chrome_wifi_reveal;
    else if(!strcmp(cmd,"cancel-join")){chrome_clear_secret();cp.search=false;}
    else if(!strcmp(cmd,"join")||!strcmp(cmd,"disconnect")){
        char request[520],hex[sizeof(chrome_wifi_secret)*2+1];
        radio_hex(hex,chrome_wifi_secret,sizeof(hex));
        if(!strcmp(cmd,"join"))snprintf(request,sizeof(request),"wlan join %s %s",value,hex[0]?hex:"-");
        else snprintf(request,sizeof(request),"wlan disconnect %s",value);
        if(controls_send(a,request)){chrome_clear_secret();cp.search=false;}
        explicit_bzero(request,sizeof(request));explicit_bzero(hex,sizeof(hex));
    }else if(!strcmp(cmd,"ask-power"))copy(cp.confirm,sizeof(cp.confirm),value);
    else return false;
    return true;
}

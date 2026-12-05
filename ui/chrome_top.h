/* SPDX-License-Identifier: MIT */
enum ChromeModule {
    CT_CLOCK, CT_WORKSPACES, CT_WIFI, CT_BT, CT_VOLUME, CT_BATTERY, CT_NOTICES, CT_QUICK, CT_POWER,
    CT_COUNT, CHROME_MODULE_ACTION=56500
};
static const struct {const char *id,*label,*kind;int icon;} chrome_modules[CT_COUNT]={
    {"clock","Clock",NULL,ICON_CLOCK},{"workspaces","Workspaces",NULL,ICON_OVERVIEW},
    {"wifi","Wi-Fi","wifi",ICON_WIFI},{"bluetooth","Bluetooth","bluetooth",ICON_BLUETOOTH},
    {"volume","Volume","audio",ICON_SPEAKER},{"battery","Battery","quick",ICON_INFO},
    {"notifications","Notifications","notifications",D_NOTIFICATIONS},{"panel","Quick settings","quick",ICON_TUNE},
    {"power","Power","power",A_POWER}
};

static const char *chrome_module_label(int module){
    static const char *const uk[CT_COUNT]={"Годинник","Робочі столи","Wi-Fi","Bluetooth","Гучність","Акумулятор","Сповіщення","Швидкі налаштування","Живлення"};
    return ui_language==1?uk[module]:tr(chrome_modules[module].label);
}
static void chrome_clock(char *out,size_t capacity){
    bool twelve=g_str_has_prefix(chrome.clock_format,"12"),date=g_str_has_suffix(chrome.clock_format,"date");
    const char *format=twelve?(date?"%-I:%M %p · %a, %-d %b":"%-I:%M %p"):(date?"%H:%M · %a, %-d %b":"%H:%M");
    GDateTime *now=g_date_time_new_now_local();
    char *value=now?g_date_time_format(now,format):NULL;
    copy(out,capacity,value?value:"");
    g_free(value);if(now)g_date_time_unref(now);
}

static bool chrome_status(App *a,int module,char *name,size_t size,char *asset,size_t asset_size){
    char detail[256]="";
    const char *icon_name=NULL;
    switch(module){
    case CT_WIFI:
        if(!a->wifi_available)return false;
        copy(detail,sizeof(detail),a->wifi_ssid);
        if(!a->wifi_on)icon_name="wifi-offline";
        else if(!a->wifi_connected)icon_name="wifi-none";
        else {
            unsigned pct=a->wifi_signal_percent;
            snprintf(asset,asset_size,"wifi-signal-%d",pct<=100?(pct>=10)+(pct>=40)+(pct>=70):0);
        }
        break;
    case CT_BT:
        if(!a->bt.available)return false;
        icon_name=a->bt.powered?"bluetooth-on":"bluetooth-off";
        for(unsigned i=0;i<a->bt.count;i++)if(a->bt.devices[i].connected){
            icon_name="bluetooth-connected";
            if(*detail)g_strlcat(detail,", ",sizeof(detail));
            g_strlcat(detail,a->bt.devices[i].name,sizeof(detail));
        }
        break;
    case CT_VOLUME:
        if(!a->sound_available)return false;
        snprintf(detail,sizeof(detail),"%d%%",a->sound_volume);icon_name=controls.muted?"mute":"speaker";
        break;
    case CT_BATTERY:
        if(!a->battery[0])return false;
        copy(detail,sizeof(detail),a->battery);
        snprintf(asset,asset_size,"battery-%d%s",CLAMP((a->battery_percent+5)/10,0,10)*10,a->battery_charging?"-charging":"");
        break;
    case CT_NOTICES:icon_name="gtk-notifications";break;
    default:break;
    }
    if(icon_name)copy(asset,asset_size,icon_name);
    snprintf(name,size,"%s%s%s",chrome_module_label(module),detail[0]?" · ":"",detail);
    return true;
}

static void chrome_workspace(App *a,Rect key,int n){
    const int number=chrome.workspaces[n],id=CHROME_WORKSPACE+number;
    bool active=number==chrome.active_workspace;
    if(!active&&glass_max_gpu()){
        glass_inlay=true;surface(a,key,key.h/2,PANEL2,id);glass_close_inlay(a,key,(Rect){0});
    }else desktop_settings_tile(a,key,id,key.h/2,active?3:-1);
    char text[16],name[120];
    snprintf(text,sizeof(text),"%d",number);
    snprintf(name,sizeof(name),"%s %d · %s %d%s",ui_language==1?"Робочий стіл":tr("Workspace"),number,ui_language==1?"Вікон":tr("Windows"),chrome.workspace_windows[n],active?(ui_language==1?" · Активний":tr(" · Active")):"");
    chrome_label(a,key,DESKTOP_FONT_BODY,TEXT,text);
    register_labeled_button(a,key,id,true,0,name);
}

/* Measure each zone independently, then constrain the centred strip between its neighbours. */
static void chrome_top_render(ShellWlSurface *s,App *a){
    char clock[128],names[CT_COUNT][300]={{0}},assets[CT_COUNT][32]={{0}};
    int widths[CT_COUNT]={0},span[3]={0},height=s->height;
    chrome_clock(clock,sizeof(clock));
    bool compact=s->width<700;
    for(int m=0;m<CT_COUNT;m++){
        if(m==CT_CLOCK){
            int text_width=canvas_units_ceil(desktop_layout(clock,DESKTOP_FONT_BODY,-1,1,0,false)->measured);
            widths[m]=MIN(text_width+42,compact?125:220);
        }else if(m==CT_WORKSPACES)widths[m]=chrome.workspace_count*(compact?32:44);
        else if(chrome_status(a,m,names[m],sizeof(names[m]),assets[m],sizeof(assets[m])))widths[m]=compact?30:38;
    }
    for(int z=0;z<3;z++)for(int i=0;i<chrome.module_count[z];i++)span[z]+=widths[chrome.modules[z][i]];
    if(span[0]+span[1]+span[2]+16>s->width){
        int available=MAX(0,s->width-16);
        int total=MAX(1,span[0]+span[1]+span[2]);
        memset(span,0,sizeof(span));
        for(int m=0;m<CT_COUNT;m++)widths[m]=(int)((long)widths[m]*available/total);
        for(int z=0;z<3;z++)for(int i=0;i<chrome.module_count[z];i++)span[z]+=widths[chrome.modules[z][i]];
    }
    int left[3]={8,CLAMP((s->width-span[1])/2,8+span[0],MAX(8+span[0],s->width-8-span[2]-span[1])),s->width-8-span[2]};
    for(int z=0;z<3;z++)for(int i=0;i<chrome.module_count[z];i++){
        int m=chrome.modules[z][i],w=widths[m],x=left[z];left[z]+=w;
        if(w<=4)continue;
        Rect strip=shell_wl_surface_strip(s,x,0,w,height);
        if(!strip.w)continue;
        if(m==CT_CLOCK){
            if(w>56)icon(a,ICON_LAYERS,strip.x+4,strip.y+(height-20)/2,20,ORANGE);
            int offset=w>56?32:0;
            desktop_settings_label(a,(Rect){strip.x+offset,strip.y,w-offset,height},DESKTOP_FONT_BODY,1,TEXT,clock);
            register_labeled_button(a,strip,CHROME_MODULE_ACTION+CT_CLOCK,false,0,clock);
        }else if(m==CT_WORKSPACES){
            int stride=w/MAX(chrome.workspace_count,1),h=MIN(height-4,34);
            for(int k=0;k<chrome.workspace_count;k++){
                Rect item={strip.x+k*stride,strip.y+(height-h)/2,MAX(1,stride-4),h};
                chrome_workspace(a,item,k);
            }
        }else{
            int h=MIN(height-4,34),iconw=MIN(24,MIN(w-4,h-4));
            Rect key={strip.x+1,strip.y+(height-h)/2,w-2,h};
            if(m==CT_POWER||pressed(a,CHROME_MODULE_ACTION+m)||desktop_pointer_over(a,key))
                desktop_settings_tile(a,key,CHROME_MODULE_ACTION+m,h/2,m==CT_POWER?5:-1);
            int xx=strip.x+(w-iconw)/2,yy=strip.y+(height-iconw)/2;
            if(iconw>0&&(!assets[m][0]||!mainline_material_draw_named(a,assets[m],xx,yy,iconw,TEXT)))
                icon(a,chrome_modules[m].icon,xx,yy,iconw,m==CT_POWER?ORANGE:TEXT);
            register_labeled_button(a,key,CHROME_MODULE_ACTION+m,true,0,names[m]);
        }
    }
}
static void chrome_top_finish(ShellWlSurface *s,App *a,ShellWlBuffer *buffer,const ShellRasterGrid *grid){
    (void)a;shell_wl_surface_glass_body(s,buffer,grid,s->height/2);
}
static bool chrome_top_action(ShellWlSurface *s,App *a,int action){
    (void)a;
    if(action>CHROME_WORKSPACE&&action<CHROME_WORKSPACE+100)
        return desktop_client_select_workspace(chrome.output,(uint32_t)(action-CHROME_WORKSPACE));
    int m=action-CHROME_MODULE_ACTION;
    if(m<0||m>=CT_COUNT||!chrome_modules[m].kind)return false;
    if(chrome_popup_shown(chrome_modules[m].kind)){
        chrome_popup_close();
        return true;
    }
    chrome_anchor_x=-1;chrome_anchor_y=s->height+CHROME_TOP_GAP+8;
    for(int i=0;i<s->button_count;i++)if(s->buttons[i].action==action){
        Rect rect;
        if(shell_wl_surface_control(s,i,&rect))chrome_anchor_x=rect.x+rect.w/2+CHROME_TOP_GAP;
        break;
    }
    chrome_popup_open(chrome_modules[m].kind);
    return true;
}
static bool chrome_top_pointer(ShellWlSurface *s,App *a,ShellWlPointerEvent event,double x,double y,uint32_t button){
    (void)s;(void)a;
    if(event!=SHELL_WL_PRESS||button!=BTN_RIGHT)return false;
    chrome_anchor_x=(int)x+CHROME_TOP_GAP;chrome_anchor_y=(int)y+CHROME_TOP_GAP;
    chrome_popup_open("panel-menu");
    return true;
}
static int chrome_top_role(ShellWlSurface *s,int index){
    return s->buttons[index].action==CHROME_MODULE_ACTION+CT_CLOCK?SHELL_WL_ROLE_LABEL:SHELL_WL_ROLE_BUTTON;
}
static const ShellWlSurfaceOps chrome_top_ops={
    .render=chrome_top_render,.finish=chrome_top_finish,.pointer=chrome_top_pointer,.action=chrome_top_action,.accessible_role=chrome_top_role
};

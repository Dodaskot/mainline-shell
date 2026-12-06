/* SPDX-License-Identifier: MIT */
enum {
    DESKTOP_ITEM_FIRST=57000,DESKTOP_ITEM_CAPACITY=20,
    DESKTOP_ITEM_W=128,DESKTOP_ITEM_H=88,DESKTOP_ITEM_GAP=24
};

typedef struct {
    char id[256],title[401],value[401],detail[401],icon[PATH_LEN];
    int x,y,glyph,tone;
    bool widget;
} DesktopItem;

static struct {
    DesktopItem items[DESKTOP_ITEM_CAPACITY],custom[DESKTOP_ITEM_CAPACITY];
    int count,custom_count,add_x,add_y;
    char selected[256],moving[256];
    uint64_t checked;
    time_t minute;
    unsigned system_state;
} desktop_items={.add_x=-1,.add_y=-1};

static const struct {const char *id,*label;int glyph,tone;} desktop_widget_types[]={
    {"widget:clock","Clock",ICON_CLOCK,3},{"widget:volume","Volume",ICON_SPEAKER,2},
    {"widget:network","Wi-Fi",ICON_WIFI,0},{"widget:resources","Resources",ICON_CPU,4}
};

static const DesktopItem *desktop_item_find(const char *id){
    for(int i=0;i<desktop_items.count;i++)
        if(!strcmp(desktop_items.items[i].id,id))return &desktop_items.items[i];
    return NULL;
}

static void desktop_item_change(const char *command,const char *id,int x,int y){
    GString *value=g_string_new("{\"id\":");
    chrome_json_append(value,id);
    g_string_append_printf(value,",\"x\":%d,\"y\":%d}",MAX(0,x),MAX(0,y));
    chrome_ipc_action(command,value->str);
    g_string_free(value,TRUE);
}

static void desktop_item_metadata(DesktopItem *item,const Json *j,int object){
    jstring(j,object,"title",item->title,sizeof(item->title));
    jstring(j,object,"value",item->value,sizeof(item->value));
    jstring(j,object,"detail",item->detail,sizeof(item->detail));
    item->widget=g_str_has_prefix(item->id,"widget:");
    item->tone=(int)(g_str_hash(item->id)%G_N_ELEMENTS(ui_theme->tile_fill));
    if(item->widget){
        item->glyph=ICON_OVERVIEW;
        for(unsigned n=0;n<G_N_ELEMENTS(desktop_widget_types);n++){
            if(strcmp(item->id,desktop_widget_types[n].id))continue;
            copy(item->title,sizeof(item->title),tr(desktop_widget_types[n].label));
            item->glyph=desktop_widget_types[n].glyph;item->tone=desktop_widget_types[n].tone;
            break;
        }
    }else if(g_str_has_prefix(item->id,"app:")){
        const char *key=item->id+4;
        int builtin=chrome_builtin(key);
        if(builtin>=0){
            copy(item->title,sizeof(item->title),tr(chrome_builtins[builtin].label));
            item->glyph=chrome_builtins[builtin].glyph;item->tone=chrome_builtins[builtin].tone;
        }else{
            icon_theme_app(key,nx(36),NULL,0,item->title,sizeof(item->title),item->icon,sizeof(item->icon));
            if(!item->title[0])copy(item->title,sizeof(item->title),key);
        }
    }
}

static void desktop_items_accept(const Json *j){
    desktop_items.count=desktop_items.custom_count=0;
    int list=json_get(j,0,"items");
    if(list>=0&&j->tokens[list].type==J_ARRAY)
        for(int i=list+1;i<j->count&&j->tokens[i].start<j->tokens[list].end&&desktop_items.count<DESKTOP_ITEM_CAPACITY;
            i=json_next(j,i)){
            DesktopItem item={0};
            jstring(j,i,"id",item.id,sizeof(item.id));
            if(!item.id[0])continue;
            item.x=(int)MIN(10000u,json_uint(j,json_get(j,i,"x"),0));
            item.y=(int)MIN(10000u,json_uint(j,json_get(j,i,"y"),0));
            desktop_item_metadata(&item,j,i);
            desktop_items.items[desktop_items.count++]=item;
        }
    int widgets=json_get(j,0,"widgets");
    if(widgets>=0&&j->tokens[widgets].type==J_OBJECT)
        for(int i=widgets+1;i+1<j->count&&j->tokens[i].start<j->tokens[widgets].end&&desktop_items.custom_count<DESKTOP_ITEM_CAPACITY;
            i=json_next(j,i+1)){
            char key[64];DesktopItem item={0};
            if(json_string(j,i,key,sizeof(key))<=0)continue;
            snprintf(item.id,sizeof(item.id),"widget:%s",key);
            desktop_item_metadata(&item,j,i+1);
            if(item.title[0])desktop_items.custom[desktop_items.custom_count++]=item;
        }
    if(!desktop_item_find(desktop_items.moving))desktop_items.moving[0]=0;
    shell_wl_surface_damage(chrome.wall);
}

static void desktop_items_tick(App *a){
    if(!desktop_items.count||a->now<desktop_items.checked+1000)return;
    desktop_items.checked=a->now;
    time_t minute=time(NULL)/60;
    unsigned state=g_str_hash(a->wifi_ssid)*31u+((unsigned)a->sound_volume<<4)+
        (a->sound_available?8u:0u)+(a->wifi_available?4u:0u)+(a->wifi_on?2u:0u)+(a->wifi_connected?1u:0u);
    if(minute!=desktop_items.minute||state!=desktop_items.system_state){
        desktop_items.minute=minute;desktop_items.system_state=state;
        shell_wl_surface_damage(chrome.wall);
    }
}

static void desktop_resource_widget_lines(char lines[3][64]){
    const HomeResources *data=&home_resources;
    const char *unknown=tr("Unavailable");
    char cpu[12],gpu[12],ram[20];
    snprintf(cpu,sizeof(cpu),"%d%%",data->stats.cpu_percent);
    snprintf(gpu,sizeof(gpu),"%d%%",data->gpu);
    snprintf(ram,sizeof(ram),"%llu%%",(unsigned long long)(data->stats.mem_total_kb?
        100u*(data->stats.mem_total_kb-data->stats.mem_avail_kb)/data->stats.mem_total_kb:0));
    snprintf(lines[0],64,"CPU %s",data->stats.cpu_known?cpu:unknown);
    snprintf(lines[1],64,"GPU %s",data->gpu_known?gpu:unknown);
    snprintf(lines[2],64,"%s %s",tr("RAM"),data->stats.mem_known?ram:unknown);
}

static void desktop_item_draw(App *a,Rect tile,const DesktopItem *item,int index){
    int id=DESKTOP_ITEM_FIRST+index;
    if(ui_effects==FX_OFF||fx_aero()||glass_max_gpu())desktop_settings_tile(a,tile,id,16,item->tone);
    else{
        uint32_t tone=ui_theme->tile_fill[item->tone];
        desktop_pane_glass(a,tile,16,mix_rgb(tone,0xffffffu,fx_light()?72u:29u),tone,
                           fx_light()?213u:194u,tone);
    }
    int size=item->widget?18:34,x=item->widget?tile.x+8:tile.x+(tile.w-size)/2;
    int y=tile.y+(item->widget?9:10);
    if(!item->icon[0]||!icon_raster_draw(a,x,y,size,item->icon))
        icon(a,item->glyph?item->glyph:ICON_LAYERS,x,y,size,ORANGE);
    if(!strcmp(item->id,"widget:resources")){
        char lines[3][64];
        desktop_resource_widget_lines(lines);
        desktop_settings_label(a,(Rect){tile.x+32,tile.y+4,tile.w-39,24},DESKTOP_FONT_SECONDARY,1,TEXT,item->title);
        for(int row=0;row<3;row++)
            desktop_settings_label(a,(Rect){tile.x+8,tile.y+29+18*row,tile.w-16,18},
                                   DESKTOP_FONT_SECONDARY,1,TEXT,lines[row]);
    }else if(item->widget){
        char value[401],detail[401];
        copy(value,sizeof(value),item->value);
        copy(detail,sizeof(detail),item->detail);
        if(!strcmp(item->id,"widget:clock"))clock_text(a,value,sizeof(value),detail,sizeof(detail));
        if(!strcmp(item->id,"widget:volume")){
            if(a->sound_available)snprintf(value,sizeof(value),"%d%%",a->sound_volume);
            else copy(value,sizeof(value),tr("Unavailable"));
        }
        if(!strcmp(item->id,"widget:network")){
            const char *status=a->wifi_connected&&a->wifi_ssid[0]?a->wifi_ssid:
                tr(!a->wifi_available?"Unavailable":a->wifi_on?"Not connected":"Wi-Fi off");
            copy(value,sizeof(value),status);
        }
        desktop_settings_label(a,(Rect){tile.x+32,tile.y+4,tile.w-39,32},DESKTOP_FONT_SECONDARY,1,TEXT,item->title);
        desktop_settings_label(a,(Rect){tile.x+10,tile.y+34,tile.w-20,28},
                               DESKTOP_FONT_TITLE,1,TEXT,value);
        desktop_settings_label(a,(Rect){tile.x+10,tile.y+63,tile.w-20,20},DESKTOP_FONT_SECONDARY,1,MUTED,detail);
    }else{
        DesktopText *layout=desktop_layout(item->title,DESKTOP_FONT_SECONDARY,tile.w-12,2,nx(16),false);
        int left=tile.x+MAX(6,(tile.w-canvas_units_ceil(layout->measured))/2);
        desktop_paint_layout(a,nx(left),nx(tile.y+51),TEXT,layout);
    }
    register_labeled_button(a,tile,id,true,0,item->title);
}

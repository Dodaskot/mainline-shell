/* SPDX-License-Identifier: MIT */
static const struct {const char *key,*title; double min,max,step;} editor_numbers[]={
    {"height","Top panel height",32,80,1},{"handle","Handle height",20,52,1},{"hold_ms","Hold (ms)",100,1000,10},
    {"dock_mm","Dock threshold (mm)",5,30,.1},{"overview_mm","Overview threshold (mm)",10,70,.1},
    {"px_per_mm","Pixels per mm (0 = auto)",0,20,.1},{"motion_ms","Motion duration (ms)",0,450,5}};
static const char *const editor_zones[]={"left","center","right","hidden"};
static const char *const editor_zone_names[]={"Left","Center","Right","Hidden"};
typedef struct {
    double nums[G_N_ELEMENTS(editor_numbers)];
    char time[16],density[16],mode[16];
    int modules[4][CT_COUNT],count[4];
} ChromeProfile;
static struct {
    ChromeProfile saved,draft,defaults;
    bool dirty,all;
    int tab,choice;
    char names[MS_WL_OUTPUTS][64],transforms[MS_WL_OUTPUTS][24],display[64],actual[24],rotation[24];
    int count;
} editor;
static ChromeProfile chrome_profile_read(const Json *j,int obj){
    ChromeProfile p={0};
    for(unsigned n=0;n<G_N_ELEMENTS(editor_numbers);n++){
        int t=json_get(j,obj,editor_numbers[n].key);
        p.nums[n]=t>=0?g_ascii_strtod(j->text+j->tokens[t].start,NULL):editor_numbers[n].min;
    }
    jstring(j,obj,"time",p.time,sizeof(p.time));jstring(j,obj,"density",p.density,sizeof(p.density));
    jstring(j,obj,"dock_mode",p.mode,sizeof(p.mode));
    bool seen[CT_COUNT]={0};
    for(int z=0;z<4;z++){
        int t=json_get(j,obj,editor_zones[z]);if(t<0||j->tokens[t].type!=J_ARRAY)continue;
        for(int i=t+1;i<json_next(j,t);i=json_next(j,i)){
            char key[40];json_string(j,i,key,sizeof(key));
            for(int m=0;m<CT_COUNT;m++)if(!seen[m]&&!strcmp(chrome_modules[m].id,key)){
                p.modules[z][p.count[z]++]=m;seen[m]=true;break;
            }
        }
    }
    for(int m=0;m<CT_COUNT;m++)if(!seen[m])p.modules[3][p.count[3]++]=m;
    return p;
}
static GString *chrome_profile_json(const ChromeProfile *p){
    GString *s=g_string_new("{");
    for(unsigned n=0;n<G_N_ELEMENTS(editor_numbers);n++){
        char num[G_ASCII_DTOSTR_BUF_SIZE];g_ascii_formatd(num,sizeof(num),"%.2f",p->nums[n]);
        g_string_append_printf(s,"\"%s\":%s,",editor_numbers[n].key,num);
    }
    g_string_append(s,"\"time\":");chrome_json_append(s,p->time);
    g_string_append(s,",\"density\":");chrome_json_append(s,p->density);
    g_string_append(s,",\"dock_mode\":");chrome_json_append(s,p->mode);
    for(int z=0;z<4;z++){
        g_string_append_printf(s,",\"%s\":[",editor_zones[z]);
        for(int n=0;n<p->count[z];n++){
            if(n)g_string_append_c(s,',');
            chrome_json_append(s,chrome_modules[p->modules[z][n]].id);
        }
        g_string_append_c(s,']');
    }
    return g_string_append_c(s,'}');
}
static void chrome_editor_preview(const ChromeProfile *p){
    GString *data=chrome_profile_json(p);Json j;JsonToken tokens[128];
    if(json_parse(&j,data->str,tokens,G_N_ELEMENTS(tokens))>0)chrome_profile(&j,0);
    g_string_free(data,TRUE);
}
static void chrome_editor_display(const char *wanted){
    int selected=-1,local=0;
    for(int i=0;i<editor.count;i++){
        if(!strcmp(editor.names[i],wanted))selected=i;
        if(!strcmp(editor.names[i],chrome.output))local=i;
    }
    if(!editor.count)return;
    int i=selected>=0?selected:local;
    if(strcmp(editor.display,editor.names[i])||strcmp(editor.actual,editor.transforms[i])){
        copy(editor.display,sizeof(editor.display),editor.names[i]);
        copy(editor.actual,sizeof(editor.actual),editor.transforms[i]);
        copy(editor.rotation,sizeof(editor.rotation),editor.actual);
    }
}
static void chrome_editor_accept(const Json *j){
    ChromeProfile saved=chrome_profile_read(j,json_get(j,0,"profile"));
    bool changed=memcmp(&editor.saved,&saved,sizeof(saved))!=0;
    editor.saved=saved;editor.defaults=chrome_profile_read(j,json_get(j,0,"defaults"));
    if(!chrome_kind("editor")||!editor.dirty||changed){
        editor.draft=saved;editor.dirty=false;chrome_profile(j,json_get(j,0,"profile"));
    }
    editor.count=0;int list=json_get(j,0,"displays");
    if(list>=0)for(int i=list+1;i<json_next(j,list)&&editor.count<MS_WL_OUTPUTS;i=json_next(j,i)){
        int k=editor.count++;jstring(j,i,"name",editor.names[k],sizeof(editor.names[k]));
        jstring(j,i,"transform",editor.transforms[k],sizeof(editor.transforms[k]));
    }
    chrome_editor_display(editor.display[0]?editor.display:chrome.output);
}
static const char *const editor_rotations[]={"normal","90","180","270"};
static const char *const editor_angles[]={"Normal","90°","180°","270°"};
static void chrome_editor_render(void){
    ChromeProfile *p=&editor.draft;
    chrome_pair("Display","edit-tab","0",true,"Panel","edit-tab","1",true);
    chrome_pair("Modules","edit-tab","2",true,"Keyboard shortcuts","open","bindings",true);
    if(editor.tab==0){
        chrome_row("Display",editor.display,ICON_MONITOR,0,"edit-choice","display",true);
        if(editor.choice==1)for(int n=0;n<editor.count;n++)
            chrome_row(editor.names[n],NULL,ICON_MONITOR,0,"edit-display",editor.names[n],true);
        const char *rot=editor.rotation;
        for(unsigned n=0;n<G_N_ELEMENTS(editor_angles);n++)if(!strcmp(editor_rotations[n],rot)){rot=editor_angles[n];break;}
        chrome_row("Display rotation",tr(rot),ICON_ROTATE,3,"edit-choice","rotation",true);
        if(editor.choice==2)for(unsigned n=0;n<G_N_ELEMENTS(editor_rotations);n++)
            chrome_row(editor_angles[n],NULL,ICON_ROTATE,3,"edit-angle",editor_rotations[n],true);
        chrome_pair("Apply rotation","edit-rotate","",editor.display[0],"Save display layout","save-layout","",true);
    }else if(editor.tab==1){
        const char *mode=!strcmp(p->mode,"always")?"Always":
                         !strcmp(p->mode,"gesture")?"Show on gesture or click":"Hide in fullscreen";
        chrome_row("Bottom dock",tr(mode),ICON_LAYERS,3,"edit-cycle","mode",true);
        const char *density=!strcmp(p->density,"compact")?"Compact":!strcmp(p->density,"large")?"Large":"Regular";
        const char *clock=!strcmp(p->time,"12h-date")?"12h with date":!strcmp(p->time,"12h")?"12h":
                          !strcmp(p->time,"24h")?"24h":"24h with date";
        chrome_row("Density",tr(density),ICON_TUNE,2,"edit-cycle","density",true);
        chrome_row("Clock",tr(clock),ICON_CLOCK,0,"edit-cycle","clock",true);
        for(unsigned n=0;n<G_N_ELEMENTS(editor_numbers);n++){
            char detail[40],value[16];snprintf(detail,sizeof(detail),"%.1f",p->nums[n]);snprintf(value,sizeof(value),"%u",n);
            chrome_row(editor_numbers[n].title,detail,ICON_TUNE,0,"edit-number",value,true);
            if(editor.choice==10+(int)n)chrome_pair("Decrease","edit-minus",value,true,"Increase","edit-plus",value,true);
        }
    }else{
        for(int z=0;z<4;z++)for(int n=0;n<p->count[z];n++){
            int m=p->modules[z][n];char value[24];
            snprintf(value,sizeof(value),"%d",m);
            chrome_row(chrome_modules[m].label,tr(editor_zone_names[z]),chrome_modules[m].icon,z,"edit-module",value,true);
            if(editor.choice==100+m){
                for(int target=0;target<4;target++){
                    char cmd[32],name[96];snprintf(cmd,sizeof(cmd),"%d %d",m,target);
                    snprintf(name,sizeof(name),"%s · %s",tr(chrome_modules[m].label),tr(editor_zone_names[target]));
                    chrome_row_named(tr(editor_zone_names[target]),name,NULL,0,3,"edit-zone",cmd,
                                     z==target?SHELL_WL_ROLE_TOGGLE_ON:SHELL_WL_ROLE_TOGGLE,-1,true);
                }
                chrome_pair("Move earlier","edit-earlier",value,n>0,"Move later","edit-later",value,n+1<p->count[z]);
            }
        }
    }
    const char *scope=tr("Apply to all displays");
    chrome_row_named(scope,scope,tr(editor.all?"On":"Off"),ICON_MONITOR,editor.all?2:3,"edit-all","",
                     editor.all?SHELL_WL_ROLE_TOGGLE_ON:SHELL_WL_ROLE_TOGGLE,-1,true);
    chrome_pair("Apply","edit-apply","",true,"Undo","edit-undo","",true);
    chrome_row("Reset",NULL,ICON_ROTATE,1,"edit-reset","",true);
}
static bool chrome_editor_action(const char *cmd,const char *value){
    if(!g_str_has_prefix(cmd,"edit-"))return false;
    ChromeProfile *p=&editor.draft;int i=atoi(value);
    if(!strcmp(cmd,"edit-tab")){editor.tab=i;editor.choice=0;cp.scroll=0;return true;}
    if(!strcmp(cmd,"edit-choice")){int k=!strcmp(value,"display")?1:2;editor.choice=editor.choice==k?0:k;return true;}
    if(!strcmp(cmd,"edit-display")){chrome_editor_display(value);editor.choice=0;return true;}
    if(!strcmp(cmd,"edit-angle")){copy(editor.rotation,sizeof(editor.rotation),value);editor.choice=0;return true;}
    if(!strcmp(cmd,"edit-rotate")){
        GString *s=g_string_new("{\"op\":\"action\",\"action\":\"rotate\",\"output\":");
        chrome_json_append(s,editor.display);g_string_append(s,",\"value\":");chrome_json_append(s,editor.rotation);
        chrome_send_packet(g_string_append_c(s,'}')->str);g_string_free(s,TRUE);return true;
    }
    if(!strcmp(cmd,"edit-all")){editor.all=!editor.all;return true;}
    if(!strcmp(cmd,"edit-apply")){
        GString *json=chrome_profile_json(p);chrome_ipc_action(editor.all?"profile-all":"profile",json->str);
        g_string_free(json,TRUE);return true;
    }
    if(!strcmp(cmd,"edit-undo")){
        if(!editor.dirty)chrome_ipc_action("profile-undo","");
        *p=editor.saved;
    }else if(!strcmp(cmd,"edit-reset"))*p=editor.defaults;
    else if(!strcmp(cmd,"edit-number")){editor.choice=10+i;return true;}
    else if(!strcmp(cmd,"edit-plus")||!strcmp(cmd,"edit-minus")){
        if(i>=0&&(unsigned)i<G_N_ELEMENTS(editor_numbers))
            p->nums[i]=CLAMP(p->nums[i]+(!strcmp(cmd,"edit-plus")?1:-1)*editor_numbers[i].step,editor_numbers[i].min,editor_numbers[i].max);
    }else if(!strcmp(cmd,"edit-cycle")){
        if(!strcmp(value,"mode"))copy(p->mode,sizeof(p->mode),!strcmp(p->mode,"always")?"gesture":
                                    !strcmp(p->mode,"gesture")?"fullscreen":"always");
        else if(!strcmp(value,"density"))copy(p->density,sizeof(p->density),!strcmp(p->density,"compact")?"regular":!strcmp(p->density,"regular")?"large":"compact");
        else copy(p->time,sizeof(p->time),!strcmp(p->time,"24h-date")?"24h":!strcmp(p->time,"24h")?"12h-date":!strcmp(p->time,"12h-date")?"12h":"24h-date");
    }else if(!strcmp(cmd,"edit-module")){editor.choice=editor.choice==100+i?0:100+i;return true;}
    else{
        int z=-1,n=0;
        for(int k=0;k<4&&z<0;k++)for(int j=0;j<p->count[k];j++)if(p->modules[k][j]==i){z=k;n=j;break;}
        if(z<0)return true;
        if(!strcmp(cmd,"edit-zone")){
            int module,target;
            if(sscanf(value,"%d %d",&module,&target)!=2||target<0||target>3||z==target)return true;
            memmove(&p->modules[z][n],&p->modules[z][n+1],(size_t)(--p->count[z]-n)*sizeof(int));
            p->modules[target][p->count[target]++]=module;editor.choice=0;
        }else{
            int other=n+(!strcmp(cmd,"edit-earlier")?-1:1);
            if(other<0||other>=p->count[z])return true;
            p->modules[z][n]=p->modules[z][other];p->modules[z][other]=i;
        }
    }
    editor.dirty=memcmp(p,&editor.saved,sizeof(*p))!=0;chrome_editor_preview(p);
    return true;
}

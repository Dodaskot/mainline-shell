/* SPDX-License-Identifier: MIT */
/* User-session system information. Read host data on entry or refresh. */
#ifndef MAINLINE_DESKTOP_SYSTEM_H
#define MAINLINE_DESKTOP_SYSTEM_H

#include <sys/statvfs.h>

enum { D_SYSTEM_STORAGE=53742,D_SYSTEM_TOP,D_SYSTEM_FILES,D_SYSTEM_STORAGE_REFRESH };
enum { SYSTEM_ROW_LP=40,SYSTEM_ROW_SPACING_LP=6,SYSTEM_STORAGE_HEADER_LP=34 };

static bool desktop_system_fixed(const App *a){
    return desktop_own_glass_frame&&g_strcmp0(desktop_window_page,"settings")==0&&
        a->screen==SYSTEM&&!a->locked&&!a->qs.visible&&!a->mu.output_sheet&&!a->bt.pairing_kind;
}

static Rect desktop_system_viewport(const App *a){
    (void)a;
    int width=desktop_settings_width(),pad=DESKTOP_CONTENT_MARGIN_LP;
    int left=width>=640?pad+138+DESKTOP_GRID_GAP_LP:pad;
    int top=DESKTOP_CAPTION_LP+DESKTOP_GRID_GAP_LP;
    if(left==pad)top+=SYSTEM_ROW_LP+DESKTOP_GRID_GAP_LP;
    return (Rect){left,top,width-left-pad,MAX(0,MIN(CH,desktop_file_output_height)-top-pad)};
}

static void desktop_system_row(App *a,const char *label,const char *value){
    if(!value||!*value||a->sys_row_count>=SYS_ROWS)return;
    SysRow *row=&a->sys_rows[a->sys_row_count++];
    copy(row->label,sizeof(row->label),label);
    copy(row->value,sizeof(row->value),value);
    const char *end;
    if(!g_utf8_validate(row->value,-1,&end))row->value[end-row->value]=0;
}

static void desktop_system_update_output(App *a){
    char name[128]="";
    for(unsigned n=0;n<MS_WL_OUTPUTS;n++){
        const ShellWlOutput *output=&shell_wl.outputs[n];
        if(!output->entered||output->width<=0||output->height<=0)continue;
        bool rotated=(output->transform&1)!=0;
        snprintf(name,sizeof(name),"%d × %d%s%s",rotated?output->height:output->width,
                 rotated?output->width:output->height,output->connector[0]?"  ·  ":"",output->connector);
        break;
    }
    for(unsigned n=0;n<a->sys_row_count;n++){
        SysRow *row=&a->sys_rows[n];
        if(!strcmp(row->label,"Display"))copy(row->value,sizeof(row->value),name[0]?name:tr("Display unavailable"));
        if(!strcmp(row->label,"Wayland surface")&&shell_wl.width>0&&shell_wl.height>0){
            int raster_width,raster_height;
            unsigned scale=shell_wl_raster_size(&shell_wl,&raster_width,&raster_height);
            snprintf(row->value,sizeof(row->value),"%d × %d  ·  %u%%",shell_wl.width,shell_wl.height,
                     (scale*100+SHELL_SCALE_DENOMINATOR/2)/SHELL_SCALE_DENOMINATOR);
        }
    }
}

static struct {
    char home[PATH_LEN],free_space[64];
} desktop_system_storage;

static void desktop_system_read_storage(void){
    const char *path=g_get_home_dir();
    if(!path)path="";
    copy(desktop_system_storage.home,sizeof(desktop_system_storage.home),path);
    desktop_system_storage.free_space[0]=0;
    struct statvfs results;
    if(path[0]&&statvfs(path,&results)==0&&results.f_frsize&&results.f_bavail<=UINT64_MAX/results.f_frsize)
        human_bytes((uint64_t)results.f_bavail*results.f_frsize,desktop_system_storage.free_space,
                    sizeof(desktop_system_storage.free_space));
}

static void desktop_system_read(App *a){
    a->sys_row_count=0;
    char *distro=g_get_os_info(G_OS_INFO_KEY_PRETTY_NAME);
    desktop_system_row(a,"Operating system",distro?distro:desktop_state.os_name);
    g_free(distro);
    if(shell_wl.surface)desktop_system_row(a,"Session","Mainline Shell · Wayland");
    struct utsname kernel;
    bool have_kernel=uname(&kernel)==0;
    if(have_kernel)desktop_system_row(a,"Architecture",kernel.machine);
    if(shell_wl.surface)desktop_system_row(a,"Display",tr("Display unavailable"));
    FILE *cpu=fopen("/proc/cpuinfo","re");
    char line[512];
    if(cpu){
        while(fgets(line,sizeof(line),cpu)){
            char *value=strchr(line,':');
            if(!value)continue;
            *value++=0;
            const char *field=g_strstrip(line);
            if(!strcmp(field,"model name")||!strcmp(field,"cpu model")){
                desktop_system_row(a,"Processor",g_strstrip(value));
                break;
            }
        }
        fclose(cpu);
    }
    char available[48]="";
    FILE *memory=fopen("/proc/meminfo","re");
    if(memory){
        while(fgets(line,sizeof(line),memory)){
            unsigned long long kb;
            if(sscanf(line,"MemTotal: %llu",&kb)==1){
                char size[48];human_bytes(kb*1024u,size,sizeof(size));
                desktop_system_row(a,"Memory",size);
            }else if(sscanf(line,"MemAvailable: %llu",&kb)==1)human_bytes(kb*1024u,available,sizeof(available));
        }
        fclose(memory);
    }
    if(have_kernel)desktop_system_row(a,"Kernel",kernel.release);
    long online=sysconf(_SC_NPROCESSORS_ONLN);
    if(online>0){
        snprintf(line,sizeof(line),"%ld",online);
        desktop_system_row(a,"Logical CPUs online",line);
    }
    desktop_system_row(a,"Available memory",available);
    if(shell_wl.surface)desktop_system_row(a,"Wayland surface",tr("Unavailable"));
    desktop_system_update_output(a);
    if(desktop_own_glass_frame)desktop_system_read_storage();
}

static void desktop_system_button(App *a,Rect row,int id,int glyph,const char *label,int tone,int offset){
    desktop_settings_tile(a,row,id,12,tone);
    icon(a,glyph,row.x+10,row.y+10,20,ORANGE);
    desktop_settings_label(a,(Rect){row.x+38,row.y,row.w-44,row.h},DESKTOP_FONT_BODY,1,TEXT,tr(label));
    desktop_settings_control(a,row,id,true,label,offset);
}

static int desktop_system_storage_top(const App *a){
    return (int)a->sys_row_count*(SYSTEM_ROW_LP+SYSTEM_ROW_SPACING_LP)+SYSTEM_ROW_LP+2*DESKTOP_GRID_GAP_LP;
}

static void desktop_system_draw_fixed(App *a){
    Rect view=desktop_system_viewport(a);
    const int gap=DESKTOP_GRID_GAP_LP,row_height=SYSTEM_ROW_LP,stride=row_height+SYSTEM_ROW_SPACING_LP;
    a->page_content=desktop_system_storage_top(a)+SYSTEM_STORAGE_HEADER_LP+3*stride;
    a->page_scroll=MIN(a->page_scroll,page_max_scroll(a));
    desktop_settings.focus_count=0;
    if(view.x>DESKTOP_CONTENT_MARGIN_LP){
        Rect rail={DESKTOP_CONTENT_MARGIN_LP,view.y,138,3*stride+12};
        desktop_settings_tile(a,rail,0,17,-1);
        Rect item={rail.x+6,rail.y+6,rail.w-12,row_height};
        desktop_system_button(a,item,A_BACK,ICON_BACK,"Settings",-1,-1);
        item.y+=stride;
        desktop_system_button(a,item,D_SYSTEM_TOP,ICON_INFO,"Overview",0,-1);
        item.y+=stride;
        desktop_system_button(a,item,D_SYSTEM_STORAGE,A_STORAGE,"Storage",3,-1);
    }else{
        Rect back={view.x,DESKTOP_CAPTION_LP+gap,MIN(160,view.w),row_height};
        desktop_system_button(a,back,A_BACK,ICON_BACK,"Settings",-1,-1);
    }
    desktop_system_update_output(a);
    const int origin=view.y-(int)a->page_scroll;
    a->clip=view;a->clip_active=true;
    static const struct {const char *name;int glyph,tone;} facts[]={
        {"Operating system",ICON_LINUX,0},{"Session",ICON_MONITOR,3},{"Architecture",ICON_CPU,2},
        {"Display",ICON_MONITOR,1},{"Processor",ICON_CPU,5},{"Memory",ICON_RAM,4},
        {"Kernel",ICON_LAYERS,0},{"Logical CPUs online",ICON_CPU,3},{"Available memory",ICON_RAM,2},
        {"Wayland surface",ICON_MONITOR,4},
    };
    for(unsigned n=0;n<a->sys_row_count;n++){
        const SysRow *info=&a->sys_rows[n];
        Rect row={view.x,origin+(int)n*stride,view.w,row_height};
        if(row.y+row.h<=view.y||row.y>=view.y+view.h)continue;
        int left=CLAMP(row.w*44/100,105,205),icon_width=row.w>=350?40:8;
        int glyph=ICON_INFO,tone=0;
        for(unsigned f=0;f<G_N_ELEMENTS(facts);f++)if(!strcmp(info->label,facts[f].name)){
            glyph=facts[f].glyph;tone=facts[f].tone;
            break;
        }
        desktop_settings_tile(a,row,0,12,tone);
        if(icon_width>8)icon(a,glyph,row.x+10,row.y+9,22,ORANGE);
        desktop_settings_label(a,(Rect){row.x+icon_width,row.y,left-icon_width,row.h},DESKTOP_FONT_BODY,1,TEXT,tr(info->label));
        desktop_settings_label(a,(Rect){row.x+left+4,row.y,row.w-left-14,row.h},DESKTOP_FONT_BODY,1,TEXT,info->value);
    }
    Rect button={view.x,origin+(int)a->sys_row_count*stride,MIN(160,(view.w-gap)/2),row_height};
    desktop_system_button(a,button,A_REFRESH,ICON_ROTATE,"Refresh",-1,button.y-origin);
    if(view.x==DESKTOP_CONTENT_MARGIN_LP){
        button.x+=button.w+gap;
        desktop_system_button(a,button,D_SYSTEM_STORAGE,A_STORAGE,"Storage",1,button.y-origin);
    }

    int y=origin+desktop_system_storage_top(a);
    Rect section={view.x,y,view.w,SYSTEM_STORAGE_HEADER_LP+3*stride-4};
    desktop_settings_tile(a,section,0,16,-1);
    icon(a,A_STORAGE,section.x+12,y+7,20,ORANGE);
    desktop_settings_label(a,(Rect){section.x+39,y,section.w-48,SYSTEM_STORAGE_HEADER_LP},DESKTOP_FONT_TITLE,1,TEXT,tr("Storage"));
    Rect home={section.x+7,y+SYSTEM_STORAGE_HEADER_LP,section.w-14,row_height};
    desktop_settings_tile(a,home,0,12,0);
    icon(a,ICON_HOME,home.x+9,home.y+10,20,ORANGE);
    desktop_settings_label(a,(Rect){home.x+36,home.y,82,home.h},DESKTOP_FONT_BODY,1,TEXT,tr("Home folder"));
    desktop_settings_label(a,(Rect){home.x+120,home.y,home.w-128,home.h},DESKTOP_FONT_SECONDARY,1,TEXT,
                           desktop_system_storage.home[0]?desktop_system_storage.home:tr("Unavailable"));
    home.y+=stride;
    desktop_settings_label(a,(Rect){home.x+10,home.y,104,home.h},DESKTOP_FONT_SECONDARY,1,MUTED,tr("Free space"));
    desktop_settings_label(a,(Rect){home.x+120,home.y,home.w-128,home.h},DESKTOP_FONT_SECONDARY,1,TEXT,
                           desktop_system_storage.free_space[0]?desktop_system_storage.free_space:tr("Unavailable"));
    button=(Rect){home.x,home.y+stride,MIN(195,(home.w-gap)/2),row_height};
    desktop_system_button(a,button,D_SYSTEM_FILES,A_FILES,"Open in Files",-1,button.y-origin);
    button.x+=button.w+gap;
    desktop_system_button(a,button,D_SYSTEM_STORAGE_REFRESH,ICON_ROTATE,"Refresh volumes",1,button.y-origin);
    a->clip_active=false;
    scroll_indicator(a,(Rect){view.x+view.w+5,view.y,3,view.h},a->page_scroll,a->page_content,ORANGE);
}

static void desktop_system_render(App *a){
    if(desktop_system_fixed(a)){desktop_system_draw_fixed(a);return;}
    heading(a,"System information",NULL,true);
    int top=248,height=126;
    rounded(a,(Rect){28,top,664,(int)a->sys_row_count*height},26,PANEL);
    for(unsigned n=0;n<a->sys_row_count;n++){
        const SysRow *row=&a->sys_rows[n];
        int y=top+(int)n*height;
        if(n)line(a,52,y,668,y,1,LINE);
        text(a,52,y+14,0,MUTED,row->label);
        raw_text(true);ellipsis(a,52,y+58,616,1,TEXT,row->value);raw_text(false);
    }
    int buttons_y=top+(int)a->sys_row_count*height+30;
    button(a,(Rect){28,buttons_y,320,92},"Refresh",A_REFRESH,true,false,0);
    button(a,(Rect){372,buttons_y,320,92},"Storage",A_STORAGE,ui_free(a),false,0);
}

static bool desktop_system_action(App *a,int id){
    if(id==A_SYSTEM||(a->screen==SYSTEM&&id==A_REFRESH)){
        desktop_system_read(a);
        if(a->screen!=SYSTEM){a->page_scroll=0;screen(a,SYSTEM);}
        a->dirty=true;
        return true;
    }
    if(a->screen!=SYSTEM)return false;
    if(id==D_SYSTEM_TOP||id==D_SYSTEM_STORAGE){page_scroll_to(a,id==D_SYSTEM_TOP?0:desktop_system_storage_top(a));return true;}
    if(id==D_SYSTEM_STORAGE_REFRESH){desktop_system_read_storage();a->dirty=true;return true;}
    if(id==D_SYSTEM_FILES){
        char *argv[]={"mainline-shell","--desktop-page","files",NULL};
        if(!g_spawn_async(NULL,argv,NULL,G_SPAWN_SEARCH_PATH,NULL,NULL,NULL,NULL))toast(a,"Desktop services are unavailable");
        return true;
    }
    if(id==A_STORAGE)return desktop_action(a,A_FILES);
    if(id==A_BACK){screen(a,came_from(a,POWER));return true;}
    return false;
}
#endif

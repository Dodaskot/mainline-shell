/* SPDX-License-Identifier: MIT */
static struct {
    char path[PATH_LEN];
    struct stat st;
    bool custom;
    uint64_t checked;
    cairo_surface_t *original,*scaled;
    uint32_t bg;
} chrome_wallpaper;

static void chrome_wallpaper_reset(void){
    if(chrome_wallpaper.original)cairo_surface_destroy(chrome_wallpaper.original);
    if(chrome_wallpaper.scaled)cairo_surface_destroy(chrome_wallpaper.scaled);
    chrome_wallpaper.original=chrome_wallpaper.scaled=NULL;
}
static cairo_status_t chrome_wallpaper_read(void *data,unsigned char *dst,unsigned bytes){
    return fread(dst,1,bytes,(FILE *)data)==bytes?CAIRO_STATUS_SUCCESS:CAIRO_STATUS_READ_ERROR;
}
/* A settings wallpaper can be replaced concurrently. Validate and decode the same open file. */
static cairo_surface_t *chrome_wallpaper_decode(const char *path,bool custom){
    int fd=open(path,O_RDONLY|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK);
    if(fd<0)return NULL;
    FILE *file=fdopen(fd,"rb");
    if(!file){close(fd);return NULL;}
    struct stat st;
    uint8_t header[24];uint32_t w=0,h=0;
    bool valid=!fstat(fd,&st)&&S_ISREG(st.st_mode)&&(!custom||st.st_uid==getuid())&&st.st_size>0&&st.st_size<=20*1024*1024&&
        fread(header,1,sizeof(header),file)==sizeof(header)&&!memcmp(header,"\x89PNG\r\n\x1a\n\0\0\0\rIHDR",16);
    if(valid){
        memcpy(&w,header+16,4);memcpy(&h,header+20,4);w=GUINT32_FROM_BE(w);h=GUINT32_FROM_BE(h);
        unsigned limit=custom?2560u:8192u;
        valid=w&&h&&w<=limit&&h<=limit&&!fseek(file,0,SEEK_SET);
    }
    cairo_surface_t *surface=valid?cairo_image_surface_create_from_png_stream(chrome_wallpaper_read,file):NULL;
    fclose(file);
    if(surface&&cairo_surface_status(surface)!=CAIRO_STATUS_SUCCESS){cairo_surface_destroy(surface);surface=NULL;}
    return surface;
}

static void chrome_wallpaper_check(App *a){
    if(chrome_wallpaper.checked&&a->now<chrome_wallpaper.checked+500)return;
    chrome_wallpaper.checked=a->now;
    char path[PATH_LEN]="";struct stat st={0};
    bool custom=desktop_wallpaper_path(path,sizeof(path))&&lstat(path,&st)==0&&S_ISREG(st.st_mode)&&st.st_uid==getuid();
    if(!custom){
        path[0]=0;memset(&st,0,sizeof(st));
        if(!strcmp(ui_theme->code,"daylight")||!strcmp(ui_theme->code,"aurora")){
            const char *lib=getenv("MAINLINE_SHELL_LIBDIR");
            snprintf(path,sizeof(path),"%s/wallpaper-%s.png",lib?lib:"/usr/lib/mainline-shell",ui_theme->code);
            if(stat(path,&st)<0)path[0]=0;
        }
    }
    const struct stat *last=&chrome_wallpaper.st;
    if(chrome_wallpaper.bg==BG&&chrome_wallpaper.custom==custom&&!strcmp(path,chrome_wallpaper.path)&&
       st.st_dev==last->st_dev&&st.st_ino==last->st_ino&&st.st_size==last->st_size&&
       st.st_mtim.tv_sec==last->st_mtim.tv_sec&&st.st_mtim.tv_nsec==last->st_mtim.tv_nsec)return;
    chrome_wallpaper_reset();
    chrome_wallpaper.st=st;chrome_wallpaper.custom=custom;chrome_wallpaper.bg=BG;
    copy(chrome_wallpaper.path,sizeof(chrome_wallpaper.path),path);
    if(*path)chrome_wallpaper.original=chrome_wallpaper_decode(path,custom);
    if(custom&&!chrome_wallpaper.original&&(!strcmp(ui_theme->code,"daylight")||!strcmp(ui_theme->code,"aurora"))){
        const char *lib=getenv("MAINLINE_SHELL_LIBDIR");
        snprintf(path,sizeof(path),"%s/wallpaper-%s.png",lib?lib:"/usr/lib/mainline-shell",ui_theme->code);
        chrome_wallpaper.original=chrome_wallpaper_decode(path,false);
    }
    shell_wl_surface_damage(chrome.wall);
}
static void chrome_wallpaper_finish(ShellWlSurface *s,App *a,ShellWlBuffer *b,const ShellRasterGrid *grid){
    (void)s;(void)a;(void)grid;
    int w=b->width,h=b->height;
    cairo_surface_t *src=chrome_wallpaper.original,*cache=chrome_wallpaper.scaled;
    if(!src){
        for(size_t i=0,n=(size_t)w*h;i<n;i++)b->pixels[i]=BG|0xff000000u;
        return;
    }
    if(!cache||cairo_image_surface_get_width(cache)!=w||cairo_image_surface_get_height(cache)!=h){
        if(cache)cairo_surface_destroy(cache);
        chrome_wallpaper.scaled=cache=cairo_image_surface_create(CAIRO_FORMAT_RGB24,w,h);
        cairo_t *cr=cairo_create(cache);
        cairo_set_source_rgb(cr,((BG>>16)&255)/255.,((BG>>8)&255)/255.,(BG&255)/255.);
        cairo_paint(cr);
        int iw=cairo_image_surface_get_width(src),ih=cairo_image_surface_get_height(src);
        double scale=MAX((double)w/iw,(double)h/ih);
        cairo_translate(cr,(w-scale*iw)/2,(h-scale*ih)/2);cairo_scale(cr,scale,scale);
        cairo_set_source_surface(cr,src,0,0);
        cairo_pattern_set_filter(cairo_get_source(cr),CAIRO_FILTER_BILINEAR);
        cairo_pattern_set_extend(cairo_get_source(cr),CAIRO_EXTEND_PAD);
        cairo_paint(cr);cairo_destroy(cr);cairo_surface_flush(cache);
    }
    if(cairo_surface_status(cache)==CAIRO_STATUS_SUCCESS)memcpy(b->pixels,cairo_image_surface_get_data(cache),(size_t)w*h*4);
    else for(size_t i=0,n=(size_t)w*h;i<n;i++)b->pixels[i]=BG|0xff000000u;
}
static void chrome_wallpaper_patch(App *a,const ShellWlSurface *s,Rect strip,Rect placed){
    cairo_surface_t *image=chrome_wallpaper.original;
    if(!image)return;
    int iw=cairo_image_surface_get_width(image),ih=cairo_image_surface_get_height(image);
    double scale=MAX((double)s->width/iw,(double)s->height/ih);
    cairo_surface_t *target=cairo_image_surface_create_for_data((unsigned char *)a->pixels,CAIRO_FORMAT_RGB24,NW,NH,NW*4);
    cairo_t *cr=cairo_create(target);
    cairo_scale(cr,canvas_unit,canvas_unit);
    cairo_rectangle(cr,strip.x,strip.y,strip.w,strip.h);
    cairo_clip(cr);
    cairo_translate(cr,strip.x-placed.x+(s->width-scale*iw)/2,strip.y-placed.y+(s->height-scale*ih)/2);
    cairo_scale(cr,scale,scale);
    cairo_set_source_surface(cr,image,0,0);
    cairo_pattern_set_filter(cairo_get_source(cr),CAIRO_FILTER_BILINEAR);
    cairo_pattern_set_extend(cairo_get_source(cr),CAIRO_EXTEND_PAD);
    cairo_paint(cr);
    cairo_destroy(cr);
    cairo_surface_flush(target);
    cairo_surface_destroy(target);
}

static void chrome_wall_render(ShellWlSurface *s,App *a){
    const int stride_x=DESKTOP_ITEM_W+DESKTOP_ITEM_GAP,stride_y=DESKTOP_ITEM_H+DESKTOP_ITEM_GAP;
    int top=chrome.top_height+16;
    int cols=MAX(0,(s->width-DESKTOP_ITEM_GAP)/stride_x);
    int rows=MAX(0,(s->height-top-CHROME_DOCK_HEIGHT-CHROME_DOCK_GAP)/stride_y);
    if(!cols||!rows)return;
    int used[DESKTOP_ITEM_CAPACITY],count=0;
    for(int i=0;i<desktop_items.count;i++){
        const DesktopItem *item=&desktop_items.items[i];
        int preferred_col=CLAMP(item->x/stride_x,0,cols-1);
        int preferred_row=CLAMP((item->y-top)/stride_y,0,rows-1);
        int slot=-1,best=INT_MAX;
        for(int p=0;p<cols*rows;p++){
            bool occupied=false;
            for(int j=0;j<count;j++)if(used[j]==p){occupied=true;break;}
            if(occupied)continue;
            int distance=abs(p%cols-preferred_col)+abs(p/cols-preferred_row);
            if(distance<best){best=distance;slot=p;if(!distance)break;}
        }
        if(slot<0)break;
        Rect placed={DESKTOP_ITEM_GAP+slot%cols*stride_x,top+slot/cols*stride_y,DESKTOP_ITEM_W,DESKTOP_ITEM_H};
        const int bleed=DESKTOP_ITEM_GAP/2;
        Rect region={placed.x-bleed,placed.y-bleed,placed.w+2*bleed,placed.h+2*bleed};
        Rect strip=shell_wl_surface_strip(s,region.x,region.y,region.w,region.h);
        if(!strip.w)break;
        used[count++]=slot;
        chrome_wallpaper_patch(a,s,strip,region);
        if(gg_mode){
            for(int y=nx(strip.y);y<nx(strip.y+strip.h);y++)
                memcpy(gg.under+(size_t)y*GG_STRIDE,a->pixels+(size_t)y*NW,(size_t)nx(strip.w)*4);
        }
        desktop_item_draw(a,(Rect){strip.x+bleed,strip.y+bleed,placed.w,placed.h},item,i);
    }
}

static bool chrome_wall_action(ShellWlSurface *s,App *a,int action){
    (void)s;(void)a;
    int index=action-DESKTOP_ITEM_FIRST;
    if(index<0||index>=desktop_items.count)return false;
    const DesktopItem *item=&desktop_items.items[index];
    if(!item->widget){
        if(!strcmp(item->id,"app:home"))chrome_popup_open("home");
        else chrome_ipc_action("launch",item->id+4);
    }else if(!strcmp(item->id,"widget:volume"))chrome_popup_open("audio");
    else if(!strcmp(item->id,"widget:network"))chrome_popup_open("wifi");
    else if(!strcmp(item->id,"widget:clock"))chrome_popup_open("home");
    else{
        chrome_anchor_x=(int)s->pointer_x;chrome_anchor_y=(int)s->pointer_y;
        copy(desktop_items.selected,sizeof(desktop_items.selected),item->id);
        chrome_popup_open("desktop-item-menu");
    }
    return true;
}

static bool chrome_wall_pointer(ShellWlSurface *s,App *a,ShellWlPointerEvent event,double x,double y,uint32_t button){
    if(desktop_items.moving[0]&&event==SHELL_WL_PRESS){
        if(button==BTN_LEFT)desktop_item_change("desktop-move",desktop_items.moving,(int)x,(int)y);
        desktop_items.moving[0]=0;
        return true;
    }
    if(event==SHELL_WL_PRESS&&button==BTN_RIGHT){
        chrome_anchor_x=(int)x;chrome_anchor_y=(int)y;
        desktop_items.add_x=(int)x;desktop_items.add_y=(int)y;
        int hit=shell_wl_surface_hit(s,x,y);
        int index=hit>=0?s->buttons[hit].action-DESKTOP_ITEM_FIRST:-1;
        if(index>=0&&index<desktop_items.count){
            copy(desktop_items.selected,sizeof(desktop_items.selected),desktop_items.items[index].id);
            chrome_popup_open("desktop-item-menu");
        }else chrome_popup_open("desktop-menu");
        return true;
    }
    (void)a;
    return false;
}
static const char *chrome_wall_description(ShellWlSurface *s,int action){
    (void)s;
    int index=action-DESKTOP_ITEM_FIRST;
    if(index<0||index>=desktop_items.count||strcmp(desktop_items.items[index].id,"widget:resources"))return "";
    char lines[3][64];
    desktop_resource_widget_lines(lines);
    static char description[192];
    snprintf(description,sizeof(description),"%s\n%s\n%s",lines[0],lines[1],lines[2]);
    return description;
}
static const ShellWlSurfaceOps chrome_wall_ops={
    .background=chrome_wallpaper_finish,.render=chrome_wall_render,.action=chrome_wall_action,.pointer=chrome_wall_pointer,
    .description=chrome_wall_description
};

static void chrome_shadow_finish(ShellWlSurface *s,App *a,ShellWlBuffer *b,const ShellRasterGrid *grid){
    (void)a;(void)grid;
    double fade=MAX(1.,40.*b->width/s->width);
    bool light=fx_light();
    for(int y=0;y<b->height;y++){
        double depth=(y+.5)/b->height;
        double alpha=depth*depth*(light?56.:108.);
        uint32_t *row=&b->pixels[(size_t)y*b->width];
        for(int x=0;x<b->width;x++){
            double end=MIN(1.,MIN(x+.5,b->width-x-.5)/fade);
            uint32_t opacity=(unsigned)lround(alpha*end);
            row[x]=opacity<<24;
            if(light)row[x]|=((opacity*43/255)<<16)|((opacity*54/255)<<8)|(opacity*102/255);
        }
    }
}
static const ShellWlSurfaceOps chrome_shadow_ops={.finish=chrome_shadow_finish};

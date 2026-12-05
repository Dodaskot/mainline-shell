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
static bool chrome_wall_pointer(ShellWlSurface *s,App *a,ShellWlPointerEvent event,double x,double y,uint32_t button){
    (void)s;(void)a;
    if(event==SHELL_WL_PRESS&&button==BTN_RIGHT){
        chrome_anchor_x=(int)x;chrome_anchor_y=(int)y;
        chrome_popup_open("desktop-menu");
    }
    return true;
}
static const ShellWlSurfaceOps chrome_wall_ops={.finish=chrome_wallpaper_finish,.pointer=chrome_wall_pointer};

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

/* SPDX-License-Identifier: MIT
 * Application icons rastered at the device's own pixels, without GTK: an SVG is drawn by librsvg at the exact size
 * (librsvg uses cairo and pango, never GTK), a PNG / XPM-free bitmap is decoded by stb_image and resampled with
 * premultiplied alpha, an area (box) filter when it shrinks and a bilinear one when it grows. Nothing is ever picked
 * by its nearest neighbour.
 *
 *   icon_raster(path, size)          SIZE x SIZE straight RGBA of the file at PATH (cached), or NULL
 *   icon_raster_draw(a, x, y, size, path)   that picture at (x, y) lp of the canvas, SIZE lp square at canvas density
 *   icon_resample(src, sw, sh, dst, dw, dh)  the filter itself
 */
#ifndef MAINLINE_ICON_RASTER_H
#define MAINLINE_ICON_RASTER_H
#include <librsvg/rsvg.h>

/* SRC (SW x SH straight RGBA) into DST (DW x DH straight RGBA): each destination pixel averages the source area it
   covers, weighted by coverage and by alpha (premultiplied), or interpolates between the four nearest centres when
   the picture grows. */
static void icon_resample(const uint8_t *src,int sw,int sh,uint8_t *dst,int dw,int dh){
    if(sw<=0||sh<=0||dw<=0||dh<=0)return;
    double fx=(double)sw/dw,fy=(double)sh/dh;
    for(int y=0;y<dh;y++)for(int x=0;x<dw;x++){
        double sum[4]={0,0,0,0},weight=0;
        if(fx>1.0||fy>1.0){
            double x0=x*fx,x1=(x+1)*fx,y0=y*fy,y1=(y+1)*fy;
            if(fx<=1.0){double c=(x+.5)*fx;x0=c-.5;x1=c+.5;}
            if(fy<=1.0){double c=(y+.5)*fy;y0=c-.5;y1=c+.5;}
            for(int sy=(int)floor(y0);sy<(int)ceil(y1);sy++){
                double wy=fmin(y1,sy+1.0)-fmax(y0,(double)sy);
                if(wy<=0)continue;
                int cy=CLAMP(sy,0,sh-1);
                for(int sx=(int)floor(x0);sx<(int)ceil(x1);sx++){
                    double wx=fmin(x1,sx+1.0)-fmax(x0,(double)sx);
                    if(wx<=0)continue;
                    const uint8_t *p=src+4*((size_t)cy*sw+CLAMP(sx,0,sw-1));
                    double w=wx*wy,alpha=p[3]/255.0;
                    sum[0]+=p[0]*alpha*w;sum[1]+=p[1]*alpha*w;sum[2]+=p[2]*alpha*w;sum[3]+=alpha*w;weight+=w;
                }
            }
        }else{
            double sx=(x+.5)*fx-.5,sy=(y+.5)*fy-.5;
            int ix=(int)floor(sx),iy=(int)floor(sy);double tx=sx-ix,ty=sy-iy;
            for(int k=0;k<4;k++){
                int px=CLAMP(ix+(k&1),0,sw-1),py=CLAMP(iy+(k>>1),0,sh-1);
                double w=((k&1)?tx:1.0-tx)*((k>>1)?ty:1.0-ty);
                const uint8_t *p=src+4*((size_t)py*sw+px);
                double alpha=p[3]/255.0;
                sum[0]+=p[0]*alpha*w;sum[1]+=p[1]*alpha*w;sum[2]+=p[2]*alpha*w;sum[3]+=alpha*w;weight+=w;
            }
        }
        uint8_t *out=dst+4*((size_t)y*dw+x);
        double coverage=weight>0?sum[3]/weight:0;
        if(coverage<=0){out[0]=out[1]=out[2]=out[3]=0;continue;}
        for(int c=0;c<3;c++)out[c]=(uint8_t)CLAMP((int)lround(sum[c]/sum[3]),0,255);
        out[3]=(uint8_t)CLAMP((int)lround(coverage*255.0),0,255);
    }
}

static bool icon_raster_svg(const char *path,int size,uint8_t *rgba){
    GError *error=NULL;
    RsvgHandle *handle=rsvg_handle_new_from_file(path,&error);
    if(!handle){g_clear_error(&error);return false;}
    cairo_surface_t *target=cairo_image_surface_create(CAIRO_FORMAT_ARGB32,size,size);
    cairo_t *cr=cairo_create(target);
    RsvgRectangle viewport={0,0,size,size};
    bool drawn=rsvg_handle_render_document(handle,cr,&viewport,&error);
    g_clear_error(&error);
    cairo_destroy(cr);cairo_surface_flush(target);
    if(drawn&&cairo_surface_status(target)==CAIRO_STATUS_SUCCESS){
        const uint8_t *data=cairo_image_surface_get_data(target);
        int stride=cairo_image_surface_get_stride(target);
        for(int y=0;y<size;y++)for(int x=0;x<size;x++){
            uint32_t p=*(const uint32_t *)(data+(size_t)y*stride+4*(size_t)x);
            unsigned alpha=p>>24;uint8_t *out=rgba+4*((size_t)y*size+x);
            if(!alpha){out[0]=out[1]=out[2]=out[3]=0;continue;}
            out[0]=(uint8_t)MIN(255u,(((p>>16)&255u)*255u+alpha/2)/alpha);
            out[1]=(uint8_t)MIN(255u,(((p>>8)&255u)*255u+alpha/2)/alpha);
            out[2]=(uint8_t)MIN(255u,((p&255u)*255u+alpha/2)/alpha);
            out[3]=(uint8_t)alpha;
        }
    }
    cairo_surface_destroy(target);
    g_object_unref(handle);
    return drawn;
}

/* A bitmap icon fitted into SIZE x SIZE: its aspect kept, centred. */
static bool icon_raster_bitmap(const char *path,int size,uint8_t *rgba){
    int width=0,height=0,channels=0;
    gchar *data=NULL;gsize length=0;
    if(!g_file_get_contents(path,&data,&length,NULL))return false;
    stbi_uc *pixels=length<=8u*1024u*1024u?stbi_load_from_memory((const stbi_uc *)data,(int)length,&width,&height,&channels,4):NULL;
    g_free(data);
    if(!pixels)return false;
    bool ok=width>0&&height>0&&width<=4096&&height<=4096;
    if(ok){
        memset(rgba,0,(size_t)size*size*4);
        int dw=width>=height?size:MAX(1,(int)lround((double)size*width/height));
        int dh=height>=width?size:MAX(1,(int)lround((double)size*height/width));
        uint8_t *fitted=malloc((size_t)dw*dh*4);
        ok=fitted!=NULL;
        if(ok){
            if(dw==width&&dh==height)memcpy(fitted,pixels,(size_t)dw*dh*4);
            else icon_resample(pixels,width,height,fitted,dw,dh);
            int left=(size-dw)/2,top=(size-dh)/2;
            for(int y=0;y<dh;y++)memcpy(rgba+4*((size_t)(top+y)*size+left),fitted+4*(size_t)y*dw,(size_t)dw*4);
            free(fitted);
        }
    }
    stbi_image_free(pixels);
    return ok;
}

/* PATH at SIZE x SIZE into RGBA (straight alpha). Only regular files up to 8 MiB are read. */
static bool icon_raster_file(const char *path,int size,uint8_t *rgba){
    if(!path||path[0]!='/'||size<=0||size>1024)return false;
    struct stat st;
    if(stat(path,&st)<0||!S_ISREG(st.st_mode)||st.st_size<=0||st.st_size>8*1024*1024)return false;
    if(g_str_has_suffix(path,".svg")||g_str_has_suffix(path,".svgz"))return icon_raster_svg(path,size,rgba);
    return icon_raster_bitmap(path,size,rgba);
}

enum { ICON_RASTER_CACHE=64 };
static struct { char path[PATH_LEN]; int size; uint8_t *rgba; bool failed; uint64_t used; } icon_raster_cache[ICON_RASTER_CACHE];
static uint64_t icon_raster_clock;
static const uint8_t *icon_raster(const char *path,int size){
    if(!path||!*path||size<=0||size>1024)return NULL;
    int slot=0;
    for(int n=0;n<ICON_RASTER_CACHE;n++){
        if(icon_raster_cache[n].size==size&&!strcmp(icon_raster_cache[n].path,path)){
            icon_raster_cache[n].used=++icon_raster_clock;
            return icon_raster_cache[n].failed?NULL:icon_raster_cache[n].rgba;
        }
        if(icon_raster_cache[n].used<icon_raster_cache[slot].used)slot=n;
    }
    free(icon_raster_cache[slot].rgba);
    icon_raster_cache[slot].rgba=malloc((size_t)size*size*4);
    copy(icon_raster_cache[slot].path,sizeof(icon_raster_cache[slot].path),path);
    icon_raster_cache[slot].size=size;icon_raster_cache[slot].used=++icon_raster_clock;
    icon_raster_cache[slot].failed=!icon_raster_cache[slot].rgba||!icon_raster_file(path,size,icon_raster_cache[slot].rgba);
    return icon_raster_cache[slot].failed?NULL:icon_raster_cache[slot].rgba;
}

static void icon_raster_blit(uint32_t *pixels,int pitch,Bounds clip,int x0,int y0,const uint8_t *rgba,int size)
{
    for(int y=MAX(y0,clip.y0);y<MIN(y0+size,clip.y1);y++)for(int x=MAX(x0,clip.x0);x<MIN(x0+size,clip.x1);x++){
        const uint8_t *p=rgba+4*((size_t)(y-y0)*size+x-x0);
        if(!p[3])continue;
        uint32_t color=(uint32_t)p[0]<<16|(uint32_t)p[1]<<8|p[2];
        uint32_t *dst=pixels+(size_t)y*pitch+x;
        *dst=canvas_blend(*dst,color,p[3]);
    }
}

/* The icon at PATH as a symbol of the canvas: (X, Y) and SIZE in layout units, rastered at nx(SIZE) pixels.
   Under Maximum's GPU glass it lies under the glass, as every application picture does. */
static bool icon_raster_draw(App *a,int x,int y,int size,const char *path){
    int pixels=nx(size);
    const uint8_t *rgba=icon_raster(path,pixels);
    if(!rgba)return false;
    bool previous_symbols=optical_symbols;
    if(glass_max_gpu())optical_symbols=true;
    canvas_rgba(a->pixels,canvas_bounds(a),nx(x),nx(y),rgba,pixels,pixels);
    optical_symbols=previous_symbols;
    glass_art_under(a,(Rect){x,y,size,size},false);
    return true;
}
#endif

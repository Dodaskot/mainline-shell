/* SPDX-License-Identifier: MIT
 * The renderer's icon pipeline (icon_theme.h, icon_raster.h) for shell/tests/test_icon_pipeline.py:
 *   icon-pipeline-test lookup NAME SIZE SCALE      the theme's file for NAME (the theme from MAINLINE_ICON_THEME)
 *   icon-pipeline-test app APP_ID SIZE             a desktop entry's id, name and icon file
 *   icon-pipeline-test raster PATH SIZE OUT        SIZE x SIZE straight RGBA bytes of the file
 *   icon-pipeline-test filter                      the resampling filter's own checks (no nearest-neighbour steps)
 */
#define main recovery_main_for_icon_test
#include "recovery_ui.c"
#undef main
#include <assert.h>

/* A shrink by a non-integer ratio must blend: a 1-pixel black and white stripe pattern averages to grey everywhere,
   where picking the nearest source pixel keeps pure black and white columns. */
static void filter_shrink(void){
    enum { S=128, D=72 };
    static uint8_t src[S*S*4],dst[D*D*4];
    for(int y=0;y<S;y++)for(int x=0;x<S;x++){uint8_t v=(x&1)?255:0;uint8_t *p=src+4*(y*S+x);p[0]=p[1]=p[2]=v;p[3]=255;}
    icon_resample(src,S,S,dst,D,D);
    int extremes=0;
    for(int i=0;i<D*D;i++){int v=dst[4*i];if(v<40||v>215)extremes++;assert(dst[4*i+3]==255);}
    printf("filter shrink 128->72 stripes: extremes=%d of %d\n",extremes,D*D);
    assert(extremes==0);
}
/* A growth interpolates: a 16-pixel ramp grown to 72 changes by a few levels per pixel and never stays flat for the
   4-5 pixels a nearest-neighbour copy repeats each source pixel. */
static void filter_grow(void){
    enum { S=16, D=72 };
    static uint8_t src[S*S*4],dst[D*D*4];
    for(int y=0;y<S;y++)for(int x=0;x<S;x++){uint8_t *p=src+4*(y*S+x);p[0]=p[1]=p[2]=(uint8_t)(x*17);p[3]=255;}
    icon_resample(src,S,S,dst,D,D);
    int worst=0,run=0,longest=0;
    for(int x=1;x<D;x++){
        int step=abs(dst[4*(36*D+x)]-dst[4*(36*D+x-1)]);
        worst=MAX(worst,step);
        run=step?0:run+1;
        if(x>=4&&x<D-4)longest=MAX(longest,run);
    }
    printf("filter grow 16->72 ramp: largest step=%d longest flat run inside=%d\n",worst,longest);
    assert(worst<=5&&longest<=1);
}
/* Alpha is premultiplied: an opaque red pixel beside a transparent green one gives red at half coverage, no green or
   dark fringe. */
static void filter_alpha(void){
    uint8_t src[2*1*4]={255,0,0,255, 0,255,0,0},dst[4];
    icon_resample(src,2,1,dst,1,1);
    printf("filter alpha: %d %d %d %d\n",dst[0],dst[1],dst[2],dst[3]);
    assert(dst[0]==255&&dst[1]==0&&dst[2]==0&&dst[3]>=126&&dst[3]<=129);
}

int main(int argc,char **argv){
    if(argc>=5&&!strcmp(argv[1],"lookup")){
        char path[PATH_MAX]="";
        bool found=icon_theme_lookup(argv[2],atoi(argv[3]),atoi(argv[4]),path,sizeof(path));
        printf("%s\n",found?path:"");
        return 0;
    }
    if(argc>=4&&!strcmp(argv[1],"app")){
        char id[256],name[256],icon[PATH_MAX];
        bool found=icon_theme_app(argv[2],atoi(argv[3]),id,sizeof(id),name,sizeof(name),icon,sizeof(icon));
        printf("%s\n%s\n%s\n",id,name,found?icon:"");
        return 0;
    }
    if(argc>=5&&!strcmp(argv[1],"raster")){
        int size=atoi(argv[3]);
        uint8_t *rgba=malloc((size_t)size*size*4);
        if(!rgba||!icon_raster_file(argv[2],size,rgba))return 1;
        FILE *out=fopen(argv[4],"wb");
        if(!out||fwrite(rgba,4,(size_t)size*size,out)!=(size_t)size*size)return 1;
        fclose(out);free(rgba);
        return 0;
    }
    if(argc>=2&&!strcmp(argv[1],"filter")){
        filter_shrink();filter_grow();filter_alpha();
        return 0;
    }
    fprintf(stderr,"lookup NAME SIZE SCALE | app APP_ID SIZE | raster PATH SIZE OUT | filter\n");
    return 2;
}

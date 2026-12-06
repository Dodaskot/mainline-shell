/* SPDX-License-Identifier: MIT
 * Exercise Maximum inlay optics on the output raster with pane geometry
 * originally recorded on the material canvas. Compare a native reference
 * and the existing lower-resolution draw followed by scaling. */
#define _GNU_SOURCE
#include <assert.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include "glass_dma_ui.h"
#include "gpu/glass_gpu.h"

enum { ROOT_WIDTH=80, ROOT_HEIGHT=120, CANVAS_WIDTH=120, CANVAS_HEIGHT=180,
       MAX_WIDTH=160, MAX_HEIGHT=240 };
static uint32_t room[MAX_WIDTH*MAX_HEIGHT], frame[MAX_WIDTH*MAX_HEIGHT], under[MAX_WIDTH*MAX_HEIGHT];
static uint8_t readback[MAX_WIDTH*MAX_HEIGHT*4];

typedef struct {int width,height;} Size;
typedef struct {float azimuth,slope;uint32_t surface_flags;} Pose;
typedef struct {unsigned changed,inlay,large,large_inlay,max_delta;} Difference;

static void paint_backing(Size size){
    for(int y=0;y<size.height;y++)for(int x=0;x<size.width;x++){
        size_t i=(size_t)y*size.width+x;
        int px=x*MAX_WIDTH/size.width,py=y*MAX_HEIGHT/size.height;
        uint32_t paper=py<12?0x00b65739u:py>=MAX_HEIGHT-12?0x004b6487u:0x00d0e3f3u;
        room[i]=paper;
        bool pane=px>=16&&px<144&&py>=72&&py<144;
        int ink_x=px-36,ink_y=py-93;
        bool edge=ink_x<2||ink_x>=22||ink_y<2||ink_y>=27;
        bool lines=ink_x>=7&&ink_x<17&&(ink_y==9||ink_y==16||ink_y==21);
        bool print=ink_x>=0&&ink_x<24&&ink_y>=0&&ink_y<29&&(edge||lines);
        uint32_t color=print?0x00353e83u:paper;
        frame[i]=color|(pane?0xff000000u:0);
        under[i]=color|(print?0xff000000u:0);
    }
}

static GgPane fixture_pane(Size size){
    float scale=(float)size.width/MAX_WIDTH;
    return (GgPane){
        .box={16*scale,72*scale,144*scale,144*scale},.clip={0,0,size.width,size.height},
        .radius=16*scale,.bevel=20*scale,.thick=.95f,.kind=GG_INLAID_BUTTON,
        .tint={.86f,.91f,1.f,.34f},.glow={.82f,.9f,1.f,12*scale},
        .body=.40f,.band=.70f,.rim=1.f,.hot=.65f,
    };
}

static void read_pixels(GgGLuint target,Size size,uint32_t *pixels){
    gg_glBindFramebuffer(GG_GL_FRAMEBUFFER,target);
    gg_glReadPixels(0,0,size.width,size.height,GG_GL_RGBA,GG_GL_UNSIGNED_BYTE,readback);
    assert(gg_glGetError()==0);
    for(int y=0;y<size.height;y++)for(int x=0;x<size.width;x++){
        const uint8_t *sample=readback+((size_t)(size.height-1-y)*size.width+x)*4;
        pixels[(size_t)y*size.width+x]=(uint32_t)sample[0]<<16|(uint32_t)sample[1]<<8|sample[2];
    }
}

static void render(Size source,Size output,bool project,const Pose *poses,int count,uint32_t *pixels){
    static Gg gpu;
    if(!gg_start(&gpu,source.width,source.height)){
        fprintf(stderr,"GPU unavailable: %s\n",gpu.error);
        exit(4);
    }
    paint_backing(source);
    gg_upload(&gpu,frame,under,room);
    GgPane pane=fixture_pane(source);
    GgGLuint target=gpu.back_fbo;
    if(project){
        gg_scale_pane(&pane,(float)output.width/source.width);
        paint_backing(output);
        gg_glPixelStorei(GG_GL_UNPACK_ROW_LENGTH,0);
        gpu.frame=gg_texture(output.width,output.height,frame,GG_GL_NEAREST);
        gpu.under=gg_texture(output.width,output.height,under,GG_GL_LINEAR);
        /* Sidewalls can sample the surrounding page past the local backing. */
        gpu.room=gg_texture(output.width,output.height,room,GG_GL_LINEAR);
        GgGLuint image=gg_texture(output.width,output.height,NULL,GG_GL_NEAREST);
        gg_glGenFramebuffers(1,&target);
        gg_glBindFramebuffer(GG_GL_FRAMEBUFFER,target);
        gg_glFramebufferTexture2D(GG_GL_FRAMEBUFFER,GG_GL_COLOR_ATTACHMENT0,GG_GL_TEXTURE_2D,image,0);
        assert(gg_glCheckFramebufferStatus(GG_GL_FRAMEBUFFER)==GG_GL_FRAMEBUFFER_COMPLETE);
        gpu.w=output.width;
        gpu.h=output.height;
    }
    gg_panes(&gpu,&pane,1,(float)CANVAS_WIDTH/output.width);
    assert(gpu.buttons==1&&gpu.inlaid[0]);
    for(int i=0;i<count;i++){
        GgShared pose={.view_serial=1,.view_slope={poses[i].slope,poses[i].slope*.25f}};
        gg_view_pose(&gpu,&pose,1);
        gg_surface_policy(&gpu,poses[i].surface_flags);
        gg_draw_optics(&gpu,&gg_look_default,poses[i].azimuth,36.f,.86f,target,0,output.width,output.height);
        read_pixels(target,output,pixels+(size_t)i*output.width*output.height);
    }
    fprintf(stderr,"%s · %d×%d canvas → %d×%d output\n",gpu.renderer,
            source.width,source.height,output.width,output.height);
    gg_stop(&gpu);
}

static void render_service(const char *helper,Size canvas,Size output,const Pose *poses,int count,uint32_t *pixels){
    size_t bytes=(size_t)gg_shared_size(output.width,output.height);
    size_t slot=(size_t)gg_frame_slot(output.width,output.height);
    int memory=memfd_create("glass-native-test",MFD_CLOEXEC|MFD_ALLOW_SEALING);
    assert(memory>=0&&ftruncate(memory,(off_t)bytes)==0&&fcntl(memory,F_ADD_SEALS,F_SEAL_SHRINK)==0);
    GgShared *shared=mmap(NULL,bytes,PROT_READ|PROT_WRITE,MAP_SHARED,memory,0);
    assert(shared!=MAP_FAILED);
    shared->magic=GG_MAGIC;
    shared->w=output.width;
    shared->h=output.height;
    shared->look=gg_look_default;
    shared->panes[0]=fixture_pane(canvas);
    gg_scale_pane(&shared->panes[0],(float)output.width/canvas.width);
    shared->pane_count=1;
    shared->optical_scale=(float)CANVAS_WIDTH/output.width;

    int sockets[2];
    assert(socketpair(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC,0,sockets)==0);
    char socket_arg[32],memory_arg[32];
    snprintf(socket_arg,sizeof(socket_arg),"%d",sockets[1]);
    snprintf(memory_arg,sizeof(memory_arg),"%d",memory);
    pid_t child=fork();
    assert(child>=0);
    if(!child){
        if(fcntl(sockets[1],F_SETFD,0)<0||fcntl(memory,F_SETFD,0)<0)_exit(126);
        execl(helper,helper,"--serve",socket_arg,memory_arg,(char *)NULL);
        _exit(127);
    }
    close(sockets[1]);
    close(memory);
    GgCpuAccess cpu;
    gg_cpu_init(&cpu);
    GgReply reply;
    assert(gg_cpu_reply(sockets[0],&reply,8000,&cpu));
    printf("helper · %s\n",reply.note);
    paint_backing(output);
    uint8_t *base=(uint8_t *)shared+GG_SHARED_HEAD;
    uint32_t stride=gg_stride(output.width);
    const unsigned sources[]={0,1,GG_ROOM_SLOT};
    const uint32_t *planes[]={frame,under,room};
    for(unsigned i=0;i<sizeof(sources)/sizeof(sources[0]);i++){
        unsigned index=sources[i];
        uint32_t *dest=(uint32_t *)(base+slot*index);
        assert(gg_cpu_begin(&cpu,index,true));
        for(int y=0;y<output.height;y++)
            memcpy(dest+(size_t)y*stride,planes[i]+(size_t)y*output.width,(size_t)output.width*4);
        assert(gg_cpu_end(&cpu,index));
    }
    for(int i=0;i<count;i++){
        unsigned flags=GG_OUT|(i?0:GG_UPLOAD_FRAME|GG_UPLOAD_UNDER|GG_NEW_PANES);
        if(i&&poses[i].surface_flags!=poses[i-1].surface_flags)flags|=GG_NEW_PANES;
        shared->surface_flags=poses[i].surface_flags;
        GgMsg command={.magic=GG_MAGIC,.flags=flags,.azimuth=poses[i].azimuth,.height=36.f,.power=.86f,
                       .serial=(unsigned)i+1};
        shared->view_serial=command.serial;
        shared->view_slope[0]=poses[i].slope;
        shared->view_slope[1]=poses[i].slope*.25f;
        assert(send(sockets[0],&command,sizeof(command),MSG_NOSIGNAL)==(ssize_t)sizeof(command));
        assert(gg_cpu_reply(sockets[0],&reply,8000,NULL)&&reply.serial==command.serial&&reply.status==0);
        const uint32_t *image=(const uint32_t *)(base+slot*2);
        assert(gg_cpu_begin(&cpu,2,false));
        for(int y=0;y<output.height;y++)for(int x=0;x<output.width;x++)
            pixels[((size_t)i*output.height+y)*output.width+x]=image[(size_t)y*stride+x]&0xffffffu;
        assert(gg_cpu_end(&cpu,2));
    }
    close(sockets[0]);
    int status=0;
    assert(waitpid(child,&status,0)==child&&WIFEXITED(status)&&WEXITSTATUS(status)==0);
    gg_cpu_close(&cpu);
    assert(munmap(shared,bytes)==0);
}

static Difference compare(const uint32_t *first,Size source,const uint32_t *second,Size output){
    Difference diff={0};
    for(int y=0;y<output.height;y++)for(int x=0;x<output.width;x++){
        uint32_t a=first[(size_t)(y*source.height/output.height)*source.width+x*source.width/output.width];
        uint32_t b=second[(size_t)y*output.width+x];
        if(a==b)continue;
        diff.changed++;
        int px=x*MAX_WIDTH/output.width,py=y*MAX_HEIGHT/output.height;
        bool inlay=px>=32&&px<64&&py>=89&&py<126;
        if(inlay)diff.inlay++;
        unsigned pixel_max=0;
        for(unsigned shift=0;shift<24;shift+=8){
            unsigned delta=(unsigned)abs((int)((a>>shift)&255)-(int)((b>>shift)&255));
            if(pixel_max<delta)pixel_max=delta;
        }
        if(diff.max_delta<pixel_max)diff.max_delta=pixel_max;
        if(pixel_max>8){
            diff.large++;
            if(inlay)diff.large_inlay++;
        }
    }
    return diff;
}

static void save(const char *dir,const char *name,const uint32_t *pixels,Size size){
    if(!dir)return;
    char path[4096];
    int length=snprintf(path,sizeof(path),"%s/%s.ppm",dir,name);
    assert(length>0&&(size_t)length<sizeof(path));
    FILE *file=fopen(path,"wb");
    assert(file);
    fprintf(file,"P6\n%d %d\n255\n",size.width,size.height);
    for(int i=0;i<size.width*size.height;i++){
        uint32_t p=pixels[i];
        uint8_t rgb[]={p>>16,p>>8,p};
        assert(fwrite(rgb,1,3,file)==3);
    }
    assert(fclose(file)==0);
}

static void check_surface_policy(const char *artifacts,const char *helper,Size canvas,Size output,
                                 uint32_t *frames){
    const Pose cycle[]={
        {28.f,0.f,0},{28.f,0.f,GG_NO_SURFACE_REFLECTIONS},
        {28.f,0.f,GG_NO_REFRACTION},{28.f,0.f,0}
    };
    if(helper)render_service(helper,canvas,output,cycle,4,frames);
    else render(canvas,output,true,cycle,4,frames);
    size_t count=(size_t)output.width*output.height;
    Difference reflection=compare(frames,output,frames+count,output);
    Difference refraction=compare(frames,output,frames+2*count,output);
    Difference independent=compare(frames+count,output,frames+2*count,output);
    Difference restored=compare(frames,output,frames+3*count,output);
    printf("%s surface policy · reflection %u (%u inlay) · refraction %u (%u inlay) · distinct %u · restored %u\n",
           helper?"service":"direct",reflection.changed,reflection.inlay,
           refraction.changed,refraction.inlay,independent.changed,restored.changed);
    assert(reflection.changed>100&&reflection.inlay>20&&refraction.changed>100&&refraction.inlay>20);
    assert(independent.changed>100&&restored.changed==0);
    if(helper||!artifacts)return;
    save(artifacts,"surface-reflections-disabled",frames+count,output);
    save(artifacts,"surface-refraction-disabled",frames+2*count,output);
}

static unsigned upper_highlight(const uint32_t *pixels,Size output){
    unsigned strength=0;
    for(int y=72;y<91;y++){
        for(int x=20;x<140;x++){
            uint32_t rgb=pixels[(size_t)y*output.width+x];
            unsigned value=(54u*(rgb>>16&255u)+183u*(rgb>>8&255u)+19u*(rgb&255u))/256u;
            if(value>225u)strength+=value-225u;
        }
    }
    return strength;
}

static void check_soft_surface(const char *artifacts,const char *helper,Size canvas,Size output,
                               uint32_t *frames){
    const Pose cycle[]={{315.f,0.f,0},{315.f,0.f,GG_SOFT_SURFACE}};
    if(helper)render_service(helper,canvas,output,cycle,2,frames);
    else render(canvas,output,true,cycle,2,frames);
    size_t count=(size_t)output.width*output.height;
    Difference diff=compare(frames,output,frames+count,output);
    unsigned original=upper_highlight(frames,output),soft=upper_highlight(frames+count,output);
    printf("%s soft glass · changed %u (%u inlay) · upper highlight energy %u → %u\n",
           helper?"service":"direct",diff.changed,diff.inlay,original,soft);
    assert(diff.changed>100&&diff.inlay>20&&soft<original);
    if(!helper){
        save(artifacts,"upper-highlight-original",frames,output);
        save(artifacts,"upper-highlight-soft",frames+count,output);
    }
}

int main(int argc,char **argv){
    static uint32_t reference[3*MAX_WIDTH*MAX_HEIGHT],separate[3*MAX_WIDTH*MAX_HEIGHT];
    static uint32_t service_reference[3*MAX_WIDTH*MAX_HEIGHT];
    static uint32_t policies[4*MAX_WIDTH*MAX_HEIGHT];
    static uint32_t coarse[CANVAS_WIDTH*CANVAS_HEIGHT];
    assert(argc<=3);
    const char *artifacts=argc>1&&argv[1][0]?argv[1]:NULL;
    const char *helper=argc>2?argv[2]:NULL;
    const Size canvas={CANVAS_WIDTH,CANVAS_HEIGHT};
    const Pose poses[]={{28.f,0.f,0},{235.f,.56f,0},{28.f,0.f,0}};
    const int scales[]={100,125,150,200};
    render(canvas,canvas,false,poses,1,coarse);
    save(artifacts,"legacy-rest",coarse,canvas);
    for(unsigned s=0;s<sizeof(scales)/sizeof(scales[0]);s++){
        int scale=scales[s];
        Size output={ROOT_WIDTH*scale/100,ROOT_HEIGHT*scale/100};
        int count=output.width*output.height;
        render(output,output,false,poses,3,reference);
        render(canvas,output,true,poses,3,separate);
        Difference rest=compare(reference,output,separate,output);
        Difference tilt=compare(reference+count,output,separate+count,output);
        Difference motion=compare(separate,output,separate+count,output);
        Difference legacy=compare(coarse,canvas,reference,output);
        Difference returned=compare(separate,output,separate+2*count,output);
        printf("%d%% · %dx%d · rest %u/%d, max delta %u · tilt %u/%d, max delta %u · returned %u · motion %u · legacy %u inlay %u\n",
               scale,output.width,output.height,rest.changed,count,rest.max_delta,tilt.changed,count,tilt.max_delta,
               returned.changed,motion.large,legacy.large,legacy.large_inlay);
        fflush(stdout);
        assert(rest.changed==0&&tilt.changed==0&&returned.changed==0);
        assert(motion.large>(unsigned)count/30&&motion.large_inlay>30);
        if(scale==200){
            /* The negative control must change the inlay itself, not just its surroundings. */
            assert(legacy.large_inlay>0);
            save(artifacts,"native-rest",reference,output);
            save(artifacts,"native-tilt",reference+count,output);
            save(artifacts,"projected-rest",separate,output);
            save(artifacts,"projected-tilt",separate+count,output);
            check_surface_policy(artifacts,NULL,canvas,output,policies);
            check_soft_surface(artifacts,NULL,canvas,output,policies);
            if(helper){
                render_service(helper,output,output,poses,3,service_reference);
                render_service(helper,canvas,output,poses,3,separate);
                rest=compare(service_reference,output,separate,output);
                tilt=compare(service_reference+count,output,separate+count,output);
                returned=compare(separate,output,separate+2*count,output);
                printf("service · rest %u · tilt %u · returned %u\n",rest.changed,tilt.changed,returned.changed);
                assert(rest.changed==0&&tilt.changed==0&&returned.changed==0);
                /* The DMA path flips raster orientation compared with texture upload.
                   Compare the authored inlay across these transports separately. */
                rest=compare(reference,output,separate,output);
                tilt=compare(reference+count,output,separate+count,output);
                printf("service vs readback · rest %u (%u inlay) · tilt %u (%u inlay)\n",
                       rest.changed,rest.inlay,tilt.changed,tilt.inlay);
                fflush(stdout);
                save(artifacts,"service-rest",separate,output);
                save(artifacts,"service-tilt",separate+count,output);
                assert(rest.inlay==0&&tilt.inlay==0);
                check_surface_policy(artifacts,helper,canvas,output,policies);
                check_soft_surface(artifacts,helper,canvas,output,policies);
            }
        }
    }
    return 0;
}

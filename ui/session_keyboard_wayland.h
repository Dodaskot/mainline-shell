/* SPDX-License-Identifier: MIT
 * External input panel: Recovery keyboard widgets on a native layer surface.
 * Keymap and symbol delivery are adapted from a03dd2e.
 */
#ifndef MAINLINE_SESSION_KEYBOARD_WAYLAND_H
#define MAINLINE_SESSION_KEYBOARD_WAYLAND_H

enum { OSK_BUBBLE_RADIUS=40, OSK_BUBBLE_HEADROOM=140 };
static struct {
    struct zwp_virtual_keyboard_v1 *input;
    struct xkb_keymap *map;
    const char *layout_file;
    int height;
    bool direct,repeated;
    uint64_t repeat,bubble_until;
    uint32_t bubble_cp;
    Rect bubble_key;
} osk;
static bool osk_keymap(void){
    struct xkb_context *context=xkb_context_new(XKB_CONTEXT_NO_FLAGS);
    if(!context)return false;
    const struct xkb_rule_names rules={.rules="evdev",.model="pc105",.layout="us,ua",.options=""};
    osk.map=xkb_keymap_new_from_names(context,&rules,XKB_KEYMAP_COMPILE_NO_FLAGS);
    xkb_context_unref(context);
    if(!osk.map)return false;
    g_autofree char *text=xkb_keymap_get_as_string(osk.map,XKB_KEYMAP_FORMAT_TEXT_V1);
    if(!text)return false;
    size_t length=strlen(text)+1;
    int fd=memfd_create("mainline-session-keymap",MFD_CLOEXEC);
    if(fd<0)return false;
    bool ok=write(fd,text,length)==(ssize_t)length;
    if(ok)zwp_virtual_keyboard_v1_keymap(osk.input,WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1,fd,length);
    close(fd);
    return ok;
}

static void osk_type(xkb_keysym_t target){
    struct xkb_keymap *map=osk.map;
    for(xkb_keycode_t code=xkb_keymap_min_keycode(map);code<=xkb_keymap_max_keycode(map);code++){
        for(xkb_layout_index_t group=0;group<xkb_keymap_num_layouts_for_key(map,code);group++){
            for(xkb_level_index_t level=0;level<xkb_keymap_num_levels_for_key(map,code,group);level++){
                const xkb_keysym_t *syms;
                if(xkb_keymap_key_get_syms_by_level(map,code,group,level,&syms)!=1||syms[0]!=target)continue;
                xkb_mod_mask_t mods=0;
                if(level&&!xkb_keymap_key_get_mods_for_level(map,code,group,level,&mods,1))continue;
                uint32_t now=(uint32_t)milliseconds();
                zwp_virtual_keyboard_v1_modifiers(osk.input,mods,0,0,group);
                zwp_virtual_keyboard_v1_key(osk.input,now,code-8,WL_KEYBOARD_KEY_STATE_PRESSED);
                zwp_virtual_keyboard_v1_key(osk.input,now,code-8,WL_KEYBOARD_KEY_STATE_RELEASED);
                zwp_virtual_keyboard_v1_modifiers(osk.input,0,0,0,0);
                return;
            }
        }
    }
}


static int osk_height(void){
    int h=1200;
    /* wl_output.scale is rounded up on a fractional output. The native
     * compositor's snapshot supplies the actual logical dimensions. */
    for(int i=0;i<desktop_client.now.output_count;i++){
        const DesktopClientOutput *o=&desktop_client.now.outputs[i];
        if(o->active&&o->height>0){
            h=o->height;
            return osk.direct?5*(CLAMP(h*9/100-6,26,58)+6)+10:CLAMP(h/4,120,240);
        }
    }
    for(int i=0;i<MS_WL_OUTPUTS;i++){
        ShellWlOutput *o=&shell_wl.outputs[i];
        if(o->handle&&o->width>0&&o->height>0){
            h=(o->transform&1?o->width:o->height)/MAX(1,o->scale);
            break;
        }
    }
    return osk.direct?5*(CLAMP(h*9/100-6,26,58)+6)+10:CLAMP(h/4,120,240);
}
static void osk_render(ShellWlSurface *s,App *a){
    int w=MIN(CW,s->width),top=MAX(0,s->height-osk.height);
    Rect strip=shell_wl_surface_strip(s,(s->width-w)/2,top,w,s->height-top);
    if(!strip.w)return;
    /* Identical geometry and styling to the mobile page's input panel. */
    mobile_draw_keyboard(a,strip,MOBILE_KEY_ROW);
}
static void osk_configure(ShellWlSurface *s,App *a,int width,int height){
    (void)a;
    int top=MAX(0,height-osk.height);
    Rect keys={0,top,width,height-top};
    shell_wl_surface_set_input(s,&keys,1);
    osk.bubble_until=0;
}
/* Recovery canvas blending stores inverse opacity in the spare byte.
 * Paint the shared bubble over transparent black, then turn its ink into
 * premultiplied ARGB for the Wayland buffer.  This preserves antialiasing
 * and the shadow without painting a rectangular background over the app.
 * Keep it outside the optical keys' render pass: the app's pixels are not
 * available to the keyboard's glass renderer. */
static void osk_finish(ShellWlSurface *s,App *a,ShellWlBuffer *buffer,const ShellRasterGrid *grid){
    int top=MAX(0,s->height-osk.height);
    int top_px=layout_raster_coordinate(top,grid->surface_height,grid->height);
    for(int y=0;y<buffer->height;y++){
        uint32_t *row=buffer->pixels+(size_t)y*buffer->width;
        if(y<top_px)memset(row,0,(size_t)buffer->width*sizeof(*row));
        else for(int x=0;x<buffer->width;x++)row[x]|=0xff000000u;
    }
    Rect key={0};uint32_t cp=0;
    if(s->pressed>=0&&s->pressed<s->button_count){
        int id=s->buttons[s->pressed].action;
        if(id>=A_KB_KEY&&id<A_KB_KEY+a->keyboard_count&&shell_wl_surface_control(s,s->pressed,&key))
            cp=a->keyboard_keys[id-A_KB_KEY];
    }else if(osk.bubble_until>a->now){key=osk.bubble_key;cp=osk.bubble_cp;}
    if(!cp||cp==' ')return;
    int w=MIN(CW,s->width),offset=(s->width-w)/2;
    key.x-=offset;
    Rect disc=key_bubble_disc(key,OSK_BUBBLE_RADIUS,w);
    disc.x+=offset;
    int margin=canvas_units_ceil(SHADOW_MARGIN)+12;
    int size=2*(OSK_BUBBLE_RADIUS+margin),pixels=nx(size);
    uint32_t *scratch=shell_wl.surface_canvas;
    for(int y=0;y<pixels;y++)for(int x=0;x<pixels;x++)scratch[(size_t)y*NW+x]=0xff000000u;
    uint32_t *saved_pixels=a->pixels;
    Rect saved_clip=a->clip;bool saved_clip_active=a->clip_active;
    a->pixels=scratch;a->clip_active=true;a->clip=(Rect){0,0,size,size};
    key_bubble_paint(a,(Rect){margin,margin,2*OSK_BUBBLE_RADIUS,2*OSK_BUBBLE_RADIUS},OSK_BUBBLE_RADIUS,cp);
    a->pixels=saved_pixels;a->clip=saved_clip;a->clip_active=saved_clip_active;
    for(int y=0;y<pixels;y++)for(int x=0;x<pixels;x++){
        uint32_t *pixel=&scratch[(size_t)y*NW+x];
        *pixel=(*pixel&0xffffffu)|((255u-(*pixel>>24))<<24);
    }
    Rect target=layout_raster_box(grid,(Rect){disc.x-margin,disc.y-margin,size,size});
    if(target.w<=0||target.h<=0)return;
    cairo_surface_t *src=cairo_image_surface_create_for_data((unsigned char *)scratch,CAIRO_FORMAT_ARGB32,pixels,pixels,NW*4);
    cairo_surface_t *dst=cairo_image_surface_create_for_data((unsigned char *)buffer->pixels,CAIRO_FORMAT_ARGB32,buffer->width,buffer->height,buffer->width*4);
    cairo_t *cr=cairo_create(dst);
    cairo_translate(cr,target.x,target.y);
    cairo_scale(cr,(double)target.w/pixels,(double)target.h/pixels);
    cairo_set_source_surface(cr,src,0,0);
    cairo_pattern_set_filter(cairo_get_source(cr),CAIRO_FILTER_BILINEAR);
    cairo_rectangle(cr,0,0,pixels,pixels);cairo_fill(cr);
    cairo_destroy(cr);cairo_surface_destroy(dst);cairo_surface_destroy(src);
}
static bool osk_action(ShellWlSurface *s,App *a,int id){
    switch(id){
    case A_KB_SHIFT:a->kb_shift=!a->kb_shift;break;
    case A_KB_SYMBOLS:a->kb_symbols=!a->kb_symbols;break;
    case A_KB_LANG:
        a->kb_uk=!a->kb_uk;a->kb_symbols=false;
        if(osk.layout_file&&!g_file_set_contents_full(osk.layout_file,a->kb_uk?"uk":"en",2,
              G_FILE_SET_CONTENTS_CONSISTENT,0600,NULL))
            fprintf(stderr,"mainline-shell-keyboard: could not save the layout\n");
        break;
    case A_KB_ENTER:osk_type(XKB_KEY_Return);break;
    case A_KB_SPACE:osk_type(XKB_KEY_space);break;
    case A_KB_BACKSPACE:osk_type(XKB_KEY_BackSpace);break;
    default:
        if(id>=A_KB_KEY&&id<A_KB_KEY+a->keyboard_count){
            uint32_t cp=a->keyboard_keys[id-A_KB_KEY];
            osk_type(xkb_utf32_to_keysym(cp));
            for(int i=0;i<s->button_count;i++)if(s->buttons[i].action==id&&shell_wl_surface_control(s,i,&osk.bubble_key)){
                osk.bubble_cp=cp;osk.bubble_until=milliseconds()+KB_BUBBLE_MS;break;
            }
        }else return false;
    }
    shell_wl_surface_damage(s);
    return true;
}
static bool osk_pointer(ShellWlSurface *s,App *a,ShellWlPointerEvent event,double x,double y,uint32_t button){
    (void)a;
    int hit=shell_wl_surface_hit(s,x,y);
    if(event==SHELL_WL_PRESS&&(!button||button==BTN_LEFT)){
        osk.repeated=false;osk.bubble_until=0;
        osk.repeat=hit>=0&&s->buttons[hit].action==A_KB_BACKSPACE?milliseconds()+KB_REPEAT_DELAY_MS:0;
    }else if(event==SHELL_WL_MOTION&&hit!=s->pressed){
        osk.repeat=0;
        if(s->pressed>=0)s->pressed=-1;
    }else if(event==SHELL_WL_CANCEL||event==SHELL_WL_LEAVE){
        osk.repeat=0;osk.repeated=false;
    }else if(event==SHELL_WL_RELEASE){
        osk.repeat=0;
        if(osk.repeated){s->pressed=-1;osk.repeated=false;return true;}
    }
    return false;
}
static void osk_tick(ShellWlSurface *s,App *a){
    int h=osk_height();
    if(h!=osk.height){
        osk.height=h;
        shell_wl_surface_set_size(s,0,h+OSK_BUBBLE_HEADROOM);
        shell_wl_surface_set_exclusive_zone(s,h+(osk.direct?0:24));
    }
    if(osk.bubble_until&&a->now>=osk.bubble_until){osk.bubble_until=0;shell_wl_surface_damage(s);}
    if(osk.repeat&&s->pressed>=0&&a->now>=osk.repeat){
        osk_type(XKB_KEY_BackSpace);osk.repeated=true;osk.repeat=a->now+KB_REPEAT_MS;
    }
}
static const ShellWlSurfaceOps osk_ops={
    .render=osk_render,.finish=osk_finish,.configure=osk_configure,.action=osk_action,.pointer=osk_pointer,.tick=osk_tick,
};
static bool osk_start(App *a,const char *argument){
    (void)argument;
    signal(SIGUSR1,SIG_IGN);
    session_keyboard_active=true;
    if(!shell_wl.virtual_keyboard_manager||!shell_wl.seat||!shell_wl.layer_shell){
        fputs("mainline-shell-keyboard: virtual-keyboard, seat and layer-shell are required\n",stderr);
        return false;
    }
    osk.direct=!g_strcmp0(getenv("MAINLINE_SHELL_DIRECT"),"1");
    const char *layout=getenv("MAINLINE_SHELL_OSK_LAYOUT_FILE");
    if(osk.direct&&layout&&g_path_is_absolute(layout)){
        osk.layout_file=layout;
        g_autofree char *saved=NULL;gsize len=0;
        if(g_file_get_contents(layout,&saved,&len,NULL)&&len==2)a->kb_uk=!memcmp(saved,"uk",2);
    }
    osk.input=zwp_virtual_keyboard_manager_v1_create_virtual_keyboard(shell_wl.virtual_keyboard_manager,shell_wl.seat);
    if(!osk.input||!osk_keymap())return false;
    osk.height=osk_height();
    ShellWlSurfaceSpec spec={
        .role=SHELL_WL_LAYER,.name="mainline-keyboard",.title="On-screen keyboard",
        .layer=SHELL_WL_LAYER_TOP,.anchor=SHELL_WL_ANCHOR_BOTTOM|SHELL_WL_ANCHOR_LEFT|SHELL_WL_ANCHOR_RIGHT,
        .height=osk.height+OSK_BUBBLE_HEADROOM,.exclusive_zone=osk.height+(osk.direct?0:24),.margin={0,0,osk.direct?0:24,0},
        .keyboard=SHELL_WL_KEYBOARD_NONE,.exit_on_close=true,.ops=&osk_ops,
    };
    return shell_wl_surface_create(&spec)!=NULL;
}
static void osk_stop(App *a){
    (void)a;
    if(osk.map)xkb_keymap_unref(osk.map);
    if(osk.input)zwp_virtual_keyboard_v1_destroy(osk.input);
}
static const ShellWlMode keyboard_mode={
    "--session-keyboard",NULL,"native input panel",osk_start,NULL,osk_stop,
    "Mainline Shell keyboard",SHELL_WL_BIND_VIRTUAL_KEYBOARD|SHELL_WL_BIND_DESKTOP,
};
#endif

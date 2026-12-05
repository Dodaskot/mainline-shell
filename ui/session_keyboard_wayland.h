/* SPDX-License-Identifier: MIT
 * External input panel: Recovery keyboard widgets on a native layer surface.
 * Keymap and symbol delivery are adapted from a03dd2e.
 */
#ifndef MAINLINE_SESSION_KEYBOARD_WAYLAND_H
#define MAINLINE_SESSION_KEYBOARD_WAYLAND_H

static struct {
    struct zwp_virtual_keyboard_v1 *input;
    struct xkb_keymap *map;
    const char *layout_file;
    int height;
    bool direct,repeated;
    uint64_t repeat;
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
    int w=MIN(CW,s->width);
    Rect strip=shell_wl_surface_strip(s,(s->width-w)/2,0,w,s->height);
    if(!strip.w)return;
    /* Identical geometry and styling to the mobile page's input panel. */
    mobile_draw_keyboard(a,strip,MOBILE_KEY_ROW);
    fx_flush(a);
    /* Surface-local pressed rectangle is the same canvas rectangle as the key. */
    if(a->pointer_down&&a->pressed_action>=A_KB_KEY){
        int saved=desktop_file_output_width;
        desktop_file_output_width=w;
        key_bubble(a);
        desktop_file_output_width=saved;
    }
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
        if(id>=A_KB_KEY&&id<A_KB_KEY+a->keyboard_count)
            osk_type(xkb_utf32_to_keysym(a->keyboard_keys[id-A_KB_KEY]));
        else return false;
    }
    shell_wl_surface_damage(s);
    return true;
}
static bool osk_pointer(ShellWlSurface *s,App *a,ShellWlPointerEvent event,double x,double y,uint32_t button){
    (void)a;
    int hit=shell_wl_surface_hit(s,x,y);
    if(event==SHELL_WL_PRESS&&(!button||button==BTN_LEFT)){
        osk.repeated=false;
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
        shell_wl_surface_set_size(s,0,h);
        shell_wl_surface_set_exclusive_zone(s,h+(osk.direct?0:24));
    }
    if(osk.repeat&&s->pressed>=0&&a->now>=osk.repeat){
        osk_type(XKB_KEY_BackSpace);osk.repeated=true;osk.repeat=a->now+KB_REPEAT_MS;
    }
}
static const ShellWlSurfaceOps osk_ops={
    .render=osk_render,.action=osk_action,.pointer=osk_pointer,.tick=osk_tick,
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
        .height=osk.height,.exclusive_zone=osk.height+(osk.direct?0:24),.margin={0,0,osk.direct?0:24,0},
        .keyboard=SHELL_WL_KEYBOARD_NONE,.opaque=true,.exit_on_close=true,.ops=&osk_ops,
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
    "Mainline Shell keyboard",SHELL_WL_BIND_VIRTUAL_KEYBOARD,
};
#endif

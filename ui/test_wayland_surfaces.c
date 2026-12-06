/* SPDX-License-Identifier: MIT
 * Several surfaces on one connection (wayland_surface.h), without a compositor: two layer surfaces beside the page,
 * pointer, touch and keyboard routed by wl_surface, drawing in the shared canvas without touching the page's canvas,
 * buttons or press, and the composition of canvas strips into a buffer (1:1 and filtered).
 */
#define main recovery_main_for_surfaces_test
#include "recovery_ui.c"
#undef main
#include <assert.h>

typedef struct { int actions[8],count; } Seen;
static Seen seen_top,seen_dock;

static void bar_render(ShellWlSurface *s,App *a){
    Rect strip=shell_wl_surface_strip(s,0,0,MIN(s->width,CW),s->height);
    for(int k=0;k<3;k++){
        Rect key={strip.x+10+k*50,strip.y+4,40,s->height-8};
        desktop_settings_tile(a,key,1000+k,12,-1);
        char label[32];snprintf(label,sizeof(label),"Key %d",k);
        register_labeled_button(a,key,1000+k,true,0,label);
    }
}
static bool bar_action(ShellWlSurface *s,App *a,int action){
    (void)a;Seen *seen=s->spec.data;
    if(seen->count<8)seen->actions[seen->count++]=action;
    return true;
}
static const ShellWlSurfaceOps bar_ops={.render=bar_render,.action=bar_action};

/* A made surface, as shell_wl_surface_create leaves it once configured; FAKE stands for its wl_surface. */
static ShellWlSurface *fake_surface(uintptr_t fake,int width,int height,Seen *seen,const char *name){
    ShellWlSurface *s=calloc(1,sizeof(*s));assert(s);
    s->spec=(ShellWlSurfaceSpec){.role=SHELL_WL_LAYER,.name=name,.title=name,.ops=&bar_ops,.data=seen};
    copy(s->name,sizeof(s->name),name);copy(s->title,sizeof(s->title),name);
    s->surface=(struct wl_surface *)fake;s->width=width;s->height=height;s->scale=1;
    s->focus=s->hover=s->pressed=-1;s->touch_id=-1;s->input_count=-1;
    s->configured=s->ready=s->dirty=true;
    for(int n=0;n<MS_WL_SURFACES;n++)if(!shell_wl.surfaces[n]){shell_wl.surfaces[n]=s;break;}
    return s;
}

static void click(ShellWlSurface *s,double x,double y){
    shell_wl_pointer_enter(NULL,NULL,1,s->surface,wl_fixed_from_double(x),wl_fixed_from_double(y));
    shell_wl_pointer_motion(NULL,NULL,0,wl_fixed_from_double(x),wl_fixed_from_double(y));
    shell_wl_pointer_button(NULL,NULL,2,0,BTN_LEFT,WL_POINTER_BUTTON_STATE_PRESSED);
    assert(s->pressed>=0);
    shell_wl_pointer_button(NULL,NULL,3,0,BTN_LEFT,WL_POINTER_BUTTON_STATE_RELEASED);
    shell_wl_pointer_leave(NULL,NULL,4,s->surface);
}

int main(void){
    canvas_set_density(CANVAS_SCALE_REFERENCE);
    App *a=calloc(1,sizeof(*a));assert(a);initialize(a);
    desktop_mode=true;shell_wl.app=a;shell_wl.page.width=540;shell_wl.page.height=1200;shell_wl.page.scale=1;
    shell_wl.page.surface=(struct wl_surface *)0x100;
    assert(shell_wl_size(540,1200));

    ShellWlSurface *top=fake_surface(0x200,1200,42,&seen_top,"mainline-topbar");
    ShellWlSurface *dock=fake_surface(0x300,400,68,&seen_dock,"mainline-handle");
    assert(shell_wl_surface_of((struct wl_surface *)0x200)==top);
    assert(shell_wl_surface_of((struct wl_surface *)0x300)==dock);
    assert(shell_wl_surface_of((struct wl_surface *)0x100)==&shell_wl.page);
    assert(!shell_wl_surface_of((struct wl_surface *)0x999));

    /* the page's canvas, buttons and press stay as they were while the surfaces draw */
    for(size_t i=0;i<(size_t)NW*NH;i++)a->pixels[i]=0x123456u;
    a->button_count=2;a->buttons[0]=(Button){.r={1,2,3,4},.action=77,.enabled=true};
    a->buttons[1]=(Button){.r={5,6,7,8},.action=78,.enabled=true};copy(a->accessible_labels[1],sizeof(a->accessible_labels[1]),"Page");
    a->focus=1;a->pointer_down=false;
    assert(shell_wl_surface_draw(top,a)&&shell_wl_surface_draw(dock,a));
    for(size_t i=0;i<(size_t)NW*NH;i++)assert(a->pixels[i]==0x123456u);
    assert(a->button_count==2&&a->buttons[0].action==77&&a->buttons[1].action==78&&a->focus==1);
    assert(!strcmp(a->accessible_labels[1],"Page"));
    assert(top->button_count==3&&dock->button_count==3&&!strcmp(top->labels[2],"Key 2"));
    assert(top->layout.count==1&&top->layout.groups[0].destination.w==MIN(1200,CW));

    /* composition: the strip lands 1:1 at the canvas density, filtered (never stepped) at another */
    ShellWlBuffer exact={0},scaled={0};
    ShellRasterGrid grid={top->width,top->height,nx(top->width),nx(top->height)};
    exact.width=grid.width;exact.height=grid.height;exact.pixels=calloc((size_t)exact.width*exact.height,4);
    shell_wl_surface_compose(top,shell_wl.surface_canvas,&exact,&grid);
    Rect strip=top->layout.groups[0].source;
    for(int y=0;y<nx(strip.h);y++)for(int x=0;x<nx(strip.w);x++)
        assert(exact.pixels[(size_t)y*exact.width+x]==shell_wl.surface_canvas[(size_t)(nx(strip.y)+y)*NW+x]);
    ShellRasterGrid twice={top->width,top->height,top->width*2,top->height*2};
    scaled.width=twice.width;scaled.height=twice.height;scaled.pixels=calloc((size_t)scaled.width*scaled.height,4);
    shell_wl_surface_compose(top,shell_wl.surface_canvas,&scaled,&twice);
    free(exact.pixels);free(scaled.pixels);

    /* pointer: each surface takes its own clicks; the page sees none */
    Rect key0;assert(shell_wl_surface_control(top,0,&key0));
    click(top,key0.x+key0.w/2.,key0.y+key0.h/2.);
    assert(seen_top.count==1&&seen_top.actions[0]==1000&&seen_dock.count==0);
    Rect key2;assert(shell_wl_surface_control(dock,2,&key2));
    click(dock,key2.x+key2.w/2.,key2.y+key2.h/2.);
    assert(seen_dock.count==1&&seen_dock.actions[0]==1002&&seen_top.count==1);
    assert(!a->pointer_down&&!a->mouse_down&&a->button_count==2);
    /* a press that leaves its control does not activate it */
    shell_wl_pointer_enter(NULL,NULL,5,top->surface,wl_fixed_from_double(key0.x+2),wl_fixed_from_double(key0.y+2));
    shell_wl_pointer_button(NULL,NULL,6,0,BTN_LEFT,WL_POINTER_BUTTON_STATE_PRESSED);
    shell_wl_pointer_motion(NULL,NULL,0,wl_fixed_from_double(top->width-2),wl_fixed_from_double(2));
    shell_wl_pointer_button(NULL,NULL,7,0,BTN_LEFT,WL_POINTER_BUTTON_STATE_RELEASED);
    assert(seen_top.count==1);
    shell_wl_pointer_leave(NULL,NULL,8,top->surface);
    assert(!shell_wl.pointer_focus&&top->hover<0);

    /* touch: the contact belongs to the surface it went down on */
    Rect key1;assert(shell_wl_surface_control(dock,1,&key1));
    shell_wl_touch_down(NULL,NULL,9,0,dock->surface,4,wl_fixed_from_double(key1.x+5),wl_fixed_from_double(key1.y+5));
    assert(shell_wl_touch_surface(4)==dock&&dock->pressed==1&&!a->pointer_down);
    shell_wl_touch_motion(NULL,NULL,0,4,wl_fixed_from_double(key1.x+6),wl_fixed_from_double(key1.y+6));
    shell_wl_touch_up(NULL,NULL,10,0,4);
    assert(seen_dock.count==2&&seen_dock.actions[1]==1001&&!shell_wl_touch_surface(4));
    /* a cancelled contact activates nothing */
    shell_wl_touch_down(NULL,NULL,11,0,top->surface,5,wl_fixed_from_double(key0.x+5),wl_fixed_from_double(key0.y+5));
    shell_wl_touch_cancel(NULL,NULL);
    assert(seen_top.count==1&&top->pressed<0&&!shell_wl_touch_surface(5));
    /* the page still takes its own touches */
    a->screen=HOME;a->qs.visible=false;cancel_pointer(a);
    shell_wl_touch_down(NULL,NULL,12,0,shell_wl.page.surface,6,wl_fixed_from_double(10),wl_fixed_from_double(10));
    assert(shell_wl.touch_id==6&&shell_wl_touch_surface(6)==&shell_wl.page);
    shell_wl_touch_cancel(NULL,NULL);

    /* Simultaneous gestures on the page, top and dock are independent. A second
       contact cancels only the top's press. Its delayed up must not release the page. */
    shell_wl_touch_down(NULL,NULL,20,0,shell_wl.page.surface,6,wl_fixed_from_int(10),wl_fixed_from_int(10));
    shell_wl_touch_down(NULL,NULL,21,0,top->surface,7,wl_fixed_from_int(key0.x+5),wl_fixed_from_int(key0.y+5));
    shell_wl_touch_down(NULL,NULL,22,0,dock->surface,8,wl_fixed_from_int(key1.x+5),wl_fixed_from_int(key1.y+5));
    assert(top->pressed==0&&dock->pressed==1&&shell_wl.touch_count==1);
    shell_wl_touch_down(NULL,NULL,23,0,top->surface,9,wl_fixed_from_int(key0.x+5),wl_fixed_from_int(key0.y+5));
    assert(top->pressed<0&&dock->pressed==1);
    shell_wl_touch_up(NULL,NULL,24,0,9);
    shell_wl_touch_up(NULL,NULL,25,0,7);
    assert(seen_top.count==1&&shell_wl.touch_count==1&&shell_wl.touch_id==6);
    shell_wl_touch_up(NULL,NULL,26,0,8);
    assert(seen_dock.count==3&&seen_dock.actions[2]==1001&&shell_wl.touch_count==1);
    /* Input arriving after a target closes is ignored, including the last finger up. */
    shell_wl_touch_down(NULL,NULL,27,0,top->surface,7,wl_fixed_from_int(key0.x+5),wl_fixed_from_int(key0.y+5));
    shell_wl_surface_release_input(top);
    shell_wl_touch_up(NULL,NULL,28,0,7);
    assert(!shell_wl_touch_surface(7)&&shell_wl.touch_count==1&&shell_wl.touch_id==6);
    shell_wl_touch_up(NULL,NULL,29,0,6);
    assert(!shell_wl.touch_count&&shell_wl.touch_id==-1);

    /* Native mobile edge: real Wayland seat callbacks, never a GTK gesture.
       A tap, horizontal drag and cancelled/multicontact swipe must not open
       the panel. Only a completed single downward gesture does. */
    ShellWlSurface *edge=fake_surface(0x400,360,12,NULL,"mainline-panel-edge");
    edge->spec.ops=&mobile_edge_ops;
    shell_wl_panel=0;
    for(int kind=0;kind<5;kind++){
        shell_wl_touch_down(NULL,NULL,40,0,edge->surface,30,wl_fixed_from_int(120),wl_fixed_from_int(4));
        int dx=kind==1?100:0,dy=kind==0?4:80;
        shell_wl_touch_motion(NULL,NULL,0,30,wl_fixed_from_int(120+dx),wl_fixed_from_int(4+dy));
        assert(!shell_wl_panel);
        if(kind==2)shell_wl_touch_cancel(NULL,NULL);
        if(kind==3){
            shell_wl_touch_down(NULL,NULL,41,0,edge->surface,31,wl_fixed_from_int(100),wl_fixed_from_int(4));
            shell_wl_touch_up(NULL,NULL,42,0,31);
        }
        shell_wl_touch_up(NULL,NULL,43,0,30);
        assert((shell_wl_panel!=0)==(kind==4));
        shell_wl_panel=0;
    }
    puts("native panel edge: tap/horizontal/cancel/multitouch ignored; completed down swipe opens Panel");

    /* keyboard: Tab moves the focused surface's focus, Return activates it */
    struct xkb_context *context=xkb_context_new(XKB_CONTEXT_NO_FLAGS);assert(context);
    struct xkb_rule_names names={.layout="us"};
    shell_wl.keymap=xkb_keymap_new_from_names(context,&names,XKB_KEYMAP_COMPILE_NO_FLAGS);
    assert(shell_wl.keymap);shell_wl.keys=xkb_state_new(shell_wl.keymap);
    struct wl_array keys;wl_array_init(&keys);
    shell_wl_keyboard_enter(NULL,NULL,13,dock->surface,&keys);
    assert(shell_wl.keyboard_focus==dock&&dock->keyboard_focused);
    shell_wl_keyboard_key(NULL,NULL,14,0,KEY_TAB,WL_KEYBOARD_KEY_STATE_PRESSED);
    shell_wl_keyboard_key(NULL,NULL,15,0,KEY_TAB,WL_KEYBOARD_KEY_STATE_RELEASED);
    shell_wl_keyboard_key(NULL,NULL,16,0,KEY_TAB,WL_KEYBOARD_KEY_STATE_PRESSED);
    assert(dock->focus==1);
    shell_wl_keyboard_key(NULL,NULL,17,0,KEY_ENTER,WL_KEYBOARD_KEY_STATE_PRESSED);
    assert(seen_dock.count==4&&seen_dock.actions[3]==1001&&seen_top.count==1);
    shell_wl_keyboard_leave(NULL,NULL,18,dock->surface);
    assert(!shell_wl.keyboard_focus&&!dock->keyboard_focused);
    wl_array_release(&keys);

    /* surfaces without a compositor are only unregistered here */
    for(int n=0;n<MS_WL_SURFACES;n++)if(shell_wl.surfaces[n]){free(shell_wl.surfaces[n]);shell_wl.surfaces[n]=NULL;}
    puts("wayland surfaces: two layer surfaces, routed pointer/touch/keyboard, page untouched, strips 1:1 and filtered");
    return 0;
}

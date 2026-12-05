/* SPDX-License-Identifier: MIT
 * Regressions at the Wayland adapter boundary: no compositor or device opens.
 */
#define main recovery_main_for_wayland_test
#include "recovery_ui.c"
#undef main
static void test_touch_button(App*a){
    cancel_pointer(a);a->pointer_requires_release=false;a->screen=HOME;a->qs.visible=false;
    a->button_count=1;a->buttons[0]=(Button){.r={120,500,240,100},.action=A_LANGUAGE,.enabled=true};
    shell_wl.touch_id=-1;shell_wl.touch_count=0;shell_wl.touch_blocked=false;
}
static void test_padded_composition(void){
    const size_t stride=NW+11;
    uint32_t *padded=malloc(stride*NH*sizeof(*padded)), *dense=malloc((size_t)NW*NH*sizeof(*dense));
    assert(padded&&dense);
    for(int y=0;y<NH;y++)for(size_t x=0;x<stride;x++){
        padded[y*stride+x] = x<(size_t)NW ? (uint32_t)(y*NW+x) : 0xbaadbaad;
        if(x<(size_t)NW)dense[(size_t)y*NW+x]=padded[y*stride+x];
    }
    const int sizes[][6]={{NW,NH,0,0,NW,NH},{540,1200,0,0,540,1200},{1280,720,478,0,324,720},{800,820,170,10,360,800}};
    for(size_t n=0;n<sizeof(sizes)/sizeof(sizes[0]);n++){
        const int *d=sizes[n];size_t bytes=(size_t)d[0]*d[1]*sizeof(uint32_t);
        uint32_t *expected=malloc(bytes),*out=malloc(bytes);assert(expected&&out);
        assert(compose_native_from(dense,expected,d[0],d[1],d[2],d[3],d[4],d[5]));
        assert(compose_native_stride(padded,stride,out,d[0],d[1],d[2],d[3],d[4],d[5]));
        assert(!memcmp(expected,out,bytes));free(expected);free(out);
    }
    free(padded);free(dense);
}
static void test_desktop_raster_projection(void){
    ShellRasterSample first=layout_sample(0,0,3,2,0,2);
    ShellRasterSample last=layout_sample(1,0,3,2,0,2);
    assert(first.low==0&&first.high==1&&first.weight==64);
    assert(last.low==1&&last.high==2&&last.weight==192);
    assert(layout_lerp(0x000000u,0xffffffu,64)==0x404040u);
    assert(layout_lerp(0xff0000u,0x0000ffu,128)==0x800080u);
    ShellRasterSample shadow=layout_sample(-1,15,12,8,12,27);
    assert(shadow.low==13&&shadow.high==14&&shadow.weight==192);
    ShellRasterSample edge=layout_sample(7,15,12,8,12,25);
    assert(edge.low==25&&edge.high==25&&edge.weight==0);
}
static void test_motion_outputs(void){
    ShellWayland w={0};
    ShellWlOutput *first=&w.outputs[0],*second=&w.outputs[1];
    first->name=1;w.page.entered|=1u;
    copy(first->connector,sizeof(first->connector),"WL-1");
    assert(shell_wl_motion_output(&w)==first);
    second->name=2;
    assert(!shell_wl_motion_output(&w));
    copy(first->connector,sizeof(first->connector),"eDP-1");
    assert(shell_wl_motion_output(&w)==first);
    w.page.entered|=2u;
    assert(!shell_wl_motion_output(&w));
    w.page.entered&=~1u;first->name=0;
    copy(second->connector,sizeof(second->connector),"HDMI-A-1");
    assert(!shell_wl_motion_output(&w));
}

static int test_clipboard_source(App *a){
    int channel[2];
    assert(pipe2(channel,O_NONBLOCK|O_CLOEXEC)==0);
    clipboard.receiving=clipboard.paste=true;
    clipboard.fd=channel[0];
    clipboard.cursor=a->fs_cursor;
    mobile_text_range(a,&clipboard.start,&clipboard.end);
    clipboard.deadline=milliseconds()+5000;
    copy(clipboard.original,sizeof(clipboard.original),a->fs_text);
    return channel[1];
}

static void test_clipboard_receive(void){
    App *a=calloc(1,sizeof(*a));assert(a);
    a->screen=FILE_EDIT;
    strcpy(a->fs_text,"AB");a->fs_cursor=1;a->fs_length=2;
    int writer=test_clipboard_source(a);
    assert(write(writer,"\xd2",1)==1);
    clipboard_tick(a);
    clipboard_tick(a); /* The source can pause between UTF-8 bytes. */
    assert(clipboard.receiving&&!strcmp(a->fs_text,"AB"));
    assert(write(writer,"\x90\n",2)==2);
    close(writer);
    clipboard_tick(a);clipboard_tick(a);
    assert(!clipboard.receiving&&a->fs_dirty&&!strcmp(a->fs_text,"AҐ\nB")&&a->fs_cursor==4);

    writer=test_clipboard_source(a);
    assert(write(writer,"\xc0\x80",2)==2);
    close(writer);
    clipboard_tick(a);clipboard_tick(a);
    assert(!clipboard.receiving&&!strcmp(a->fs_text,"AҐ\nB"));

    writer=test_clipboard_source(a);
    assert(write(writer,"X",1)==1);
    close(writer);
    a->fs_cursor=0;
    clipboard_tick(a);
    assert(!clipboard.receiving&&!strcmp(a->fs_text,"AҐ\nB"));

    memset(a->fs_text,'a',TEXT_LIMIT-1);
    a->fs_text[TEXT_LIMIT-1]=0;
    a->fs_cursor=a->fs_length=TEXT_LIMIT-1;
    writer=test_clipboard_source(a);
    assert(write(writer,"BC",2)==2);
    close(writer);
    clipboard_tick(a);
    assert(!clipboard.receiving&&a->fs_length==TEXT_LIMIT-1&&a->fs_text[TEXT_LIMIT-1]==0);
    free(a);
}

int main(void){
    test_motion_outputs();
    test_padded_composition();
    test_desktop_raster_projection();
    test_clipboard_receive();
    App*a=calloc(1,sizeof(*a));assert(a);initialize(a);desktop_mode=true;
    shell_wl.app=a;shell_wl.page.width=540;shell_wl.page.height=1200;
    assert(shell_wl_size(540,1200));int x,y;
    assert(shell_wl_position(180.,412.5,&x,&y)&&x==240&&y==550);
    assert(shell_wl_size(1200,540));assert(shell_wl.vx>0&&shell_wl.vy==0);
    assert(!shell_wl_position(0,200,&x,&y));
    assert(!shell_wl_size(9000,540));assert(shell_wl_size(540,1200));
    shell_wl.page.surface=(struct wl_surface *)0x100;
    test_touch_button(a);
    shell_wl_touch_down(NULL,NULL,0,0,shell_wl.page.surface,7,wl_fixed_from_double(180),wl_fixed_from_double(412.5));
    assert(a->pointer_down&&shell_wl.touch_id==7);
    shell_wl_touch_up(NULL,NULL,0,0,7);assert(a->screen==LANGUAGE&&!a->pointer_down);
    test_touch_button(a);
    shell_wl_touch_down(NULL,NULL,0,0,shell_wl.page.surface,8,wl_fixed_from_double(180),wl_fixed_from_double(412.5));
    shell_wl_touch_down(NULL,NULL,0,0,shell_wl.page.surface,9,wl_fixed_from_double(220),wl_fixed_from_double(450));
    assert(shell_wl.touch_blocked&&!a->pointer_down&&a->pressed_action==0);
    shell_wl_touch_up(NULL,NULL,0,0,8);assert(shell_wl.touch_count==1&&a->screen==HOME);
    shell_wl_touch_up(NULL,NULL,0,0,9);assert(!shell_wl.touch_count&&!shell_wl.touch_blocked&&a->screen==HOME);
    test_touch_button(a);
    shell_wl_touch_down(NULL,NULL,0,0,shell_wl.page.surface,10,wl_fixed_from_double(180),wl_fixed_from_double(412.5));
    shell_wl_touch_cancel(NULL,NULL);assert(!a->pointer_down&&!a->pointer_requires_release&&!shell_wl.touch_count);
    shell_wl.page.configured=shell_wl.page.ready=true;a->dirty=false;
    for(int n=0;n<MS_WL_BUFFERS;n++)shell_wl.page.buffers[n].busy=true;
    assert(shell_wl_present(a,false,false)&&a->dirty); /* no loss of a rendered-but-not-committed frame */
    for(int n=0;n<MS_WL_BUFFERS;n++)shell_wl.page.buffers[n].busy=false;
    shell_wl.repeat_at=123; shell_wl_keyboard_repeat(NULL,NULL,0,500);assert(!shell_wl.repeat_at);
    shell_wl.windows[0].handle=(void*)1;shell_wl.windows[0].id=14;
    shell_wl.windows[1].handle=(void*)2;shell_wl.windows[1].id=15;
    assert(wayland_window_count()==2&&wayland_window_id(0)==14&&wayland_window_id(1)==15);
    memset(&shell_wl.windows[0],0,sizeof(shell_wl.windows[0]));
    assert(wayland_window_id(0)==15&&!wayland_window_activate_id(14)&&!wayland_window_close_id(14));
    memset(shell_wl.windows,0,sizeof(shell_wl.windows));
    desktop_action(a,A_NAV_MODE+NAV_BUTTONS);assert(a->nav_mode==NAV_BUTTONS);
    desktop_state.view=1;tap_action(a,A_NAV_HOME);assert(a->screen==HOME&&desktop_state.view==0);
    tap_action(a,A_NAV_TERMINAL);assert(a->screen==HOME&&desktop_state.view==2);
    tap_action(a,A_NAV_BACK);assert(a->screen==HOME&&desktop_state.view==0);
    a->fs_dirty=true;a->fs_new_file=false;a->screen=HOME;a->qs.visible=true;shell_wl.closed=false;
    shell_wl_toplevel_close(NULL,NULL);assert(!shell_wl.closed&&a->screen==FILE_EDIT&&!a->qs.visible&&a->fs_dirty);
    a->fs_dirty=false;a->fs_new_file=true;a->screen=TOOLS;
    shell_wl_toplevel_close(NULL,NULL);assert(!shell_wl.closed&&a->screen==FILE_EDIT&&a->fs_new_file);
    a->fs_new_file=false;shell_wl_toplevel_close(NULL,NULL);assert(shell_wl.closed);
    free(a->pixels);free(a);
    puts("{\"ok\":true,\"checks\":[\"aspect_mapping\",\"desktop_raster_projection\",\"resize_limits\",\"touch_tap\",\"multitouch_cancel\",\"touch_cancel\",\"busy_buffers_retain_redraw\",\"repeat_disabled\",\"stable_window_ids\",\"navigation_mode\",\"dirty_window_close\",\"desktop_navigation_tap\",\"clipboard_async_utf8_and_limits\"]}");
    return 0;
}

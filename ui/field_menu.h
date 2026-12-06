/* SPDX-License-Identifier: MIT */
#ifndef MAINLINE_FIELD_MENU_H
#define MAINLINE_FIELD_MENU_H

enum {FIELD_MENU_WIDTH=220,FIELD_MENU_PAD=6,FIELD_MENU_ROW=DESKTOP_CONTROL_LP};

static ShellWlSurface *shell_wl_field_menu(void){
    for(int n=0;n<MS_WL_SURFACES;n++){
        ShellWlSurface *s=shell_wl.surfaces[n];
        if(s&&s->xdg_popup)return s;
    }
    return NULL;
}

static void shell_wl_field_menu_render(ShellWlSurface *s,App *a){
    Rect pane=shell_wl_surface_strip(s,0,0,s->width,s->height);
    enum ClipboardField field=(enum ClipboardField)(intptr_t)s->spec.data;
    size_t capacity,start,end;
    const char *content=field==CLIPBOARD_DOCUMENT?a->fs_text:clipboard_field_text(a,field,&capacity,&start,&end);
    bool can_copy=content&&*content&&shell_wl_clipboard_ready();
    bool can_paste=content&&(field!=CLIPBOARD_DOCUMENT||(a->screen==FILE_EDIT&&!a->fs_truncated))&&
        shell_wl.selection_offer.proxy&&shell_wl.selection_offer.preference;
    if(ui_effects==FX_OFF)flat_fill(a,pane,14,PANEL);
    else glass_surface(a,pane,14,false);
    for(int i=0;i<2;i++){
        Rect key={pane.x+FIELD_MENU_PAD,pane.y+FIELD_MENU_PAD+i*FIELD_MENU_ROW,pane.w-2*FIELD_MENU_PAD,FIELD_MENU_ROW};
        const char *label=tr(i?"Paste":"Copy");
        bool enabled=i?can_paste:can_copy;
        if(enabled&&(s->focus==i||(a->mouse_shown&&inside(key,a->mouse_x,a->mouse_y))))veil(a,key,10,ORANGE,50);
        desktop_settings_label(a,(Rect){key.x+12,key.y,key.w-24,key.h},DESKTOP_FONT_BODY,1,enabled?TEXT:MUTED,label);
        register_labeled_button(a,key,i?D_PASTE_TEXT:D_COPY_TEXT,enabled,0,label);
    }
}

static void shell_wl_field_menu_finish(ShellWlSurface *s,App *a,ShellWlBuffer *buffer,const ShellRasterGrid *grid){
    (void)a;
    shell_wl_surface_glass_body(s,buffer,grid,14);
}

static bool shell_wl_field_menu_action(ShellWlSurface *s,App *a,int action){
    enum ClipboardField field=(enum ClipboardField)(intptr_t)s->spec.data;
    clipboard_start_field(a,field,action==D_PASTE_TEXT);
    shell_wl_surface_destroy(s);
    return true;
}

static bool shell_wl_field_menu_key(ShellWlSurface *s,App *a,uint32_t key,xkb_keysym_t symbol,bool pressed){
    (void)a;
    if(key!=KEY_ESC&&symbol!=XKB_KEY_Menu)return false;
    if(pressed)shell_wl_surface_destroy(s);
    return true;
}

static int shell_wl_field_menu_role(ShellWlSurface *s,int index){
    (void)s;(void)index;return SHELL_WL_ROLE_MENU_ITEM;
}

static const ShellWlSurfaceOps field_menu_ops={
    .render=shell_wl_field_menu_render,.finish=shell_wl_field_menu_finish,.action=shell_wl_field_menu_action,
    .key=shell_wl_field_menu_key,.accessible_role=shell_wl_field_menu_role
};

static bool shell_wl_field_menu_open(App *a,int id,uint32_t serial,double x,double y,bool keyboard){
    ShellWlSurface *page=&shell_wl.page;
    if(!page->xdg_toplevel||!page->configured||!serial||a->locked||a->qs.visible||a->job.pid)return false;
    enum ClipboardField field;
    size_t capacity,start,end;
    switch(id){
    case A_FS_CARET:
        if(desktop_text_fixed(a))field=CLIPBOARD_DOCUMENT;
        else if(desktop_file_fixed_dialog(a)&&a->screen==FILE_PROMPT)field=CLIPBOARD_FILE_PATH;
        else return false;
        break;
    case D_TEXT_FIND:field=CLIPBOARD_DOCUMENT_SEARCH;break;
    case D_SETTINGS_SEARCH:field=CLIPBOARD_SETTINGS_SEARCH;break;
    case D_SEARCH:field=CLIPBOARD_APP_SEARCH;break;
    case A_WEB_ADDRESS:case D_BROWSER_START_ADDRESS:
        if(!desktop_browser_fixed(a))return false;
        if(!desktop_browser_editing(a))desktop_browser_begin_address(a,id);
        field=CLIPBOARD_ADDRESS;break;
    default:return false;
    }
    if(field!=CLIPBOARD_DOCUMENT&&!clipboard_field_text(a,field,&capacity,&start,&end))return false;
    if(field==CLIPBOARD_DOCUMENT&&!keyboard&&a->screen==FILE_EDIT){
        mobile_text_range(a,&start,&end);
        if(start==end)a->fs_cursor=desktop_text_offset_at(a,(int)x,(int)y);
    }
    ShellWlSurfaceSpec spec={
        .role=SHELL_WL_POPUP,.name="mainline-field-menu",.title=tr("Text actions"),
        .parent=page->xdg_surface,.grab_serial=serial,
        .anchor_rect={CLAMP((int)x,0,page->width-1),CLAMP((int)y,0,page->height-1),1,1},
        .width=FIELD_MENU_WIDTH,.height=2*(FIELD_MENU_ROW+FIELD_MENU_PAD),
        .ops=&field_menu_ops,.data=(void *)(intptr_t)field
    };
    ShellWlSurface *popup=shell_wl_surface_create(&spec);
    if(popup&&keyboard){
        const char *text=field==CLIPBOARD_DOCUMENT?a->fs_text:clipboard_field_text(a,field,&capacity,&start,&end);
        popup->focus=text&&*text?0:1;
    }
    return popup!=NULL;
}

#endif

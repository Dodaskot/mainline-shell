/* SPDX-License-Identifier: MIT */
#ifndef MAINLINE_DESKTOP_THEME_H
#define MAINLINE_DESKTOP_THEME_H

static bool desktop_theme_fixed(const App *a){
    return desktop_own_glass_frame&&g_strcmp0(desktop_window_page,"settings")==0&&
        a->screen==THEME&&!a->locked&&!a->qs.visible&&!a->mu.output_sheet&&!a->bt.pairing_kind;
}

static Rect desktop_theme_viewport(const App *a){
    (void)a;
    int width=desktop_settings_width(),pad=DESKTOP_CONTENT_MARGIN_LP;
    int left=width>=620?pad+136+DESKTOP_GRID_GAP_LP:pad;
    int top=DESKTOP_CAPTION_LP+pad+DESKTOP_CONTROL_LP+DESKTOP_GRID_GAP_LP;
    return (Rect){left,top,width-left-pad,MAX(0,MIN(CH,desktop_file_output_height)-top-pad)};
}

/* A palette sample of the same desktop arrangement in each theme. The
 * miniatures use the candidate's actual material and terminal colors. */
static void desktop_theme_sample(App *a,Rect box,const Theme *theme){
    uint32_t high=theme->material==MATERIAL_AMOLED?theme->bg:theme->panel2;
    uint32_t low=theme->bg;
    if(theme->backdrop){
        unsigned width=theme->backdrop_w?theme->backdrop_w:BACKDROP_W;
        unsigned height=theme->backdrop_h?theme->backdrop_h:BACKDROP_H;
        const uint8_t *top=theme->backdrop+((size_t)(height/5)*width+width/3)*3;
        const uint8_t *bottom=theme->backdrop+((size_t)(height*4/5)*width+width*2/3)*3;
        high=(uint32_t)top[0]<<16|(uint32_t)top[1]<<8|top[2];
        low=(uint32_t)bottom[0]<<16|(uint32_t)bottom[1]<<8|bottom[2];
    }
    gradient(a,box,10,high,low);
    Rect files={box.x+14,box.y+13,box.w*7/10,box.h-27};
    Rect terminal={box.x+box.w/2,box.y+box.h/2-2,box.w/2-12,box.h/2-9};
    gradient(a,files,8,theme->panel2,theme->panel);
    tile_outline(a,files,8,1,theme->edge,190);
    gradient(a,(Rect){files.x+2,files.y+2,files.w-4,17},6,theme->panel2,theme->panel2);
    icon(a,A_FILES,files.x+7,files.y+3,14,theme->accent);
    int divider=files.x+files.w/3;
    line(a,divider,files.y+20,divider,files.y+files.h-6,1,theme->line);
    for(int row=0;row<3;row++){
        int y=files.y+24+11*row;
        icon(a,A_FILES,files.x+7,y-4,10,theme->accent);
        rounded(a,(Rect){files.x+21,y,MAX(5,files.w/3-26),3},2,theme->edge);
        rounded(a,(Rect){divider+8,y,files.w/4,4},2,theme->muted);
    }
    gradient(a,terminal,8,theme->panel2,theme->panel);
    tile_outline(a,terminal,8,1,theme->edge,210);
    icon(a,ICON_TERMINAL,terminal.x+7,terminal.y+4,11,theme->accent);
    static const uint32_t ansi[16]=TM_ANSI_PALETTE;
    const uint32_t *palette=theme->terminal_palette?theme->terminal_palette:ansi;
    icon(a,ICON_CHEVRON,terminal.x+7,terminal.y+21,10,theme->accent);
    int swatch=MAX(2,MIN(8,(terminal.w-27)/6));
    for(int n=0;n<6;n++)
        rectangle(a,(Rect){terminal.x+23+n*swatch,terminal.y+23,swatch,5},palette[n+1]);
}

static bool desktop_theme_selected(const App *a,const Theme *theme){
    if(desktop_theme_fixed(a)&&*a->desktop_theme_choice)return !strcmp(a->desktop_theme_choice,theme->code);
    return ui_theme==theme;
}

static void desktop_theme_card(App *a,Rect card,const Theme *theme,int id,int tone,const ThemeFile *file){
    bool active=desktop_theme_selected(a,theme);
    int offset=card.y-a->clip.y+(int)a->page_scroll;
    if(card.y+card.h>a->clip.y&&card.y<a->clip.y+a->clip.h){
        desktop_settings_tile(a,card,id,16,tone);
        desktop_theme_sample(a,(Rect){card.x+10,card.y+10,card.w-20,card.h-51},theme);
        Rect label={card.x+36,card.y+card.h-38,card.w-(file?86:46),38};
        desktop_settings_label(a,label,DESKTOP_FONT_BODY,1,TEXT,theme->name);
        if(active){
            tile_outline(a,card,16,2,ORANGE,230);
            rounded(a,(Rect){card.x+11,label.y+9,20,20},10,ORANGE);
            icon(a,ICON_CHECK,card.x+14,label.y+12,14,ON_ORANGE);
        }else vector_circle(a,card.x+21,label.y+19,9,2,MUTED);
    }
    if(file){
        int remove=A_THEME_REMOVE+(int)(file-theme_files);
        Rect action={card.x+card.w-44,card.y+card.h-43,40,40};
        bool armed=a->theme_armed==remove&&a->now<a->theme_armed_until;
        if(action.y+action.h>a->clip.y&&action.y<a->clip.y+a->clip.h){
            desktop_settings_tile(a,action,remove,12,-1);
            icon(a,ICON_TRASH,action.x+10,action.y+10,20,armed?RED:ORANGE);
        }
        desktop_settings_control(a,action,remove,ui_free(a),"Remove theme",offset+card.h-43);
    }
    desktop_settings_control(a,card,id,ui_free(a),theme->name,offset);
}

static void render_desktop_theme_fixed(App *a){
    desktop_settings.focus_count=0;
    Rect view=desktop_theme_viewport(a);
    int pad=DESKTOP_CONTENT_MARGIN_LP, gap=DESKTOP_GRID_GAP_LP;
    bool sidebar=view.x>pad;
    int status_top=DESKTOP_CAPTION_LP+pad;
    Rect status={view.x,status_top,view.w,DESKTOP_CONTROL_LP};
    if(sidebar){
        static const struct {const char *name;int id,icon;} links[]={
            {"Home",D_HOME,ICON_HOME},{"Apps",D_APPS,ICON_LAYERS},{"Files",D_OPEN_FILES,A_FILES},
            {"Browser",D_BROWSER,ICON_BROWSER},{"Terminal",A_TERMINAL,ICON_TERMINAL},{"Settings",D_SETTINGS,ICON_TUNE},
        };
        Rect rail={pad,status_top,136,MIN(view.h+status.h+gap,7*44+16)};
        desktop_settings_tile(a,rail,0,16,4);
        a->clip_active=true;a->clip=rail;
        for(unsigned n=0;n<G_N_ELEMENTS(links);n++){
            Rect link={rail.x+6,rail.y+6+(int)n*44,rail.w-12,DESKTOP_CONTROL_LP};
            if(link.y+link.h<=rail.y+rail.h)
                desktop_settings_control(a,link,links[n].id,true,links[n].name,-1);
            icon(a,links[n].icon,link.x+9,link.y+9,22,ORANGE);
            desktop_settings_label(a,(Rect){link.x+40,link.y,link.w-46,link.h},DESKTOP_FONT_BODY,1,TEXT,tr(links[n].name));
        }
        Rect picked={rail.x+6,rail.y+6+6*44,rail.w-12,DESKTOP_CONTROL_LP};
        veil(a,picked,12,ORANGE,46);
        icon(a,ICON_LAYERS,picked.x+9,picked.y+9,22,ORANGE);
        desktop_settings_label(a,(Rect){picked.x+40,picked.y,picked.w-46,picked.h},DESKTOP_FONT_BODY,1,TEXT,tr("Theme"));
        a->clip_active=false;
    }
    if(!sidebar){
        Rect back={status.x,status.y,DESKTOP_CONTROL_LP,DESKTOP_CONTROL_LP};
        desktop_settings_tile(a,back,A_BACK,12,-1);
        icon(a,ICON_BACK,back.x+9,back.y+9,22,ORANGE);
        desktop_settings_control(a,back,A_BACK,true,"Back",-1);
        status.x+=back.w+8;status.w-=back.w+8;
    }
    desktop_settings_tile(a,status,0,12,-1);
    char current[160];
    snprintf(current,sizeof(current),tr("Current theme: %s"),ui_theme->name);
    desktop_settings_label(a,(Rect){status.x+14,status.y,status.w-28,status.h},DESKTOP_FONT_BODY,1,TEXT,current);

    static const int tones[]={1,0,4,5};
    const int columns=view.w>=416?2:1, card_h=148, stride=card_h+gap;
    const int width=MIN(view.w,256*columns+gap*(columns-1));
    const int card_w=(width-gap*(columns-1))/columns;
    const int left=view.x+(view.w-width)/2;
    const int rows=((int)THEME_COUNT+columns-1)/columns;
    static const struct {const char *label;int id,glyph,tone;} tools[]={
        {"Apply",D_THEME_APPLY,0,-1},{"Undo",D_THEME_UNDO,0,-1},
        {"Create theme",D_THEME_CREATE,ICON_LAYERS,0},{"Import theme",A_THEME_ADD,ICON_DOWNLOAD,3},
        {"Edit current theme",A_THEME_EDIT,ICON_TUNE,5},{"Background from a photo",A_THEME_PHOTO,ICON_IMAGE,-1},
        {"Return removed themes",A_THEME_RESTORE,ICON_TRASH,-1},
    };
    Rect commands[G_N_ELEMENTS(tools)];
    int x=left,y=rows*stride;
    for(unsigned n=0;n<G_N_ELEMENTS(tools);n++){
        if(tools[n].id==A_THEME_RESTORE&&!theme_files_hidden){commands[n]=(Rect){0};continue;}
        DesktopText *layout=desktop_layout(tr(tools[n].label),DESKTOP_FONT_BODY,-1,1,0,false);
        int w=MIN(width,MAX(68,(int)lround((double)layout->measured/nx(100)*100)+24+(tools[n].glyph?28:0)));
        if(x+w>left+width){x=left;y+=DESKTOP_CONTROL_LP+8;}
        commands[n]=(Rect){x,y,w,DESKTOP_CONTROL_LP};x+=w+8;
    }
    int imported_top=y+DESKTOP_CONTROL_LP+gap, imported_count=0;
    for(unsigned n=0;n<theme_file_count;n++)if(theme_file_ui(&theme_files[n]))imported_count++;
    a->page_content=imported_top+((imported_count+columns-1)/columns)*stride;
    a->page_scroll=MIN(a->page_scroll,page_max_scroll(a));
    int top=view.y-(int)a->page_scroll;
    a->clip_active=true;a->clip=view;
    for(unsigned n=0;n<THEME_COUNT;n++){
        Rect card={left+(int)(n%columns)*(card_w+gap),top+(int)(n/columns)*stride,card_w,card_h};
        desktop_theme_card(a,card,&themes[n],A_THEME_ITEM+(int)n,tones[n],NULL);
    }
    for(unsigned n=0;n<G_N_ELEMENTS(tools);n++){
        Rect box=commands[n];
        if(!box.w)continue;
        int offset=box.y, id=tools[n].id, glyph=tools[n].glyph;
        bool enabled=ui_free(a)&&(id==D_THEME_APPLY?*a->desktop_theme_choice:
                                   id==D_THEME_UNDO?*a->previous_desktop_theme:true);
        box.y+=top;
        if(box.y+box.h>view.y&&box.y<view.y+view.h){
            desktop_settings_tile(a,box,id,12,tools[n].tone);
            if(id==D_THEME_APPLY&&enabled)veil(a,box,12,ORANGE,190);
            uint32_t ink=!enabled?MUTED:id==D_THEME_APPLY?ON_ORANGE:TEXT;
            if(glyph)icon(a,glyph,box.x+10,box.y+10,20,enabled?ORANGE:MUTED);
            int indent=glyph?38:12;
            desktop_settings_label(a,(Rect){box.x+indent,box.y,box.w-indent-8,box.h},DESKTOP_FONT_BODY,1,ink,tr(tools[n].label));
        }
        desktop_settings_control(a,box,id,enabled,tools[n].label,offset);
    }
    int slot=0;
    for(unsigned n=0;n<theme_file_count;n++){
        ThemeFile *file=&theme_files[n];
        if(!theme_file_ui(file))continue;
        Rect card={left+(slot%columns)*(card_w+gap),top+imported_top+(slot/columns)*stride,card_w,card_h};
        desktop_theme_card(a,card,&file->theme,A_THEME_ITEM+THEME_COUNT+(int)n,-1,file);
        slot++;
    }
    a->clip_active=false;
    scroll_indicator(a,(Rect){view.x+view.w+5,view.y,3,view.h},a->page_scroll,a->page_content,ORANGE);
}
#endif

/* SPDX-License-Identifier: MIT */
#ifndef MAINLINE_MOBILE_THEME_H
#define MAINLINE_MOBILE_THEME_H

enum {
    MOBILE_THEME_HEADER_TOP=MOBILE_HOME_STATUS_HEIGHT,
    MOBILE_THEME_BODY_TOP=MOBILE_THEME_HEADER_TOP+MOBILE_CONTROL_LP+MOBILE_GRID_GAP_LP,
    MOBILE_THEME_EDITOR_TOP=MOBILE_THEME_BODY_TOP+MOBILE_CONTROL_LP+MOBILE_GRID_GAP_LP,
    MOBILE_THEME_SLIDER_ROW=64,
};

static bool mobile_theme_fixed(const App *a){
    return desktop_mobile_session&&desktop_mode&&!desktop_window_page&&
        (a->screen==THEME||a->screen==THEME_EDITOR)&&!a->locked&&!a->qs.visible&&
        !a->mu.output_sheet&&!a->bt.pairing_kind&&!w7_on()&&
        desktop_file_output_width>=320&&desktop_file_output_height>=320;
}

static int mobile_theme_editor_footer(const App *a){
    int navigation=a->nav_mode==NAV_GESTURES?MOBILE_HOME_GESTURE:a->nav_mode==NAV_BUTTONS?MOBILE_CONTROL_LP:4;
    return mobile_home_height()-navigation-MOBILE_CONTROL_LP;
}

static Rect mobile_theme_viewport(const App *a){
    bool edit=a->screen==THEME_EDITOR;
    int top=edit?MOBILE_THEME_EDITOR_TOP:MOBILE_THEME_BODY_TOP;
    int bottom=edit?mobile_theme_editor_footer(a):mobile_home_nav_top(a);
    if(edit&&a->editor_warning[0])bottom-=42;
    return (Rect){MOBILE_PAGE_MARGIN_LP,top,mobile_home_width()-2*MOBILE_PAGE_MARGIN_LP,
                  MAX(0,bottom-MOBILE_GRID_GAP_LP-top)};
}

static void mobile_theme_key(App *a,Rect key,int id,const char *label,int glyph,int tone,bool active,bool enabled){
    desktop_settings_tile(a,key,id,14,tone);
    if(active)mobile_state_glow(a,key,14,tone>=0?tone:3);
    uint32_t ink=enabled?TEXT:MUTED;
    int inset=10;
    if(glyph){
        icon(a,glyph,key.x+8,key.y+(key.h-MOBILE_ICON_LP)/2,MOBILE_ICON_LP,enabled?ORANGE:MUTED);
        inset=38;
    }
    mobile_home_label(a,(Rect){key.x+inset,key.y,key.w-inset-8,key.h},MOBILE_FONT_BODY,2,ink,label,!glyph);
    register_labeled_button(a,key,id,enabled,0,label);
}

static void mobile_theme_heading(App *a,bool edit){
    char clock[24],date[128];
    clock_text(a,clock,sizeof(clock),date,sizeof(date));
    mobile_home_status(a,clock);
    int pad=MOBILE_PAGE_MARGIN_LP,side=MOBILE_CONTROL_LP,top=MOBILE_THEME_HEADER_TOP;
    Rect head={pad,top,mobile_home_width()-2*pad,side};
    if(ui_effects==FX_OFF)flat_fill(a,head,16,PANEL);
    else glass_surface(a,head,16,false);
    mobile_home_button(a,(Rect){head.x,head.y,side,side},A_BACK,ICON_BACK,tr("Back"),true);
    int right=head.x+head.w;
    if(!edit){
        /* One way into the editor: «Edit current theme» in the card below. The layers key that stood here opened
           the same editor on a copy and had no caption (2026-12-04, the owner: «a clone button without a
           description»); saving an edited built-in theme already makes a theme of the owner's. */
        right-=side;
        mobile_home_button(a,(Rect){right,top,side,side},A_THEME_ADD,ICON_DOWNLOAD,
                           tr("Add a theme from a file"),ui_free(a));
    }
    int x=head.x+side+6;
    mobile_home_label(a,(Rect){x,top,(edit?head.x+head.w:right)-x-8,side},
                      MOBILE_HOME_TITLE_FONT,1,TEXT,edit?te_label("Theme editor","Редактор теми","Themeneditor"):tr("Theme"),false);
}

static void mobile_theme_sample(App *a,Rect box,const Theme *theme,const ThemeFile *file){
    uint32_t high=theme->panel2,low=theme->bg;
    if(theme->material==MATERIAL_AMOLED)high=low;
    unsigned width,height;
    const uint8_t *image=theme_preview_image(theme,file,&width,&height);
    if(image){
        const uint8_t *top=image+((size_t)(height/4)*width+width/3)*3;
        const uint8_t *bottom=image+((size_t)(height*3/4)*width+width/2)*3;
        high=(uint32_t)top[0]<<16|(uint32_t)top[1]<<8|top[2];
        low=(uint32_t)bottom[0]<<16|(uint32_t)bottom[1]<<8|bottom[2];
    }
    gradient(a,box,12,high,low);
    tile_outline(a,box,12,1,theme->edge,180);
    int x=box.x+8,y=box.y+6,w=box.w-16,h=(box.h-18)/3;
    static const int glyph[]={ICON_OVERVIEW,A_FILES,ICON_TUNE},tone[]={3,1,2};
    for(int n=0;n<3;n++){
        int top=y+n*(h+3),size=MIN(20,h-4);
        Rect row={x,top,w,h};
        gradient(a,row,7,theme->tile_fill[tone[n]],theme->tile_fill[tone[n]]);
        tile_outline(a,row,7,1,theme->edge,170);
        icon(a,glyph[n],x+5,top+(h-size)/2,size,theme->accent);
    }
}

static void mobile_theme_card(App *a,Rect card,const Theme *theme,int id,const ThemeFile *file){
    if(card.y>=a->clip.y+a->clip.h||card.y+card.h<=a->clip.y)return;
    int tone=theme==&themes[1]?0:theme==&themes[2]?3:-1;
    desktop_settings_tile(a,card,id,16,tone);
    bool selected=theme==ui_theme;
    int foot=card.y+card.h-MOBILE_CONTROL_LP;
    mobile_theme_sample(a,(Rect){card.x+8,card.y+8,card.w-16,card.h-MOBILE_CONTROL_LP-10},theme,file);
    if(selected)mobile_state_glow(a,card,16,tone>=0?tone:3);
    uint32_t marker=selected?ORANGE:MUTED;
    vector_circle(a,card.x+18,foot+MOBILE_CONTROL_LP/2,8,2,marker);
    if(selected)vector_circle(a,card.x+18,foot+MOBILE_CONTROL_LP/2,5,5,marker);
    int action_width=file?MOBILE_CONTROL_LP:0;
    mobile_home_label(a,(Rect){card.x+32,foot,card.w-40-action_width,MOBILE_CONTROL_LP},
                      MOBILE_FONT_BODY,1,TEXT,theme->name,false);
    if(file){
        int remove=A_THEME_REMOVE+(int)(file-theme_files);
        Rect key={card.x+card.w-MOBILE_CONTROL_LP,foot,MOBILE_CONTROL_LP,MOBILE_CONTROL_LP};
        bool armed=a->theme_armed==remove&&a->now<a->theme_armed_until;
        if(armed)veil(a,key,10,RED,60);
        icon(a,ICON_TRASH,key.x+12,key.y+12,MOBILE_ICON_LP,armed?RED:ORANGE);
        char label[144];
        snprintf(label,sizeof(label),"%s · %s",tr("Remove theme"),theme->name);
        register_labeled_button(a,key,remove,ui_free(a),0,label);
    }
    register_labeled_button(a,(Rect){card.x,card.y,card.w,card.h},id,ui_free(a),0,theme->name);
}

static void render_mobile_theme_gallery(App *a){
    mobile_theme_heading(a,false);
    Rect view=mobile_theme_viewport(a);
    if(view.h<1)return;
    static const int gap=MOBILE_GRID_GAP_LP,hero_h=76,card_h=146;
    int columns=CLAMP((view.w+gap)/(136+gap),1,4);
    int card_w=MIN(192,(view.w-gap*(columns-1))/columns);
    int card_left=view.x+(view.w-card_w*columns-gap*(columns-1))/2;
    int imported=0;
    for(unsigned n=0;n<theme_file_count;n++)if(theme_file_ui(&theme_files[n]))imported++;
    int rows=((int)THEME_COUNT+imported+columns-1)/columns;
    /* The commands fill their rows edge to edge with the cards' gap between them: Undo on the left, Background
       from a photo on the right, each as far from its edge of the page as the other (2026-12-04, the owner). A third
       command, when themes were removed, joins a wide row or takes a row of its own. */
    int commands=theme_files_hidden?3:2, per_row=commands==3&&view.w>=568?3:2;
    a->page_content=hero_h+gap+rows*(card_h+gap)+((commands+per_row-1)/per_row)*(MOBILE_CONTROL_LP+gap);
    a->page_scroll=MIN(a->page_scroll,page_max_scroll(a));
    int y=view.y-(int)a->page_scroll;
    a->clip=view;a->clip_active=true;
    Rect hero={view.x,y,view.w,hero_h};
    if(ui_effects==FX_OFF)flat_fill(a,hero,18,PANEL);
    else glass_surface(a,hero,18,false);
    int edit_w=MIN(162,view.w/2);
    int edit_x=view.x+view.w-edit_w-8;
    icon(a,ICON_LAYERS,hero.x+12,hero.y+25,MOBILE_ICON_LP,ORANGE);
    mobile_home_label(a,(Rect){hero.x+45,hero.y+7,edit_x-hero.x-51,25},MOBILE_FONT_SECONDARY,
                      1,MUTED,te_label("Current theme","Поточна тема","Aktuelles Thema"),false);
    mobile_home_label(a,(Rect){hero.x+45,hero.y+32,edit_x-hero.x-51,33},MOBILE_FONT_BODY,
                      1,TEXT,ui_theme->name,false);
    mobile_theme_key(a,(Rect){edit_x,y+14,edit_w,MOBILE_CONTROL_LP},A_THEME_EDIT,
                     tr("Edit current theme"),0,3,false,ui_free(a));
    y+=hero_h+gap;
    int slot=0;
    for(unsigned position=0;position<THEME_COUNT;position++){
        int n=position<2?1-(int)position:(int)position;
        Rect card={card_left+slot%columns*(card_w+gap),y+slot/columns*(card_h+gap),card_w,card_h};
        mobile_theme_card(a,card,&themes[n],A_THEME_ITEM+n,NULL);
        slot++;
    }
    for(unsigned n=0;n<theme_file_count;n++){
        ThemeFile *file=&theme_files[n];
        if(!theme_file_ui(file))continue;
        Rect card={card_left+slot%columns*(card_w+gap),y+slot/columns*(card_h+gap),card_w,card_h};
        mobile_theme_card(a,card,&file->theme,A_THEME_ITEM+THEME_COUNT+(int)n,file);
        slot++;
    }
    y+=rows*(card_h+gap);
    static const struct {int id,glyph,tone;const char *name;} actions[]={
        {D_THEME_UNDO,0,0,"Undo"},{A_THEME_PHOTO,0,2,"Background from a photo"},
        {A_THEME_RESTORE,0,1,"Return removed themes"},
    };
    for(int n=0;n<commands;n++){
        int column=n%per_row,in_row=MIN(per_row,commands-n/per_row*per_row),span=view.w-gap*(in_row-1);
        /* Whole pixels: the last key of a row ends on the page's edge. */
        int left=view.x+span*column/in_row+gap*column,width=span*(column+1)/in_row-span*column/in_row;
        Rect key={left,y+n/per_row*(MOBILE_CONTROL_LP+gap),width,MOBILE_CONTROL_LP};
        mobile_theme_key(a,key,actions[n].id,tr(actions[n].name),actions[n].glyph,actions[n].tone,false,
                         ui_free(a)&&(n!=0||*a->previous_desktop_theme));
    }
    a->clip_active=false;
    scroll_indicator(a,(Rect){view.x+view.w+4,view.y,3,view.h},a->page_scroll,a->page_content,ORANGE);
    mobile_home_nav(a);
}

typedef struct {
    Rect view, role, group, swatches, color, hue, bars[7], shape_preview, format;
    int columns, swatch_width, colors_height, shapes_height;
} MobileThemeEditor;

static MobileThemeEditor mobile_theme_editor_geometry(const App *a){
    MobileThemeEditor g={.view=mobile_theme_viewport(a)};
    int gap=MOBILE_GRID_GAP_LP,w=g.view.w,x=g.view.x,y=g.view.y-(int)a->page_scroll;
    g.role=(Rect){x,y,w,MOBILE_CONTROL_LP};
    g.group=(Rect){x,y+MOBILE_CONTROL_LP+gap,w,MOBILE_CONTROL_LP};
    g.columns=MIN(8,(w+8)/(MOBILE_CONTROL_LP+8));
    g.swatch_width=(w-(g.columns-1)*8)/g.columns;
    int page_roles=MIN(8,EDITOR_ROLES-8*a->editor_page);
    int swatch_rows=(page_roles+g.columns-1)/g.columns;
    g.swatches=(Rect){x,g.group.y+MOBILE_CONTROL_LP+gap,w,swatch_rows*(MOBILE_CONTROL_LP+8)-8};
    int color_y=g.swatches.y+g.swatches.h+gap, color_h=126;
    g.color=(Rect){x,color_y,w-MOBILE_CONTROL_LP-gap,color_h};
    g.hue=(Rect){x+w-MOBILE_CONTROL_LP,color_y,MOBILE_CONTROL_LP,color_h};
    int first_color=color_y+color_h+gap;
    int preview_height=2*MOBILE_CONTROL_LP+gap;
    if(a->editor.flags&THEME_FLAG_BENTO)preview_height+=gap;
    g.shape_preview=(Rect){x,y,w,preview_height};
    int first_shape=y+g.shape_preview.h+gap;
    for(int i=0;i<7;i++){
        int top=i<4?first_color+i*(MOBILE_THEME_SLIDER_ROW+gap):first_shape+(i-4)*(MOBILE_THEME_SLIDER_ROW+gap);
        int lead=w*38/100;
        g.bars[i]=(Rect){x+lead,top+8,w-lead-12,MOBILE_CONTROL_LP};
    }
    g.format=(Rect){x,first_shape+3*(MOBILE_THEME_SLIDER_ROW+gap),w,MOBILE_CONTROL_LP};
    g.colors_height=first_color-y+4*(MOBILE_THEME_SLIDER_ROW+gap)-gap;
    g.shapes_height=g.format.y-y+g.format.h;
    return g;
}

static Rect mobile_theme_editor_control(const App *a,int kind){
    MobileThemeEditor g=mobile_theme_editor_geometry(a);
    if(kind==1)return g.color;
    if(kind==2)return g.hue;
    return g.bars[kind-3];
}

static bool mobile_theme_slider_action(int id){return id>=D_THEME_SLIDER&&id<D_THEME_SLIDER+7;}

static int mobile_theme_slider_max(int id){
    int index=id-D_THEME_SLIDER;
    if(index>=4)return editor_style_max[index-4];
    return index==0?62:100;
}

static int mobile_theme_slider_value(const App *a,int id){
    int index=id-D_THEME_SLIDER;
    if(index>=4)return editor_style(&a->editor,index-4);
    if(index==0)return (int)lroundf(100.f*(255-a->editor.surface_alpha)/255.f);
    return editor_level(&a->editor,index);
}

static bool mobile_theme_slider_set(App *a,int id,int value){
    if(!mobile_theme_fixed(a)||a->screen!=THEME_EDITOR||!ui_free(a)||a->pointer_down)return false;
    int index=id-D_THEME_SLIDER;
    if((index>=4)!=a->editor_shape)return false;
    int maximum=mobile_theme_slider_max(id);
    editor_adjust(a,index,(float)CLAMP(value,0,maximum)/maximum);
    return true;
}

static const char *mobile_theme_editor_slider_name(int index){
    static const char *const labels[][3]={
        {"Transparency","Прозорість","Transparenz"},{"Border transparency","Прозорість рамки","Randtransparenz"},
        {"Shadow","Сила тіні","Schatten"},{"Backdrop blur","Розмиття тла","Hintergrundunschärfe"},
        {"Tile corners","Кути плиток","Kachelecken"},{"Icon corners","Кути значків","Symbolecken"},
        {"Border width","Товщина рамки","Randbreite"},
    };
    return te_label(labels[index][0],labels[index][1],labels[index][2]);
}

static void mobile_theme_editor_slider(App *a,const MobileThemeEditor *g,int index){
    Rect bar=g->bars[index],row={g->view.x,bar.y-8,g->view.w,MOBILE_THEME_SLIDER_ROW};
    if(row.y>=g->view.y+g->view.h||row.y+row.h<=g->view.y)return;
    int id=D_THEME_SLIDER+index,maximum=index<4?100:editor_style_max[index-4];
    int level=index<4?editor_level(&a->editor,index):editor_style(&a->editor,index-4);
    int visible=index==0?(int)lroundf(100.f*(255-a->editor.surface_alpha)/255):level;
    desktop_settings_tile(a,row,id,16,index<4?index:index-4);
    const char *label=mobile_theme_editor_slider_name(index);
    mobile_home_label(a,(Rect){row.x+10,row.y+4,bar.x-row.x-15,row.h-8},MOBILE_FONT_SECONDARY,2,TEXT,label,false);
    char value[24];snprintf(value,sizeof(value),index<4?"%d%%":"%d",visible);
    mobile_home_label(a,(Rect){bar.x,bar.y,bar.w,22},MOBILE_FONT_SECONDARY,1,TEXT,value,true);
    int cy=bar.y+34,cx=bar.x+(bar.w-1)*level/maximum;
    flat_fill(a,(Rect){bar.x,cy-3,bar.w,6},3,LINE);
    if(cx>bar.x)flat_fill(a,(Rect){bar.x,cy-3,cx-bar.x,6},3,ORANGE);
    vector_circle(a,cx,cy,8,8,ui_theme->knob);
    register_labeled_button(a,bar,id,ui_free(a),0,label);
}

/* The editor previews the draft pigment while the surrounding page keeps its
   active theme. Submit the same inlaid surface as Home before drawing its ink. */
static void mobile_theme_draft_glass(App *a,Rect box,int radius,uint32_t fill,uint32_t ink,unsigned opacity){
    if(ui_effects==FX_OFF){
        veil(a,box,radius,fill,opacity);
        return;
    }
    int saved_tone=fx_tone;
    uint32_t saved_glow=fx_glow;
    fx_tone=-1;
    fx_glow=ink?ink:0xffffff;
    glass_inlay=true;
    liquid_glass(a,box,radius,true,mix_rgb(fill,0xffffff,24),fill,opacity);
    glass_close_inlay(a,box,(Rect){0});
    fx_glow=saved_glow;
    fx_tone=saved_tone;
}

static void mobile_theme_editor_colors(App *a,const MobileThemeEditor *g){
    char role[80],hex[24];editor_name(a->editor_role,role,sizeof(role));
    uint32_t color=*editor_color(&a->editor,a->editor_role);
    snprintf(hex,sizeof(hex),"#%06X",color);
    desktop_settings_tile(a,g->role,0,16,3);
    mobile_home_label(a,(Rect){g->role.x+12,g->role.y,g->role.w-128,g->role.h},MOBILE_FONT_BODY,1,TEXT,role,false);
    flat_fill(a,(Rect){g->role.x+g->role.w-112,g->role.y+12,24,24},6,color);
    mobile_home_label(a,(Rect){g->role.x+g->role.w-80,g->role.y,72,g->role.h},MOBILE_FONT_SECONDARY,1,TEXT,hex,true);
    Rect group=g->group;
    if(ui_effects==FX_OFF)flat_fill(a,group,16,PANEL);
    else glass_surface(a,group,16,false);
    mobile_home_button(a,(Rect){group.x,group.y,MOBILE_CONTROL_LP,group.h},D_THEME_PREVIOUS,ICON_BACK,
                       tr("Previous"),ui_free(a));
    mobile_home_button(a,(Rect){group.x+group.w-MOBILE_CONTROL_LP,group.y,MOBILE_CONTROL_LP,group.h},
                       A_TE_PAGE,ICON_CHEVRON,tr("Next"),ui_free(a));
    char name[96];
    snprintf(name,sizeof(name),"%s %d / %d",te_label("Color group","Група кольорів","Farbgruppe"),
             a->editor_page+1,EDITOR_PAGES);
    mobile_home_label(a,(Rect){group.x+48,group.y,group.w-96,group.h},MOBILE_FONT_BODY,1,TEXT,name,true);
    for(int n=0;n<8;n++){
        int slot=8*a->editor_page+n;
        if(slot>=EDITOR_ROLES)break;
        Rect key={g->swatches.x+n%g->columns*(g->swatch_width+8),g->swatches.y+n/g->columns*(MOBILE_CONTROL_LP+8),
                  g->swatch_width,MOBILE_CONTROL_LP};
        uint32_t ink=*editor_color(&a->editor,slot);
        mobile_theme_draft_glass(a,key,12,ink,ink,220);
        /* A clear swatch of the exact selected RGB stays inside the lit rim. */
        flat_fill(a,(Rect){key.x+7,key.y+7,key.w-14,key.h-14},6,ink);
        tile_outline(a,key,12,slot==a->editor_role?3:1,slot==a->editor_role?ORANGE:EDGE,230);
        editor_name(slot,name,sizeof(name));
        register_labeled_button(a,key,A_TE_COLOR+slot,ui_free(a),0,name);
    }
    Rect color_box=g->color,hue_box=g->hue;
    if(color_box.y+color_box.h>g->view.y&&color_box.y<g->view.y+g->view.h){
        for(int x=0;x<color_box.w;x+=2){
            uint32_t top=editor_rgb(a->editor_hue,(float)x/(color_box.w-1),1.f);
            gradient(a,(Rect){color_box.x+x,color_box.y,MIN(2,color_box.w-x),color_box.h},0,top,0);
        }
        for(int y=0;y<hue_box.h;y+=2)
            rectangle(a,(Rect){hue_box.x,hue_box.y+y,hue_box.w,MIN(2,hue_box.h-y)},
                      editor_rgb((float)y/(hue_box.h-1),1,1));
        tile_outline(a,color_box,4,1,EDGE,210);
        tile_outline(a,hue_box,4,1,EDGE,210);
        int cx=color_box.x+(int)((color_box.w-1)*a->editor_sat);
        int cy=color_box.y+(int)((color_box.h-1)*(1-a->editor_value));
        int hy=hue_box.y+(int)((hue_box.h-1)*a->editor_hue);
        vector_circle(a,cx,cy,8,4,0);
        vector_circle(a,cx,cy,7,2,0xffffff);
        vector_circle(a,hue_box.x+hue_box.w/2,hy,8,4,0);
        vector_circle(a,hue_box.x+hue_box.w/2,hy,7,2,0xffffff);
    }
    for(int i=0;i<4;i++)mobile_theme_editor_slider(a,g,i);
}

static void mobile_theme_editor_shapes(App *a,const MobileThemeEditor *g){
    Rect group=g->shape_preview;
    int half=(group.w-MOBILE_GRID_GAP_LP)/2;
    const ThemeFileHeader *draft=&a->editor;
    int radius=editor_style(draft,0),badge=editor_style(draft,1),rim=editor_style(draft,2);
    bool tiles=(draft->flags&THEME_FLAG_BENTO)!=0;
    const int glyph[]={A_FILES,ICON_TERMINAL},tone[]={0,3};
    const char *labels[]={tr("Files"),tr("Terminal")};
    const char *details[]={tr("Home and mounted storage"),tr("Current user session")};
    for(int i=0;i<2;i++){
        Rect card=tiles?(Rect){group.x+i*(half+MOBILE_GRID_GAP_LP),group.y,half,group.h}:
                        (Rect){group.x,group.y+i*(MOBILE_CONTROL_LP+MOBILE_GRID_GAP_LP),group.w,MOBILE_CONTROL_LP};
        uint32_t fill=draft->tile_fill[tone[i]],ink=draft->tile_ink[tone[i]];
        if(ui_effects!=FX_OFF&&draft->shadow_strength)float_shadow(a,card,radius,draft->shadow_strength/3);
        mobile_theme_draft_glass(a,card,radius,fill,ink,draft->surface_alpha);
        tile_outline(a,card,radius,nx(rim),draft->colors[4],draft->edge_alpha);
        Rect mark={card.x+10,card.y+(tiles?8:(card.h-40)/2),40,40};
        veil(a,mark,badge,draft->colors[1],draft->surface_alpha);
        icon(a,glyph[i],mark.x+(mark.w-MOBILE_ICON_LP)/2,mark.y+(mark.h-MOBILE_ICON_LP)/2,MOBILE_ICON_LP,ink);
        int x=tiles?card.x+12:mark.x+mark.w+10;
        int y=tiles?mark.y+mark.h+4:card.y+3,width=card.x+card.w-10-x;
        mobile_home_label(a,(Rect){x,y,width,22},MOBILE_FONT_BODY,1,draft->colors[5],labels[i],false);
        mobile_home_label(a,(Rect){x,y+22,width,tiles?34:19},MOBILE_FONT_SECONDARY,tiles?2:1,draft->colors[6],details[i],false);
    }
    for(int i=4;i<7;i++)mobile_theme_editor_slider(a,g,i);
    Rect key=g->format;key.w=half;
    mobile_theme_key(a,key,A_TE_LAYOUT,te_label("Tiles","Плитки","Kacheln"),ICON_OVERVIEW,0,tiles,ui_free(a)&&!tiles);
    key.x+=half+MOBILE_GRID_GAP_LP;
    mobile_theme_key(a,key,A_TE_LAYOUT,te_label("List","Список","Liste"),0,3,!tiles,ui_free(a)&&tiles);
}

static void render_mobile_theme_editor(App *a){
    mobile_theme_heading(a,true);
    Rect view=mobile_theme_viewport(a);
    const int gap=MOBILE_GRID_GAP_LP,half=(view.w-gap)/2;
    Rect tab={view.x,MOBILE_THEME_BODY_TOP,half,MOBILE_CONTROL_LP};
    mobile_theme_key(a,tab,A_TE_COLORS_TAB,te_label("Colors","Кольори","Farben"),0,0,
                     !a->editor_shape,ui_free(a)&&a->editor_shape);
    tab.x+=half+gap;tab.w=view.w-half-gap;
    mobile_theme_key(a,tab,A_TE_TILES_TAB,te_label("Tiles","Плитки","Kacheln"),ICON_OVERVIEW,1,
                     a->editor_shape,ui_free(a)&&!a->editor_shape);
    MobileThemeEditor g=mobile_theme_editor_geometry(a);
    a->page_content=a->editor_shape?g.shapes_height:g.colors_height;
    if(a->page_scroll>page_max_scroll(a)){
        a->page_scroll=page_max_scroll(a);
        g=mobile_theme_editor_geometry(a);
    }
    a->clip=view;a->clip_active=true;
    if(a->editor_shape)mobile_theme_editor_shapes(a,&g);
    else mobile_theme_editor_colors(a,&g);
    a->clip_active=false;
    scroll_indicator(a,(Rect){view.x+view.w+4,view.y,3,view.h},a->page_scroll,a->page_content,ORANGE);
    int y=mobile_theme_editor_footer(a),save_w=MIN(110,view.w/3);
    char name[144];snprintf(name,sizeof(name),"%s · %s",te_label("Name","Назва","Name"),a->editor.name);
    mobile_theme_key(a,(Rect){view.x,y,view.w-save_w-gap,MOBILE_CONTROL_LP},A_TE_NAME,name,0,3,false,ui_free(a));
    const char *save=a->editor_confirm_contrast?te_label("Save anyway","Зберегти все одно","Trotzdem speichern"):
                                              te_label("Save","Зберегти","Speichern");
    mobile_theme_key(a,(Rect){view.x+view.w-save_w,y,save_w,MOBILE_CONTROL_LP},A_TE_SAVE,save,0,5,false,ui_free(a));
    if(a->editor_warning[0])
        mobile_home_label(a,(Rect){view.x,y-42,view.w,42},MOBILE_FONT_SECONDARY,2,ORANGE,a->editor_warning,false);
    if(a->nav_mode==NAV_GESTURES){
        int middle=mobile_home_width()/2;
        flat_fill(a,(Rect){middle-60,mobile_home_height()-9,120,4},2,MUTED);
    }else if(a->nav_mode==NAV_BUTTONS){
        const int edge=mobile_home_height()-MOBILE_CONTROL_LP,width=view.w/3;
        static const int actions[]={A_NAV_BACK,A_NAV_HOME,A_NAV_TERMINAL};
        static const int glyphs[]={ICON_BACK,ICON_HOME,ICON_WINDOWS};
        static const char *const labels[]={"Back","Home","Windows"};
        for(int i=0;i<3;i++)
            mobile_home_button(a,(Rect){view.x+i*width,edge,width,MOBILE_CONTROL_LP},
                               actions[i],glyphs[i],tr(labels[i]),true);
    }
}

#endif

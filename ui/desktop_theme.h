/* SPDX-License-Identifier: MIT */
#ifndef MAINLINE_DESKTOP_THEME_H
#define MAINLINE_DESKTOP_THEME_H

static bool desktop_theme_fixed(const App *a){
    return desktop_settings_window_fixed(a)&&a->screen==THEME;
}

static Rect desktop_theme_viewport(const App *a){
    return desktop_settings_column(desktop_settings_body(a),desktop_settings_page_width(a));
}

/* A palette sample of the same desktop arrangement in each theme. The
 * miniatures use the candidate's actual material and terminal colors. */
static void desktop_theme_sample(App *a,Rect box,const Theme *theme,const ThemeFile *file){
    uint32_t high=theme->material==MATERIAL_AMOLED?theme->bg:theme->panel2;
    uint32_t low=theme->bg;
    unsigned width,height;
    const uint8_t *image=theme_preview_image(theme,file,&width,&height);
    if(image){
        const uint8_t *top=image+((size_t)(height/5)*width+width/3)*3;
        const uint8_t *bottom=image+((size_t)(height*4/5)*width+width*2/3)*3;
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
        /* The chosen card glows in its tone; no ring around it. */
        if(active)desktop_settings_glow(a,card,16,tone>=0?tone:3);
        desktop_settings_tile(a,card,id,16,tone);
        desktop_theme_sample(a,(Rect){card.x+10,card.y+10,card.w-20,card.h-51},theme,file);
        Rect label={card.x+38,card.y+card.h-38,card.w-(file?88:48),38};
        bool strong=desktop_text_strong_use(true);  /* the theme's name is bold, as on the render 14 */
        desktop_settings_label(a,label,DESKTOP_FONT_BODY,1,TEXT,theme->name);
        desktop_text_strong_use(strong);
        if(active){
            vector_circle(a,card.x+22,label.y+19,11,11,ORANGE);
            icon(a,ICON_CHECK,card.x+15,label.y+12,14,ON_ORANGE);
        }else vector_circle(a,card.x+22,label.y+19,10,2,MUTED);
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

/* Themes (reference 14): what is applied, the four public themes as cards, then the commands. */
static void render_desktop_theme_fixed(App *a){
    Rect body=desktop_settings_page_begin(a,"Theme",ICON_LAYERS);
    Rect view=desktop_theme_viewport(a);
    int gap=DESKTOP_GRID_GAP_LP;
    static const int tones[]={1,0,4,5};
    const int columns=view.w>=416?2:1, card_h=148, stride=card_h+gap;
    const int width=MIN(view.w,272*columns+gap*(columns-1));
    const int card_w=(width-gap*(columns-1))/columns;
    const int left=view.x+(view.w-width)/2;
    const int rows=((int)THEME_COUNT+columns-1)/columns;
    const int status_h=DESKTOP_CONTROL_LP+gap;
    static const struct {const char *label;int id,glyph,tone;} tools[]={
        {"Apply",D_THEME_APPLY,0,-1},{"Undo",D_THEME_UNDO,0,-1},
        {"Create theme",D_THEME_CREATE,ICON_LAYERS,0},{"Import theme",A_THEME_ADD,ICON_DOWNLOAD,3},
        {"Edit current theme",A_THEME_EDIT,ICON_TUNE,5},{"Background from a photo",A_THEME_PHOTO,ICON_IMAGE,-1},
        {"Return removed themes",A_THEME_RESTORE,ICON_TRASH,-1},
    };
    Rect commands[G_N_ELEMENTS(tools)];
    int x=left,y=status_h+rows*stride+4;
    for(unsigned n=0;n<G_N_ELEMENTS(tools);n++){
        if(tools[n].id==A_THEME_RESTORE&&!theme_files_hidden){commands[n]=(Rect){0};continue;}
        DesktopText *layout=desktop_layout(tr(tools[n].label),DESKTOP_FONT_BODY,-1,1,0,false);
        int w=MIN(width,MAX(84,(int)lround((double)layout->measured/nx(100)*100)+32+(tools[n].glyph?28:0)));
        if(x+w>left+width){x=left;y+=DESKTOP_CONTROL_LP+8;}
        commands[n]=(Rect){x,y,w,DESKTOP_CONTROL_LP};x+=w+8;
    }
    int imported_top=y+DESKTOP_CONTROL_LP+gap, imported_count=0;
    for(unsigned n=0;n<theme_file_count;n++)if(theme_file_ui(&theme_files[n]))imported_count++;
    a->page_content=imported_top+((imported_count+columns-1)/columns)*stride;
    a->page_scroll=MIN(a->page_scroll,page_max_scroll(a));
    int top=view.y-(int)a->page_scroll;
    Rect previous=a->clip;bool clipped=a->clip_active;
    desktop_settings_clip(a,body);
    Rect status={left,top,width,DESKTOP_CONTROL_LP};
    if(status.y+status.h>a->clip.y){
        desktop_settings_tile(a,status,0,12,-1);
        char current[160];
        snprintf(current,sizeof(current),tr("Current theme: %s"),ui_theme->name);
        desktop_settings_label(a,(Rect){status.x+16,status.y,status.w-32,status.h},DESKTOP_FONT_BODY,1,TEXT,current);
    }
    for(unsigned n=0;n<THEME_COUNT;n++){
        Rect card={left+(int)(n%columns)*(card_w+gap),top+status_h+(int)(n/columns)*stride,card_w,card_h};
        desktop_theme_card(a,card,&themes[n],A_THEME_ITEM+(int)n,tones[n],NULL);
    }
    for(unsigned n=0;n<G_N_ELEMENTS(tools);n++){
        Rect box=commands[n];
        if(!box.w)continue;
        int offset=box.y, id=tools[n].id, glyph=tools[n].glyph;
        bool enabled=ui_free(a)&&(id==D_THEME_APPLY?*a->desktop_theme_choice:
                                   id==D_THEME_UNDO?*a->previous_desktop_theme:true);
        box.y+=top;
        if(box.y+box.h>a->clip.y&&box.y<a->clip.y+a->clip.h){
            desktop_settings_tile(a,box,id,12,id==D_THEME_APPLY?(enabled?3:-1):tools[n].tone);
            if(id==D_THEME_APPLY&&enabled)veil(a,box,12,ORANGE,200);
            uint32_t ink=!enabled?MUTED:id==D_THEME_APPLY?ON_ORANGE:TEXT;
            int indent=glyph?40:16;
            if(glyph)icon(a,glyph,box.x+12,box.y+10,20,enabled?ORANGE:MUTED);
            DesktopText *layout=desktop_layout(tr(tools[n].label),DESKTOP_FONT_BODY,-1,1,0,false);
            int text_w=(int)lround((double)layout->measured/nx(100)*100);
            if(!glyph)indent=MAX(12,(box.w-text_w)/2);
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
    a->clip=previous;a->clip_active=clipped;
    desktop_settings_scrollbar(a,view,a->page_scroll,a->page_content);
}

/* ---- The theme editor (reference 15): colors or tiles on the left, the draft on the right. */
enum { DESKTOP_EDITOR_SPLIT_LP = 600, DESKTOP_EDITOR_PREVIEW_LP = 236, DESKTOP_EDITOR_FOOTER_MARGIN_LP = 16 };

static bool desktop_theme_editor_view(const App *a){
    return desktop_settings_window_fixed(a)&&a->screen==THEME_EDITOR;
}

typedef struct { Rect left, right, tabs[2], name, group, prev, next, swatches, sv, hues, bars[7], layout, cancel, save, scroll;
                 int origin, content; } DesktopThemeEditor;

/* One geometry for drawing and for editor_touch (editor_control). */
static DesktopThemeEditor desktop_theme_editor_geometry(const App *a){
    DesktopThemeEditor e={0};
    Rect view=desktop_settings_column(desktop_settings_body(a),desktop_settings_page_width(a));
    int gap=DESKTOP_GRID_GAP_LP,c=DESKTOP_CONTROL_LP;
    bool two=view.w>=DESKTOP_EDITOR_SPLIT_LP;
    e.origin=view.y-(int)a->page_scroll;
    int lw=two?view.w-DESKTOP_EDITOR_PREVIEW_LP-gap:view.w;
    e.left=(Rect){view.x,e.origin,lw,0};
    int y=e.origin;
    e.tabs[0]=(Rect){view.x,y,MIN(150,(lw-8)/2),c};
    e.tabs[1]=(Rect){view.x+e.tabs[0].w+8,y,e.tabs[0].w,c};
    y+=c+gap+24;
    e.name=(Rect){view.x,y,lw,c};
    y+=c+gap;
    if(!a->editor_shape){
        y+=22;
        e.prev=(Rect){view.x,y,c,c};
        e.next=(Rect){view.x+lw-c,y,c,c};
        e.group=(Rect){view.x+c+8,y,lw-2*c-16,c};
        y+=c+8;
        e.swatches=(Rect){view.x,y,lw,2*36+8};
        y+=e.swatches.h+gap;
        e.sv=(Rect){view.x,y,lw,112};
        y+=e.sv.h+10;
        e.hues=(Rect){view.x,y,lw,20};
        y+=e.hues.h+30;
        for(int i=0;i<4;i++){e.bars[i]=(Rect){view.x+lw/2,y,lw/2,c};y+=c+8;}
    }else{
        for(int i=4;i<7;i++){e.bars[i]=(Rect){view.x+lw/2,y,lw/2,c};y+=c+8;}
        e.layout=(Rect){view.x,y,lw,c};
        y+=c+8;
    }
    e.left.h=y-e.origin;
    if(two){
        e.right=(Rect){view.x+lw+gap,e.origin,DESKTOP_EDITOR_PREVIEW_LP,MAX(e.left.h,5*56+2*24)};
        y=MAX(y,e.right.y+e.right.h+gap);
    }else{
        e.right=(Rect){view.x,y+gap,lw,5*56+2*24};
        y=e.right.y+e.right.h+gap;
    }
    /* Cancel and Save stand in a footer of their own at the window's foot, clear of its edge, as in the render 15;
       the colours and tiles scroll above it. The content counts the footer, so its end scrolls clear of it. */
    int w=MIN(150,(view.w-8)/2),foot=view.y+view.h-DESKTOP_EDITOR_FOOTER_MARGIN_LP-c;
    int reserved=c+DESKTOP_EDITOR_FOOTER_MARGIN_LP+gap+(a->editor_warning[0]?28:0);
    e.cancel=(Rect){view.x+view.w-2*w-8,foot,w,c};
    e.save=(Rect){view.x+view.w-w,foot,w,c};
    e.scroll=(Rect){view.x,view.y,view.w,MAX(0,view.h-reserved)};
    e.content=y-e.origin+reserved;
    return e;
}

static Rect desktop_theme_editor_control(const App *a,int kind){
    DesktopThemeEditor e=desktop_theme_editor_geometry(a);
    if(kind==1)return e.sv;
    if(kind==2)return e.hues;
    int bar=kind-3;
    if(bar<0||bar>=7)return (Rect){0};
    Rect r=e.bars[bar];
    return (Rect){r.x+10,r.y,MAX(1,r.w-20),r.h};
}

static void desktop_theme_editor_button(App *a,Rect r,int id,const char *label,int glyph,bool chosen,int tone,bool raw){
    if(chosen)desktop_settings_glow(a,r,12,tone);
    desktop_settings_tile(a,r,id,12,chosen?tone:-1);
    int indent=12;
    if(glyph){icon(a,glyph,r.x+10,r.y+10,20,ORANGE);indent=38;}
    else if(id==A_BACK){
        DesktopText *layout=desktop_layout(tr(label),DESKTOP_FONT_BODY,-1,1,0,false);
        indent=MAX(12,(r.w-(int)lround((double)layout->measured/nx(100)*100))/2);
    }
    raw_text(raw);
    desktop_settings_label(a,(Rect){r.x+indent,r.y,r.w-indent-8,r.h},DESKTOP_FONT_BODY,1,TEXT,raw?label:tr(label));
    raw_text(false);
    desktop_settings_control(a,r,id,ui_free(a),label,r.y-a->clip.y+(int)a->page_scroll);
}

static void desktop_theme_editor_bar(App *a,Rect r,const char *label,int value,int maximum,int kind){
    char text[120];
    snprintf(text,sizeof(text),"%s  %d",label,value);
    raw_text(true);
    desktop_settings_label(a,(Rect){r.x-r.w,r.y,r.w-12,r.h},DESKTOP_FONT_BODY,1,TEXT,text);
    raw_text(false);
    Rect track=desktop_theme_editor_control(a,kind);
    Rect line_box={track.x,track.y+track.h/2-3,track.w,6};
    int knob=line_box.x+(line_box.w-1)*value/MAX(1,maximum);
    flat_fill(a,line_box,3,LINE);
    if(knob>line_box.x)flat_fill(a,(Rect){line_box.x,line_box.y,knob-line_box.x,6},3,ORANGE);
    vector_circle(a,knob,line_box.y+3,9,9,mix_rgb(LINE,TEXT,40u));
    vector_circle(a,knob,line_box.y+3,8,8,ui_theme->knob);
}

/* The draft's own colours on tiles of the desktop: what Save will apply. */
static void desktop_theme_editor_preview(App *a,Rect r){
    ThemeFileHeader *d=&a->editor;
    flat_fill(a,r,18,d->colors[0]);
    tile_outline(a,r,18,1,d->colors[4],120);
    static const struct {const char *label;int glyph;} rows[]={
        {"Files",A_FILES},{"Browser",ICON_BROWSER},{"Terminal",ICON_TERMINAL},{"Apps",ICON_LAYERS},{"Settings",ICON_TUNE},
    };
    for(int n=0;n<5;n++){
        Rect row={r.x+14,r.y+16+n*56,r.w-28,46};
        flat_fill(a,row,14,d->tile_fill[n]);
        tile_outline(a,row,14,1,d->colors[4],90);
        icon(a,rows[n].glyph,row.x+12,row.y+12,22,d->tile_ink[n]);
        desktop_settings_label(a,(Rect){row.x+46,row.y,row.w-80,row.h},DESKTOP_FONT_BODY,1,d->colors[5],tr(rows[n].label));
        icon(a,ICON_CHEVRON,row.x+row.w-26,row.y+14,18,d->colors[6]);
    }
}

static void desktop_theme_editor_fixed(App *a){
    Rect body=desktop_settings_page_begin(a,te_label("Theme editor","Редактор теми","Themeneditor"),ICON_LAYERS);
    DesktopThemeEditor e=desktop_theme_editor_geometry(a);
    ThemeFileHeader *d=&a->editor;
    a->page_content=e.content;
    a->page_scroll=MIN(a->page_scroll,page_max_scroll(a));
    e=desktop_theme_editor_geometry(a);
    Rect previous=a->clip;bool clipped=a->clip_active;
    desktop_settings_clip(a,(Rect){body.x,body.y,body.w,e.scroll.y+e.scroll.h-body.y});
    desktop_theme_editor_button(a,e.tabs[0],A_TE_COLORS_TAB,te_label("Colors","Кольори","Farben"),ICON_THEME,!a->editor_shape,3,true);
    desktop_theme_editor_button(a,e.tabs[1],A_TE_TILES_TAB,te_label("Tiles","Плитки","Kacheln"),ICON_OVERVIEW,a->editor_shape,0,true);
    desktop_settings_label(a,(Rect){e.name.x,e.name.y-24,e.name.w,20},DESKTOP_FONT_SECONDARY,1,MUTED,
                           te_label("Theme name","Назва теми","Themenname"));
    desktop_theme_editor_button(a,e.name,A_TE_NAME,d->name,0,false,-1,true);
    if(!a->editor_shape){
        char label[120],name[80];
        editor_name(a->editor_role,name,sizeof(name));
        desktop_settings_label(a,(Rect){e.group.x-48,e.group.y-24,e.group.w,20},DESKTOP_FONT_SECONDARY,1,MUTED,
                               te_label("Color role","Роль кольору","Farbrolle"));
        desktop_settings_tile(a,e.prev,D_THEME_PREVIOUS,12,-1);
        icon(a,ICON_BACK,e.prev.x+9,e.prev.y+9,22,ORANGE);
        desktop_settings_control(a,e.prev,D_THEME_PREVIOUS,ui_free(a),"Previous color group",e.prev.y-e.origin);
        desktop_settings_tile(a,e.next,A_TE_PAGE,12,-1);
        icon(a,ICON_CHEVRON,e.next.x+11,e.next.y+11,18,ORANGE);
        desktop_settings_control(a,e.next,A_TE_PAGE,ui_free(a),"Next color group",e.next.y-e.origin);
        desktop_settings_tile(a,e.group,0,12,-1);
        snprintf(label,sizeof(label),"%s   #%06X",name,*editor_color(d,a->editor_role));
        flat_fill(a,(Rect){e.group.x+10,e.group.y+10,20,20},6,*editor_color(d,a->editor_role));
        raw_text(true);
        desktop_settings_label(a,(Rect){e.group.x+40,e.group.y,e.group.w-48,e.group.h},DESKTOP_FONT_BODY,1,TEXT,label);
        raw_text(false);
        int sw=(e.swatches.w-3*8)/4;
        for(int i=0;i<8;i++){
            int role=a->editor_page*8+i;
            if(role>=EDITOR_ROLES)break;
            Rect r={e.swatches.x+(i%4)*(sw+8),e.swatches.y+(i/4)*44,sw,36};
            bool chosen=role==a->editor_role;
            if(chosen)desktop_settings_glow(a,r,12,3);
            flat_fill(a,r,12,*editor_color(d,role));
            tile_outline(a,r,12,1,chosen?0xffffffu:LINE,chosen?230u:120u);
            editor_name(role,name,sizeof(name));
            raw_text(true);desktop_settings_control(a,r,A_TE_COLOR+role,ui_free(a),name,r.y-e.origin);raw_text(false);
        }
        Rect sv=e.sv;
        int columns=48;
        for(int i=0;i<columns;i++){
            uint32_t top=editor_rgb(a->editor_hue,i/(float)(columns-1),1);
            int x0=sv.x+sv.w*i/columns,x1=sv.x+sv.w*(i+1)/columns;
            gradient(a,(Rect){x0,sv.y,x1-x0,sv.h},0,top,0);
        }
        tile_outline(a,sv,0,1,LINE,160);
        for(int i=0;i<columns;i++){
            int x0=e.hues.x+e.hues.w*i/columns,x1=e.hues.x+e.hues.w*(i+1)/columns;
            rectangle(a,(Rect){x0,e.hues.y,x1-x0,e.hues.h},editor_rgb(i/(float)(columns-1),1,1));
        }
        int cx=sv.x+(int)(a->editor_sat*(sv.w-1)),cy=sv.y+(int)((1-a->editor_value)*(sv.h-1));
        vector_circle(a,cx,cy,9,4,0);vector_circle(a,cx,cy,8,2,0xffffff);
        int hx=e.hues.x+(int)((e.hues.w-1)*a->editor_hue);
        vector_circle(a,hx,e.hues.y+e.hues.h/2,11,5,0);vector_circle(a,hx,e.hues.y+e.hues.h/2,10,3,0xffffff);
        snprintf(label,sizeof(label),"%s %d°   %s %d%%   %s %d%%",te_label("Hue","Відтінок","Farbton"),
                 (int)lroundf(a->editor_hue*360.f)%360,te_label("Saturation","Насиченість","Sättigung"),
                 (int)lroundf(a->editor_sat*100.f),te_label("Brightness","Яскравість","Helligkeit"),
                 (int)lroundf(a->editor_value*100.f));
        raw_text(true);
        desktop_settings_label(a,(Rect){e.hues.x,e.hues.y+e.hues.h+4,e.hues.w,22},DESKTOP_FONT_SECONDARY,1,MUTED,label);
        raw_text(false);
        static const char*const titles[4][3]={{"Transparency","Прозорість","Transparenz"},{"Border transparency","Прозорість рамки","Randtransparenz"},
                                              {"Shadow","Сила тіні","Schatten"},{"Backdrop blur","Розмиття тла","Hintergrundunschärfe"}};
        for(int i=0;i<4;i++)desktop_theme_editor_bar(a,e.bars[i],te_label(titles[i][0],titles[i][1],titles[i][2]),
                                                     editor_level(d,i),100,3+i);
    }else{
        static const char *const labels[][3]={
            {"Tile corners","Кути плиток","Kachelecken"},{"Icon corners","Кути значків","Symbolecken"},
            {"Border width","Товщина рамки","Randbreite"}
        };
        for(int i=0;i<3;i++)desktop_theme_editor_bar(a,e.bars[4+i],te_label(labels[i][0],labels[i][1],labels[i][2]),
                                                     editor_style(d,i),editor_style_max[i],7+i);
        desktop_theme_editor_button(a,e.layout,A_TE_LAYOUT,editor_layout_label(d),ICON_OVERVIEW,false,-1,true);
    }
    desktop_theme_editor_preview(a,e.right);
    /* the footer does not scroll: it is clipped to the whole body, below the scrolled band */
    desktop_settings_clip(a,body);
    if(a->editor_warning[0])
        desktop_settings_label(a,(Rect){e.left.x,e.save.y-28,e.right.x+e.right.w-e.left.x,22},DESKTOP_FONT_SECONDARY,1,
                               ORANGE,a->editor_warning);
    desktop_theme_editor_button(a,e.cancel,A_BACK,"Cancel",0,false,-1,false);
    const char *save=a->editor_confirm_contrast?te_label("Save anyway","Зберегти все одно","Trotzdem speichern"):
                                                te_label("Save","Зберегти","Speichern");
    bool usable=ui_free(a);
    desktop_settings_tile(a,e.save,A_TE_SAVE,12,usable?3:-1);
    if(usable)veil(a,e.save,12,ORANGE,200);
    raw_text(true);
    DesktopText *save_layout=desktop_layout(save,DESKTOP_FONT_BODY,-1,1,0,false);
    int save_inset=MAX(12,(e.save.w-(int)lround((double)save_layout->measured/nx(100)*100))/2);
    desktop_settings_label(a,(Rect){e.save.x+save_inset,e.save.y,e.save.w-save_inset-8,e.save.h},DESKTOP_FONT_BODY,1,usable?ON_ORANGE:MUTED,save);
    raw_text(false);
    desktop_settings_control(a,e.save,A_TE_SAVE,usable,save,e.save.y-e.origin);
    a->clip=previous;a->clip_active=clipped;
    /* the band's own measure: the footer's room is in the page's content, not in what scrolls */
    desktop_settings_scrollbar(a,e.scroll,a->page_scroll,a->page_content-(body.h-e.scroll.h));
}
#endif

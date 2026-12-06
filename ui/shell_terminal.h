/* SPDX-License-Identifier: MIT
 * Mainline Shell's Terminal: Recovery's terminal page and grid model (terminal_model.h, extended for
 * xterm-256color) on a PTY the renderer owns (terminal_pty.h). The PC window is the page
 * `--desktop-page terminal`, the phone's is the TERMINAL page with the Recovery keyboard.
 *
 * The grid is not drawn on the layout canvas: its glyphs are shaped by Pango at the output's own
 * pixel density and painted over the composed frame (shell_terminal_paint), as the text editor's are,
 * so a 1.5x or 2x output gets glyphs made for its pixels and the window can be any size.
 */
#ifndef MAINLINE_SHELL_TERMINAL_H
#define MAINLINE_SHELL_TERMINAL_H
#include <glib-unix.h>
#include <xkbcommon/xkbcommon.h>
#include <xkbcommon/xkbcommon-compose.h>
#include "terminal_pty.h"

enum {
    ST_MENU=57000, ST_COPY, ST_PASTE, ST_SELECT_ALL, ST_NEW_WINDOW, ST_ZOOM_IN, ST_ZOOM_OUT, ST_ZOOM_RESET,
    ST_KEYBOARD, ST_MENU_CLOSE,
    ST_MENU_ITEMS=8,
    ST_GRID_PADDING=4,
    ST_FONT_DEFAULT=11, ST_FONT_MIN=7, ST_FONT_MAX=30,
    ST_SCROLLBACK_DEFAULT=10000,
    ST_PASTE_LIMIT=1<<20,
};

typedef struct { int x, y, w, h, stride; unsigned char *alpha; } StGlyph;
typedef struct { int64_t line; unsigned col; } StPoint;


static struct {
    TerminalModel model;
    NativeTerminalPty pty;
    bool started, exited;
    guint watch, paste_watch;
    GIOCondition watching;
    /* geometry: the grid's box in window logical units, set by the page each frame */
    Rect view;
    bool glass;
    /* fonts at the output's density */
    PangoContext *context;
    PangoFontDescription *font[4];
    GHashTable *glyphs;
    double scale, font_px, cell_w, cell_h;
    double logical_cell_w, logical_cell_h;
    int ascent, pad;
    char font_name[96];
    int font_size;
    unsigned scrollback;
    time_t prefs_mtime, settings_mtime;
    uint64_t prefs_checked;
    /* the view: lines scrolled back from the newest */
    unsigned scroll;
    /* selection, in absolute lines (lines dropped from the history count) */
    bool selecting, selected;
    StPoint anchor, head;
    int select_unit;  /* 1 cells, 2 words, 3 lines */
    uint64_t click_at;
    int clicks;
    StPoint click_cell;
    /* the mouse as the program asked for it (vim, htop) */
    int mouse_button;
    unsigned mouse_col, mouse_row;
    /* touch scrolling */
    bool touching, touch_moved;
    int32_t touch_id;
    double touch_y, touch_rest;
    /* the context menu */
    bool menu;
    int menu_index;
    Rect menu_box;  /* window units */
    /* the phone's keys */
    bool keyboard;
    char title[256];
    GString *paste;
    bool paste_bracket;
} st = {.pty = {.fd = -1}, .touch_id = -1};

static bool shell_wl_has_keyboard_focus(void);
static void shell_wl_terminal_title(const char *title);
static void shell_wl_terminal_close(void);

static bool shell_terminal_window(void){
    return desktop_own_glass_frame&&!g_strcmp0(desktop_window_page,"terminal");
}
static bool shell_terminal_mobile(void){
    return desktop_mobile_session&&!desktop_window_page;
}
static bool shell_terminal_fixed(const App *a){
    if(a->screen!=TERMINAL||a->locked||a->qs.visible)return false;
    if(shell_terminal_window())return desktop_file_output_width>=160&&desktop_file_output_height>=120;
    return shell_terminal_mobile()&&!a->mu.output_sheet&&!a->bt.pairing_kind&&!task_shown(a)&&!w7_on()&&
        desktop_file_output_width>=240&&desktop_file_output_height>=240;
}
static bool shell_terminal_alive(void){return st.started&&!st.exited;}

/* ---- preferences: the same files the GTK terminal kept ---- */

static void st_prefs_path(char *path,size_t size,bool settings){
    const char *base=getenv("XDG_CONFIG_HOME"),*home=getenv("HOME");
    char directory[PATH_MAX];
    if(base&&base[0]=='/')snprintf(directory,sizeof(directory),"%s/mainline-shell",base);
    else snprintf(directory,sizeof(directory),"%s/.config/mainline-shell",home&&home[0]=='/'?home:"/");
    snprintf(path,size,"%s/%s",directory,settings?"settings.json":shell_terminal_mobile()?"mobile-terminal.json":"desktop-terminal.json");
}
static void st_load_prefs(void){
    char path[PATH_MAX];
    st_prefs_path(path,sizeof(path),false);
    copy(st.font_name,sizeof(st.font_name),"Monospace");
    st.font_size=ST_FONT_DEFAULT;st.scrollback=ST_SCROLLBACK_DEFAULT;
    struct stat info;
    st.prefs_mtime=stat(path,&info)==0?info.st_mtime:0;
    char *data=desktop_read_json(path);
    if(!data)return;
    JsonToken tokens[32];Json j;
    if(json_parse(&j,data,tokens,32)>0){
        char name[96];jstring(&j,0,"font",name,sizeof(name));
        if(name[0]&&g_utf8_validate(name,-1,NULL))copy(st.font_name,sizeof(st.font_name),name);
        uint64_t size=json_uint(&j,json_get(&j,0,"size"),ST_FONT_DEFAULT);
        if(size>=ST_FONT_MIN&&size<=ST_FONT_MAX)st.font_size=(int)size;
        uint64_t lines=json_uint(&j,json_get(&j,0,"scrollback"),ST_SCROLLBACK_DEFAULT);
        if(lines>=100&&lines<=TM_HISTORY_MAX)st.scrollback=(unsigned)lines;
    }
    free(data);
}
static bool st_save_font_size(App *a,int size){
    char path[PATH_MAX],staging[PATH_MAX+16];
    st_prefs_path(path,sizeof(path),false);
    char *directory=g_path_get_dirname(path);
    bool made=g_mkdir_with_parents(directory,0700)==0;
    g_free(directory);
    /* keep every other key of the file as it is */
    char *data=made?desktop_read_json(path):NULL;
    GString *out=g_string_new("{");
    bool any=false;
    if(data){
        JsonToken tokens[32];Json j;
        if(json_parse(&j,data,tokens,32)>0&&tokens[0].type==J_OBJECT){
            for(int i=1;i<j.count;){
                const JsonToken *key=&tokens[i],*value=&tokens[i+1];
                if(i+1>=j.count||value->start<key->end)break;
                int next=i+2;while(next<j.count&&tokens[next].start<value->end)next++;
                if(strncmp(data+key->start,"size",(size_t)(key->end-key->start))||key->end-key->start!=4){
                    g_string_append_printf(out,"%s\"%.*s\":%s%.*s%s",any?",":"",key->end-key->start,data+key->start,
                                           value->type==J_STRING?"\"":"",value->end-value->start,data+value->start,
                                           value->type==J_STRING?"\"":"");
                    any=true;
                }
                i=next;
            }
        }
        free(data);
    }
    g_string_append_printf(out,"%s\"size\":%d}\n",any?",":"",size);
    snprintf(staging,sizeof(staging),"%s.%d.tmp",path,(int)getpid());
    bool saved=made&&g_file_set_contents(staging,out->str,(gssize)out->len,NULL)&&rename(staging,path)==0;
    if(!saved)unlink(staging);
    g_string_free(out,TRUE);
    if(!saved)toast(a,"Could not save terminal preferences");
    return saved;
}

/* ---- fonts and glyphs at the output's pixels ---- */

static void st_glyph_free(gpointer data){
    StGlyph *glyph=data;
    if(glyph)free(glyph->alpha);
    free(glyph);
}
static void st_fonts_drop(void){
    for(int n=0;n<4;n++){if(st.font[n])pango_font_description_free(st.font[n]);st.font[n]=NULL;}
    if(st.glyphs)g_hash_table_remove_all(st.glyphs);
    st.font_px=0;
}
static void st_measure_font(const PangoFontDescription *font,int *width,int *height,int *baseline){
    PangoLayout *layout=pango_layout_new(st.context);
    pango_layout_set_font_description(layout,font);
    pango_layout_set_text(layout,"MMMMMMMMMMMMMMMMMMMM",-1);
    PangoRectangle logical;
    pango_layout_get_extents(layout,NULL,&logical);
    *width=MAX(1,(int)lround((double)logical.width/PANGO_SCALE/20.));
    g_object_unref(layout);
    /* A fallback glyph must not change the height of its row. */
    PangoFontMetrics *metrics=pango_context_get_metrics(st.context,font,NULL);
    *baseline=PANGO_PIXELS_CEIL(pango_font_metrics_get_ascent(metrics));
    *height=MAX(1,*baseline+PANGO_PIXELS_CEIL(pango_font_metrics_get_descent(metrics)));
    pango_font_metrics_unref(metrics);
}
static bool st_fonts(double scale){
    double px=st.font_size*96./72.*scale;
    if(st.font[0]&&fabs(px-st.font_px)<.01)return true;
    st_fonts_drop();
    if(!st.context){
        st.context=pango_font_map_create_context(pango_cairo_font_map_get_default());
        cairo_font_options_t *options=cairo_font_options_create();
        cairo_font_options_set_antialias(options,CAIRO_ANTIALIAS_GRAY);
        cairo_font_options_set_hint_style(options,CAIRO_HINT_STYLE_SLIGHT);
        cairo_font_options_set_hint_metrics(options,CAIRO_HINT_METRICS_ON);
        pango_cairo_context_set_font_options(st.context,options);
        cairo_font_options_destroy(options);
    }
    if(!st.glyphs)st.glyphs=g_hash_table_new_full(g_int64_hash,g_int64_equal,g_free,st_glyph_free);
    for(int n=0;n<4;n++){
        PangoFontDescription *desc=pango_font_description_from_string(st.font_name);
        pango_font_description_unset_fields(desc,PANGO_FONT_MASK_SIZE|PANGO_FONT_MASK_STYLE|PANGO_FONT_MASK_WEIGHT);
        if(!pango_font_description_get_family(desc))pango_font_description_set_family(desc,"Monospace");
        pango_font_description_set_absolute_size(desc,px*PANGO_SCALE);
        pango_font_description_set_weight(desc,n&1?PANGO_WEIGHT_BOLD:PANGO_WEIGHT_NORMAL);
        pango_font_description_set_style(desc,n&2?PANGO_STYLE_ITALIC:PANGO_STYLE_NORMAL);
        st.font[n]=desc;
    }
    int width,height;
    st_measure_font(st.font[0],&width,&height,&st.ascent);
    st.cell_w=width;st.cell_h=height;
    if(shell_terminal_mobile()){
        /* Preserve the mobile 2× grid in logical units across scale changes.
         * Glyphs and their baseline still use the current output density. */
        if(scale!=2.){
            PangoFontDescription *reference=pango_font_description_copy(st.font[0]);
            pango_font_description_set_absolute_size(reference,st.font_size*96./72.*2.*PANGO_SCALE);
            int baseline;
            st_measure_font(reference,&width,&height,&baseline);
            pango_font_description_free(reference);
        }
        st.logical_cell_w=width/2.;st.logical_cell_h=height/2.;
        st.cell_w=st.logical_cell_w*scale;st.cell_h=st.logical_cell_h*scale;
    }
    st.font_px=px;
    return true;
}
static const StGlyph *st_glyph(uint32_t cp,uint32_t mark,unsigned style,unsigned width){
    gint64 key=(gint64)cp|((gint64)(mark&0x1fffffu)<<21)|((gint64)(style&3u)<<42)|((gint64)(width&3u)<<44);
    StGlyph *glyph=g_hash_table_lookup(st.glyphs,&key);
    if(glyph)return glyph;
    glyph=calloc(1,sizeof(*glyph));
    if(!glyph)return NULL;
    char text[16];
    size_t n=utf8_encode(cp,text);
    if(mark)n+=utf8_encode(mark,text+n);
    text[n]=0;
    PangoLayout *layout=pango_layout_new(st.context);
    pango_layout_set_font_description(layout,st.font[style&3u]);
    pango_layout_set_text(layout,text,(int)n);
    PangoRectangle ink,logical;
    pango_layout_get_pixel_extents(layout,&ink,&logical);
    int baseline=pango_layout_get_baseline(layout)/PANGO_SCALE;
    int origin_y=st.ascent-baseline;
    /* a glyph narrower than its cells (a wide character from a fallback face) stands in their middle */
    int cell_width=(int)lround(width*st.cell_w);
    int origin_x=logical.width<cell_width?(cell_width-logical.width)/2:0;
    if(ink.width>0&&ink.height>0){
        glyph->x=origin_x+ink.x-1;glyph->y=origin_y+ink.y-1;
        glyph->w=ink.width+2;glyph->h=ink.height+2;
        cairo_surface_t *surface=cairo_image_surface_create(CAIRO_FORMAT_A8,glyph->w,glyph->h);
        cairo_t *cr=cairo_create(surface);
        cairo_set_source_rgba(cr,1,1,1,1);
        cairo_move_to(cr,origin_x-glyph->x,origin_y-glyph->y);
        pango_cairo_show_layout(cr,layout);
        cairo_destroy(cr);
        cairo_surface_flush(surface);
        glyph->stride=cairo_image_surface_get_stride(surface);
        glyph->alpha=malloc((size_t)glyph->stride*glyph->h);
        if(glyph->alpha)memcpy(glyph->alpha,cairo_image_surface_get_data(surface),(size_t)glyph->stride*glyph->h);
        else glyph->w=glyph->h=0;
        cairo_surface_destroy(surface);
    }
    g_object_unref(layout);
    gint64 *stored=g_new(gint64,1);
    *stored=key;
    g_hash_table_insert(st.glyphs,stored,glyph);
    return glyph;
}

/* ---- colours ---- */

static uint32_t st_color(uint32_t color){
    if(color==TM_DEFAULT_FG)return terminal_scheme_fg();
    if(color==TM_DEFAULT_BG)return terminal_scheme_bg();
    if((color>>24)==(TM_INDEXED>>24)){
        static const uint32_t ansi[16]=TM_ANSI_PALETTE;
        const uint32_t *palette=terminal_scheme_palette();
        unsigned index=color&15u;
        return (palette?palette[index]:ansi[index])&0xffffffu;
    }
    return color&0xffffffu;
}

/* ---- the shell ---- */

static void st_send(const void *bytes,size_t length){
    if(!shell_terminal_alive()||!length)return;
    if(!nt_pty_send(&st.pty,bytes,length)&&errno!=EPIPE)fprintf(stderr,"mainline-shell: terminal input: %s\n",strerror(errno));
}
static void st_send_text(const char *text){st_send(text,strlen(text));}
static gboolean st_io(gint fd,GIOCondition condition,gpointer data);
static void st_watch(void){
    GIOCondition want=G_IO_IN|G_IO_HUP|G_IO_ERR|(st.pty.end>st.pty.start?G_IO_OUT:0);
    if(st.watch&&want==st.watching)return;
    if(st.watch)g_source_remove(st.watch);
    st.watch=st.pty.fd>=0?g_unix_fd_add(st.pty.fd,want,st_io,NULL):0;
    st.watching=want;
}
static void st_output(void *context,const void *bytes,size_t length){
    (void)context;
    TerminalModel *t=&st.model;
    uint64_t before=t->dropped_lines+t->history_count;
    unsigned page=t->page;
    tm_feed(t,bytes,length);
    if(t->reply_length){st_send(t->replies,t->reply_length);t->reply_length=0;}
    /* Scrolled back, the view stays on the lines it shows while output arrives (VTE keeps it so). */
    uint64_t after=t->dropped_lines+t->history_count;
    if(st.scroll&&after>before&&!t->page)st.scroll=(unsigned)MIN((uint64_t)t->history_count,st.scroll+(after-before));
    if(page!=t->page){st.scroll=0;st.selected=st.selecting=false;}
    if(t->title_changed){t->title_changed=false;copy(st.title,sizeof(st.title),t->title);if(shell_terminal_window())shell_wl_terminal_title(t->title[0]?t->title:tr("Terminal"));}
}
static void st_exited(App *a){
    if(st.exited)return;
    st.exited=true;
    if(st.watch){g_source_remove(st.watch);st.watch=0;}
    nt_pty_close(&st.pty);
    /* The window closes with its shell, as the GTK terminal did; the phone's page returns. */
    if(shell_terminal_window())shell_wl_terminal_close();
    else if(a->screen==TERMINAL){st.menu=false;screen(a,came_from(a,HOME));}
    a->dirty=true;
}
static App *st_app;
static gboolean st_io(gint fd,GIOCondition condition,gpointer data){
    (void)fd;(void)condition;(void)data;
    App *a=st_app;
    bool changed=nt_pty_pump(&st.pty,st_output,NULL);
    if(st.pty.exited){st.watch=0;st_exited(a);return G_SOURCE_REMOVE;}
    if(changed&&a)a->dirty=true;
    GIOCondition want=G_IO_IN|G_IO_HUP|G_IO_ERR|(st.pty.end>st.pty.start?G_IO_OUT:0);
    if(want!=st.watching){st.watch=0;st_watch();return G_SOURCE_REMOVE;}
    return G_SOURCE_CONTINUE;
}
static bool shell_terminal_start(App *a){
    if(shell_terminal_alive())return true;
    st_app=a;
    if(st.started){tm_free(&st.model);st.started=st.exited=false;}
    st_load_prefs();
    if(!tm_init(&st.model,24,80)||!tm_set_history(&st.model,st.scrollback)){toast(a,"Could not start the terminal");return false;}
    const char *directory=shell_terminal_directory;
    if(!directory||!*directory)directory=getenv("HOME");
    if(!nt_pty_open(&st.pty,24,80,directory)){
        fprintf(stderr,"mainline-shell: terminal: %s\n",strerror(errno));
        toast(a,"Could not start the login shell");
        return false;
    }
    st.started=true;st.exited=false;st.scroll=0;st.selected=st.selecting=false;
    st_watch();
    return true;
}
static void shell_terminal_stop(void){
    if(!st.started)return;
    if(st.watch){g_source_remove(st.watch);st.watch=0;}
    nt_pty_close(&st.pty);
    st.exited=true;
}

/* ---- geometry ---- */

static int st_page_width(void){return MIN(CW,desktop_file_output_width);}
static int st_caption_controls(void){return st_page_width()-DESKTOP_CONTENT_MARGIN_LP-3*DESKTOP_CONTROL_LP-8;}
static bool st_rows_cols(int *rows,int *cols){
    if(!st.cell_w||!st.cell_h||st.scale<=0)return false;
    if(shell_terminal_mobile()){
        *cols=CLAMP((int)((st.view.w-2*ST_GRID_PADDING)/st.logical_cell_w),2,TM_MAX_COLS);
        *rows=CLAMP((int)((st.view.h-2*ST_GRID_PADDING)/st.logical_cell_h),1,TM_MAX_ROWS);
        return true;
    }
    int width=(int)floor(st.view.w*st.scale)-2*st.pad,height=(int)floor(st.view.h*st.scale)-2*st.pad;
    *cols=CLAMP((int)(width/st.cell_w),2,TM_MAX_COLS);
    *rows=CLAMP((int)(height/st.cell_h),1,TM_MAX_ROWS);
    return true;
}
static void st_resize(void){
    int rows,cols;
    if(!st.started||st.exited||!st_rows_cols(&rows,&cols))return;
    if((unsigned)rows==st.model.rows&&(unsigned)cols==st.model.cols)return;
    if(!tm_resize(&st.model,(unsigned)rows,(unsigned)cols))return;
    st.scroll=MIN(st.scroll,st.model.page?0u:st.model.history_count);
    st.selected=false;
    (void)nt_pty_resize(&st.pty,rows,cols);  /* the kernel sends the shell SIGWINCH */
}
/* The newest line's index among tm_line's lines and the first one the view shows. */
static unsigned st_first_line(void){
    unsigned count=tm_line_count(&st.model),rows=st.model.rows;
    unsigned scroll=st.model.page?0:MIN(st.scroll,st.model.history_count);
    return count-rows-scroll;
}
static int64_t st_absolute(unsigned index){return (int64_t)(st.model.page?0:st.model.dropped_lines)+index;}
static bool st_cell_at(double x,double y,StPoint *point,bool clamp){
    if(!st.cell_w||!st.cell_h)return false;
    double px=(x-st.view.x)*st.scale-st.pad,py=(y-st.view.y)*st.scale-st.pad;
    int col=(int)floor(px/st.cell_w),row=(int)floor(py/st.cell_h);
    if(shell_terminal_mobile()){
        px=floor(x*st.scale)-lround(st.view.x*st.scale)-st.pad;
        py=floor(y*st.scale)-lround(st.view.y*st.scale)-st.pad;
        /* Invert the rounded device-pixel edges used for painting. */
        col=(int)ceil((px+.5)/st.cell_w)-1;
        row=(int)ceil((py+.5)/st.cell_h)-1;
    }
    if(!clamp&&(col<0||row<0||col>=(int)st.model.cols||row>=(int)st.model.rows))return false;
    col=CLAMP(col,0,(int)st.model.cols-1);row=CLAMP(row,0,(int)st.model.rows-1);
    point->line=st_absolute(st_first_line()+(unsigned)row);point->col=(unsigned)col;
    return true;
}
static bool st_inside(double x,double y){
    return st.started&&x>=st.view.x&&y>=st.view.y&&x<st.view.x+st.view.w&&y<st.view.y+st.view.h;
}

/* ---- selection and the clipboard ---- */

static const TmLine *st_line_abs(int64_t line){
    int64_t index=line-(int64_t)(st.model.page?0:st.model.dropped_lines);
    if(index<0||index>=(int64_t)tm_line_count(&st.model))return NULL;
    return tm_line(&st.model,(unsigned)index);
}
static bool st_word_char(uint32_t cp){
    return cp>' '&&(g_unichar_isalnum(cp)||strchr("-_./?%&#:@~+=",cp<128?(int)cp:0)!=NULL)&&cp!=0;
}
static void st_selection(StPoint *start,StPoint *end){
    StPoint a=st.anchor,b=st.head;
    if(b.line<a.line||(b.line==a.line&&b.col<a.col)){StPoint swap=a;a=b;b=swap;}
    if(st.select_unit==3){a.col=0;b.col=st.model.cols-1;}
    else if(st.select_unit==2){
        const TmLine *line=st_line_abs(a.line);
        if(line&&st_word_char(tm_cell(line,a.col)->cp))while(a.col&&st_word_char(tm_cell(line,a.col-1)->cp))a.col--;
        line=st_line_abs(b.line);
        if(line&&st_word_char(tm_cell(line,b.col)->cp))while(b.col+1<st.model.cols&&st_word_char(tm_cell(line,b.col+1)->cp))b.col++;
    }
    *start=a;*end=b;
}
static bool st_selected(int64_t line,unsigned col){
    if(!st.selected)return false;
    StPoint a,b;st_selection(&a,&b);
    if(line<a.line||line>b.line)return false;
    if(line==a.line&&col<a.col)return false;
    if(line==b.line&&col>b.col)return false;
    return true;
}
static char *st_selection_text(size_t *length){
    if(!st.selected)return NULL;
    StPoint a,b;st_selection(&a,&b);
    GString *text=g_string_new(NULL);
    for(int64_t n=a.line;n<=b.line;n++){
        const TmLine *line=st_line_abs(n);
        if(!line)continue;
        unsigned first=n==a.line?a.col:0,last=n==b.line?b.col:st.model.cols-1;
        size_t mark=text->len;
        for(unsigned c=first;c<=last&&c<st.model.cols;c++){
            const TmCell *cell=tm_cell(line,c);
            if(!cell->width)continue;
            char bytes[8];
            g_string_append_len(text,bytes,(gssize)utf8_encode(cell->cp?cell->cp:' ',bytes));
            if(cell->mark)g_string_append_len(text,bytes,(gssize)utf8_encode(cell->mark,bytes));
        }
        bool wrapped=line->soft_wrapped&&n<b.line&&last+1>=st.model.cols;
        if(!wrapped){
            while(text->len>mark&&text->str[text->len-1]==' ')g_string_truncate(text,text->len-1);
            if(n<b.line)g_string_append_c(text,'\n');
        }
    }
    *length=text->len;
    return g_string_free(text,FALSE);
}
static void st_copy(App *a){
    size_t length=0;
    char *text=st_selection_text(&length);
    if(!text||!length){g_free(text);return;}
    (void)shell_wl_offer_text(a,text,length);
    g_free(text);
}
static void st_paste_text(const char *text,size_t length){
    if(!length)return;
    /* A pasted line ends with Return, as VTE sends it; bracketed paste marks it for the program. */
    GString *out=g_string_sized_new(length+16);
    if(st.model.bracketed_paste)g_string_append(out,"\033[200~");
    for(size_t n=0;n<length;n++){
        char c=text[n];
        if(c=='\r'&&n+1<length&&text[n+1]=='\n')continue;
        if(c=='\n')c='\r';
        /* the end marker inside the text would let it run as typed keys */
        if(st.model.bracketed_paste&&c=='\033')continue;
        g_string_append_c(out,c);
    }
    if(st.model.bracketed_paste)g_string_append(out,"\033[201~");
    st_send(out->str,out->len);
    g_string_free(out,TRUE);
    st.scroll=0;
}
static gboolean st_paste_read(gint fd,GIOCondition condition,gpointer data){
    (void)condition;App *a=data;
    char buffer[16384];
    for(;;){
        ssize_t n=read(fd,buffer,sizeof(buffer));
        if(n>0){
            if(st.paste->len+(size_t)n>ST_PASTE_LIMIT){toast(a,"Clipboard text is too long");break;}
            g_string_append_len(st.paste,buffer,n);continue;
        }
        if(n<0&&errno==EINTR)continue;
        if(n<0&&(errno==EAGAIN||errno==EWOULDBLOCK))return G_SOURCE_CONTINUE;
        if(n==0){
            if(!g_utf8_validate(st.paste->str,(gssize)st.paste->len,NULL))toast(a,"Clipboard text is not UTF-8");
            else st_paste_text(st.paste->str,st.paste->len);
            a->dirty=true;
        }
        break;
    }
    close(fd);
    g_string_free(st.paste,TRUE);st.paste=NULL;st.paste_watch=0;
    return G_SOURCE_REMOVE;
}
static void st_paste(App *a){
    if(!shell_terminal_alive()||st.paste_watch)return;
    int fd=-1;
    if(!shell_wl_receive_text(&fd)){toast(a,"Clipboard unavailable");return;}
    if(fd<0){toast(a,"Clipboard text unavailable");return;}
    st.paste=g_string_new(NULL);
    st.paste_watch=g_unix_fd_add(fd,G_IO_IN|G_IO_HUP|G_IO_ERR,st_paste_read,a);
}
static void st_select_all(App *a){
    unsigned count=tm_line_count(&st.model);
    st.anchor=(StPoint){st_absolute(0),0};
    st.head=(StPoint){st_absolute(count-1),st.model.cols-1};
    st.select_unit=1;st.selected=true;st.selecting=false;a->dirty=true;
}

/* ---- the font size ---- */

static void st_zoom(App *a,int step){
    int size=step?CLAMP(st.font_size+step,ST_FONT_MIN,ST_FONT_MAX):ST_FONT_DEFAULT;
    if(size==st.font_size&&step)return;
    st.font_size=size;
    if(st_save_font_size(a,size)){
        char path[PATH_MAX];struct stat info;
        st_prefs_path(path,sizeof(path),false);
        if(stat(path,&info)==0)st.prefs_mtime=info.st_mtime;
    }
    st_fonts_drop();a->dirty=true;
}

/* ---- another window ---- */

static void st_new_window(App *a){
    char cwd[PATH_MAX]={0},link[64];
    if(st.pty.pid>0){
        snprintf(link,sizeof(link),"/proc/%d/cwd",(int)st.pty.pid);
        ssize_t n=readlink(link,cwd,sizeof(cwd)-1);
        if(n>0)cwd[n]=0;else cwd[0]=0;
    }
    char *argv[]={"mainline-shell","--desktop-page","terminal","--directory",cwd[0]?cwd:(char*)g_get_home_dir(),NULL};
    if(!g_spawn_async(NULL,argv,NULL,G_SPAWN_SEARCH_PATH,NULL,NULL,NULL,NULL))toast(a,"Could not start the terminal");
}

/* ---- keys ---- */

/* The keys a program reads from a terminal, as xterm and VTE send them. */
static bool st_key_bytes(xkb_keysym_t sym,bool shift,bool alt,bool ctrl,char *out,size_t size){
    TerminalModel *t=&st.model;
    unsigned mods=(shift?1u:0u)|(alt?2u:0u)|(ctrl?4u:0u);
    const char *simple=NULL;char letter=0;int tilde=0;
    switch(sym){
    case XKB_KEY_Up:letter='A';break;case XKB_KEY_Down:letter='B';break;
    case XKB_KEY_Right:letter='C';break;case XKB_KEY_Left:letter='D';break;
    case XKB_KEY_Home:case XKB_KEY_KP_Home:letter='H';break;case XKB_KEY_End:case XKB_KEY_KP_End:letter='F';break;
    case XKB_KEY_F1:letter='P';break;case XKB_KEY_F2:letter='Q';break;case XKB_KEY_F3:letter='R';break;case XKB_KEY_F4:letter='S';break;
    case XKB_KEY_Insert:case XKB_KEY_KP_Insert:tilde=2;break;case XKB_KEY_Delete:case XKB_KEY_KP_Delete:tilde=3;break;
    case XKB_KEY_Page_Up:case XKB_KEY_KP_Page_Up:tilde=5;break;case XKB_KEY_Page_Down:case XKB_KEY_KP_Page_Down:tilde=6;break;
    case XKB_KEY_F5:tilde=15;break;case XKB_KEY_F6:tilde=17;break;case XKB_KEY_F7:tilde=18;break;case XKB_KEY_F8:tilde=19;break;
    case XKB_KEY_F9:tilde=20;break;case XKB_KEY_F10:tilde=21;break;case XKB_KEY_F11:tilde=23;break;case XKB_KEY_F12:tilde=24;break;
    case XKB_KEY_Return:case XKB_KEY_KP_Enter:simple=alt?"\033\r":"\r";break;
    case XKB_KEY_BackSpace:simple=ctrl?(alt?"\033\b":"\b"):(alt?"\033\177":"\177");break;
    case XKB_KEY_Tab:simple=shift?"\033[Z":alt?"\033\t":"\t";break;
    case XKB_KEY_ISO_Left_Tab:simple="\033[Z";break;
    case XKB_KEY_Escape:simple=alt?"\033\033":"\033";break;
    default:return false;
    }
    if(simple){copy(out,size,simple);return true;}
    if(letter){
        bool function=letter=='P'||letter=='Q'||letter=='R'||letter=='S';
        if(mods)snprintf(out,size,"\033[1;%u%c",mods+1,letter);
        else if(function||t->application_cursor)snprintf(out,size,"\033O%c",letter);
        else snprintf(out,size,"\033[%c",letter);
        return true;
    }
    if(mods)snprintf(out,size,"\033[%d;%u~",tilde,mods+1);
    else snprintf(out,size,"\033[%d~",tilde);
    return true;
}
static void st_menu_open(App *a,double x,double y,bool keyboard);
static bool st_menu_key(App *a,xkb_keysym_t sym);
static void st_scroll_lines(App *a,int lines){
    unsigned history=st.model.page?0:st.model.history_count;
    int64_t value=(int64_t)st.scroll+lines;
    st.scroll=(unsigned)CLAMP(value,0,(int64_t)history);
    a->dirty=true;
}
/* A key the page reads itself; false gives it to the rest of the shell. */
static bool shell_terminal_key(App *a,struct xkb_state *state,struct xkb_compose_state *compose,uint32_t raw_key,bool pressed){
    if(!shell_terminal_fixed(a)||!state)return false;
    if(!pressed)return true;
    xkb_keysym_t sym=xkb_state_key_get_one_sym(state,raw_key+8);
    bool shift=xkb_state_mod_name_is_active(state,XKB_MOD_NAME_SHIFT,XKB_STATE_MODS_EFFECTIVE)>0;
    bool ctrl=xkb_state_mod_name_is_active(state,XKB_MOD_NAME_CTRL,XKB_STATE_MODS_EFFECTIVE)>0;
    bool alt=xkb_state_mod_name_is_active(state,XKB_MOD_NAME_ALT,XKB_STATE_MODS_EFFECTIVE)>0;
    bool logo=xkb_state_mod_name_is_active(state,XKB_MOD_NAME_LOGO,XKB_STATE_MODS_EFFECTIVE)>0;
    if(logo)return false;
    if(st.menu)return st_menu_key(a,sym);
    /* Ctrl reads the key where the first layout has it: Ctrl+C is Ctrl+C in Ukrainian too. */
    xkb_keysym_t base=sym;
    struct xkb_keymap *keymap=xkb_state_get_keymap(state);
    const xkb_keysym_t *syms=NULL;
    if(keymap&&xkb_keymap_key_get_syms_by_level(keymap,raw_key+8,0,0,&syms)>0)base=xkb_keysym_to_lower(syms[0]);
    if((sym>=XKB_KEY_a&&sym<=XKB_KEY_z)||(sym>=XKB_KEY_A&&sym<=XKB_KEY_Z))base=xkb_keysym_to_lower(sym);
    if((sym==XKB_KEY_Menu&&!shift&&!ctrl&&!alt)||(sym==XKB_KEY_F10&&shift&&!ctrl&&!alt)){
        st_menu_open(a,st.view.x+16,st.view.y+16,true);return true;
    }
    if(ctrl&&shift&&!alt){
        if(base==XKB_KEY_c){st_copy(a);return true;}
        if(base==XKB_KEY_v){st_paste(a);return true;}
        if(base==XKB_KEY_a){st_select_all(a);return true;}
        if(base==XKB_KEY_n&&shell_terminal_window()){st_new_window(a);return true;}
    }
    if(shift&&!ctrl&&!alt&&(sym==XKB_KEY_Insert||sym==XKB_KEY_KP_Insert)){st_paste(a);return true;}
    if(ctrl&&!alt){
        if(sym==XKB_KEY_plus||sym==XKB_KEY_equal||sym==XKB_KEY_KP_Add){st_zoom(a,1);return true;}
        if(sym==XKB_KEY_minus||sym==XKB_KEY_KP_Subtract||sym==XKB_KEY_underscore){st_zoom(a,-1);return true;}
        if(sym==XKB_KEY_0||sym==XKB_KEY_KP_0){st_zoom(a,0);return true;}
    }
    if(shift&&!ctrl&&!alt&&!st.model.page){
        int page=MAX(1,(int)st.model.rows-1);
        if(sym==XKB_KEY_Page_Up){st_scroll_lines(a,page);return true;}
        if(sym==XKB_KEY_Page_Down){st_scroll_lines(a,-page);return true;}
        if(sym==XKB_KEY_Home){st_scroll_lines(a,(int)st.model.history_count);return true;}
        if(sym==XKB_KEY_End){st_scroll_lines(a,-(int)st.model.history_count);return true;}
    }
    if(!shell_terminal_alive())return true;
    char bytes[64]={0};size_t length=0;
    if(st_key_bytes(sym,shift,alt,ctrl,bytes,sizeof(bytes)))length=strlen(bytes);
    else{
        char text[64]={0};int n=0;
        if(compose&&!ctrl&&!alt){
            xkb_compose_state_feed(compose,sym);
            enum xkb_compose_status status=xkb_compose_state_get_status(compose);
            if(status==XKB_COMPOSE_COMPOSING)return true;
            if(status==XKB_COMPOSE_CANCELLED){xkb_compose_state_reset(compose);return true;}
            if(status==XKB_COMPOSE_COMPOSED){n=xkb_compose_state_get_utf8(compose,text,sizeof(text));xkb_compose_state_reset(compose);}
        }
        if(!n)n=xkb_state_key_get_utf8(state,raw_key+8,text,sizeof(text));
        if(ctrl){
            /* Ctrl with a letter or [\]^_ is its control code; Ctrl+Space is NUL. */
            uint32_t c=base<128?(uint32_t)base:0;
            if(c>='a'&&c<='z')bytes[length++]=(char)(c-'a'+1);
            else if(c=='['||c=='\\'||c==']')bytes[length++]=(char)(c-'['+27);
            else if(c==' '||c=='2'||c=='@')bytes[length++]=0;
            else if(c=='6'||c=='^')bytes[length++]=30;
            else if(c=='-'||c=='/'||c=='_')bytes[length++]=31;
            else if(c=='3')bytes[length++]=27;else if(c=='4')bytes[length++]=28;else if(c=='5')bytes[length++]=29;
            else if(c=='8')bytes[length++]=127;
            else if(n>0&&(unsigned char)text[0]<32){bytes[length++]=text[0];}
            if(!length)return n>0;
            if(alt){memmove(bytes+1,bytes,length);bytes[0]=27;length++;}
        }else{
            if(n<=0||n>=(int)sizeof(text))return false;
            if(alt)bytes[length++]=27;
            memcpy(bytes+length,text,(size_t)n);length+=(size_t)n;
        }
    }
    st.scroll=0;
    st_send(bytes,length);
    a->dirty=true;
    return true;
}

/* ---- the mouse ---- */

static void st_mouse_report(int button,bool press,bool motion,unsigned col,unsigned row,unsigned mods){
    TerminalModel *t=&st.model;
    unsigned code=(unsigned)button+(motion?32u:0u)+mods;
    char out[48];
    if(t->mouse_sgr)snprintf(out,sizeof(out),"\033[<%u;%u;%u%c",code,col+1,row+1,press?'M':'m');
    else{
        if(!press)code=3u+(motion?32u:0u)+mods;
        if(col>222||row>222)return;
        snprintf(out,sizeof(out),"\033[M%c%c%c",(char)(32+code),(char)(33+col),(char)(33+row));
    }
    st_send_text(out);
}
static unsigned st_mods(const App *a){return (a->hw_mods&HW_SHIFT?4u:0u)|(a->hw_mods&HW_ALT?8u:0u)|(a->hw_mods&HW_CTRL?16u:0u);}
static bool st_grid_cell(double x,double y,unsigned *col,unsigned *row){
    StPoint point;
    if(!st_cell_at(x,y,&point,true))return false;
    *col=point.col;*row=(unsigned)(point.line-st_absolute(st_first_line()));
    return true;
}
static bool shell_terminal_pointer_button(App *a,double x,double y,uint32_t button,bool pressed){
    if(!shell_terminal_fixed(a))return false;
    if(st.menu){
        /* the menu's items are page buttons; a press outside closes it */
        bool inside=x>=st.menu_box.x&&y>=st.menu_box.y&&x<st.menu_box.x+st.menu_box.w&&y<st.menu_box.y+st.menu_box.h;
        if(!inside&&pressed){st.menu=false;a->dirty=true;return true;}
        return false;
    }
    if(!st_inside(x,y)&&!(st.selecting&&!pressed))return false;
    unsigned col=0,row=0;
    bool report=st.model.mouse_mode&&!(a->hw_mods&HW_SHIFT)&&shell_terminal_alive()&&st_grid_cell(x,y,&col,&row);
    int code=button==BTN_LEFT?0:button==BTN_MIDDLE?1:button==BTN_RIGHT?2:-1;
    if(report&&code>=0){
        st_mouse_report(code,pressed,false,col,row,st_mods(a));
        st.mouse_button=pressed?code:-1;st.mouse_col=col;st.mouse_row=row;
        return true;
    }
    if(button==BTN_LEFT){
        StPoint point;
        if(pressed&&st_cell_at(x,y,&point,true)){
            uint64_t now=milliseconds();
            st.clicks=now-st.click_at<400&&point.line==st.click_cell.line&&point.col==st.click_cell.col?st.clicks%3+1:1;
            st.click_at=now;st.click_cell=point;
            if(a->hw_mods&HW_SHIFT&&st.selected)st.head=point;
            else{st.anchor=st.head=point;st.selected=st.clicks>1;}
            st.select_unit=st.clicks;st.selecting=true;a->dirty=true;
        }else if(!pressed&&st.selecting){
            st.selecting=false;a->dirty=true;
        }
        return true;
    }
    if(button==BTN_MIDDLE&&pressed){st_paste(a);return true;}
    if(button==BTN_RIGHT&&pressed){st_menu_open(a,x,y,false);return true;}
    return true;
}
static bool shell_terminal_pointer_motion(App *a,double x,double y){
    if(!shell_terminal_fixed(a)||st.menu)return false;
    if(st.selecting){
        StPoint point;
        if(st_cell_at(x,y,&point,true)&&(point.line!=st.head.line||point.col!=st.head.col)){
            st.head=point;st.selected=true;a->dirty=true;
        }
        /* past the grid's edges the history follows the pointer */
        if(y<st.view.y)st_scroll_lines(a,1);else if(y>=st.view.y+st.view.h)st_scroll_lines(a,-1);
        return true;
    }
    unsigned col,row;
    if(st.model.mouse_mode>=1002&&shell_terminal_alive()&&st_inside(x,y)&&st_grid_cell(x,y,&col,&row)&&
       (col!=st.mouse_col||row!=st.mouse_row)&&(st.mouse_button>=0||st.model.mouse_mode==1003)){
        st.mouse_col=col;st.mouse_row=row;
        st_mouse_report(st.mouse_button>=0?st.mouse_button:3,true,true,col,row,st_mods(a));
    }
    return false;
}
static bool shell_terminal_axis(App *a,double x,double y,double value){
    if(!shell_terminal_fixed(a)||!st_inside(x,y)||st.menu)return false;
    static double rest;
    rest+=value/10.;
    int notches=(int)rest;
    rest-=notches;
    if(!notches)return true;
    unsigned col,row;
    if(st.model.mouse_mode&&shell_terminal_alive()&&!(a->hw_mods&HW_SHIFT)&&st_grid_cell(x,y,&col,&row)){
        for(int n=0;n<abs(notches);n++)st_mouse_report(notches<0?64:65,true,false,col,row,st_mods(a));
        return true;
    }
    if(st.model.page&&st.model.alternate_scroll&&shell_terminal_alive()){
        /* less, man and vim on the alternate screen scroll with the arrows (VTE does the same) */
        const char *arrow=notches<0?(st.model.application_cursor?"\033OA":"\033[A"):(st.model.application_cursor?"\033OB":"\033[B");
        for(int n=0;n<3*abs(notches);n++)st_send_text(arrow);
        return true;
    }
    st_scroll_lines(a,-3*notches);
    return true;
}
/* A finger in the grid scrolls the history; a tap leaves it to the page. */
static bool shell_terminal_touch(App *a,int phase,int32_t id,double x,double y){
    if(!shell_terminal_fixed(a))return false;
    if(phase==0){
        if(!st_inside(x,y)||st.menu)return false;
        st.touching=true;st.touch_moved=false;st.touch_id=id;st.touch_y=y;st.touch_rest=0;
        return true;
    }
    if(!st.touching||id!=st.touch_id)return false;
    if(phase==1){
        double dy=y-st.touch_y;st.touch_y=y;
        if(!st.touch_moved&&fabs(dy)<1.)return true;
        st.touch_moved=true;
        double cell=st.scale>0?st.cell_h/st.scale:16.;
        st.touch_rest+=dy/cell;
        int lines=(int)st.touch_rest;st.touch_rest-=lines;
        if(lines){
            if(st.model.page&&st.model.alternate_scroll&&shell_terminal_alive()){
                const char *arrow=lines>0?(st.model.application_cursor?"\033OA":"\033[A"):(st.model.application_cursor?"\033OB":"\033[B");
                for(int n=0;n<abs(lines);n++)st_send_text(arrow);
            }else st_scroll_lines(a,lines);
        }
        return true;
    }
    st.touching=false;st.touch_id=-1;
    return true;
}

/* ---- the context menu (the GTK terminal's) ---- */

static const struct { int action; const char *label; } st_menu_items[ST_MENU_ITEMS]={
    {ST_COPY,"Copy"},{ST_PASTE,"Paste"},{ST_SELECT_ALL,"Select all"},{ST_NEW_WINDOW,"New window"},
    {ST_ZOOM_IN,"Larger text"},{ST_ZOOM_OUT,"Smaller text"},{ST_ZOOM_RESET,"Normal size"},
    {A_TERM_CLOSE,"Exit terminal"},
};
/* a window has its own Close; the phone's page ends its shell from the menu */
static bool st_menu_item_shown(int n){
    int action=st_menu_items[n].action;
    return (action!=ST_NEW_WINDOW||shell_terminal_window())&&(action!=A_TERM_CLOSE||!shell_terminal_window());
}
static bool st_menu_item_enabled(int n){
    int action=st_menu_items[n].action;
    if(action==ST_COPY)return st.selected;
    if(action==ST_PASTE)return shell_terminal_alive()&&shell_wl_clipboard_ready();
    return true;
}
enum { ST_MENU_ROW=40, ST_MENU_WIDTH=220, ST_MENU_PAD=6 };
static int st_menu_count(void){int count=0;for(int n=0;n<ST_MENU_ITEMS;n++)count+=st_menu_item_shown(n);return count;}
static Rect st_menu_canvas(void){
    /* drawn below the caption on the canvas; the window's layout shows it where it opened */
    return (Rect){0,DESKTOP_CAPTION_LP+8,ST_MENU_WIDTH,st_menu_count()*ST_MENU_ROW+2*ST_MENU_PAD};
}
static void st_menu_open(App *a,double x,double y,bool keyboard){
    Rect box=st_menu_canvas();
    if(shell_terminal_window()){
        int width=desktop_file_output_width,height=desktop_file_output_height;
        box.x=(int)CLAMP(x,8,MAX(8,width-box.w-8));box.y=(int)CLAMP(y,DESKTOP_CAPTION_LP,MAX(DESKTOP_CAPTION_LP,height-box.h-8));
    }
    st.menu_box=box;st.menu=true;st.menu_index=keyboard?0:-1;a->focus=-1;a->dirty=true;
}
static void st_menu_activate(App *a,int action){
    st.menu=false;a->dirty=true;
    switch(action){
    case ST_COPY:st_copy(a);break;
    case ST_PASTE:st_paste(a);break;
    case ST_SELECT_ALL:st_select_all(a);break;
    case ST_NEW_WINDOW:st_new_window(a);break;
    case ST_ZOOM_IN:st_zoom(a,1);break;
    case ST_ZOOM_OUT:st_zoom(a,-1);break;
    case ST_ZOOM_RESET:st_zoom(a,0);break;
    case A_TERM_CLOSE:shell_terminal_stop();if(shell_terminal_window())shell_wl_terminal_close();else screen(a,came_from(a,HOME));break;
    default:break;
    }
}
static bool st_menu_key(App *a,xkb_keysym_t sym){
    int shown[ST_MENU_ITEMS],count=0;
    for(int n=0;n<ST_MENU_ITEMS;n++)if(st_menu_item_shown(n))shown[count++]=n;
    if(sym==XKB_KEY_Escape||sym==XKB_KEY_Menu){st.menu=false;a->dirty=true;return true;}
    if(sym==XKB_KEY_Down||sym==XKB_KEY_Up||sym==XKB_KEY_Tab){
        int step=sym==XKB_KEY_Up?-1:1;
        for(int k=0;k<count;k++){
            st.menu_index=(st.menu_index+step+count)%count;
            if(st_menu_item_enabled(shown[st.menu_index]))break;
        }
        a->dirty=true;return true;
    }
    if((sym==XKB_KEY_Return||sym==XKB_KEY_KP_Enter||sym==XKB_KEY_space)&&st.menu_index>=0&&st.menu_index<count&&
       st_menu_item_enabled(shown[st.menu_index])){
        st_menu_activate(a,st_menu_items[shown[st.menu_index]].action);return true;
    }
    return true;
}
static void st_menu_draw(App *a,Rect box){
    if(ui_effects==FX_OFF)flat_fill(a,box,14,PANEL);
    else glass_surface(a,box,14,false);
    int row=0;
    for(int n=0;n<ST_MENU_ITEMS;n++){
        if(!st_menu_item_shown(n))continue;
        Rect item={box.x+ST_MENU_PAD,box.y+ST_MENU_PAD+row*ST_MENU_ROW,box.w-2*ST_MENU_PAD,ST_MENU_ROW-2};
        bool enabled=st_menu_item_enabled(n),lit=row==st.menu_index;
        if(lit||pressed(a,st_menu_items[n].action))veil(a,item,10,ORANGE,lit?60u:90u);
        if(shell_terminal_window())
            desktop_settings_label(a,(Rect){item.x+12,item.y,item.w-20,item.h},DESKTOP_FONT_BODY,1,enabled?TEXT:MUTED,tr(st_menu_items[n].label));
        else mobile_home_label(a,(Rect){item.x+12,item.y,item.w-20,item.h},MOBILE_FONT_BODY,1,enabled?TEXT:MUTED,tr(st_menu_items[n].label),false);
        register_labeled_button(a,item,st_menu_items[n].action,enabled,0,tr(st_menu_items[n].label));
        row++;
    }
}

/* ---- the pages ---- */

/* The phone's page: Recovery's terminal page in the shell's glass, the grid as large as the room left. */
typedef struct { Rect header, keys, box, keyboard, menu; int key_height; bool side, compact; } StMobileLayout;
static StMobileLayout st_mobile_layout(const App *a){
    int pad=MOBILE_PAGE_MARGIN_LP,gap=8,key=MOBILE_CONTROL_LP;
    int width=mobile_home_width(),height=mobile_home_height();
    int inner=width-2*pad,bottom=height-(a->nav_mode==NAV_BUTTONS?key+8:24);
    StMobileLayout out={0};
    bool keyboard=st.keyboard;
    out.side=keyboard&&width>=560&&width>height;
    out.compact=keyboard&&!out.side&&height<520;
    out.header=(Rect){pad,out.compact?4:MOBILE_HOME_STATUS_HEIGHT,inner,key};
    int top=out.header.y+key+gap;
    if(keyboard){
        int room=out.side?bottom-out.header.y-key-gap:bottom-top-120;
        int row=CLAMP((room-key-8)/4-MOBILE_KEY_GAP,out.side||out.compact?18:24,MOBILE_KEY_ROW);
        int keys_height=4*(row+MOBILE_KEY_GAP)+key+8;
        int keyboard_width=out.side?MIN(360,inner/2):inner;
        out.key_height=row;
        /* the keys keep the Recovery's proportions and rest on the panel's lower edge (mobile_draw_keyboard):
           the page keeps the rest of the panel's height for its grid */
        int keys_inner=keyboard_width-8,keys_gap=CLAMP(keys_inner*6/MOBILE_KEYBOARD_SHARE,2,6),letter=(keys_inner-9*keys_gap)/10;
        int fill=(keys_height-8-(MOBILE_KEYBOARD_ROWS-1)*MOBILE_KEY_GAP)/MOBILE_KEYBOARD_ROWS;
        int key_row=MAX(16,MIN(fill,MAX(MOBILE_CONTROL_LP,letter*5/4)));
        keys_height=MIN(keys_height,MOBILE_KEYBOARD_ROWS*(key_row+MOBILE_KEY_GAP)-MOBILE_KEY_GAP+8);
        out.keyboard=(Rect){pad+inner-keyboard_width,bottom-keys_height,keyboard_width,keys_height};
        if(out.side)inner-=keyboard_width+MOBILE_GRID_GAP_LP;
        else bottom=out.keyboard.y-gap;
    }
    /* Tab, Esc, Ctrl+C, Ctrl+D and the arrows, as the Recovery page had them */
    if(!out.compact||bottom-top>=key+96){
        out.keys=(Rect){pad,bottom-key,inner,key};
        bottom=out.keys.y-gap;
    }
    out.box=(Rect){pad,top,inner,MAX(0,bottom-top)};
    out.menu=(Rect){pad+inner-MIN(260,inner),top,MIN(260,inner),st_menu_count()*ST_MENU_ROW+2*ST_MENU_PAD};
    return out;
}
static void st_mobile_render(App *a){
    StMobileLayout layout=st_mobile_layout(a);
    Rect head=layout.header;
    int key=MOBILE_CONTROL_LP;
    char clock[64],date[64];
    clock_text(a,clock,sizeof(clock),date,sizeof(date));
    if(!layout.compact)mobile_home_status(a,clock);
    mobile_text_surface(a,head,17);
    mobile_home_button(a,(Rect){head.x,head.y,key,key},A_BACK,ICON_BACK,tr("Back"),true);
    Rect more={head.x+head.w-key,head.y,key,key};
    desktop_settings_tile(a,more,ST_MENU,14,-1);
    mobile_files_more(a,more,ST_MENU,tr("Terminal controls"),true);
    Rect keyboard={more.x-key-4,head.y,key,key};
    mobile_home_button(a,keyboard,ST_KEYBOARD,ICON_KEYBOARD,tr("Keyboard"),shell_terminal_alive());
    if(st.keyboard)veil(a,keyboard,14,ORANGE,40u);
    icon(a,ICON_TERMINAL,head.x+key+8,head.y+(key-MOBILE_ICON_LP)/2,MOBILE_ICON_LP,ORANGE);
    mobile_caption_title(a,(Rect){head.x+key+8+MOBILE_ICON_LP+8,head.y,keyboard.x-head.x-key-24-MOBILE_ICON_LP,key},
                         tr("Terminal"));
    /* the grid's pane: its text is painted over the frame at the output's pixels */
    st.glass=ui_terminal->follow_theme&&ui_effects!=FX_OFF&&!fx_aero();
    if(layout.box.h>=40){
        if(st.glass)liquid_glass(a,layout.box,19,false,terminal_scheme_bg(),terminal_scheme_bg(),fx_light()?190u:212u);
        else gradient(a,layout.box,19,terminal_scheme_bg(),terminal_scheme_bg());
        fx_flush(a);
        int offset=(desktop_file_output_width-mobile_home_width())/2;
        st.view=(Rect){layout.box.x+offset+6,layout.box.y+6,layout.box.w-12,layout.box.h-12};
    }else st.view=(Rect){0};
    if(layout.keys.h){
        static const struct { int action; const char *face, *name; } keys[]={
            {A_TERM_TAB,"Tab","Tab"},{A_TERM_ESCAPE,"Esc","Esc"},{A_TERM_INTERRUPT,"^C","Ctrl+C"},{A_TERM_EOF,"^D","Ctrl+D"},
            {A_TERM_LEFT,"←","Left"},{A_TERM_UP,"↑","Up"},{A_TERM_DOWN,"↓","Down"},{A_TERM_RIGHT,"→","Right"},
        };
        int count=G_N_ELEMENTS(keys),gap=4;
        for(int n=0;n<count;n++){
            int left=layout.keys.x+n*(layout.keys.w+gap)/count,right=layout.keys.x+(n+1)*(layout.keys.w+gap)/count-gap;
            Rect r={left,layout.keys.y,right-left,layout.keys.h};
            desktop_settings_tile(a,r,keys[n].action,12,n<4?n:-1);
            raw_text(true);
            mobile_home_label(a,(Rect){r.x+2,r.y,r.w-4,r.h},MOBILE_FONT_BODY,1,shell_terminal_alive()?TEXT:MUTED,keys[n].face,true);
            raw_text(false);
            register_labeled_button(a,r,keys[n].action,shell_terminal_alive(),0,tr(keys[n].name));
        }
    }
    if(layout.keyboard.h){a->kb_drawn=true;mobile_draw_keyboard(a,layout.keyboard,layout.key_height);}
    if(st.menu){
        int offset=(desktop_file_output_width-mobile_home_width())/2;
        st.menu_box=(Rect){layout.menu.x+offset,layout.menu.y,layout.menu.w,layout.menu.h};
        st_menu_draw(a,layout.menu);
    }
    mobile_text_navigation(a);
}
/* The PC window: the caption every page has, then the grid on the window's glass. */
static void st_window_render(App *a){
    int margin=DESKTOP_CONTENT_MARGIN_LP;
    int width=desktop_file_output_width,height=desktop_file_output_height;
    st.view=(Rect){margin,DESKTOP_CAPTION_LP+4,MAX(0,width-2*margin),MAX(0,height-DESKTOP_CAPTION_LP-4-margin)};
    /* Daylight's glass shows through the default background, as the GTK terminal's did; other
       themes keep the scheme's own background in a pane */
    st.glass=ui_theme->material==MATERIAL_DAYLIGHT&&ui_effects!=FX_OFF&&!fx_aero()&&ui_terminal->follow_theme;
    if(st.menu)st_menu_draw(a,st_menu_canvas());
}
static void shell_terminal_render(App *a){
    st_app=a;
    if(!st.started&&!shell_terminal_start(a)){
        st.view=(Rect){0};
    }
    if(shell_terminal_window())st_window_render(a);
    else st_mobile_render(a);
}

/* ---- painting the grid over the composed frame ---- */

static inline void st_blend(uint32_t *pixel,uint32_t color,unsigned alpha){
    if(!alpha)return;
    if(alpha>=255){*pixel=color|0xff000000u;return;}
    *pixel=(canvas_blend(*pixel,color,alpha)&0xffffffu)|0xff000000u;
}
static void st_fill(uint32_t *pixels,int stride,Bounds clip,int x0,int y0,int x1,int y1,uint32_t color){
    x0=MAX(x0,clip.x0);y0=MAX(y0,clip.y0);x1=MIN(x1,clip.x1);y1=MIN(y1,clip.y1);
    color|=0xff000000u;
    for(int y=y0;y<y1;y++){uint32_t *row=pixels+(size_t)y*stride;for(int x=x0;x<x1;x++)row[x]=color;}
}
static void st_fill_rounded(uint32_t *pixels,int stride,Bounds clip,int x0,int y0,int x1,int y1,int radius,uint32_t color){
    radius=MIN(radius,MIN(x1-x0,y1-y0)/2);
    const CanvasCorner *corner=radius>0?canvas_corner((float)radius,radius):NULL;
    for(int y=MAX(y0,clip.y0);y<MIN(y1,clip.y1);y++){
        int edge=MIN(y-y0,y1-1-y);
        uint32_t *row=pixels+(size_t)y*stride;
        for(int x=MAX(x0,clip.x0);x<MIN(x1,clip.x1);x++){
            int side=MIN(x-x0,x1-1-x);
            unsigned alpha=255;
            if(edge<radius&&side<radius){
                float cover=corner?corner->cover[(size_t)edge*radius+side]:canvas_corner_coverage((float)radius,edge,side);
                alpha=(unsigned)(cover*255.f+.5f);
            }
            st_blend(&row[x],color,alpha);
        }
    }
}
static void st_paint_glyph(uint32_t *pixels,int stride,Bounds clip,int x,int y,const StGlyph *glyph,uint32_t color){
    if(!glyph||!glyph->alpha||glyph->w<=0)return;
    int gx=x+glyph->x,gy=y+glyph->y;
    int top=MAX(0,clip.y0-gy),bottom=MIN(glyph->h,clip.y1-gy),left=MAX(0,clip.x0-gx),right=MIN(glyph->w,clip.x1-gx);
    for(int row=top;row<bottom;row++){
        const unsigned char *mask=glyph->alpha+(size_t)row*glyph->stride;
        uint32_t *target=pixels+(size_t)(gy+row)*stride+gx;
        for(int col=left;col<right;col++)st_blend(&target[col],color,mask[col]);
    }
}
/* Box drawing and block elements are drawn to the cell's edges, as VTE draws them: a face's own
 * glyphs end short of a cell taller than its line and leave gaps in frames and bars. */
static const uint8_t st_box[0x80][4]={  /* left, right, up, down: 1 light, 2 heavy, 3 double */
    [0x00]={1,1,0,0},[0x01]={2,2,0,0},[0x02]={0,0,1,1},[0x03]={0,0,2,2},[0x04]={1,1,0,0},[0x05]={2,2,0,0},[0x06]={0,0,1,1},[0x07]={0,0,2,2},
    [0x08]={1,1,0,0},[0x09]={2,2,0,0},[0x0a]={0,0,1,1},[0x0b]={0,0,2,2},[0x0c]={0,1,0,1},[0x0d]={0,2,0,1},[0x0e]={0,1,0,2},[0x0f]={0,2,0,2},
    [0x10]={1,0,0,1},[0x11]={2,0,0,1},[0x12]={1,0,0,2},[0x13]={2,0,0,2},[0x14]={0,1,1,0},[0x15]={0,2,1,0},[0x16]={0,1,2,0},[0x17]={0,2,2,0},
    [0x18]={1,0,1,0},[0x19]={2,0,1,0},[0x1a]={1,0,2,0},[0x1b]={2,0,2,0},[0x1c]={0,1,1,1},[0x1d]={0,2,1,1},[0x1e]={0,1,2,1},[0x1f]={0,1,1,2},
    [0x20]={0,1,2,2},[0x21]={0,2,2,1},[0x22]={0,2,1,2},[0x23]={0,2,2,2},[0x24]={1,0,1,1},[0x25]={2,0,1,1},[0x26]={1,0,2,1},[0x27]={1,0,1,2},
    [0x28]={1,0,2,2},[0x29]={2,0,2,1},[0x2a]={2,0,1,2},[0x2b]={2,0,2,2},[0x2c]={1,1,0,1},[0x2d]={2,1,0,1},[0x2e]={1,2,0,1},[0x2f]={2,2,0,1},
    [0x30]={1,1,0,2},[0x31]={2,1,0,2},[0x32]={1,2,0,2},[0x33]={2,2,0,2},[0x34]={1,1,1,0},[0x35]={2,1,1,0},[0x36]={1,2,1,0},[0x37]={2,2,1,0},
    [0x38]={1,1,2,0},[0x39]={2,1,2,0},[0x3a]={1,2,2,0},[0x3b]={2,2,2,0},[0x3c]={1,1,1,1},[0x3d]={2,1,1,1},[0x3e]={1,2,1,1},[0x3f]={2,2,1,1},
    [0x40]={1,1,2,1},[0x41]={1,1,1,2},[0x42]={1,1,2,2},[0x43]={2,1,2,1},[0x44]={1,2,2,1},[0x45]={2,1,1,2},[0x46]={1,2,1,2},[0x47]={2,2,2,1},
    [0x48]={2,2,1,2},[0x49]={2,1,2,2},[0x4a]={1,2,2,2},[0x4b]={2,2,2,2},[0x4c]={1,1,0,0},[0x4d]={2,2,0,0},[0x4e]={0,0,1,1},[0x4f]={0,0,2,2},
    [0x50]={3,3,0,0},[0x51]={0,0,3,3},[0x52]={0,3,0,1},[0x53]={0,1,0,3},[0x54]={0,3,0,3},[0x55]={3,0,0,1},[0x56]={1,0,0,3},[0x57]={3,0,0,3},
    [0x58]={0,3,1,0},[0x59]={0,1,3,0},[0x5a]={0,3,3,0},[0x5b]={3,0,1,0},[0x5c]={1,0,3,0},[0x5d]={3,0,3,0},[0x5e]={0,3,1,1},[0x5f]={0,1,3,3},
    [0x60]={0,3,3,3},[0x61]={3,0,1,1},[0x62]={1,0,3,3},[0x63]={3,0,3,3},[0x64]={3,3,0,1},[0x65]={1,1,0,3},[0x66]={3,3,0,3},[0x67]={3,3,1,0},
    [0x68]={1,1,3,0},[0x69]={3,3,3,0},[0x6a]={3,3,1,1},[0x6b]={1,1,3,3},[0x6c]={3,3,3,3},[0x6d]={0,1,0,1},[0x6e]={1,0,0,1},[0x6f]={1,0,1,0},
    [0x70]={0,1,1,0},[0x74]={1,0,0,0},[0x75]={0,0,1,0},[0x76]={0,1,0,0},[0x77]={0,0,0,1},[0x78]={2,0,0,0},[0x79]={0,0,2,0},[0x7a]={0,2,0,0},
    [0x7b]={0,0,0,2},[0x7c]={1,2,0,0},[0x7d]={0,0,1,2},[0x7e]={2,1,0,0},[0x7f]={0,0,2,1},
};
static void st_fill_alpha(uint32_t *pixels,int stride,Bounds clip,int x0,int y0,int x1,int y1,uint32_t color,unsigned alpha){
    x0=MAX(x0,clip.x0);y0=MAX(y0,clip.y0);x1=MIN(x1,clip.x1);y1=MIN(y1,clip.y1);
    for(int y=y0;y<y1;y++){uint32_t *row=pixels+(size_t)y*stride;for(int x=x0;x<x1;x++)st_blend(&row[x],color,alpha);}
}
static bool st_special(uint32_t *pixels,int stride,Bounds clip,int x,int y,int w,int h,uint32_t cp,uint32_t color){
    if(cp>=0x2500&&cp<0x2580){
        const uint8_t *arm=st_box[cp-0x2500];
        if(!arm[0]&&!arm[1]&&!arm[2]&&!arm[3])return false;
        int light=MAX(1,(int)lround(st.scale*.75)),heavy=MAX(light+1,light*2),gap=MAX(1,light);
        int cx=x+w/2,cy=y+h/2;
        for(int side=0;side<4;side++){
            int kind=arm[side];
            if(!kind)continue;
            int t=kind==2?heavy:light;
            for(int line=0;line<(kind==3?2:1);line++){
                int shift=kind==3?(line?gap+light/2+1:-gap-light/2-1):0;
                if(side<2){
                    int top=cy-t/2+shift,from=side==0?x:cx-t/2,to=side==0?cx+(t+1)/2:x+w;
                    if(kind==3)from=side==0?x:cx-gap-light,to=side==0?cx+gap+light:x+w;
                    st_fill(pixels,stride,clip,from,top,to,top+t,color);
                }else{
                    int left=cx-t/2+shift,from=side==2?y:cy-t/2,to=side==2?cy+(t+1)/2:y+h;
                    if(kind==3)from=side==2?y:cy-gap-light,to=side==2?cy+gap+light:y+h;
                    st_fill(pixels,stride,clip,left,from,left+t,to,color);
                }
            }
        }
        return true;
    }
    if(cp<0x2580||cp>0x259f)return false;
    unsigned n=cp-0x2580;
    if(n==0){st_fill(pixels,stride,clip,x,y,x+w,y+h/2,color);return true;}
    if(n>=1&&n<=8){int top=y+h-(h*(int)n+4)/8;st_fill(pixels,stride,clip,x,top,x+w,y+h,color);return true;}
    if(n>=9&&n<=15){int right=x+(w*(int)(16-n)+4)/8;st_fill(pixels,stride,clip,x,y,right,y+h,color);return true;}
    if(n==16){st_fill(pixels,stride,clip,x+w/2,y,x+w,y+h,color);return true;}
    if(n>=17&&n<=19){st_fill_alpha(pixels,stride,clip,x,y,x+w,y+h,color,(unsigned)(64*(n-16)));return true;}
    if(n==20){st_fill(pixels,stride,clip,x,y,x+w,y+(h+4)/8,color);return true;}
    if(n==21){st_fill(pixels,stride,clip,x+w-(w+4)/8,y,x+w,y+h,color);return true;}
    /* quadrants: upper left, upper right, lower left, lower right */
    static const uint8_t quadrants[10]={4,8,1,13,9,7,11,2,6,14};
    uint8_t q=quadrants[n-22];
    int mx=x+w/2,my=y+h/2;
    if(q&1)st_fill(pixels,stride,clip,x,y,mx,my,color);
    if(q&2)st_fill(pixels,stride,clip,mx,y,x+w,my,color);
    if(q&4)st_fill(pixels,stride,clip,x,my,mx,y+h,color);
    if(q&8)st_fill(pixels,stride,clip,mx,my,x+w,y+h,color);
    return true;
}
static int st_cell_edge(unsigned index,double pitch){return (int)(index*pitch+.5);}
static void shell_terminal_paint(App *a,uint32_t *pixels,int width,int height,double scale){
    if(!shell_terminal_fixed(a)||!st.started||scale<=0||st.view.w<=0||st.view.h<=0)return;
    if(!st_fonts(scale))return;
    st.scale=scale;
    st.pad=(int)lround(ST_GRID_PADDING*scale);
    st_resize();
    TerminalModel *t=&st.model;
    int vx0=(int)lround(st.view.x*scale),vy0=(int)lround(st.view.y*scale);
    int vx1=(int)lround((st.view.x+st.view.w)*scale),vy1=(int)lround((st.view.y+st.view.h)*scale);
    Bounds clip={MAX(0,vx0),MAX(0,vy0),MIN(width,vx1),MIN(height,vy1)};
    if(clip.x0>=clip.x1||clip.y0>=clip.y1)return;
    uint32_t default_bg=terminal_scheme_bg(),default_fg=terminal_scheme_fg();
    bool window=shell_terminal_window();
    /* an open menu lies over the grid: its composed pixels are laid back after the grid */
    Bounds hole={0,0,0,0};uint32_t *kept=NULL;
    if(st.menu){
        hole=(Bounds){MAX(0,(int)floor(st.menu_box.x*scale)),MAX(0,(int)floor(st.menu_box.y*scale)),
                      MIN(width,(int)ceil((st.menu_box.x+st.menu_box.w)*scale)),MIN(height,(int)ceil((st.menu_box.y+st.menu_box.h)*scale))};
        if(hole.x1>hole.x0&&hole.y1>hole.y0&&(kept=malloc((size_t)(hole.x1-hole.x0)*(hole.y1-hole.y0)*sizeof(*kept))))
            for(int y=hole.y0;y<hole.y1;y++)memcpy(kept+(size_t)(y-hole.y0)*(hole.x1-hole.x0),pixels+(size_t)y*width+hole.x0,(size_t)(hole.x1-hole.x0)*sizeof(*kept));
    }
    if(window&&!st.glass)st_fill_rounded(pixels,width,clip,vx0,vy0,vx1,vy1,(int)lround(12*scale),default_bg);
    int gx=vx0+st.pad,gy=vy0+st.pad;
    Bounds grid={clip.x0,clip.y0,MIN(clip.x1,gx+st_cell_edge(t->cols,st.cell_w)+st.pad),
                 MIN(clip.y1,gy+st_cell_edge(t->rows,st.cell_h)+st.pad)};
    unsigned first=st_first_line();
    bool focused=shell_wl_has_keyboard_focus();
    const TmPage *page=tm_const_page(t);
    unsigned cursor_index=(t->page?0:t->history_count)+page->row;
    bool cursor=t->cursor_visible&&shell_terminal_alive()&&cursor_index>=first&&cursor_index<first+t->rows;
    /* backgrounds first, so a glyph's tail over the next cell or row is never covered */
    for(int pass=0;pass<2;pass++){
        for(unsigned r=0;r<t->rows;r++){
            const TmLine *line=tm_line(t,first+r);
            if(!line)break;
            int64_t absolute=st_absolute(first+r);
            int y=gy+st_cell_edge(r,st.cell_h),bottom=gy+st_cell_edge(r+1,st.cell_h);
            for(unsigned c=0;c<t->cols;c++){
                const TmCell *cell=tm_cell(line,c);
                if(!cell->width)continue;
                int x=gx+st_cell_edge(c,st.cell_w),right=gx+st_cell_edge(c+cell->width,st.cell_w);
                bool inverse=(cell->flags&TM_INVERSE)!=0;
                if(st_selected(absolute,c))inverse=!inverse;
                bool at_cursor=cursor&&focused&&first+r==cursor_index&&c==page->col;
                if(at_cursor)inverse=!inverse;
                uint32_t fg=st_color(cell->fg),bg=st_color(cell->bg);
                bool plain_bg=cell->bg==TM_DEFAULT_BG&&!inverse;
                if(inverse){uint32_t swap=fg;fg=bg;bg=swap;}
                if(cell->flags&TM_DIM)fg=mix_rgb(fg,bg,128u);
                if(pass==0){
                    /* on glass the default background stays the glass; elsewhere the pane is already that colour */
                    if(!plain_bg)st_fill(pixels,width,grid,x,y,right,bottom,bg);
                    continue;
                }
                if(cell->flags&TM_HIDDEN)continue;
                unsigned style=(cell->flags&TM_BOLD?1u:0u)|(cell->flags&TM_ITALIC?2u:0u);
                if(!cell->mark&&st_special(pixels,width,grid,x,y,right-x,bottom-y,cell->cp,fg)){}
                else if(cell->cp>' '||cell->mark)st_paint_glyph(pixels,width,grid,x,y,st_glyph(cell->cp,cell->mark,style,cell->width),fg);
                int thick=MAX(1,(int)lround(scale));
                if(cell->flags&TM_UNDERLINE){int line_y=MIN(y+st.ascent+thick+1,bottom-thick);st_fill(pixels,width,grid,x,line_y,right,line_y+thick,fg);}
                if(cell->flags&TM_STRIKE){int line_y=y+st.ascent*2/3;st_fill(pixels,width,grid,x,line_y,right,line_y+thick,fg);}
            }
        }
    }
    if(cursor&&!focused){
        /* a window without the keyboard shows its cursor as an outline */
        int x=gx+st_cell_edge(page->col,st.cell_w),right=gx+st_cell_edge(page->col+1,st.cell_w);
        int y=gy+st_cell_edge(cursor_index-first,st.cell_h),bottom=gy+st_cell_edge(cursor_index-first+1,st.cell_h);
        int thick=MAX(1,(int)lround(scale));
        st_fill(pixels,width,grid,x,y,right,y+thick,default_fg);
        st_fill(pixels,width,grid,x,bottom-thick,right,bottom,default_fg);
        st_fill(pixels,width,grid,x,y,x+thick,bottom,default_fg);
        st_fill(pixels,width,grid,right-thick,y,right,bottom,default_fg);
    }
    /* where the view stands in the history */
    unsigned history=t->page?0:t->history_count;
    if(history&&(st.scroll||window)){
        int track=vy1-vy0-2*st.pad,bar=MAX((int)lround(24*scale),track*(int)t->rows/(int)(history+t->rows));
        int top=vy0+st.pad+(int)((int64_t)(track-bar)*(history-st.scroll)/history);
        int w=MAX(2,(int)lround(3*scale)),x=vx1-w-MAX(1,(int)lround(2*scale));
        st_fill_rounded(pixels,width,clip,x,top,x+w,top+bar,w/2,mix_rgb(default_fg,default_bg,st.scroll?96u:180u));
    }
    if(kept){
        for(int y=hole.y0;y<hole.y1;y++)memcpy(pixels+(size_t)y*width+hole.x0,kept+(size_t)(y-hole.y0)*(hole.x1-hole.x0),(size_t)(hole.x1-hole.x0)*sizeof(*kept));
        free(kept);
    }
    (void)a;
}

/* ---- actions and the loop ---- */

static void shell_terminal_tick(App *a){
    if(!st.started||!a)return;
    uint64_t now=milliseconds();
    if(now-st.prefs_checked<1000)return;
    st.prefs_checked=now;
    /* another window changed the text size, Settings the colours: follow them, as the GTK terminal did */
    char path[PATH_MAX];struct stat info;
    st_prefs_path(path,sizeof(path),false);
    time_t mtime=stat(path,&info)==0?info.st_mtime:0;
    if(mtime!=st.prefs_mtime){int size=st.font_size;st_load_prefs();if(size!=st.font_size)st_fonts_drop();tm_set_history(&st.model,st.scrollback);a->dirty=true;}
    st_prefs_path(path,sizeof(path),true);
    mtime=stat(path,&info)==0?info.st_mtime:0;
    if(mtime!=st.settings_mtime){
        if(st.settings_mtime){
            char *data=desktop_read_json(path);
            if(data){
                JsonToken tokens[160];Json j;
                if(json_parse(&j,data,tokens,160)>0){
                    char scheme[64];jstring(&j,0,"terminal_scheme",scheme,sizeof(scheme));
                    if(scheme[0]&&strcmp(scheme,ui_terminal->code)){theme_files_scan();(void)terminal_select(scheme);a->dirty=true;}
                }
                free(data);
            }
        }
        st.settings_mtime=mtime;
    }
}
static bool shell_terminal_action(App *a,int id){
    if(id==A_TERMINAL){
        st_app=a;
        if(shell_terminal_start(a)){
            if(a->terminal_command[0]){st_send_text(a->terminal_command);a->terminal_command[0]=0;}
            st.scroll=0;
            if(a->screen!=TERMINAL)screen(a,TERMINAL);
        }
        return true;
    }
    if(a->screen!=TERMINAL||!(shell_terminal_window()||shell_terminal_mobile()))return false;
    for(int n=0;n<ST_MENU_ITEMS;n++)if(id==st_menu_items[n].action){st_menu_activate(a,id);return true;}
    if(id==ST_MENU){if(st.menu)st.menu=false;else st_menu_open(a,0,0,false);a->dirty=true;return true;}
    if(id==ST_KEYBOARD){st.keyboard=!st.keyboard;a->kb_shift=false;a->dirty=true;return true;}
    if(id==A_BACK&&st.menu){st.menu=false;a->dirty=true;return true;}
    if(id==A_BACK&&st.keyboard&&shell_terminal_mobile()){st.keyboard=false;a->dirty=true;return true;}
    if(id==A_BACK||id==A_NAV_BACK){
        /* the shell keeps running behind Home and comes back from Continue or the Terminal tile */
        if(shell_terminal_window())return false;
        st.menu=false;screen(a,came_from(a,HOME));return true;
    }
    if(id==A_TERM_CLOSE){shell_terminal_stop();st.menu=false;if(shell_terminal_window())shell_wl_terminal_close();else screen(a,came_from(a,HOME));return true;}
    if(id==A_TERM_LIVE){st.scroll=0;a->dirty=true;return true;}
    if(!shell_terminal_alive())return id>=A_TERMINAL&&id<=A_TERM_RIGHT;
    const char *bytes=NULL;char arrow[4]={27,st.model.application_cursor?'O':'[',0,0};
    switch(id){
    case A_TERM_TAB:bytes="\t";break;case A_TERM_ESCAPE:bytes="\033";break;
    case A_TERM_INTERRUPT:bytes="\003";break;case A_TERM_EOF:bytes="\004";break;
    case A_TERM_UP:arrow[2]='A';bytes=arrow;break;case A_TERM_DOWN:arrow[2]='B';bytes=arrow;break;
    case A_TERM_RIGHT:arrow[2]='C';bytes=arrow;break;case A_TERM_LEFT:arrow[2]='D';bytes=arrow;break;
    case A_KB_ENTER:bytes="\r";break;case A_KB_BACKSPACE:bytes="\177";break;case A_KB_SPACE:bytes=" ";break;
    case A_KB_SHIFT:a->kb_shift=!a->kb_shift;a->dirty=true;return true;
    case A_KB_LANG:a->kb_uk=!a->kb_uk;a->dirty=true;return true;
    case A_KB_SYMBOLS:a->kb_symbols=!a->kb_symbols;a->dirty=true;return true;
    default:break;
    }
    if(id>=A_KB_KEY&&id<A_KB_KEY+a->keyboard_count){
        char text[8];size_t n=utf8_encode(a->keyboard_keys[id-A_KB_KEY],text);
        st.scroll=0;st_send(text,n);a->dirty=true;return true;
    }
    if(bytes){st.scroll=0;st_send_text(bytes);a->dirty=true;return true;}
    return false;
}
#endif

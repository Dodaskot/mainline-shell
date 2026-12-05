/* SPDX-License-Identifier: MIT
 * Bounded UTF-8 / ANSI terminal grid. This is a VT100-oriented subset, not a
 * complete xterm: no mouse, clipboard/OSC actions, sixel, printer or reflow.
 * Control semantics reference https://invisible-island.net/xterm/ctlseqs/ .
 */
#ifndef A22X_TERMINAL_MODEL_H
#define A22X_TERMINAL_MODEL_H
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#ifdef MAINLINE_SHELL
/* Mainline Shell: a grid as large as its window and a long history, both on the heap. Colours keep
 * their kind: the 16 palette entries and the defaults are tags the chosen scheme resolves, a direct
 * colour is plain RGB (the Recovery model compared RGB values, so 38;2 matching a palette entry changed). */
#define TM_MAX_COLS 1024
#define TM_MAX_ROWS 512
#define TM_HISTORY 512
#define TM_HISTORY_MAX 500000
#define TM_DEFAULT_FG 0x02000000u
#define TM_DEFAULT_BG 0x03000000u
#define TM_INDEXED 0x01000000u
#define TM_OSC_LIMIT 1024
#else
#define TM_MAX_COLS 80
#define TM_MAX_ROWS 60
#define TM_HISTORY 512
#define TM_DEFAULT_FG 0xe5e9efu
#define TM_DEFAULT_BG 0x0b0e13u
#endif
#define TM_PARAMS 24
#define TM_ANSI_PALETTE {0x101318,0xe06c75,0x98c379,0xe5c07b,0x61afef,0xc678dd,0x56b6c2,0xd7dce2,\
    0x7f8996,0xff8e95,0xb5e697,0xffdc92,0x8bc8ff,0xe7a7ff,0x8fe1e9,0xffffff}
#define TM_BOLD 1u
#define TM_DIM 2u
#define TM_UNDERLINE 4u
#define TM_INVERSE 8u
#define TM_HIDDEN 16u
#define TM_ITALIC 32u
#define TM_STRIKE 64u
#define TM_BLINK 128u

typedef struct {uint32_t cp,mark,fg,bg;uint8_t flags,width;} TmCell;
#ifdef MAINLINE_SHELL
/* A screen line holds capacity_cols cells; a history line only its cells up to the last non-blank one
 * (length), so a long history of short lines stays small. Read cells through tm_cell. */
typedef struct {TmCell *cells;unsigned length;bool soft_wrapped;} TmLine;
#else
typedef struct {TmCell cells[TM_MAX_COLS];} TmLine;
#endif
typedef struct {uint32_t fg,bg;uint8_t flags;} TmStyle;
typedef struct {
#ifdef MAINLINE_SHELL
    TmLine *lines;
#else
    TmLine lines[TM_MAX_ROWS];
#endif
    unsigned row,col,saved_row,saved_col,top,bottom;
    TmStyle style,saved_style;
    bool wrap_pending,origin;
} TmPage;
typedef struct {
#ifdef MAINLINE_SHELL
    TmPage pages[2];TmLine *history;unsigned history_capacity,capacity_rows,capacity_cols;
#else
    TmPage pages[2];TmLine history[TM_HISTORY];
#endif
    unsigned rows,cols,page,history_first,history_count;
    uint64_t dropped_lines,generation;
    bool cursor_visible,autowrap,insert,newline,application_cursor;
    bool tabs[TM_MAX_COLS],graphics[2],shift_out;
    unsigned parser,param_count,params[TM_PARAMS],sequence_bytes,charset;
    bool private_csi,ignore_csi,param_present;
    uint32_t utf_value,utf_min;unsigned utf_left;
    char replies[256];size_t reply_length;
#ifdef MAINLINE_SHELL
    /* xterm modes a shell's programs use (vim, less, htop): keypad, bracketed paste, mouse, focus. */
    bool application_keypad,bracketed_paste,mouse_sgr,focus_events,alternate_scroll,greater_csi;
    unsigned mouse_mode;          /* 0, 1000 (press/release), 1002 (+drag) or 1003 (+motion) */
    bool sub_param[TM_PARAMS];    /* the parameter followed a colon: 38:2::r:g:b, 4:3 */
    uint32_t last_cp;             /* REP repeats it */
    char osc[TM_OSC_LIMIT];unsigned osc_length;bool osc_overflow,osc_active;
    char title[256];bool title_changed;
#endif
} TerminalModel;

enum {TM_GROUND,TM_ESCAPE,TM_CSI,TM_OSC,TM_STRING,TM_STRING_ESC,TM_CHARSET,TM_ESC_IGNORE};

static inline TmPage *tm_page(TerminalModel*t){return &t->pages[t->page];}
static inline const TmPage *tm_const_page(const TerminalModel*t){return &t->pages[t->page];}
static inline unsigned tm_min(unsigned a,unsigned b){return a<b?a:b;}
static inline TmCell tm_blank(TmStyle s){return(TmCell){.cp=' ',.fg=s.fg,.bg=s.bg,.flags=s.flags,.width=1};}
static inline TmStyle tm_default_style(void){return(TmStyle){TM_DEFAULT_FG,TM_DEFAULT_BG,0};}
static inline void tm_clear_line(TerminalModel*t,TmLine*line,TmStyle style){
    for(unsigned c=0;c<t->cols;c++)line->cells[c]=tm_blank(style);
#ifdef MAINLINE_SHELL
    line->soft_wrapped=false;
#endif
}
static inline void tm_reset_page(TerminalModel*t,TmPage*p){
#ifdef MAINLINE_SHELL
    TmLine*lines=p->lines;memset(p,0,sizeof(*p));p->lines=lines;
#else
    memset(p,0,sizeof(*p));
#endif
    p->style=p->saved_style=tm_default_style();p->bottom=t->rows-1;
    for(unsigned r=0;r<t->rows;r++)tm_clear_line(t,&p->lines[r],p->style);
}
#ifdef MAINLINE_SHELL
static inline const TmCell*tm_cell(const TmLine*line,unsigned col){
    static const TmCell blank={.cp=' ',.fg=TM_DEFAULT_FG,.bg=TM_DEFAULT_BG,.width=1};
    return col<line->length?&line->cells[col]:&blank;
}
static inline bool tm_cell_blank(const TmCell*c){
    return c->cp==' '&&!c->mark&&c->fg==TM_DEFAULT_FG&&c->bg==TM_DEFAULT_BG&&!c->flags&&c->width==1;
}
/* Every screen line of both pages holds capacity_cols cells; new cells are blank. */
static inline bool tm_reserve(TerminalModel*t,unsigned rows,unsigned cols){
    TmCell blank=tm_blank(tm_default_style());
    if(cols>t->capacity_cols){
        for(unsigned page=0;page<2;page++)for(unsigned r=0;r<t->capacity_rows;r++){
            TmLine*line=&t->pages[page].lines[r];
            TmCell*cells=realloc(line->cells,(size_t)cols*sizeof(TmCell));
            if(!cells)return false;
            for(unsigned c=t->capacity_cols;c<cols;c++)cells[c]=blank;
            line->cells=cells;line->length=cols;
        }
        t->capacity_cols=cols;
    }
    if(rows>t->capacity_rows){
        for(unsigned page=0;page<2;page++){
            TmLine*lines=realloc(t->pages[page].lines,(size_t)rows*sizeof(TmLine));
            if(!lines)return false;
            t->pages[page].lines=lines;
            for(unsigned r=t->capacity_rows;r<rows;r++){
                lines[r]=(TmLine){.cells=malloc((size_t)t->capacity_cols*sizeof(TmCell)),.length=t->capacity_cols};
                if(!lines[r].cells){
                    /* keep both pages the same height: the rows allocated so far stay for the next try */
                    for(unsigned k=r+1;k<rows;k++)lines[k]=(TmLine){0};
                    return false;
                }
                for(unsigned c=0;c<t->capacity_cols;c++)lines[r].cells[c]=blank;
            }
        }
        t->capacity_rows=rows;
    }
    return true;
}
static inline void tm_history_release(TerminalModel*t){
    if(t->history)for(unsigned n=0;n<t->history_capacity;n++){free(t->history[n].cells);t->history[n]=(TmLine){0};}
    t->history_first=t->history_count=0;
}
/* The history keeps the newest CAPACITY lines (scrollback preference). */
static inline bool tm_set_history(TerminalModel*t,unsigned capacity){
    if(capacity<1)capacity=1;
    if(capacity>TM_HISTORY_MAX)capacity=TM_HISTORY_MAX;
    if(t->history&&capacity==t->history_capacity)return true;
    TmLine*ring=calloc(capacity,sizeof(TmLine));if(!ring)return false;
    unsigned keep=t->history_count<capacity?t->history_count:capacity,skip=t->history_count-keep;
    for(unsigned n=0;n<t->history_count;n++){
        TmLine*line=&t->history[(t->history_first+n)%t->history_capacity];
        if(n<skip){free(line->cells);t->dropped_lines++;}else ring[n-skip]=*line;
        *line=(TmLine){0};
    }
    if(t->history){for(unsigned n=0;n<t->history_capacity;n++)free(t->history[n].cells);free(t->history);}
    t->history=ring;t->history_capacity=capacity;t->history_first=0;t->history_count=keep;t->generation++;
    return true;
}
static inline void tm_free(TerminalModel*t){
    if(!t)return;
    tm_history_release(t);free(t->history);
    for(unsigned page=0;page<2;page++){
        if(t->pages[page].lines)for(unsigned r=0;r<t->capacity_rows;r++)free(t->pages[page].lines[r].cells);
        free(t->pages[page].lines);
    }
    memset(t,0,sizeof(*t));
}
#endif
static inline bool tm_init(TerminalModel*t,unsigned rows,unsigned cols){
    if(!t||!rows||rows>TM_MAX_ROWS||!cols||cols>TM_MAX_COLS)return false;
#ifdef MAINLINE_SHELL
    /* The storage stays across a reset (ESC c, the Recovery page's reset); only what it holds is cleared. */
    tm_history_release(t);
    TmLine*lines[2]={t->pages[0].lines,t->pages[1].lines},*history=t->history;
    unsigned capacity_rows=t->capacity_rows,capacity_cols=t->capacity_cols,history_capacity=t->history_capacity;
    memset(t,0,sizeof(*t));
    t->pages[0].lines=lines[0];t->pages[1].lines=lines[1];t->capacity_rows=capacity_rows;t->capacity_cols=capacity_cols;
    t->history=history;t->history_capacity=history_capacity;
    if(!tm_reserve(t,rows,cols)||(!t->history&&!tm_set_history(t,TM_HISTORY)))return false;
    t->alternate_scroll=true;
#else
    memset(t,0,sizeof(*t));
#endif
    t->rows=rows;t->cols=cols;t->autowrap=t->cursor_visible=true;
    for(unsigned c=8;c<TM_MAX_COLS;c+=8)t->tabs[c]=true;
    tm_reset_page(t,&t->pages[0]);tm_reset_page(t,&t->pages[1]);return true;
}
static inline unsigned tm_line_count(const TerminalModel*t){return(t->page?0:t->history_count)+t->rows;}
#ifdef MAINLINE_SHELL
#define TM_HISTORY_SLOTS(t) ((t)->history_capacity)
#else
#define TM_HISTORY_SLOTS(t) TM_HISTORY
#endif
static inline const TmLine*tm_line(const TerminalModel*t,unsigned row){
    unsigned history=t->page?0:t->history_count;
    if(row<history)return &t->history[(t->history_first+row)%TM_HISTORY_SLOTS(t)];
    row-=history;return row<t->rows?&tm_const_page(t)->lines[row]:NULL;
}
static inline void tm_history_push(TerminalModel*t,const TmLine*line){
    unsigned index=(t->history_first+t->history_count)%TM_HISTORY_SLOTS(t);
    if(t->history_count==TM_HISTORY_SLOTS(t)){index=t->history_first;t->history_first=(t->history_first+1)%TM_HISTORY_SLOTS(t);t->dropped_lines++;}
    else t->history_count++;
#ifdef MAINLINE_SHELL
    TmLine*slot=&t->history[index];
    unsigned length=t->cols;while(length&&tm_cell_blank(&line->cells[length-1]))length--;
    TmCell*cells=length?realloc(slot->cells,(size_t)length*sizeof(TmCell)):NULL;
    if(length&&!cells)length=0;  /* out of memory: the line is kept empty rather than lost with its order */
    if(!length){free(slot->cells);cells=NULL;}
    if(length)memcpy(cells,line->cells,(size_t)length*sizeof(TmCell));
    *slot=(TmLine){.cells=cells,.length=length,.soft_wrapped=line->soft_wrapped};
#else
    t->history[index]=*line;
#endif
}
static inline void tm_scroll_up(TerminalModel*t,unsigned top,unsigned bottom,unsigned count,bool history){
    TmPage*p=tm_page(t);if(top>bottom||bottom>=t->rows)return;
    count=tm_min(count,bottom-top+1);
    for(unsigned n=0;n<count;n++){
        if(history&&!t->page&&top==0&&bottom==t->rows-1)tm_history_push(t,&p->lines[top]);
        if(bottom>top){
            TmLine recycled=p->lines[top];
            memmove(&p->lines[top],&p->lines[top+1],(bottom-top)*sizeof(TmLine));
            p->lines[bottom]=recycled;
        }
        tm_clear_line(t,&p->lines[bottom],p->style);
    }
}
static inline void tm_scroll_down(TerminalModel*t,unsigned top,unsigned bottom,unsigned count){
    TmPage*p=tm_page(t);if(top>bottom||bottom>=t->rows)return;
    count=tm_min(count,bottom-top+1);
    for(unsigned n=0;n<count;n++){
        if(bottom>top){
            TmLine recycled=p->lines[bottom];
            memmove(&p->lines[top+1],&p->lines[top],(bottom-top)*sizeof(TmLine));
            p->lines[top]=recycled;
        }
        tm_clear_line(t,&p->lines[top],p->style);
    }
}
#ifdef MAINLINE_SHELL
/* A window resized: the grid follows it and the shell is told (SIGWINCH). The prompt's line stays on
 * the screen: a lower window moves the lines above it into the history, a taller one brings the newest
 * history back above it. Lines are not rewrapped: a narrower window hides their ends. */
static inline void tm_rotate(TmLine*lines,unsigned count,unsigned by,bool up){
    if(!by||by>=count)return;
    TmLine keep[64];
    while(by){
        unsigned step=by<64?by:64;
        if(up){memcpy(keep,lines,step*sizeof(TmLine));memmove(lines,lines+step,(count-step)*sizeof(TmLine));memcpy(lines+count-step,keep,step*sizeof(TmLine));}
        else{memcpy(keep,lines+count-step,step*sizeof(TmLine));memmove(lines+step,lines,(count-step)*sizeof(TmLine));memcpy(lines,keep,step*sizeof(TmLine));}
        by-=step;
    }
}
static inline bool tm_resize(TerminalModel*t,unsigned rows,unsigned cols){
    if(!t||!t->rows||!rows||rows>TM_MAX_ROWS||!cols||cols>TM_MAX_COLS)return false;
    unsigned old_rows=t->rows,old_cols=t->cols;
    if(rows==old_rows&&cols==old_cols)return true;
    if(!tm_reserve(t,rows>old_rows?rows:old_rows,cols>old_cols?cols:old_cols))return false;
    TmPage*primary=&t->pages[0];
    unsigned pulled=0;
    if(primary->row>=rows){
        unsigned shifted=primary->row-rows+1;
        for(unsigned r=0;r<shifted;r++)tm_history_push(t,&primary->lines[r]);
        tm_rotate(primary->lines,old_rows,shifted,true);
        primary->row-=shifted;primary->saved_row-=tm_min(primary->saved_row,shifted);
    }else if(rows>old_rows&&!t->page){
        pulled=tm_min(rows-old_rows,t->history_count);
        if(pulled){
            tm_rotate(primary->lines,old_rows+pulled,pulled,false);
            TmCell blank=tm_blank(tm_default_style());
            for(unsigned r=0;r<pulled;r++){
                TmLine*from=&t->history[(t->history_first+t->history_count-pulled+r)%t->history_capacity],*to=&primary->lines[r];
                unsigned n=tm_min(from->length,old_cols);
                if(n)memcpy(to->cells,from->cells,n*sizeof(TmCell));
                for(unsigned c=n;c<t->capacity_cols;c++)to->cells[c]=blank;
                to->soft_wrapped=from->soft_wrapped;
                free(from->cells);*from=(TmLine){0};
            }
            t->history_count-=pulled;
            primary->row+=pulled;primary->saved_row+=pulled;
        }
    }
    t->rows=rows;t->cols=cols;
    TmCell blank=tm_blank(tm_default_style());
    for(unsigned page=0;page<2;page++){
        TmPage*p=&t->pages[page];
        unsigned kept=tm_min(rows,old_rows+(page?0:pulled));
        if(cols!=old_cols)for(unsigned r=0;r<kept;r++){
            TmLine*line=&p->lines[r];
            if(cols<old_cols&&line->cells[cols-1].width==2)line->cells[cols-1]=blank;
            for(unsigned c=old_cols;c<cols;c++)line->cells[c]=blank;
        }
        for(unsigned r=kept;r<rows;r++)tm_clear_line(t,&p->lines[r],p->style);
        p->row=tm_min(p->row,rows-1);p->col=tm_min(p->col,cols-1);
        p->saved_row=tm_min(p->saved_row,rows-1);p->saved_col=tm_min(p->saved_col,cols-1);
        if(old_rows!=rows||p->bottom>=rows){p->top=0;p->bottom=rows-1;}
        if(old_cols!=cols)p->wrap_pending=false;
    }
    t->generation++;
    return true;
}
#endif
static inline void tm_index(TerminalModel*t){
    TmPage*p=tm_page(t);p->wrap_pending=false;
    if(p->row==p->bottom)tm_scroll_up(t,p->top,p->bottom,1,true);
    else if(p->row+1<t->rows)p->row++;
}
static inline void tm_reverse_index(TerminalModel*t){
    TmPage*p=tm_page(t);p->wrap_pending=false;
    if(p->row==p->top)tm_scroll_down(t,p->top,p->bottom,1);else if(p->row)p->row--;
}
static inline void tm_erase(TerminalModel*t,unsigned row,unsigned first,unsigned end){
    if(row>=t->rows||first>=t->cols)return;
    end=tm_min(end,t->cols);TmPage*p=tm_page(t);TmLine*line=&p->lines[row];
    if(first&&line->cells[first].width==0)line->cells[first-1]=tm_blank(p->style);
    if(end<t->cols&&end&&line->cells[end-1].width==2)line->cells[end]=tm_blank(p->style);
    for(unsigned c=first;c<end;c++)line->cells[c]=tm_blank(p->style);
#ifdef MAINLINE_SHELL
    if(end==t->cols)line->soft_wrapped=false;
#endif
}
static inline void tm_fix_wide(TerminalModel*t,TmLine*line){
    TmStyle style=tm_page(t)->style;
    for(unsigned c=0;c<t->cols;c++){
        if(!line->cells[c].width&&(c==0||line->cells[c-1].width!=2))line->cells[c]=tm_blank(style);
        if(line->cells[c].width==2&&(c+1==t->cols||line->cells[c+1].width!=0))line->cells[c]=tm_blank(style);
    }
}
static inline unsigned tm_width(uint32_t cp){
    if((cp>=0x300&&cp<=0x36f)||(cp>=0x1ab0&&cp<=0x1aff)||(cp>=0x1dc0&&cp<=0x1dff)||
       (cp>=0x20d0&&cp<=0x20ff)||(cp>=0xfe00&&cp<=0xfe0f)||(cp>=0xfe20&&cp<=0xfe2f)||cp==0x200d)return 0;
    return ((cp>=0x1100&&cp<=0x115f)||(cp>=0x2e80&&cp<=0xa4cf)||(cp>=0xac00&&cp<=0xd7a3)||
            (cp>=0xf900&&cp<=0xfaff)||(cp>=0xfe10&&cp<=0xfe19)||(cp>=0xfe30&&cp<=0xfe6f)||
            (cp>=0xff01&&cp<=0xff60)||(cp>=0xffe0&&cp<=0xffe6)||(cp>=0x1f300&&cp<=0x1faff)||
            (cp>=0x20000&&cp<=0x3fffd))?2:1;
}
static inline uint32_t tm_graphic(uint32_t cp){
    static const uint32_t chars[31]={0x25c6,0x2592,0x2409,0x240c,0x240d,0x240a,0xb0,0xb1,
        0x2424,0x240b,0x2518,0x2510,0x250c,0x2514,0x253c,0x23ba,0x23bb,0x2500,0x23bc,0x23bd,
        0x251c,0x2524,0x2534,0x252c,0x2502,0x2264,0x2265,0x3c0,0x2260,0xa3,0xb7};
    return cp>=0x60&&cp<=0x7e?chars[cp-0x60]:cp;
}
static inline void tm_put(TerminalModel*t,uint32_t cp){
    TmPage*p=tm_page(t);if(t->graphics[t->shift_out?1:0]&&cp<0x80)cp=tm_graphic(cp);
    unsigned width=tm_width(cp);
    if(!width){
        unsigned col=p->wrap_pending?p->col:(p->col?p->col-1:0);
        if(!p->lines[p->row].cells[col].width&&col)col--;
        p->lines[p->row].cells[col].mark=cp;t->generation++;return;
    }
#ifdef MAINLINE_SHELL
    t->last_cp=cp;
    /* A line the text ran past is joined to the next when it is copied. */
    if(p->wrap_pending&&t->autowrap){p->lines[p->row].soft_wrapped=true;p->col=0;tm_index(t);}
    p->wrap_pending=false;
    if(width==2&&p->col+1>=t->cols){if(t->autowrap&&t->cols>1){p->lines[p->row].soft_wrapped=true;p->col=0;tm_index(t);}else{cp=0xfffd;width=1;}}
#else
    if(p->wrap_pending&&t->autowrap){p->col=0;tm_index(t);}
    p->wrap_pending=false;
    if(width==2&&p->col+1>=t->cols){if(t->autowrap&&t->cols>1){p->col=0;tm_index(t);}else{cp=0xfffd;width=1;}}
#endif
    TmLine*line=&p->lines[p->row];
    if(t->insert){unsigned count=tm_min(width,t->cols-p->col);if(p->col+count<t->cols)memmove(&line->cells[p->col+count],&line->cells[p->col],(t->cols-p->col-count)*sizeof(TmCell));tm_fix_wide(t,line);}
    tm_erase(t,p->row,p->col,p->col+width);
    line->cells[p->col]=(TmCell){.cp=cp,.fg=p->style.fg,.bg=p->style.bg,.flags=p->style.flags,.width=(uint8_t)width};
    if(width==2)line->cells[p->col+1]=(TmCell){.fg=p->style.fg,.bg=p->style.bg,.flags=p->style.flags,.width=0};
    if(p->col+width>=t->cols){p->col=t->cols-1;p->wrap_pending=t->autowrap;}else p->col+=width;
    t->generation++;
}
static inline void tm_save_cursor(TerminalModel*t){TmPage*p=tm_page(t);p->saved_row=p->row;p->saved_col=p->col;p->saved_style=p->style;}
static inline void tm_restore_cursor(TerminalModel*t){TmPage*p=tm_page(t);p->row=tm_min(p->saved_row,t->rows-1);p->col=tm_min(p->saved_col,t->cols-1);p->style=p->saved_style;p->wrap_pending=false;}
static inline void tm_position(TerminalModel*t,unsigned row,unsigned col){
    TmPage*p=tm_page(t);unsigned top=p->origin?p->top:0,bottom=p->origin?p->bottom:t->rows-1;
    p->row=top+tm_min(row,bottom-top);p->col=tm_min(col,t->cols-1);p->wrap_pending=false;
}
static inline uint32_t tm_color(unsigned index){
#ifdef MAINLINE_SHELL
    if(index<16)return TM_INDEXED|index;
#else
    static const uint32_t colors[16]=TM_ANSI_PALETTE;
    if(index<16)return colors[index];
#endif
    if(index>=232){unsigned c=8+10*tm_min(index-232,23);return(c<<16)|(c<<8)|c;}
    index-=16;unsigned r=index/36,g=(index/6)%6,b=index%6;r=r?55+40*r:0;g=g?55+40*g:0;b=b?55+40*b:0;
    return(r<<16)|(g<<8)|b;
}
static inline unsigned tm_param(const TerminalModel*t,unsigned index,unsigned fallback){return index<t->param_count&&t->params[index]?t->params[index]:fallback;}
static inline void tm_sgr(TerminalModel*t){
    TmStyle*s=&tm_page(t)->style;
    for(unsigned i=0;i<t->param_count;i++){
        unsigned p=t->params[i];
#ifdef MAINLINE_SHELL
        /* Colon sub-parameters belong to the attribute before them: 4:3 (an underline style),
           38:5:n, 38:2:r:g:b and 38:2:space:r:g:b, as kitty and VTE read them. */
        unsigned run=0,v[6]={0};
        while(i+1+run<t->param_count&&t->sub_param[i+1+run]){if(run<6)v[run]=t->params[i+1+run];run++;}
        if(run){
            if(p==4){if(v[0])s->flags|=TM_UNDERLINE;else s->flags&=~TM_UNDERLINE;}
            else if(p==38||p==48){
                uint32_t color=0;bool valid=false;
                if(run>=2&&v[0]==5){color=tm_color(tm_min(v[1],255));valid=true;}
                else if(run>=4&&v[0]==2){unsigned o=run>=5?2:1;color=(tm_min(v[o],255)<<16)|(tm_min(v[o+1],255)<<8)|tm_min(v[o+2],255);valid=true;}
                if(valid){if(p==38)s->fg=color;else s->bg=color;}
            }
            i+=run;continue;
        }
        if(p==3){s->flags|=TM_ITALIC;continue;}if(p==23){s->flags&=~TM_ITALIC;continue;}
        if(p==9){s->flags|=TM_STRIKE;continue;}if(p==29){s->flags&=~TM_STRIKE;continue;}
        if(p==5||p==6){s->flags|=TM_BLINK;continue;}if(p==25){s->flags&=~TM_BLINK;continue;}
        if(p==21){s->flags|=TM_UNDERLINE;continue;}
        if(p==58){unsigned skip=i+1<t->param_count&&t->params[i+1]==5?2:i+1<t->param_count&&t->params[i+1]==2?4:0;i+=tm_min(skip,t->param_count-1-i);continue;}
#endif
        if(!p)*s=tm_default_style();else if(p==1)s->flags|=TM_BOLD;else if(p==2)s->flags|=TM_DIM;
        else if(p==4)s->flags|=TM_UNDERLINE;else if(p==7)s->flags|=TM_INVERSE;else if(p==8)s->flags|=TM_HIDDEN;
        else if(p==22)s->flags&=~(TM_BOLD|TM_DIM);else if(p==24)s->flags&=~TM_UNDERLINE;else if(p==27)s->flags&=~TM_INVERSE;else if(p==28)s->flags&=~TM_HIDDEN;
        else if(p>=30&&p<=37)s->fg=tm_color(p-30);else if(p>=40&&p<=47)s->bg=tm_color(p-40);
        else if(p>=90&&p<=97)s->fg=tm_color(p-90+8);else if(p>=100&&p<=107)s->bg=tm_color(p-100+8);
        else if(p==39)s->fg=TM_DEFAULT_FG;else if(p==49)s->bg=TM_DEFAULT_BG;
        else if(p==38||p==48){
            uint32_t color=0;bool valid=false;
            if(i+2<t->param_count&&t->params[i+1]==5){color=tm_color(tm_min(t->params[i+2],255));i+=2;valid=true;}
            else if(i+4<t->param_count&&t->params[i+1]==2){color=(tm_min(t->params[i+2],255)<<16)|(tm_min(t->params[i+3],255)<<8)|tm_min(t->params[i+4],255);i+=4;valid=true;}
            if(valid){if(p==38)s->fg=color;else s->bg=color;}
        }
    }
}
static inline void tm_reply(TerminalModel*t,const char*s){size_t n=strlen(s);if(n<=sizeof(t->replies)-t->reply_length){memcpy(t->replies+t->reply_length,s,n);t->reply_length+=n;}}
static inline void tm_modes(TerminalModel*t,bool set){
    for(unsigned i=0;i<t->param_count;i++){
        unsigned mode=t->params[i];TmPage*p=tm_page(t);
        if(t->private_csi){
            if(mode==1)t->application_cursor=set;
            else if(mode==6){p->origin=set;tm_position(t,0,0);}
            else if(mode==7){t->autowrap=set;p->wrap_pending=false;}
            else if(mode==25)t->cursor_visible=set;
#ifdef MAINLINE_SHELL
            else if(mode==2004)t->bracketed_paste=set;
            else if(mode==1000||mode==1002||mode==1003)t->mouse_mode=set?mode:0;
            else if(mode==1006)t->mouse_sgr=set;
            else if(mode==1004)t->focus_events=set;
            else if(mode==1007)t->alternate_scroll=set;
#endif
            else if(mode==1048){if(set)tm_save_cursor(t);else tm_restore_cursor(t);}
            else if(mode==47||mode==1047||mode==1049){
                if(set&&!t->page){if(mode==1049)tm_save_cursor(t);t->page=1;tm_reset_page(t,tm_page(t));}
                else if(!set&&t->page){t->page=0;if(mode==1049)tm_restore_cursor(t);}
            }
        }else if(mode==4)t->insert=set;else if(mode==20)t->newline=set;
    }
}
static inline void tm_csi(TerminalModel*t,unsigned char final){
    if(t->ignore_csi)return;
    TmPage*p=tm_page(t);unsigned n=tm_param(t,0,1),zero=t->params[0];
    /* As xterm's CursorUp and CursorDown: up stops at the top margin from any row at or below it,
       down at the bottom margin from any row at or above it; past a margin the screen's edge
       (2026-11-14 reviews: ESC[B at the region's foot left it, and the next LF no longer scrolled
       the region; from below the region ESC[A went past the top margin). */
    unsigned up=p->row>=p->top?p->top:0,down=p->row<=p->bottom?p->bottom:t->rows-1;
#ifdef MAINLINE_SHELL
    /* CSI > c asks which terminal this is (vim); other CSI > sequences (modifyOtherKeys) are not ours. */
    if(t->greater_csi){if(final=='c'&&!zero)tm_reply(t,"\033[>1;10;0c");return;}
    if(final=='b'&&!t->private_csi){if(t->last_cp)for(unsigned k=0;k<tm_min(n,t->cols*t->rows);k++)tm_put(t,t->last_cp);return;}
    if(final=='t'||final=='q')return;
#endif
    if(t->private_csi&&final!='h'&&final!='l'&&final!='n')return;
    switch(final){
    case 'A':p->row=p->row>up+tm_min(n,t->rows)?p->row-n:up;break;
    case 'B':case 'e':p->row=tm_min(p->row+tm_min(n,t->rows),down);break;
    case 'C':case 'a':p->col=tm_min(p->col+tm_min(n,t->cols),t->cols-1);break;
    case 'D':p->col=p->col>n?p->col-n:0;break;
    case 'E':p->row=tm_min(p->row+tm_min(n,t->rows),down);p->col=0;break;
    case 'F':p->row=p->row>up+tm_min(n,t->rows)?p->row-n:up;p->col=0;break;
    case 'G':case '`':p->col=tm_min(n-1,t->cols-1);break;
    case 'd':tm_position(t,n-1,p->col);break;
    case 'H':case 'f':tm_position(t,n-1,tm_param(t,1,1)-1);break;
    case 'J':
        if(zero==0){tm_erase(t,p->row,p->col,t->cols);for(unsigned r=p->row+1;r<t->rows;r++)tm_clear_line(t,&p->lines[r],p->style);}
        else if(zero==1){for(unsigned r=0;r<p->row;r++)tm_clear_line(t,&p->lines[r],p->style);tm_erase(t,p->row,0,p->col+1);}
        else if(zero==2)for(unsigned r=0;r<t->rows;r++)tm_clear_line(t,&p->lines[r],p->style);
        else if(zero==3&&!t->page){t->dropped_lines+=t->history_count;t->history_count=t->history_first=0;}
        break;
    case 'K':if(zero==0)tm_erase(t,p->row,p->col,t->cols);else if(zero==1)tm_erase(t,p->row,0,p->col+1);else if(zero==2)tm_erase(t,p->row,0,t->cols);break;
    case 'm':tm_sgr(t);return;
    case 's':tm_save_cursor(t);return;
    case 'u':tm_restore_cursor(t);break;
    case 'r':{unsigned first=tm_param(t,0,1),last=tm_param(t,1,t->rows);if(first<last&&last<=t->rows){p->top=first-1;p->bottom=last-1;tm_position(t,0,0);}break;}
    case 'S':tm_scroll_up(t,p->top,p->bottom,n,false);break;
    case 'T':tm_scroll_down(t,p->top,p->bottom,n);break;
    case 'L':if(p->row>=p->top&&p->row<=p->bottom)tm_scroll_down(t,p->row,p->bottom,n);break;
    case 'M':if(p->row>=p->top&&p->row<=p->bottom)tm_scroll_up(t,p->row,p->bottom,n,false);break;
    case '@':case 'P':{
        unsigned count=tm_min(n,t->cols-p->col),remaining=t->cols-p->col-count;TmLine*line=&p->lines[p->row];
        if(final=='@'){if(remaining)memmove(&line->cells[p->col+count],&line->cells[p->col],remaining*sizeof(TmCell));tm_erase(t,p->row,p->col,p->col+count);}
        else{if(remaining)memmove(&line->cells[p->col],&line->cells[p->col+count],remaining*sizeof(TmCell));tm_erase(t,p->row,t->cols-count,t->cols);}
        tm_fix_wide(t,line);break;
    }
    case 'X':tm_erase(t,p->row,p->col,p->col+tm_min(n,t->cols));break;
    case 'I':for(unsigned k=0;k<tm_min(n,t->cols);k++){do{if(p->col+1<t->cols)p->col++;else break;}while(!t->tabs[p->col]);}break;
    case 'Z':for(unsigned k=0;k<tm_min(n,t->cols);k++){do{if(p->col)p->col--;else break;}while(!t->tabs[p->col]);}break;
    case 'g':if(!zero)t->tabs[p->col]=false;else if(zero==3)memset(t->tabs,0,sizeof(t->tabs));break;
    case 'h':case 'l':tm_modes(t,final=='h');t->generation++;return;
    case 'n':if(zero==5&&!t->private_csi)tm_reply(t,"\033[0n");else if(zero==6){char out[48];snprintf(out,sizeof(out),"\033[%s%u;%uR",t->private_csi?"?":"",p->row-(p->origin?p->top:0)+1,p->col+1);tm_reply(t,out);}return;
    case 'c':if(!zero&&!t->private_csi)tm_reply(t,"\033[?1;0c");return;
    default:return;
    }
    tm_page(t)->wrap_pending=false;t->generation++;
}
static inline void tm_control(TerminalModel*t,unsigned char byte){
    TmPage*p=tm_page(t);
    if(byte=='\r'){p->col=0;p->wrap_pending=false;}
    else if(byte=='\n'||byte=='\v'||byte=='\f'){tm_index(t);if(t->newline)p->col=0;}
    else if(byte=='\b'){if(p->col)p->col--;p->wrap_pending=false;}
    else if(byte=='\t'){do{if(p->col+1<t->cols)p->col++;else break;}while(!t->tabs[p->col]);p->wrap_pending=false;}
    else if(byte==14)t->shift_out=true;else if(byte==15)t->shift_out=false;
    t->generation++;
}
#ifdef MAINLINE_SHELL
/* OSC 0 and 2 name the window (a shell's prompt sets the running command). Other OSC strings, the
   clipboard's 52 among them, are read and dropped. */
static inline void tm_osc(TerminalModel*t){
    t->osc_active=false;
    if(t->osc_overflow||t->osc_length<2)return;
    t->osc[t->osc_length]=0;
    if((t->osc[0]=='0'||t->osc[0]=='2')&&t->osc[1]==';'){
        const char*text=t->osc+2;size_t n=strlen(text);if(n>=sizeof(t->title))n=sizeof(t->title)-1;
        while(n&&((unsigned char)text[n]&0xc0)==0x80)n--;  /* never cut a character */
        if(strncmp(t->title,text,n)||t->title[n]){memcpy(t->title,text,n);t->title[n]=0;t->title_changed=true;}
    }
}
#endif
static inline void tm_byte(TerminalModel*t,unsigned char byte){
again:
#ifdef MAINLINE_SHELL
    if(t->parser==TM_OSC&&byte!=27&&byte!=7&&byte!=24&&byte!=26){
        if(byte>=32){if(t->osc_length+1<sizeof(t->osc))t->osc[t->osc_length++]=(char)byte;else t->osc_overflow=true;}
        return;
    }
    if(t->parser==TM_OSC&&byte==7){tm_osc(t);t->parser=TM_GROUND;return;}
#endif
    if(t->parser==TM_OSC||t->parser==TM_STRING){if(byte==27)t->parser=TM_STRING_ESC;else if(byte==7&&t->parser==TM_OSC)t->parser=TM_GROUND;else if(byte==24||byte==26)t->parser=TM_GROUND;return;}
    /* ESC that is not ST ends the string and starts a sequence of its own, as xterm does (2026-11-14
       review: inside an OSC it switched to a string BEL no longer ended, and all later output was
       swallowed until a chance ESC \). */
#ifdef MAINLINE_SHELL
    if(t->parser==TM_STRING_ESC){if(byte=='\\'){if(t->osc_active)tm_osc(t);t->parser=TM_GROUND;return;}t->osc_active=false;t->parser=TM_ESCAPE;goto again;}
#else
    if(t->parser==TM_STRING_ESC){if(byte=='\\'){t->parser=TM_GROUND;return;}t->parser=TM_ESCAPE;goto again;}
#endif
    if(byte==24||byte==26){t->parser=TM_GROUND;t->utf_left=0;return;}
    if(byte==27){if(t->utf_left){tm_put(t,0xfffd);t->utf_left=0;}t->parser=TM_ESCAPE;return;}
    if(byte<32){if(t->utf_left){tm_put(t,0xfffd);t->utf_left=0;}tm_control(t,byte);return;}
    if(byte==127)return;
    if(t->parser==TM_CHARSET){t->graphics[t->charset]=byte=='0';t->parser=TM_GROUND;return;}
    if(t->parser==TM_ESC_IGNORE){t->parser=TM_GROUND;return;}
    if(t->parser==TM_ESCAPE){
        t->parser=TM_GROUND;
        if(byte=='['){t->parser=TM_CSI;t->param_count=1;memset(t->params,0,sizeof(t->params));t->private_csi=t->ignore_csi=t->param_present=false;t->sequence_bytes=0;
#ifdef MAINLINE_SHELL
            memset(t->sub_param,0,sizeof(t->sub_param));t->greater_csi=false;
#endif
        }
#ifdef MAINLINE_SHELL
        else if(byte==']'){t->parser=TM_OSC;t->osc_length=0;t->osc_overflow=false;t->osc_active=true;}
        else if(byte=='='||byte=='>')t->application_keypad=byte=='=';
#else
        else if(byte==']')t->parser=TM_OSC;
#endif
        else if(byte=='P'||byte=='_'||byte=='^'||byte=='X'){t->parser=TM_STRING;
#ifdef MAINLINE_SHELL
            t->osc_active=false;
#endif
        }
        else if(byte=='('||byte==')'){t->parser=TM_CHARSET;t->charset=byte==')';}
        else if(byte=='#'||byte=='%'||byte==' ')t->parser=TM_ESC_IGNORE;
        else if(byte=='7')tm_save_cursor(t);else if(byte=='8')tm_restore_cursor(t);
        else if(byte=='D')tm_index(t);else if(byte=='M')tm_reverse_index(t);else if(byte=='E'){tm_page(t)->col=0;tm_index(t);}
        else if(byte=='H')t->tabs[tm_page(t)->col]=true;
        else if(byte=='c'){unsigned rows=t->rows,cols=t->cols;tm_init(t,rows,cols);}
        else if(byte=='Z')tm_reply(t,"\033[?1;0c");
        t->generation++;return;
    }
    if(t->parser==TM_CSI){
        if(++t->sequence_bytes>512)t->ignore_csi=true;
        if(byte>='0'&&byte<='9'){unsigned*i=&t->params[t->param_count-1];*i=*i<10000?tm_min(*i*10u+byte-'0',10000):10000;t->param_present=true;return;}
        if(byte==';'){if(t->param_count<TM_PARAMS)t->param_count++;else t->ignore_csi=true;return;}
        if(byte=='?'&&t->param_count==1&&!t->param_present){t->private_csi=true;return;}
#ifdef MAINLINE_SHELL
        if(byte=='>'&&t->param_count==1&&!t->param_present&&!t->private_csi){t->greater_csi=true;return;}
        if(byte==':'){if(t->param_count<TM_PARAMS){t->sub_param[t->param_count]=true;t->param_count++;}else t->ignore_csi=true;return;}
#endif
        if(byte>=0x40&&byte<=0x7e){tm_csi(t,byte);t->parser=TM_GROUND;return;}
        if(byte>=0x20&&byte<=0x3f){t->ignore_csi=true;return;}
        t->parser=TM_GROUND;return;
    }
    if(t->utf_left){
        if((byte&0xc0)!=0x80){t->utf_left=0;tm_put(t,0xfffd);goto again;}
        t->utf_value=(t->utf_value<<6)|(byte&63u);
        if(!--t->utf_left){uint32_t cp=t->utf_value;if(cp<t->utf_min||cp>0x10ffff||(cp>=0xd800&&cp<=0xdfff))cp=0xfffd;tm_put(t,cp);}return;
    }
    if(byte<0x80){tm_put(t,byte);return;}
    if(byte>=0xc2&&byte<=0xdf){t->utf_value=byte&31u;t->utf_left=1;t->utf_min=0x80;}
    else if(byte>=0xe0&&byte<=0xef){t->utf_value=byte&15u;t->utf_left=2;t->utf_min=0x800;}
    else if(byte>=0xf0&&byte<=0xf4){t->utf_value=byte&7u;t->utf_left=3;t->utf_min=0x10000;}
    else tm_put(t,0xfffd);
}
static inline void tm_feed(TerminalModel*t,const void*data,size_t length){const unsigned char*p=data;for(size_t n=0;n<length;n++)tm_byte(t,p[n]);}

/* Strict canonical base64; no decoding to C strings, so NUL/control bytes are
 * retained as data. The caller supplies the exact fixed input/output bounds. */
static inline size_t tm_base64_encode(const unsigned char*data,size_t length,char*out,size_t capacity){
    static const char table[]="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    size_t need=((length+2)/3)*4;if(need+1>capacity)return SIZE_MAX;size_t at=0;
    for(size_t n=0;n<length;n+=3){unsigned x=(unsigned)data[n]<<16;if(n+1<length)x|=(unsigned)data[n+1]<<8;if(n+2<length)x|=data[n+2];out[at++]=table[(x>>18)&63];out[at++]=table[(x>>12)&63];out[at++]=n+1<length?table[(x>>6)&63]:'=';out[at++]=n+2<length?table[x&63]:'=';}
    out[at]=0;return at;
}
static inline int tm_base64_digit(unsigned char c){if(c>='A'&&c<='Z')return c-'A';if(c>='a'&&c<='z')return c-'a'+26;if(c>='0'&&c<='9')return c-'0'+52;if(c=='+')return 62;if(c=='/')return 63;return -1;}
static inline size_t tm_base64_decode(const char*s,unsigned char*out,size_t capacity){
    size_t n=strlen(s),at=0;if(n%4)return SIZE_MAX;
    for(size_t i=0;i<n;i+=4){int a=tm_base64_digit((unsigned char)s[i]),b=tm_base64_digit((unsigned char)s[i+1]);int c=s[i+2]=='='?-2:tm_base64_digit((unsigned char)s[i+2]),d=s[i+3]=='='?-2:tm_base64_digit((unsigned char)s[i+3]);
        if(a<0||b<0||c==-1||d==-1||(c==-2&&d!=-2)||((c==-2||d==-2)&&i+4!=n)||(c==-2&&(b&15))||(d==-2&&c>=0&&(c&3)))return SIZE_MAX;
        size_t count=c==-2?1:(d==-2?2:3);if(count>capacity-at)return SIZE_MAX;out[at++]=(unsigned char)((a<<2)|(b>>4));if(count>1)out[at++]=(unsigned char)((b<<4)|(c>>2));if(count>2)out[at++]=(unsigned char)((c<<6)|d);
    }
    return at;
}
#endif

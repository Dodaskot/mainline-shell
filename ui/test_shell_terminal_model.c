/* SPDX-License-Identifier: MIT — the Mainline Shell terminal model (terminal_model.h with
 * MAINLINE_SHELL): xterm escape sequences, 256 colours and direct colour, the alternate screen,
 * window-sized grids, resize, a long trimmed history and a fuzzed stream. No PTY or display. */
#define MAINLINE_SHELL 1
#include <stdlib.h>
#include <stdio.h>
#include "terminal_model.h"

static unsigned checks;
#define CHECK(x) do{checks++;if(!(x)){fprintf(stderr,"shell-terminal-model check %u line %d failed: %s\n",checks,__LINE__,#x);exit(1);}}while(0)
static void feed(TerminalModel*t,const char*s){tm_feed(t,s,strlen(s));}
static const TmCell*cell(TerminalModel*t,unsigned row,unsigned col){return &tm_page(t)->lines[row].cells[col];}
static uint32_t at(TerminalModel*t,unsigned row,unsigned col){return cell(t,row,col)->cp;}
static bool row_is(TerminalModel*t,unsigned row,const char*s){for(unsigned c=0;s[c];c++)if(at(t,row,c)!=(unsigned char)s[c])return false;return true;}
static bool line_is(const TmLine*line,const char*s){for(unsigned c=0;s[c];c++)if(tm_cell(line,c)->cp!=(unsigned char)s[c])return false;return true;}

int main(void){
    TerminalModel*t=calloc(1,sizeof(*t));if(!t)return 2;

    /* a window-sized grid: wider and taller than the Recovery's 80x60 */
    CHECK(tm_init(t,50,200)&&t->rows==50&&t->cols==200);
    feed(t,"\033[1;200HZ");CHECK(at(t,0,199)=='Z'&&tm_page(t)->col==199&&tm_page(t)->wrap_pending);
    feed(t,"\033[50;1HB");CHECK(at(t,49,0)=='B');
    CHECK(!tm_init(t,0,10)&&!tm_init(t,10,TM_MAX_COLS+1));
    CHECK(tm_init(t,24,80));

    /* 16 palette entries stay palette entries (the scheme decides their RGB), 256 and direct colours */
    feed(t,"\033[31;42mA\033[0m");CHECK(cell(t,0,0)->fg==(TM_INDEXED|1)&&cell(t,0,0)->bg==(TM_INDEXED|2));
    feed(t,"\033[91mB\033[0m");CHECK(cell(t,0,1)->fg==(TM_INDEXED|9));
    feed(t,"\033[38;5;3mC\033[38;5;196mD\033[38;5;232mE\033[0m");
    CHECK(cell(t,0,2)->fg==(TM_INDEXED|3)&&cell(t,0,3)->fg==0xff0000u&&cell(t,0,4)->fg==0x080808u);
    feed(t,"\033[38;2;1;2;3;48;2;250;251;252mF\033[0m");CHECK(cell(t,0,5)->fg==0x010203u&&cell(t,0,5)->bg==0xfafbfcu);
    /* a direct colour equal to a palette entry's RGB is still that RGB */
    feed(t,"\033[38;2;224;108;117mG\033[0m");CHECK(cell(t,0,6)->fg==0xe06c75u);
    /* colon sub-parameters, with and without the colour space */
    feed(t,"\033[38:2::10:20:30mH\033[48:2:40:50:60mI\033[38:5:208mJ\033[0m");
    CHECK(cell(t,0,7)->fg==0x0a141eu&&cell(t,0,8)->bg==0x28323cu&&cell(t,0,9)->fg==tm_color(208));
    feed(t,"\033[4:3mK\033[4:0mL\033[0m");CHECK((cell(t,0,10)->flags&TM_UNDERLINE)&&!(cell(t,0,11)->flags&TM_UNDERLINE));
    CHECK(cell(t,0,11)->fg==TM_DEFAULT_FG&&!(cell(t,0,11)->flags&TM_ITALIC));
    feed(t,"\033[1;2;3;4;7;9mM\033[22;23;24;27;29mN\033[0m");
    CHECK((cell(t,0,12)->flags&(TM_BOLD|TM_DIM|TM_ITALIC|TM_UNDERLINE|TM_INVERSE|TM_STRIKE))==(TM_BOLD|TM_DIM|TM_ITALIC|TM_UNDERLINE|TM_INVERSE|TM_STRIKE));
    CHECK(cell(t,0,13)->flags==0);
    feed(t,"\033[39;49mO");CHECK(cell(t,0,14)->fg==TM_DEFAULT_FG&&cell(t,0,14)->bg==TM_DEFAULT_BG);
    /* a malformed sub-parameter run is consumed and changes nothing else */
    feed(t,"\033[38:2mP\033[0m");CHECK(cell(t,0,15)->fg==TM_DEFAULT_FG&&cell(t,0,15)->flags==0);

    /* the alternate screen: its own page, no history, the main page and cursor come back */
    CHECK(tm_init(t,4,20));
    feed(t,"main line\r\n\033[2;3H");
    feed(t,"\033[?1049h");CHECK(t->page==1&&tm_line_count(t)==4&&at(t,0,0)==' ');
    feed(t,"\033[HALT\r\n1\r\n2\r\n3\r\n4\r\n5");CHECK(t->history_count==0&&row_is(t,3,"5"));
    feed(t,"\033[?1049l");CHECK(t->page==0&&row_is(t,0,"main line")&&tm_page(t)->row==1&&tm_page(t)->col==2);
    feed(t,"\033[?47hX\033[?47l");CHECK(t->page==0&&row_is(t,0,"main line"));

    /* modes programs ask for */
    feed(t,"\033[?2004h\033[?1002h\033[?1006h\033[?1004h");CHECK(t->bracketed_paste&&t->mouse_mode==1002&&t->mouse_sgr&&t->focus_events);
    feed(t,"\033[?2004l\033[?1002l\033[?1006l");CHECK(!t->bracketed_paste&&!t->mouse_mode&&!t->mouse_sgr);
    feed(t,"\033=");CHECK(t->application_keypad);feed(t,"\033>");CHECK(!t->application_keypad);
    feed(t,"\033[?1h");CHECK(t->application_cursor);feed(t,"\033[?1l");CHECK(!t->application_cursor);

    /* replies: device attributes, secondary attributes; CSI > m (modifyOtherKeys) is not SGR */
    t->reply_length=0;feed(t,"\033[c");CHECK(t->reply_length==7&&!memcmp(t->replies,"\033[?1;0c",7));
    t->reply_length=0;feed(t,"\033[>c");CHECK(t->reply_length==10&&!memcmp(t->replies,"\033[>1;10;0c",10));
    t->reply_length=0;feed(t,"\033[H\033[0m\033[>4;1mQ");CHECK(at(t,0,0)=='Q'&&cell(t,0,0)->flags==0&&!(cell(t,0,0)->flags&TM_UNDERLINE));

    /* REP repeats the last character; DECSCUSR and window operations are ignored */
    CHECK(tm_init(t,3,20));feed(t,"a\033[3b\033[2 q\033[22;0tz");CHECK(row_is(t,0,"aaaaz"));

    /* window titles, ended by BEL or ST; another OSC and a cut one change nothing */
    CHECK(tm_init(t,3,20));feed(t,"\033]0;hello\007");CHECK(!strcmp(t->title,"hello")&&t->title_changed);
    t->title_changed=false;feed(t,"\033]2;Єнот\033\\");CHECK(!strcmp(t->title,"Єнот")&&t->title_changed);
    t->title_changed=false;feed(t,"\033]52;c;SECRET\007\033]0;x\030");CHECK(!strcmp(t->title,"Єнот")&&!t->title_changed);
    feed(t,"\033Pdata\033\\\033]0;y\033\\");CHECK(!strcmp(t->title,"y"));
    CHECK(row_is(t,0,"  "));

    /* soft wraps are kept for copying */
    CHECK(tm_init(t,3,4));feed(t,"abcdef\r\ngh");CHECK(tm_page(t)->lines[0].soft_wrapped&&!tm_page(t)->lines[1].soft_wrapped);

    /* resize keeps the cursor's line; the newest history comes back when the grid grows */
    CHECK(tm_init(t,5,10));
    feed(t,"l1\r\nl2\r\nl3\r\nl4\r\nl5\r\nl6\r\nl7\r\n$ ");
    CHECK(t->history_count==3&&row_is(t,4,"$ ")&&tm_page(t)->row==4);
    CHECK(tm_resize(t,3,10)&&t->history_count==5&&tm_page(t)->row==2&&row_is(t,2,"$ ")&&row_is(t,0,"l6"));
    CHECK(tm_resize(t,6,16)&&t->history_count==2&&tm_page(t)->row==5&&row_is(t,0,"l3")&&row_is(t,5,"$ ")&&at(t,0,15)==' ');
    CHECK(tm_resize(t,6,4)&&tm_page(t)->col<=3&&row_is(t,5,"$ "));
    CHECK(tm_resize(t,6,40)&&at(t,5,30)==' ');
    CHECK(tm_resize(t,400,1000)&&t->rows==400&&t->cols==1000);
    feed(t,"\033[400;1000H#");CHECK(at(t,399,999)=='#');
    CHECK(!tm_resize(t,TM_MAX_ROWS+1,10));
    /* the alternate page keeps no history and is cleared below its old height */
    CHECK(tm_init(t,4,10));feed(t,"\033[?1049h\033[4;1HZ");CHECK(tm_resize(t,8,10)&&t->page==1&&at(t,3,0)=='Z'&&at(t,7,0)==' '&&t->history_count==0);

    /* a long history: trimmed lines, the oldest dropped */
    CHECK(tm_init(t,3,120)&&tm_set_history(t,10000)&&t->history_capacity==10000);
    for(unsigned n=0;n<20000;n++){char line[32];snprintf(line,sizeof(line),"%05u\r\n",n);feed(t,line);}
    CHECK(t->history_count==10000&&t->dropped_lines==20000+1-3-10000+1-1);
    CHECK(line_is(tm_line(t,0),"09998")&&tm_line(t,0)->length==5);
    CHECK(tm_cell(tm_line(t,0),100)->cp==' '&&tm_cell(tm_line(t,0),100)->fg==TM_DEFAULT_FG);
    CHECK(tm_set_history(t,100)&&t->history_count==100&&line_is(tm_line(t,0),"19898"));
    feed(t,"\033[3J");CHECK(t->history_count==0);

    /* wide and combining characters */
    CHECK(tm_init(t,2,10));feed(t,"e\xcc\x81\xe6\x97\xa5x");
    CHECK(at(t,0,0)=='e'&&cell(t,0,0)->mark==0x301&&at(t,0,1)==0x65e5&&cell(t,0,1)->width==2&&cell(t,0,2)->width==0&&at(t,0,3)=='x');

    /* a reset keeps the storage */
    CHECK(tm_init(t,30,150));feed(t,"abc\033c");CHECK(t->rows==30&&t->cols==150&&at(t,0,0)==' '&&t->history);

    /* random bytes, with resizes between them, never leave the grid */
    uint32_t random=0x9e3779b9u;unsigned char bytes[257];
    for(unsigned chunk=0;chunk<6000;chunk++){
        for(unsigned n=0;n<sizeof(bytes);n++){random=random*1664525u+1013904223u;bytes[n]=(unsigned char)(random>>24);}
        tm_feed(t,bytes,sizeof(bytes));
        if(chunk%97==0){unsigned rows=2+(random>>8)%120,cols=2+(random>>16)%300;CHECK(tm_resize(t,rows,cols));}
        TmPage*p=tm_page(t);
        if(p->row>=t->rows||p->col>=t->cols||p->top>p->bottom||p->bottom>=t->rows||t->history_count>t->history_capacity||t->param_count>TM_PARAMS||t->osc_length>=TM_OSC_LIMIT){
            fprintf(stderr,"shell-terminal-model bounds failed at chunk %u\n",chunk);return 1;
        }
    }
    tm_free(t);free(t);
    printf("{\"ok\":true,\"checks\":%u,\"fuzz_bytes\":%u,\"pty_io\":false}\n",checks,6000u*257u);
    return 0;
}

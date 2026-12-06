/* SPDX-License-Identifier: MIT */
#ifndef MAINLINE_MOBILE_ANIMATIONS_H
#define MAINLINE_MOBILE_ANIMATIONS_H

static void mobile_animation_icon(App *a,int x,int y,int kind,bool selected){
    float t=1.f;
    if(selected&&animation_demo_active(a))
        t=MIN(1.f,(float)(a->now-a->anim_demo_at)/ANIMATION_DEMO_MS);
    float eased=1.f-(1.f-t)*(1.f-t)*(1.f-t);
    Rect back={x,y,29,21},front={x+10,y+8,29,21};
    unsigned behind_alpha=95,front_alpha=255;
    bool zoom=kind==ANIM_ZOOM||kind==ANIM_BLUR;
    if(zoom){
        front.w=15+(int)lroundf(14.f*eased);
        front.h=11+(int)lroundf(10.f*eased);
        if(kind==ANIM_BLUR)veil(a,back,4,ORANGE,75);
    }
    if(kind==ANIM_SLIDE)front.x+=(int)lroundf((1.f-eased)*8.f);
    if(kind==ANIM_FADE||kind==ANIM_DISSOLVE){
        behind_alpha+=(unsigned)((1.f-eased)*100.f);
        front_alpha=100u+(unsigned)(155.f*eased);
        veil(a,front,4,ORANGE,kind==ANIM_DISSOLVE?65:32);
    }
    tile_outline(a,back,4,1,ORANGE,behind_alpha);
    tile_outline(a,front,4,2,ORANGE,front_alpha);
    if(zoom||kind==ANIM_SLIDE){
        int ax=front.x+front.w-7,ay=front.y+(zoom?6:front.h/2);
        line(a,ax-8,ay+(zoom?7:0),ax,ay,1,ORANGE);
        line(a,ax-5,ay-(zoom?0:4),ax,ay,1,ORANGE);
        line(a,ax,ay,ax-(zoom?0:5),ay+4,1,ORANGE);
    }
}

static void render_mobile_animations(App *a){
    const int gap=MOBILE_GRID_GAP_LP,height=74;
    desktop_settings.focus_count=0;
    mobile_settings_caption(a,"Animations");
    Rect view=mobile_settings_leaf_viewport(a);
    int columns=view.w>=594&&desktop_file_output_width>desktop_file_output_height?2:1;
    int width=(view.w-(columns-1)*gap)/columns,rows=(ANIMATION_COUNT+columns-1)/columns;
    a->page_content=rows*(height+gap)-gap;
    a->page_scroll=MIN(a->page_scroll,page_max_scroll(a));
    a->clip=view;a->clip_active=true;
    for(int n=0;n<ANIMATION_COUNT;n++){
        int offset=(n/columns)*(height+gap);
        Rect row={view.x+(n%columns)*(width+gap),view.y+offset-(int)a->page_scroll,width,height};
        bool selected=n==(int)a->animation,enabled=ui_free(a);
        int action=A_ANIMATION_ITEM+n;
        if(row.y+height>view.y&&row.y<view.y+view.h){
            desktop_settings_tile(a,row,action,18,n);
            if(!mainline_animation_icon(a,(Rect){row.x+15,row.y+(row.h-44)/2,44,44},n,selected))
                mobile_animation_icon(a,row.x+16,row.y+22,n,selected);
            mobile_home_label(a,(Rect){row.x+70,row.y+6,row.w-109,26},MOBILE_FONT_BODY,1,TEXT,tr(animation_names[n]),false);
            mobile_home_label(a,(Rect){row.x+70,row.y+28,row.w-109,39},MOBILE_FONT_SECONDARY,2,MUTED,tr(animation_notes[n]),false);
            int cx=row.x+row.w-24,cy=row.y+height/2;
            vector_circle(a,cx,cy,9,2,selected?ORANGE:MUTED);
            if(selected)vector_circle(a,cx,cy,5,5,ORANGE);
        }
        desktop_settings_control(a,row,action,enabled,animation_names[n],offset);
    }
    a->clip_active=false;
    scroll_indicator(a,(Rect){view.x+view.w+3,view.y,3,view.h},a->page_scroll,a->page_content,ORANGE);
}
#endif

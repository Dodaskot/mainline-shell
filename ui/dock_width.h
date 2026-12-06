/* SPDX-License-Identifier: MIT */
#ifndef MAINLINE_DOCK_WIDTH_H
#define MAINLINE_DOCK_WIDTH_H

typedef struct {
    double width, velocity;
    int target;
    uint64_t updated;
    bool active;
} DockWidth;

/* Preserve the current velocity when an app opens or closes during a resize. */
static int dock_width_step(DockWidth *motion,int target,unsigned duration,uint64_t now)
{
    if(!motion->updated||!duration){
        *motion=(DockWidth){.width=target,.target=target,.updated=now};
        return target;
    }
    if(motion->active&&now>motion->updated){
        double elapsed=(double)(now-motion->updated),rate=6.5/duration;
        double displacement=motion->width-motion->target;
        double slope=motion->velocity+rate*displacement;
        double decay=exp(-rate*elapsed);
        motion->width=motion->target+(displacement+slope*elapsed)*decay;
        motion->velocity=(motion->velocity-slope*rate*elapsed)*decay;
    }
    motion->updated=now;
    motion->target=target;
    motion->active=fabs(motion->width-target)>.45||fabs(motion->velocity)>.004;
    if(!motion->active){
        motion->width=target;
        motion->velocity=0.;
    }
    return (int)lround(motion->width);
}
#endif

/* SPDX-License-Identifier: MIT */
#ifndef MAINLINE_ICON_OPTICAL_MOTION_H
#define MAINLINE_ICON_OPTICAL_MOTION_H
#include <math.h>
#include <stdbool.h>
#include <stdint.h>

typedef struct {
    float value,velocity,target;
} IconOpticalChannel;

typedef struct {
    IconOpticalChannel hover,contact;
    uint64_t updated;
} IconOpticalMotion;

static inline bool icon_optical_step(IconOpticalChannel *channel,float target,float elapsed,
                                     float duration,bool animate)
{
    if(!animate){
        *channel=(IconOpticalChannel){.value=target,.target=target};
        return false;
    }
    if(elapsed>0.f&&(channel->value!=channel->target||channel->velocity)){
        float rate=5.f/duration;
        float displacement=channel->value-channel->target;
        float slope=channel->velocity+rate*displacement;
        float decay=expf(-rate*elapsed);
        channel->value=channel->target+(displacement+slope*elapsed)*decay;
        channel->velocity=(channel->velocity-rate*slope*elapsed)*decay;
    }
    channel->target=target;
    if(fabsf(channel->value-target)<.006f&&fabsf(channel->velocity)<.00015f){
        channel->value=target;
        channel->velocity=0.f;
        return false;
    }
    return true;
}

static inline bool icon_optical_motion(IconOpticalMotion *motion,bool hovered,bool pressed,
                                       uint64_t now,bool animate)
{
    float elapsed=motion->updated&&now>motion->updated?(float)(now-motion->updated):0.f;
    motion->updated=now;
    bool hover=icon_optical_step(&motion->hover,hovered,elapsed,165.f,animate);
    float contact_duration=motion->contact.target>0.f?90.f:155.f;
    bool contact=icon_optical_step(&motion->contact,pressed,elapsed,contact_duration,animate);
    return hover||contact;
}
#endif

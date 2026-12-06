/* SPDX-License-Identifier: MIT */
#ifndef MAINLINE_APP_LENS_SHAPE_H
#define MAINLINE_APP_LENS_SHAPE_H
#include <math.h>
#include <string.h>

enum AppLensShape { APP_LENS_SQUARE, APP_LENS_CONTINUOUS, APP_LENS_CIRCLE, APP_LENS_SYMBOL, APP_LENS_COUNT };

static const char *const app_lens_ids[APP_LENS_COUNT]={
    "app-lens-square","app-lens-continuous","app-lens-circle","app-lens-symbol",
};

static inline int app_lens_shape(const char *name)
{
    for(int shape=0;shape<APP_LENS_COUNT;shape++)
        if(!strcmp(name,app_lens_ids[shape]))return shape;
    return -1;
}

static inline float app_lens_distance(int shape,float x,float y)
{
    x=fabsf(x);y=fabsf(y);
    if(shape==APP_LENS_SQUARE)return 1.f-fmaxf(x,y);
    if(shape==APP_LENS_CIRCLE)return 1.f-hypotf(x,y);
    /* The implicit n=4 superellipse, with the local gradient applied to
       the one-pixel coverage band. */
    float x2=x*x,y2=y*y;
    float norm=hypotf(x*x2,y*y2);
    return (1.f-x2*x2-y2*y2)/fmaxf(1.f,4.f*norm);
}
#endif

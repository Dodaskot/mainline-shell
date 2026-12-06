/* SPDX-License-Identifier: MIT */
#ifndef A22X_GLASS_STROKE_CONTRAST_H
#define A22X_GLASS_STROKE_CONTRAST_H

#include <math.h>
#include <stdint.h>

/* Bound the luminance of the covered stroke against the actual backing.
 * The soft knee keeps changes from the glass pass visible inside the limit. */
/* Leave room for contrast against nearby pixels on a refracted gradient. */
#define GG_STROKE_CONTRAST 3.9
#define GG_STROKE_SWITCH .18
#define GG_STROKE_STRING_(value) #value
#define GG_STROKE_STRING(value) GG_STROKE_STRING_(value)

static inline float gg_stroke_linear(float srgb)
{
    return srgb <= .04045f ? srgb / 12.92f : powf((srgb + .055f) / 1.055f, 2.4f);
}

static inline float gg_stroke_srgb(float linear)
{
    return linear <= .0031308f ? 12.92f * linear : 1.055f * powf(linear, 1.f / 2.4f) - .055f;
}

static inline float gg_stroke_luminance(uint32_t rgb)
{
    return .2126f * gg_stroke_linear((rgb >> 16 & 255) / 255.f) +
           .7152f * gg_stroke_linear((rgb >> 8 & 255) / 255.f) +
           .0722f * gg_stroke_linear((rgb & 255) / 255.f);
}

static inline uint32_t gg_stroke_contrast(uint32_t backing, uint32_t glass, float coverage)
{
    if (coverage <= .4f) return glass;
    float luminance = gg_stroke_luminance(glass);
    float below = gg_stroke_luminance(backing);
    float endpoint, amount;
    if (below < (float)GG_STROKE_SWITCH) {
        float bottom = (below + .05f) * (float)GG_STROKE_CONTRAST - .05f;
        float knee = bottom + .10f;
        if (luminance >= knee) return glass;
        endpoint = 1.f;
        amount = (bottom + .10f * luminance / knee - luminance) / (1.f - luminance);
    } else {
        float top = (below + .05f) / (float)GG_STROKE_CONTRAST - .05f;
        float knee = .75f * top;
        if (luminance <= knee) return glass;
        endpoint = 0.f;
        amount = 1.f - (knee + (top - knee) * (luminance - knee) / (1.f - knee)) / luminance;
    }
    float edge = fminf(1.f, (coverage - .4f) / .58f);
    amount *= edge * edge * (3.f - 2.f * edge);
    uint32_t corrected = glass & 0xff000000u;
    for (unsigned shift = 0; shift < 24; shift += 8) {
        float color = gg_stroke_linear((glass >> shift & 255) / 255.f);
        float srgb = gg_stroke_srgb(color + (endpoint - color) * amount);
        corrected |= (uint32_t)(255.f * fmaxf(0.f, fminf(1.f, srgb)) + .5f) << shift;
    }
    return corrected;
}

#define GG_STROKE_CONTRAST_GLSL \
    "vec3 strokeLinear(vec3 rgb){return mix(rgb/12.92,pow((rgb+.055)/1.055,vec3(2.4)),step(.04045,rgb));}\n" \
    "vec3 strokeSrgb(vec3 rgb){return mix(rgb*12.92,1.055*pow(rgb,vec3(1./2.4))-.055,step(.0031308,rgb));}\n" \
    "vec3 strokeContrast(vec3 backing,vec3 glass,float coverage){\n" \
    "  const vec3 weights=vec3(.2126,.7152,.0722);\n" \
    "  const float ratio=" GG_STROKE_STRING(GG_STROKE_CONTRAST) ";\n" \
    "  vec3 linear=strokeLinear(clamp(glass,0.,1.));\n" \
    "  float luminance=dot(linear,weights),below=dot(strokeLinear(backing),weights);\n" \
    "  float endpoint,amount;\n" \
    "  if(below<" GG_STROKE_STRING(GG_STROKE_SWITCH) "){\n" \
    "    float bottom=(below+.05)*ratio-.05,knee=bottom+.10;\n" \
    "    if(luminance>=knee)return glass;\n" \
    "    endpoint=1.;amount=(bottom+.10*luminance/knee-luminance)/(1.-luminance);\n" \
    "  }else{\n" \
    "    float top=(below+.05)/ratio-.05,knee=.75*top;\n" \
    "    if(luminance<=knee)return glass;\n" \
    "    endpoint=0.;amount=1.-(knee+(top-knee)*(luminance-knee)/(1.-knee))/luminance;\n" \
    "  }\n" \
    "  return strokeSrgb(mix(linear,vec3(endpoint),amount*smoothstep(.4,.98,coverage)));\n" \
    "}\n"
#endif

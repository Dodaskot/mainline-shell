/* SPDX-License-Identifier: MIT */
#ifndef MAINLINE_GLASS_THEMES_H
#define MAINLINE_GLASS_THEMES_H
#include "glass_gpu_proto.h"
#include <stdbool.h>
#include <string.h>

typedef struct{GgLook look;float root_body,button_body,plain_body,card_body,card_white;uint32_t plain,tone[6],root,card[6];   /* PLAIN, ROOT: plain glass's and a root pane's own colour (0: the panel's); CARD: a card's glass where it is not its tone's */   /* CARD_WHITE: a card's glass this much whiter than its tone's (milky, on a light ground) */
   /* TONE: the six tones' glass (0: the theme's own tile colour) */
    /* Material overrides for these root surfaces; zero body keeps the ordinary root material. */
    uint32_t stats_tint;float stats_body,nav_body;
}GgTheme;
/* The default optics for both Recovery and compositor-owned glass. */
static inline const GgTheme *gg_theme_material(const char *code, bool bright, bool black)
{
    static const GgTheme daylight={{{.74f,.76f,.82f},{1.f,1.f,1.f},.03f,3.f,0.1f,0.4f,0.5f,.30f,.6f,.22f,0.f,.55f,.45f,.03f,0.f,0.f,.60f,0.4f,0.06f,3.f,0.f,0.02f,0.18f,1.f,3.f,.8f,0.1f,.12f,.35f,2.6f,0.f,1.5f},.25f,.45f,.35f,.45f,.5f,0u,{0xe2e9ffu,0xffebcau,0xd6ffdeu,0xe1e0f7u,0xd5f0f6u,0xffd6e9u},0u,{0xc7ecffu,0xfff4ccu,0xd1ffeeu,0xe3e0ffu,0,0},0u,0.f,.40f};
    static const GgTheme aurora={{{.03f,.05f,.09f},{.75f,.90f,1.f},.03f,6.f,.10f,0.6f,1.f,.50f,.6f,0.f,0.05f,0.55f,0.65f,.04f,0.125f,0.f,0.6f,0.7f,0.06f,3.f,0.f,0.02f,0.18f,1.2f,3.f,1.f,0.1625f,.12f,.30f,3.f,6.5f,3.625f},.12f,.40f,.25f,.40f,0.f,0x235c81u,{0x16538cu,0x53583cu,0x0c6260u,0x513c82u,0x01585bu,0x643b51u},0x1f8c64u,{0x165384u,0x767546u,0x0f9b81u,0,0,0},0x052b49u,.50f,0.f};
    static const GgTheme amoled={{{0.f,0.f,0.f},{.50f,.50f,.50f},.02f,6.f,.10f,0.6f,1.f,.50f,.6f,0.f,0.05f,0.55f,0.65f,.02f,0.125f,0.f,0.6f,0.7f,0.06f,3.f,0.f,0.02f,0.18f,1.2f,3.f,1.f,0.1625f,.12f,.30f,3.f,6.5f,3.625f},.30f,.60f,.30f,.50f,0.f,0u,{0x0c111du,0x1e1912u,0x0c1c17u,0x1b1128u,0x082121u,0x251217u},0u,{0,0x423b2du,0x0a3a38u,0,0,0},0u,0.f,0.f};
    static const GgTheme light={{{.74f,.76f,.82f},{1.f,1.f,1.f},.03f,3.f,0.1f,0.4f,0.5f,.30f,.6f,.22f,0.f,.15f,.60f,.03f,0.f,0.f,.60f,0.5f,0.06f,3.f,0.f,0.02f,0.18f,1.f,3.f,.8f,0.2f,.12f,.35f,2.6f,0.f,1.5f},.25f,.55f,.35f,.40f,.3f,0u,{0,0,0,0,0,0},0u,{0,0,0,0,0,0},0u,0.f,0.f};
    static const GgTheme dark={{{.03f,.04f,.06f},{.70f,.80f,.90f},.03f,6.f,.10f,0.6f,1.f,.50f,.6f,0.f,0.05f,0.55f,0.65f,.04f,0.125f,0.f,0.6f,0.7f,0.06f,3.f,0.f,0.02f,0.18f,1.2f,3.f,1.f,0.1625f,.12f,.30f,3.f,6.5f,3.625f},.15f,.55f,.25f,.45f,0.f,0u,{0,0,0,0,0,0},0u,{0,0,0,0,0,0},0u,0.f,0.f};
    /* A theme of no named material: the neutral light or dark glass in its own colours; on a black ground AMOLED's
       optics (its dim room, its thin light) with the theme's own tile colours. */
    if(!strcmp(code,"daylight"))return &daylight;
    if(!strcmp(code,"aurora"))return &aurora;
    if(!strcmp(code,"amoled"))return &amoled;
    if(bright)return &light;
    if(black){
        static GgTheme neutral_black;
        if(!neutral_black.look.glint){
            neutral_black=dark;
            neutral_black.look=amoled.look;
            neutral_black.root_body=amoled.root_body;
            neutral_black.button_body=amoled.button_body;
            neutral_black.plain_body=amoled.plain_body;
            neutral_black.card_body=amoled.card_body;
        }
        return &neutral_black;
    }
    return &dark;
}

#endif

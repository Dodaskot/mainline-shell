/* SPDX-License-Identifier: MIT */
#ifndef MAINLINE_CHROME_I18N_H
#define MAINLINE_CHROME_I18N_H

/* A few labels have a different meaning on the desktop, e.g. an audio volume
 * and a storage volume. Look up the contextual label before the shared one. */
static const char *chrome_tr(const char *text){
    if(!ui_language||ui_raw||!*text)return text;
    char key[128];
    if(g_snprintf(key,sizeof(key),"Desktop chrome: %s",text)<(int)sizeof(key)){
        const char *translation=tr(key);
        if(translation!=key)return translation;
    }
    return tr(text);
}
#endif

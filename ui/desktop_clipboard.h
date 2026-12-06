/* SPDX-License-Identifier: MIT
 * Text transfers with other Wayland clients. Native paste reads the
 * focused Wayland selection without blocking the renderer.
 */
#ifndef MAINLINE_DESKTOP_CLIPBOARD_H
#define MAINLINE_DESKTOP_CLIPBOARD_H
enum ClipboardField {
    CLIPBOARD_DOCUMENT, CLIPBOARD_ADDRESS, CLIPBOARD_FILE_PATH, CLIPBOARD_SETTINGS_SEARCH,
    CLIPBOARD_APP_SEARCH, CLIPBOARD_DOCUMENT_SEARCH
};

static struct {
    pid_t pid;
    int fd;
    bool paste, receiving, abandoned;
    uint64_t deadline;
    size_t cursor, start, end;
    unsigned browser_token, browser_revision;
    pid_t browser_process;
    enum ClipboardField field;
    enum Screen screen;
    int prompt;
    char original[TEXT_LIMIT+1];
    char received[TEXT_LIMIT+1];
    size_t received_length;
} clipboard = {.fd=-1};

static unsigned clipboard_browser_sequence;

static bool clipboard_utf8(const char *text, size_t length) {
    if (memchr(text, 0, length)) return false;
    const char *end = text + length;
    while (text < end) {
        const char *start = text;
        uint32_t cp = utf8_next(&text);
        if (cp == 0xfffd && (text-start != 3 || memcmp(start,"\xef\xbf\xbd",3))) return false;
    }
    return true;
}

static void clipboard_reset(void) {
    if (clipboard.fd >= 0) close(clipboard.fd);
    clipboard.fd = -1;
    clipboard.pid = 0;
    clipboard.receiving = false;
    clipboard.received_length = 0;
    clipboard.browser_token = 0;
    clipboard.field = CLIPBOARD_DOCUMENT;
    clipboard.original[0] = 0;
    clipboard.abandoned = false;
}

static void clipboard_start(App *a, bool paste) {
    if (clipboard.fd>=0) {toast(a,"Clipboard transfer in progress"); return;}
    if (a->screen != FILE_EDIT && (paste || a->screen != FILE_TEXT)) return;
    if (paste && a->fs_truncated) return;
    if (!paste && shell_wl_copy_selection(a)) return;
    int fd;
    mobile_text_range(a,&clipboard.start,&clipboard.end);
    if (paste && shell_wl_receive_text(&fd)) {
        if (fd<0) {toast(a,"Clipboard text unavailable"); return;}
        clipboard.fd=fd;
        clipboard.receiving=clipboard.paste=true;
        clipboard.deadline=milliseconds()+5000;
        clipboard.cursor=a->fs_cursor;
        copy(clipboard.original,sizeof(clipboard.original),a->fs_text);
        return;
    }
    /* The renderer owns its clipboard (wl_data_device); no helper programs. */
    if (paste) toast(a,"Clipboard unavailable");
}

static char *clipboard_field_text(App *a,enum ClipboardField field,size_t *capacity,size_t *start,size_t *end){
    char *text;
    switch(field){
    case CLIPBOARD_ADDRESS:
        if(!desktop_browser_editing(a))return NULL;
        text=a->web_entry;*capacity=sizeof(a->web_entry);
        *start=MIN(desktop_browser_anchor,desktop_browser_caret);
        *end=MAX(desktop_browser_anchor,desktop_browser_caret);
        return text;
    case CLIPBOARD_FILE_PATH:
        if(!desktop_file_fixed_dialog(a)||a->screen!=FILE_PROMPT)return NULL;
        text=a->fs_prompt;*capacity=sizeof(a->fs_prompt);
        *start=*end=MIN(a->prompt_cursor,strlen(text));
        return text;
    case CLIPBOARD_SETTINGS_SEARCH:
        if(!desktop_settings_fixed(a))return NULL;
        text=desktop_settings.query;*capacity=sizeof(desktop_settings.query);break;
    case CLIPBOARD_APP_SEARCH:
        if(!desktop_apps_visible(a))return NULL;
        text=desktop_state.query;*capacity=sizeof(desktop_state.query);break;
    case CLIPBOARD_DOCUMENT_SEARCH:
        if(!text_document_fixed(a)||!mobile_text.finding)return NULL;
        text=mobile_text.query;*capacity=sizeof(mobile_text.query);
        *start=*end=mobile_text_query_caret();
        return text;
    default:return NULL;
    }
    *start=*end=strlen(text);
    return text;
}

static void clipboard_start_field(App *a,enum ClipboardField field,bool paste){
    if(field==CLIPBOARD_DOCUMENT){clipboard_start(a,paste);return;}
    size_t capacity,start,end;
    char *text=clipboard_field_text(a,field,&capacity,&start,&end);
    if(!text)return;
    if(!paste){
        if(start==end){start=0;end=strlen(text);}
        if(end>start&&shell_wl_offer_text(a,text+start,end-start))toast(a,"Text copied");
        return;
    }
    if(clipboard.fd>=0){toast(a,"Clipboard transfer in progress");return;}
    int fd=-1;
    if(!shell_wl_receive_text(&fd)||fd<0){toast(a,"Clipboard text unavailable");return;}
    clipboard.fd=fd;
    clipboard.receiving=clipboard.paste=true;
    clipboard.deadline=milliseconds()+5000;
    clipboard.field=field;clipboard.screen=a->screen;clipboard.prompt=a->fs_prompt_kind;
    clipboard.start=start;clipboard.end=end;
    copy(clipboard.original,sizeof(clipboard.original),text);
}

static void clipboard_cancel_browser(void) {
    if (clipboard.browser_token) clipboard_reset();
}

static void clipboard_start_browser(App *a) {
    if (clipboard.fd>=0||!shell_wl_browser_can_paste(a)) return;
    int fd;
    if (!shell_wl_receive_text(&fd)||fd<0) return;
    if (!++clipboard_browser_sequence) ++clipboard_browser_sequence;
    /* Bind the request to the current Web field before the source answers. */
    char command[24];
    snprintf(command,sizeof(command),"p%u",clipboard_browser_sequence);
    if (!web_send(a,command)) {close(fd); return;}
    clipboard.fd=fd;
    clipboard.receiving=clipboard.paste=true;
    clipboard.deadline=milliseconds()+5000;
    clipboard.browser_token=clipboard_browser_sequence;
    clipboard.browser_revision=a->web_tab_request;
    clipboard.browser_process=a->web_pid;
}

static bool clipboard_paste_target(App *a) {
    if (clipboard.browser_token) {
        return shell_wl_browser_can_paste(a)&&clipboard.browser_process==a->web_pid&&
            clipboard.browser_revision==a->web_tab_request;
    }
    if(clipboard.field!=CLIPBOARD_DOCUMENT){
        size_t capacity,start,end;
        const char *text=clipboard_field_text(a,clipboard.field,&capacity,&start,&end);
        return text&&a->screen==clipboard.screen&&a->fs_prompt_kind==clipboard.prompt&&
            start==clipboard.start&&end==clipboard.end&&!strcmp(text,clipboard.original);
    }
    size_t start,end;
    mobile_text_range(a,&start,&end);
    return start==clipboard.start&&end==clipboard.end&& !clipboard.abandoned && a->screen==FILE_EDIT && !a->fs_truncated &&
        a->fs_cursor==clipboard.cursor && !strcmp(a->fs_text,clipboard.original);
}

static void clipboard_insert(App *a, const char *text, size_t length) {
    if (!clipboard_paste_target(a)) return;
    if (clipboard.browser_token) {
        if (length&&!clipboard_utf8(text,length)) toast(a,"Clipboard text is not UTF-8");
        else if (length) {
            char packet[TEXT_LIMIT+24];
            int prefix=snprintf(packet,sizeof(packet),"P%u ",clipboard.browser_token);
            memcpy(packet+prefix,text,length);
            packet[prefix+length]=0;
            web_send(a,packet);
        }
        return;
    }
    if(clipboard.field!=CLIPBOARD_DOCUMENT){
        size_t capacity,start,end;
        char *target=clipboard_field_text(a,clipboard.field,&capacity,&start,&end);
        if(!target||!length)return;
        if(!clipboard_utf8(text,length)||memchr(text,'\n',length)||memchr(text,'\r',length)||
           length>=capacity-(strlen(target)-end+start)){
            toast(a,"Clipboard text unavailable");return;
        }
        if(clipboard.field==CLIPBOARD_ADDRESS)desktop_browser_replace_address(a,text,length);
        else{
            memmove(target+start+length,target+end,strlen(target+end)+1);
            memcpy(target+start,text,length);
            if(clipboard.field==CLIPBOARD_FILE_PATH){a->prompt_cursor=start+length;a->prompt_caret_follow=true;}
            if(clipboard.field==CLIPBOARD_SETTINGS_SEARCH)desktop_settings_changed(a);
            if(clipboard.field==CLIPBOARD_APP_SEARCH)desktop_request_catalog(a,120);
            if(clipboard.field==CLIPBOARD_DOCUMENT_SEARCH)mobile_text_query_set_caret(a,start+length);
            a->dirty=true;
        }
        return;
    }
    if (length>TEXT_LIMIT-a->fs_length+clipboard.end-clipboard.start) toast(a,"Clipboard text exceeds editor limit");
    else if (!clipboard_utf8(text,length)) toast(a,"Clipboard text is not UTF-8");
    else if (length) {
        (void)mobile_text_delete_selection(a);
        size_t at=a->fs_cursor;
        memmove(a->fs_text+at+length,a->fs_text+at,a->fs_length-at+1);
        memcpy(a->fs_text+at,text,length);
        a->fs_cursor+=length; a->fs_length+=length;
        a->fs_dirty=a->fs_caret_follow=a->dirty=true;
    }
}

static void clipboard_read(App *a) {
    if (!clipboard_paste_target(a)) {
        clipboard_reset();
        return;
    }
    if (milliseconds()>=clipboard.deadline) toast(a,"Clipboard text unavailable");
    else {
        size_t length=clipboard.received_length;
        ssize_t used=read(clipboard.fd,clipboard.received+length,sizeof(clipboard.received)-length);
        if (used>0) {
            clipboard.received_length+=(size_t)used;
            size_t limit=clipboard.browser_token||clipboard.field!=CLIPBOARD_DOCUMENT?
                TEXT_LIMIT:TEXT_LIMIT-a->fs_length+clipboard.end-clipboard.start;
            if (clipboard.received_length<=limit) return;
            toast(a,clipboard.browser_token?"Clipboard text unavailable":"Clipboard text exceeds editor limit");
        } else if (used==0) {
            clipboard.received[length]=0;
            clipboard_insert(a,clipboard.received,length);
        } else if (errno==EAGAIN||errno==EINTR) return;
        else toast(a,"Clipboard text unavailable");
    }
    clipboard_reset();
}

static void clipboard_tick(App *a) {
    if (clipboard.receiving) {clipboard_read(a); return;}
    if (!clipboard.pid) return;
    int status=0;
    pid_t ended=waitpid(clipboard.pid,&status,WNOHANG);
    if (!ended) {
        if (milliseconds()>clipboard.deadline) (void)kill(clipboard.pid,SIGKILL);
        return;
    }
    if (ended<0 && errno==EINTR) return;
    if (ended<0 || !WIFEXITED(status) || WEXITSTATUS(status)) {
        toast(a,"Clipboard text unavailable");
    } else if (!clipboard.paste) {
        toast(a,"Text copied");
    } else if (clipboard_paste_target(a)) {
        char text[TEXT_LIMIT+2];
        ssize_t used=pread(clipboard.fd,text,sizeof(text)-1,0);
        if (used<0) toast(a,"Clipboard text unavailable");
        else {
            text[used]=0;
            clipboard_insert(a,text,(size_t)used);
        }
    }
    clipboard_reset();
}

static void clipboard_leave_editor(void) {
    if (clipboard.receiving) clipboard_reset();
    else if (clipboard.pid && clipboard.paste) clipboard.abandoned=true;
}
static void clipboard_stop(void) {desktop_stop_child(clipboard.pid); clipboard_reset();}
#endif

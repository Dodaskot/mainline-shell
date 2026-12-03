/* SPDX-License-Identifier: MIT
 * Text transfers with other Wayland clients. Native paste reads the
 * focused Wayland selection without blocking the renderer.
 */
#ifndef MAINLINE_DESKTOP_CLIPBOARD_H
#define MAINLINE_DESKTOP_CLIPBOARD_H
static struct {
    pid_t pid;
    int fd;
    bool paste, receiving, abandoned;
    uint64_t deadline;
    size_t cursor, start, end;
    unsigned browser_token, browser_revision;
    pid_t browser_process;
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
    fd = memfd_create("mainline-clipboard", MFD_CLOEXEC);
    if (fd < 0) {toast(a,"Clipboard unavailable"); return;}
    size_t start=clipboard.start,end=clipboard.end;
    if(start==end){start=0;end=a->fs_length;}
    if (!paste && (write(fd,a->fs_text+start,end-start)!=(ssize_t)(end-start) || lseek(fd,0,SEEK_SET)<0)) {
        close(fd); toast(a,"Could not copy text"); return;
    }
    pid_t child = fork();
    if (!child) {
        if (dup2(fd,paste?STDOUT_FILENO:STDIN_FILENO)<0) _exit(126);
        (void)close_range(3,~0u,0);
        if (paste) {
            struct rlimit max_size={TEXT_LIMIT+1,TEXT_LIMIT+1};
            if (setrlimit(RLIMIT_FSIZE,&max_size)<0) _exit(126);
            execlp("wl-paste","wl-paste","--no-newline","--type","text",(char*)NULL);
        } else execlp("wl-copy","wl-copy","--type","text/plain;charset=utf-8",(char*)NULL);
        _exit(127);
    }
    if (child<0) {close(fd); toast(a,"Clipboard unavailable"); return;}
    clipboard.pid=child; clipboard.fd=fd; clipboard.paste=paste;
    clipboard.deadline=milliseconds()+5000; clipboard.cursor=a->fs_cursor;
    if (paste) copy(clipboard.original,sizeof(clipboard.original),a->fs_text);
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

static bool clipboard_paste_target(const App *a) {
    if (clipboard.browser_token) {
        return shell_wl_browser_can_paste(a)&&clipboard.browser_process==a->web_pid&&
            clipboard.browser_revision==a->web_tab_request;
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
            size_t limit=clipboard.browser_token?TEXT_LIMIT:TEXT_LIMIT-a->fs_length+clipboard.end-clipboard.start;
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

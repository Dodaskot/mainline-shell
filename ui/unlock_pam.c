/* SPDX-License-Identifier: MIT */
/* Authenticate the real uid through PAM; only a private inherited fd carries
 * conversation messages. No password is accepted through argv, environment
 * or stdin; this program has no privileges and never controls Wayland. */
#define _GNU_SOURCE
#include <security/pam_appl.h>
#include <sys/socket.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/types.h>
#include <pwd.h>
#include <unistd.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>

#define AUTH_FD 3
#define AUTH_MAX 1024
#ifndef MAINLINE_PAM_SERVICE
#define MAINLINE_PAM_SERVICE "mainline-shell"
#endif
static bool send_message(char type,const char *message){
    char packet[AUTH_MAX+1];
    size_t n=message?strnlen(message,AUTH_MAX-1):0;
    packet[0]=type;
    if(n)memcpy(packet+1,message,n);
    ssize_t sent;
    do sent=send(AUTH_FD,packet,n+1,MSG_NOSIGNAL);while(sent<0&&errno==EINTR);
    return sent==(ssize_t)(n+1);
}
static void free_replies(struct pam_response *replies,int count){
    for(int i=0;i<count;i++)if(replies[i].resp){
        explicit_bzero(replies[i].resp,strlen(replies[i].resp));
        free(replies[i].resp);
    }
    free(replies);
}
static int conversation(int count,const struct pam_message **messages,struct pam_response **out,void *data){
    (void)data;
    if(count<=0||count>32||!messages||!out)return PAM_CONV_ERR;
    struct pam_response *replies=calloc((size_t)count,sizeof(*replies));
    if(!replies)return PAM_BUF_ERR;
    for(int i=0;i<count;i++){
        const struct pam_message *m=messages[i];
        if(!m)goto fail;
        char type;
        switch(m->msg_style){
        case PAM_PROMPT_ECHO_OFF:type='P';break;
        case PAM_PROMPT_ECHO_ON:type='Q';break;
        case PAM_ERROR_MSG:type='E';break;
        case PAM_TEXT_INFO:type='I';break;
        default:goto fail;
        }
        if(!send_message(type,m->msg))goto fail;
        if(type=='P'||type=='Q'){
            char packet[AUTH_MAX+1]={0};
            ssize_t n;
            do n=recv(AUTH_FD,packet,sizeof(packet),MSG_TRUNC);while(n<0&&errno==EINTR);
            if(n<1||n>AUTH_MAX||packet[0]!='R'||memchr(packet+1,0,(size_t)n-1)){
                explicit_bzero(packet,sizeof(packet));goto fail;
            }
            replies[i].resp=strndup(packet+1,(size_t)n-1);
            explicit_bzero(packet,sizeof(packet));
            if(!replies[i].resp)goto fail;
        }
    }
    *out=replies;
    return PAM_SUCCESS;
fail:
    free_replies(replies,count);
    return PAM_CONV_ERR;
}
int main(int argc,char **argv){
    (void)argv;
    if(argc!=1||getuid()==0||getuid()!=geteuid())return 2;
    struct rlimit zero={0,0};
    if(setrlimit(RLIMIT_CORE,&zero)||prctl(PR_SET_DUMPABLE,0,0,0,0))return 2;
    int type=0;socklen_t length=sizeof(type);
    if(getsockopt(AUTH_FD,SOL_SOCKET,SO_TYPE,&type,&length)||type!=SOCK_SEQPACKET)return 2;
    struct passwd *pw=getpwuid(getuid());
    if(!pw||!pw->pw_name||!*pw->pw_name)return 2;
    char *username=strdup(pw->pw_name);
    if(!username)return 2;
    struct pam_conv conv={conversation,NULL};
    pam_handle_t *pam=NULL;
#ifdef MAINLINE_PAM_TEST_CONFDIR
    int rc=pam_start_confdir(MAINLINE_PAM_SERVICE,username,&conv,MAINLINE_PAM_TEST_CONFDIR,&pam);
#else
    int rc=pam_start(MAINLINE_PAM_SERVICE,username,&conv,&pam);
#endif
    if(rc==PAM_SUCCESS)rc=pam_authenticate(pam,0);
    if(rc==PAM_SUCCESS)rc=pam_acct_mgmt(pam,0);
    if(pam){
        const void *authenticated=NULL;
        if(rc==PAM_SUCCESS&&(pam_get_item(pam,PAM_USER,&authenticated)!=PAM_SUCCESS||
            !authenticated||strcmp(authenticated,username)))rc=PAM_AUTH_ERR;
        int ended=pam_end(pam,rc);
        if(ended!=PAM_SUCCESS)rc=ended;
    }
    free(username);
    if(!send_message(rc==PAM_SUCCESS?'S':'F',NULL))return 2;
    return rc==PAM_SUCCESS?0:1;
}

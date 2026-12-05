/* SPDX-License-Identifier: MIT */
/* Native agent for the logind session. Polkit owns the authorization decision;
 * the renderer only presents a trusted PolkitAgentSession conversation. */
#ifndef MAINLINE_POLKIT_AGENT_H
#define MAINLINE_POLKIT_AGENT_H
#define POLKIT_AGENT_I_KNOW_API_IS_SUBJECT_TO_CHANGE
#include <polkitagent/polkitagent.h>

typedef struct { PolkitAgentListener parent; } MainlineAgent;
typedef struct { PolkitAgentListenerClass parent; } MainlineAgentClass;
G_DEFINE_TYPE(MainlineAgent,mainline_agent,POLKIT_AGENT_TYPE_LISTENER)

static struct {
    MainlineAgent *listener;
    gpointer registration;
    GTask *task;
    PolkitAgentSession *session;
    GPtrArray *identities;
    guint selected;
    char *cookie;
    ShellWlSurface *surface;
    bool complete,gained,cancel;
} pk;

static void pk_text(char *dst,size_t cap,const char *src){
    char *valid=g_utf8_make_valid(src?src:"",-1);
    copy(dst,cap,valid);g_free(valid);
}
static void pk_identity(void){
    if(!pk.identities||pk.selected>=pk.identities->len)return;
    PolkitIdentity *identity=g_ptr_array_index(pk.identities,pk.selected);
    char *label=polkit_identity_to_string(identity);
    pk_text(lock_agent_identity,sizeof(lock_agent_identity),label);g_free(label);
    lock_damage_all();
}
static void pk_next(void){
    if(!lock_agent_select||!pk.identities||!pk.identities->len)return;
    pk.selected=(pk.selected+1)%pk.identities->len;pk_identity();
}
static void pk_request(PolkitAgentSession *session,const gchar *request,gboolean echo,gpointer data){
    (void)data;if(session!=pk.session||pk.complete||pk.cancel)return;
    lock_clear();sl.echo=echo;sl.prompt=true;pk_text(sl.message,sizeof(sl.message),request);lock_damage_all();
}
static void pk_message(PolkitAgentSession *session,const gchar *message,gpointer data){
    (void)data;if(session!=pk.session||pk.complete||pk.cancel)return;
    pk_text(sl.notice,sizeof(sl.notice),message);sl.notice_error=false;lock_damage_all();
}
static void pk_error(PolkitAgentSession *session,const gchar *message,gpointer data){
    pk_message(session,message,data);sl.notice_error=true;
}
static void pk_completed(PolkitAgentSession *session,gboolean gained,gpointer data){
    (void)data;if(session!=pk.session)return;
    pk.complete=true;pk.gained=gained;sl.prompt=false;lock_clear();
}
static void pk_begin(void){
    if(!pk.task||pk.session||!pk.identities||pk.selected>=pk.identities->len)return;
    lock_agent_select=false;sl.prompt=false;lock_clear();
    pk_text(sl.message,sizeof(sl.message),"Waiting for authentication");
    pk.session=polkit_agent_session_new(g_ptr_array_index(pk.identities,pk.selected),pk.cookie);
    if(!pk.session){pk.complete=true;return;}
    g_signal_connect(pk.session,"request",G_CALLBACK(pk_request),NULL);
    g_signal_connect(pk.session,"show-info",G_CALLBACK(pk_message),NULL);
    g_signal_connect(pk.session,"show-error",G_CALLBACK(pk_error),NULL);
    g_signal_connect(pk.session,"completed",G_CALLBACK(pk_completed),NULL);
    polkit_agent_session_initiate(pk.session);lock_damage_all();
}
static void pk_submit(void){
    if(pk.cancel||pk.complete)return;
    if(lock_agent_select){pk_begin();return;}
    if(!pk.session||!sl.prompt)return;
    sl.prompt=false;sl.notice[0]=0;
    polkit_agent_session_response(pk.session,sl.secret);
    lock_clear();lock_damage_all();
}
static void pk_cancel(void){pk.cancel=true;sl.prompt=false;lock_clear();}
static void pk_closed(ShellWlSurface *s,App *a){(void)a;if(pk.surface==s)pk.surface=NULL;pk_cancel();}
static const ShellWlSurfaceOps pk_ops={.render=lock_render,.finish=lock_finish,.action=lock_action,.key=lock_key,.closed=pk_closed};
static void pk_finish(bool success){
    if(pk.session){
        g_signal_handlers_disconnect_by_func(pk.session,G_CALLBACK(pk_completed),NULL);
        g_signal_handlers_disconnect_by_func(pk.session,G_CALLBACK(pk_request),NULL);
        g_signal_handlers_disconnect_by_func(pk.session,G_CALLBACK(pk_message),NULL);
        g_signal_handlers_disconnect_by_func(pk.session,G_CALLBACK(pk_error),NULL);
        if(!pk.complete)polkit_agent_session_cancel(pk.session);
        g_clear_object(&pk.session);
    }
    if(pk.surface){shell_wl_surface_destroy(pk.surface);pk.surface=NULL;}
    lock_clear();sl.prompt=sl.echo=false;sl.notice[0]=sl.message[0]=0;
    lock_agent_identity[0]=lock_agent_message[0]=0;
    lock_agent_select=false;
    g_clear_pointer(&pk.identities,g_ptr_array_unref);
    if(pk.cookie){explicit_bzero(pk.cookie,strlen(pk.cookie));g_clear_pointer(&pk.cookie,g_free);}
    GTask *task=g_steal_pointer(&pk.task);
    pk.complete=pk.gained=pk.cancel=false;
    if(task){
        if(success)g_task_return_boolean(task,TRUE);
        else g_task_return_new_error(task,G_IO_ERROR,G_IO_ERROR_CANCELLED,"Authentication cancelled or not granted");
        g_object_unref(task);
    }
}
static void pk_initiate(PolkitAgentListener *listener,const gchar *action_id,const gchar *message,
    const gchar *icon_name,PolkitDetails *details,const gchar *cookie,GList *identities,
    GCancellable *cancellable,GAsyncReadyCallback callback,gpointer data){
    (void)action_id;(void)icon_name;(void)details;
    GTask *task=g_task_new(listener,cancellable,callback,data);
    if(pk.task||!cookie||!identities){
        g_task_return_new_error(task,G_IO_ERROR,G_IO_ERROR_BUSY,"Authentication agent unavailable");
        g_object_unref(task);return;
    }
    pk.task=task;pk.cookie=g_strdup(cookie);
    pk.identities=g_ptr_array_new_with_free_func(g_object_unref);pk.selected=0;
    for(GList *node=identities;node;node=node->next){
        if(!POLKIT_IS_UNIX_USER(node->data))continue;
        if(polkit_unix_user_get_uid(POLKIT_UNIX_USER(node->data))==(gint)getuid())pk.selected=pk.identities->len;
        g_ptr_array_add(pk.identities,g_object_ref(node->data));
    }
    if(!pk.identities->len){pk_finish(false);return;}
    pk_text(lock_agent_message,sizeof(lock_agent_message),message);
    sl.opened=true;sl.keyboard=true;
    pk_identity();lock_agent_select=pk.identities->len>1;
    ShellWlSurfaceSpec spec={.role=SHELL_WL_LAYER,.name="mainline-polkit",.title="Authentication required",
        .layer=SHELL_WL_LAYER_OVERLAY,.anchor=15,.keyboard=SHELL_WL_KEYBOARD_EXCLUSIVE,
        .exclusive_zone=-1,.opaque=true,.accessible_window=true,.ops=&pk_ops};
    pk.surface=shell_wl_surface_create(&spec);
    if(!pk.surface){pk_finish(false);return;}
    if(!lock_agent_select)pk_begin();
}
static gboolean pk_initiate_finish(PolkitAgentListener *listener,GAsyncResult *result,GError **error){
    if(!g_task_is_valid(result,listener))return FALSE;
    return g_task_propagate_boolean(G_TASK(result),error);
}
static void mainline_agent_class_init(MainlineAgentClass *klass){
    PolkitAgentListenerClass *listener=POLKIT_AGENT_LISTENER_CLASS(klass);
    listener->initiate_authentication=pk_initiate;
    listener->initiate_authentication_finish=pk_initiate_finish;
}
static void mainline_agent_init(MainlineAgent *agent){(void)agent;}
static bool pk_start(App *a,const char *argument){
    (void)a;(void)argument;
    struct rlimit zero={0,0};
    if(setrlimit(RLIMIT_CORE,&zero)||prctl(PR_SET_DUMPABLE,0,0,0,0))return false;
    lock_agent_mode=true;lock_agent_submit=pk_submit;lock_agent_cancel=pk_cancel;lock_agent_next=pk_next;
    GError *error=NULL;
    PolkitSubject *subject=polkit_unix_session_new_for_process_sync(getpid(),NULL,&error);
    if(subject){
        pk.listener=g_object_new(mainline_agent_get_type(),NULL);
        pk.registration=polkit_agent_listener_register(POLKIT_AGENT_LISTENER(pk.listener),
            POLKIT_AGENT_REGISTER_FLAGS_NONE,subject,"/org/dodaskot/MainlineShell/AuthenticationAgent",NULL,&error);
        g_object_unref(subject);
    }
    if(!pk.registration){
        fprintf(stderr,"mainline-shell: polkit session registration failed: %s\n",error?error->message:"unavailable");
        g_clear_error(&error);g_clear_object(&pk.listener);return false;
    }
    g_clear_error(&error);return true;
}
static void pk_tick(App *a){
    (void)a;
    if(!pk.task)return;
    GCancellable *cancel=g_task_get_cancellable(pk.task);
    if(pk.cancel||(cancel&&g_cancellable_is_cancelled(cancel)))pk_finish(false);
    else if(pk.complete)pk_finish(pk.gained);
}
static void pk_stop(App *a){
    (void)a;if(pk.task)pk_finish(false);
    if(pk.registration){polkit_agent_listener_unregister(pk.registration);pk.registration=NULL;}
    g_clear_object(&pk.listener);
}
static const ShellWlMode polkit_mode={"--polkit",NULL,"native polkit session authentication agent",pk_start,pk_tick,pk_stop,"Mainline authorization",0};
#endif

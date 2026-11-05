#define _GNU_SOURCE
#include "abi.h"
#include <dlfcn.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* Only the fingerprinted SystemSettings process opts in. Clear environment
 * immediately so later vendor child execs do not inherit the preload. */
static int enabled, appended, adding;
static void *root_container, *permanent_label;
static void *action_table[28];
static void *symbol(const char *name) { return dlsym(RTLD_NEXT, name); }
static void *required(const char *name) {
    void *p = symbol(name);
    if (!p) _exit(127); /* A pass-through dependency must exist. */
    return p;
}
__attribute__((constructor)) static void initialize(void) {
    const char *flag = getenv("BS_SETTINGS_HOOK");
    char path[512]; ssize_t n = readlink("/proc/self/exe", path, sizeof(path)-1);
    if (flag && !strcmp(flag,"1") && getuid()==0 && n>0) {
        path[n]=0; const char *base=strrchr(path,'/');
        enabled=base && !strcmp(base+1,"SystemSettings.vendor");
    }
    unsetenv("BS_SETTINGS_HOOK");
    unsetenv("LD_PRELOAD");
}
static int activate(void *prompt) {
    (void)prompt;
    if (!enabled || !root_container || !appended) return 0;
    void *(*get_app)(void*)=symbol(GET_APP);
    void **(*get_proxy)(void*)=symbol(GET_PROXY);
    void (*launch)(void*,const int*,const struct native_string*,int,int)=symbol(LAUNCH);
    if (!get_app || !get_proxy || !launch) return 0;
    void *app=get_app(root_container);
    void **proxy=app ? get_proxy(app) : NULL;
    if (!proxy || !*proxy) return 0;
    const int id=32;
    const char argument[]="braillescale:file-sharing";
    struct native_string text={argument,sizeof(argument)-1,{0}};
    launch(*proxy,&id,&text,1,0);
    return 1;
}
static void append(void *container) {
    if (!enabled || adding || appended || container!=root_container) return;
    void *(*allocate)(size_t)=symbol("_Znwj");
    void (*label_ctor)(void*,const struct native_string*)=symbol(LABEL_CTOR);
    void (*action_ctor)(void*,struct native_shared*,void*)=symbol(ACTION_CTOR);
    void (*add)(void*,void*)=symbol(ADD_RAW);
    void *dtor=symbol(PROMPT_DTOR), *delete_action=symbol(PROMPT_DELETE);
    void **native_table=symbol("_ZTV11BasicAction");
    if (!allocate || !label_ctor || !action_ctor || !add || !dtor || !delete_action || !native_table) return;
    adding=1;
    if (!permanent_label) {
        const char text[]="File sharing";
        struct native_string label_text={text,sizeof(text)-1,{0}};
        permanent_label=allocate(sizeof(void*)+sizeof(struct native_string));
        label_ctor(permanent_label,&label_text);
    }
    /* BasicAction is abstract: its destructor slots are null. Supply native
     * Prompt destructor/deleting destructor and this action's activation.
     * Leave all braille/key/focus/navigation methods exactly native. */
    memcpy(action_table,native_table,sizeof action_table);
    action_table[3]=dtor;
    action_table[4]=delete_action;
    action_table[26]=(void*)activate;
    void *action=allocate(112);
    struct native_shared label={permanent_label,NULL};
    action_ctor(action,&label,container);
    *(void***)action=action_table+2;
    add(container,action); /* Native shared ownership and virtual destruction. */
    appended=1; adding=0;
    (void)bs_settings_ready(1);
}
typedef void *(*ctor_fn)(void*,const struct native_string*,void*,void*,struct native_shared*);
static void *construct(const char *name,void *self,const struct native_string *title,void *app,void *parent,struct native_shared *label) {
    ((ctor_fn)required(name))(self,title,app,parent,label);
    static const char root_name[]="Setting container";
    if (enabled && !parent && title && title->size==sizeof(root_name)-1 && !memcmp(title->data,root_name,sizeof(root_name)-1)) {
        root_container=self; appended=0;
        (void)bs_settings_ready(0);
    }
    return self; /* ARM C++ constructors return their this pointer. */
}
void *ctor1(void*,const struct native_string*,void*,void*,struct native_shared*) __asm__(CTOR1);
void *ctor1(void*a,const struct native_string*b,void*c,void*d,struct native_shared*e) {return construct(CTOR1,a,b,c,d,e);}
void *ctor2(void*,const struct native_string*,void*,void*,struct native_shared*) __asm__(CTOR2);
void *ctor2(void*a,const struct native_string*b,void*c,void*d,struct native_shared*e) {return construct(CTOR2,a,b,c,d,e);}
void add_raw(void*,void*) __asm__(ADD_RAW);
void add_raw(void*a,void*b) {((void(*)(void*,void*))required(ADD_RAW))(a,b);append(a);}
void add_shared(void*,struct native_shared*) __asm__(ADD_SHARED);
void add_shared(void*a,struct native_shared*b) {((void(*)(void*,struct native_shared*))required(ADD_SHARED))(a,b);append(a);}
void add_index(void*,struct native_shared*,int) __asm__(ADD_INDEX);
void add_index(void*a,struct native_shared*b,int i) {((void(*)(void*,struct native_shared*,int))required(ADD_INDEX))(a,b,i);append(a);}
static void invalidate(void *container,int destroyed) {
    if (container==root_container) {
        appended=0; (void)bs_settings_ready(0);
        if (destroyed) root_container=NULL;
    }
}
void clear(void*) __asm__(CLEAR);
void clear(void*a) {invalidate(a,0);((void(*)(void*))required(CLEAR))(a);}
void *dtor1(void*) __asm__(DTOR1);
void *dtor1(void*a) {invalidate(a,1);return ((void*(*)(void*))required(DTOR1))(a);}
void *dtor2(void*) __asm__(DTOR2);
void *dtor2(void*a) {invalidate(a,1);return ((void*(*)(void*))required(DTOR2))(a);}

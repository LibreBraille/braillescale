#include "abi.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>
int counts[4], launched;
void *last_action;
void *table[28] __asm__("_ZTV11BasicAction");
void constructor(void*,const struct native_string*,void*,void*,struct native_shared*) __asm__(CTOR1);
void constructor(void*a,const struct native_string*b,void*c,void*d,struct native_shared*e) {(void)a;(void)b;(void)c;(void)d;(void)e;counts[0]++;}
void constructor2(void*a,const struct native_string*b,void*c,void*d,struct native_shared*e) __asm__(CTOR2);
void constructor2(void*a,const struct native_string*b,void*c,void*d,struct native_shared*e) {constructor(a,b,c,d,e);}
void add(void*,void*) __asm__(ADD_RAW);
void add(void*a,void*b) {(void)a;counts[1]++;if(b)last_action=b;}
void add_shared(void*a,struct native_shared*b) __asm__(ADD_SHARED);
void add_shared(void*a,struct native_shared*b) {add(a,b->pointer);}
void add_index(void*a,struct native_shared*b,int i) __asm__(ADD_INDEX);
void add_index(void*a,struct native_shared*b,int i) {(void)i;add(a,b->pointer);}
void pd(void*) __asm__(PROMPT_DTOR);
void pd(void*a) {(void)a;}
void pdel(void*) __asm__(PROMPT_DELETE);
void pdel(void*a) {free(a);}
void clear(void*) __asm__(CLEAR);
void clear(void*a) {(void)a;counts[2]++;if(last_action){((void(*)(void*))(*(void***)last_action)[2])(last_action);last_action=0;}}
void destroy(void*) __asm__(DTOR1);
void destroy(void*a) {(void)a;counts[3]++;if(last_action){pdel(last_action);last_action=0;}}
void destroy2(void*a) __asm__(DTOR2);
void destroy2(void*a) {destroy(a);}
void label_ctor(void*,const struct native_string*) __asm__(LABEL_CTOR);
void label_ctor(void*a,const struct native_string*b) {(void)a;assert(b->size==12&&!memcmp(b->data,"File sharing",12));}
void action_ctor(void*,struct native_shared*,void*) __asm__(ACTION_CTOR);
void action_ctor(void*a,struct native_shared*b,void*c) {assert(b->pointer&&!b->control);*(void***)a=table+2;((void**)a)[1]=c;}
void *get_app(void*) __asm__(GET_APP);
void *get_app(void*a) {return a;}
void **get_proxy(void*) __asm__(GET_PROXY);
void **get_proxy(void*a) {static void *p;p=a;return &p;}
void launch(void*,const int*,const struct native_string*,int,int) __asm__(LAUNCH);
void launch(void*a,const int*b,const struct native_string*c,int d,int e) {const char arg[]="braillescale:file-sharing";assert(a&&*b==32&&c->size==sizeof(arg)-1&&!memcmp(c->data,arg,sizeof(arg)-1)&&d==1&&!e);launched++;}
void *native_new(size_t n) __asm__("_Znwj");
void *native_new(size_t n) {return calloc(1,n);}

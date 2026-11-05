#define _GNU_SOURCE
#include "abi.h"
#include <assert.h>
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
extern void constructor(void*, const struct native_string*,void*,void*,struct native_shared*) __asm__(CTOR1);
extern void add(void*,void*) __asm__(ADD_RAW);
extern void clear(void*) __asm__(CLEAR);
extern void destroy(void*) __asm__(DTOR1);
extern int counts[4], launched;
extern void *last_action;
int main(int argc, char **argv) {
    assert(argc==2);
    int root, child, other; struct native_shared label={0};
    struct native_string name={"Setting container",17,{0}}, unrelated={"Other",5,{0}};
    constructor(&other,&unrelated,&other,0,&label); add(&other,0);
    assert(counts[1]==1 && !last_action);
    constructor(&child,&name,&child,&root,&label); add(&child,0);
    assert(counts[1]==2 && !last_action);
    constructor(&root,&name,&root,0,&label); add(&root,0);
    if (getenv("EXPECT_DISABLED")) { assert(!last_action); puts("disabled passthrough PASS"); return 0; }
    assert(last_action && counts[1]==4);
    assert(!getenv("LD_PRELOAD") && !getenv("BS_SETTINGS_HOOK"));
    struct stat st; assert(!lstat(argv[1],&st) && S_ISREG(st.st_mode) && (st.st_mode&0777)==0600 && st.st_uid==0);
    FILE *marker=fopen(argv[1],"r");long pid=0;assert(marker && fscanf(marker,"%ld",&pid)==1 && pid==getpid());fclose(marker);
    void *first=last_action; add(&root,0); assert(last_action==first && counts[1]==5);
    void **vt=*(void***)last_action;
    assert(((int(*)(void*))vt[24])(last_action)); assert(launched==1);
    clear(&root); assert(counts[2]==1 && access(argv[1],F_OK)); add(&root,0); assert(counts[1]==7 && last_action);
    destroy(&root); assert(counts[3]==1); add(&other,0); assert(counts[1]==8);
    puts("root-only append, duplicate prevention, native activation, clear/rebuild and destruction PASS");
    return 0;
}

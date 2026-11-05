#define _GNU_SOURCE
#include "abi.h"
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "../source/compat.h"
#ifndef BS_RUN_DIR
#define BS_RUN_DIR "/run/braillescale"
#endif
int bs_settings_ready(int present) {
    struct stat st;
    if (getuid()!=0) return -1;
    (void)mkdir(BS_RUN_DIR,0700);
    int dir=open(BS_RUN_DIR,O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC);
    if (dir<0) return -1;
    if (fstat(dir,&st) || st.st_uid!=0 || (st.st_mode&0777)!=0700) {close(dir);return -1;}
    char expected[32],temporary[64];
    int count=snprintf(expected,sizeof expected,"%ld\n",(long)getpid());
    if (!present) {
        int fd=openat(dir,"native-settings.pid",O_RDONLY|O_NOFOLLOW|O_CLOEXEC);
        char current[32]; ssize_t n=fd<0?-1:read(fd,current,sizeof current);
        if(fd>=0)close(fd);
        if(n==count&&!memcmp(current,expected,(size_t)count)) (void)unlinkat(dir,"native-settings.pid",0);
        close(dir); return 0;
    }
    snprintf(temporary,sizeof temporary,"native-settings.%ld.new",(long)getpid());
    int fd=openat(dir,temporary,O_WRONLY|O_CREAT|O_EXCL|O_NOFOLLOW|O_CLOEXEC,0600);
    if(fd<0){close(dir);return -1;}
    int ok=write(fd,expected,(size_t)count)==count && fsync(fd)==0;
    if(close(fd))ok=0;
    if(ok && renameat(dir,temporary,dir,"native-settings.pid")==0){close(dir);return 0;}
    (void)unlinkat(dir,temporary,0); close(dir); return -1;
}

#define _GNU_SOURCE
#include "ui.h"
#include "control.h"
#include "platform.h"
#include "input.h"
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

static BsUi ui;
static BsUiData data;
static bs_control *control;
static InputState keyboard;
static int dirty = 1, width, overflow, outstanding, sign_in_requested;
static unsigned long revision;
static volatile sig_atomic_t stopping;
typedef struct { unsigned char type,state,auxiliary,source; uint32_t value; unsigned long epoch; } Event;
static Event queue[32];
static unsigned read_at, write_at;
static void stop(int signo) { (void)signo; stopping = 1; }
static long long milliseconds(void) {
#if defined(__arm__) && !defined(__aarch64__)
    /* Explicit Linux time64 syscall ABI; the target's glibc2.26 lacks the
     * newer glibc wrapper selected by current ARM compilation headers. */
    struct { long long tv_sec, tv_nsec; } value;
    if (syscall(SYS_clock_gettime64, CLOCK_MONOTONIC, &value)) return 0;
#else
    struct timespec value;
    if (clock_gettime(CLOCK_MONOTONIC, &value)) return 0;
#endif
    return (long long)value.tv_sec * 1000 + value.tv_nsec / 1000000;
}
static void focus_changed(int active) {
    read_at = write_at = 0; input_reset(&keyboard);
    bs_ui_clear_secret(&ui);
    if (ui.screen == BS_PASSWORD_FIRST || ui.screen == BS_PASSWORD_CONFIRM) { ui.screen = BS_SETTINGS; ui.item = BI_PASSWORD; ui.notice[0] = 0; }
    dirty = 1; ++revision;
    fprintf(stderr,"braillescale %s\n",active ? "resumed" : "paused");
}
static void key_received(unsigned char type,unsigned char state,unsigned char auxiliary,uint32_t value,unsigned char source) {
    if (write_at-read_at >= 32) { read_at=write_at; overflow=1; dirty=1; ++revision; return; }
    queue[write_at++%32]=(Event){type,state,auxiliary,source,value,platform_generation()};
}
static void submit(bs_action action,int value,const char *secret) {
    if (!control || bs_control_submit(control,action,value,secret)) {
        snprintf(ui.notice,sizeof(ui.notice),errno==EBUSY ? "working; please wait" : "service unavailable; try again");
    } else { outstanding=1; snprintf(ui.notice,sizeof(ui.notice),"working..."); }
    dirty=1; ++revision;
}
static void action(BsUiAction which) {
    switch(which) {
    case BA_CONNECT: sign_in_requested=1; submit(BS_CONNECT,0,NULL); break;
    case BA_DISCONNECT: sign_in_requested=0; submit(BS_DISCONNECT,0,NULL); break;
    case BA_SHARING: submit(BS_SHARING,!data.sharing_desired,NULL); break;
    case BA_WRITES: submit(BS_READ_ONLY,data.writable,NULL); break;
    case BA_PASSWORD: submit(BS_PASSWORD,0,ui.password); bs_ui_clear_secret(&ui); break;
    case BA_EXPORT_INTERNAL: submit(BS_EXPORT_INTERNAL,0,NULL); break;
    case BA_EXPORT_USB: submit(BS_EXPORT_USB,0,NULL); break;
    case BA_EXPORT_SD: submit(BS_EXPORT_SD,0,NULL); break;
    case BA_HOME: platform_home(); break;
    default: break;
    }
}
static void character(uint32_t c,int modifiers,int number) {
    if (number && c >= 'a' && c <= 'j') c=c=='j'?'0':'1'+c-'a';
    if ((modifiers & SM_SHIFT) && c>='a' && c<='z') c-='a'-'A';
    if (!(modifiers & (SM_CTRL|SM_ALT))) bs_ui_character(&ui,c);
}
static void dispatch(const Event *e) {
    if (!platform_active() || e->epoch != platform_generation()) return;
    InputResult result;
    input_native(&keyboard,e->type,e->state,e->auxiliary,e->value,e->source,&result);
    BsUiKey key=BU_NONE;
    if (result.action==IA_HOME) key=BU_HOME;
    else if (result.action==IA_HELP) bs_ui_show_help(&ui);
    else if (result.action==IA_KEY) {
        switch(result.key) {
        case SK_UP: key=BU_PREVIOUS; break;
        case SK_DOWN: case SK_TAB: key=BU_NEXT; break;
        case SK_LEFT: key=BU_LEFT; break;
        case SK_RIGHT: key=BU_RIGHT; break;
        case SK_ENTER: key=BU_ENTER; break;
        case SK_ESCAPE: key=BU_BACK; break;
        case SK_BACKSPACE: bs_ui_backspace(&ui); break;
        default: break;
        }
    } else if (result.action==IA_REVIEW) {
        switch(result.review) {
        case SR_PREVIOUS: key=BU_PREVIOUS; break;
        case SR_NEXT: key=BU_NEXT; break;
        case SR_PAN_LEFT: key=BU_LEFT; break;
        case SR_PAN_RIGHT: key=BU_RIGHT; break;
        default: break;
        }
    } else if (result.action==IA_TEXT) {
        if (result.value==' ' && (ui.screen==BS_MENU || ui.screen==BS_SETTINGS || ui.screen==BS_SIGN_IN)) key=BU_ENTER;
        else character(result.value,result.modifiers,result.number);
    } else if (result.action==IA_BRAILLE && (ui.screen==BS_PASSWORD_FIRST || ui.screen==BS_PASSWORD_CONFIRM)) {
        uint32_t chars[16]; unsigned long epoch=platform_generation();
        int count=platform_backtranslate(result.value,chars,16);
        if (!platform_pump(0) || !platform_active() || epoch!=platform_generation()) return;
        for(int i=0;i<count;++i) character(chars[i],result.modifiers,result.number && i==0);
    }
    if (key!=BU_NONE) action(bs_ui_key(&ui,key,&data,width));
    if (result.action!=IA_NONE) { dirty=1; ++revision; }
}
static void snapshot(void) {
    const bs_snapshot *s=bs_control_snapshot(control);
    if (!s) return;
    data.connected=s->state==BS_CONNECTED;
    data.connecting=s->network_desired || s->state==BS_STARTING || s->state==BS_NEEDS_LOGIN;
    data.sharing=s->sharing; data.sharing_desired=s->sharing_desired;
    data.writable=!s->read_only; data.debug=s->debug_allowed;
    data.password_set=s->password_set; data.passwordless=s->passwordless; data.rsync=s->sharing;
    const char *names[]={"not connected","starting","sign in on another device","connected","offline","connection error"};
    snprintf(data.status,sizeof(data.status),"%s",s->state>=BS_STOPPED && s->state<=BS_ERROR ? names[s->state] : "unknown status");
    snprintf(data.address,sizeof(data.address),"%s",s->address);
    if (gethostname(data.hostname,sizeof(data.hostname))) data.hostname[0]=0;
    data.hostname[sizeof(data.hostname)-1]=0;
    snprintf(data.auth_url,sizeof(data.auth_url),"%s",s->auth_url);
    snprintf(data.message,sizeof(data.message),"%s",s->message);
    if (outstanding && !s->busy) {
        outstanding=0;
        snprintf(ui.notice,sizeof(ui.notice),"%s",s->message);
        if (!s->message[0] && s->error) snprintf(ui.notice,sizeof(ui.notice),"operation failed; try again");
    }
    if (sign_in_requested && s->state==BS_NEEDS_LOGIN &&
        bs_ui_offer_sign_in(&ui,&data)) {
        sign_in_requested=0; bs_ui_clear_secret(&ui);
    }
    if (data.connected) sign_in_requested=0;
    bs_ui_sync(&ui,&data);
    dirty=1; ++revision;
}
int main(int argc,char **argv) {
    umask(077);
    if (argc==2 && (!strcmp(argv[1],"--status") || !strcmp(argv[1],"--shutdown"))) {
        if(geteuid()!=0)return 2;
        bs_control *client=bs_control_open(NULL);
        if(!client || bs_control_submit(client,!strcmp(argv[1],"--shutdown")?BS_SHUTDOWN:BS_REFRESH,0,NULL))return 1;
        int changed=0;
        while(!(changed=bs_control_poll(client)))usleep(20000);
        const bs_snapshot *s=bs_control_snapshot(client);
        int result=changed<0 || !s || s->error;
        if(s)printf("state=%d sharing=%d read_only=%d ssh=%d error=%d\n",s->state,s->sharing,s->read_only,s->ssh_forwarded,s->error);
        bs_control_close(client);
        return result;
    }
    if (argc==2 && !strcmp(argv[1],"--probe")) {
        if (!platform_connect()) return 3;
        int good=platform_cells()>0 && platform_preferred_probe();
        platform_close();
        if(good) puts("braillescale native display/translation probe passed");
        return !good;
    }
    if (argc>2 || (argc==2 && strcmp(argv[1],"--daemon"))) return 2;
    if (argc==2) {
        pid_t child=fork(); if(child<0)return 2; if(child)return 0;
        if(setsid()<0)return 2;
        int null=open("/dev/null",O_RDWR),log=open("/run/owner-braillescale.log",O_WRONLY|O_APPEND|O_CREAT,0600);
        if(null>=0){dup2(null,0);dup2(null,1);if(null>2)close(null);}
        if(log>=0){dup2(log,2);if(log>2)close(log);}
    }
    signal(SIGINT,stop); signal(SIGTERM,stop); signal(SIGHUP,stop);
    bs_ui_init(&ui); snprintf(data.status,sizeof(data.status),"not connected");
    width=platform_cells();
    if(!width || !platform_connect() || !platform_register(32,key_received,focus_changed)){platform_close();return 3;}
    FILE *pid=fopen("/run/owner-braillescale.pid","w");
    if(pid){fprintf(pid,"%ld\n",(long)getpid());fclose(pid);}
    fprintf(stderr,"braillescale registered activity32, %d cells\n",width);
    /* Opening the menu starts only an idle controller, never Tailscale. */
    control=bs_control_open(NULL);
    long long refresh=0;
    while(!stopping && platform_pump(20)) {
        if(control) {
            int changed=bs_control_poll(control);
            if(changed!=0)snapshot();
            long long now=milliseconds();
            if(now>=refresh && !outstanding){if(!bs_control_submit(control,BS_REFRESH,0,NULL))refresh=now+2000;else refresh=now+500;}
        }
        if(overflow) {
            overflow=0; bs_ui_clear_secret(&ui); input_reset(&keyboard); ui.screen=BS_MENU;
            snprintf(ui.notice,sizeof(ui.notice),"input interrupted; try again"); dirty=1; ++revision;
        }
        while(read_at!=write_at){Event e=queue[read_at++%32];dispatch(&e);}
        if(dirty && platform_active()) {
            char line[1200];int computer;bs_ui_line(&ui,&data,line,sizeof(line),&computer);
            unsigned long epoch=platform_generation(),version=revision;
            if(platform_text_frame(line,width,ui.pan,computer,epoch) && epoch==platform_generation() && version==revision)dirty=0;
        }
    }
    bs_ui_clear_secret(&ui);
    bs_control_close(control); platform_close();
    unlink("/run/owner-braillescale.pid");
    return 0;
}

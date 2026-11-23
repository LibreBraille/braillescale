#define _GNU_SOURCE
#include "ui.h"
#include "control.h"
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#include "compat.h"

#if BREAD_APP_ABI_VERSION < 2
#error "braillescale needs the widget runtime (bread-app-runtime ABI 2)"
#endif

/* These must match the bread-menu registration in package_app.py. */
#define BS_ACTIVITY 1010
#define BS_SERVICE "com.humanware.app.braillescale"
#define BS_LOCK "/run/braillescale.lock"
#define BS_PID "/run/braillescale.pid"
#define BS_LOG "/run/braillescale.log"

static BreadApp *app;
static BsUi ui;
static BsUiData data;
static bs_control *control;
static int outstanding, sign_in_requested;
static volatile sig_atomic_t stopping;

static void stop(int signo) { (void)signo; stopping = 1; }

static void submit(bs_action action) {
    if (!control || bs_control_submit(control, action)) {
        bs_ui_notice(&ui, errno == EBUSY ? "still working on the last request" : "the braillescale service is not responding; try again");
        return;
    }
    outstanding = 1;
    bs_ui_wait(&ui, 1);
}
static void request(BsUiAction action) {
    switch (action) {
    case BA_CONNECT: sign_in_requested = 1; submit(BS_CONNECT); break;
    case BA_DISCONNECT: sign_in_requested = 0; submit(BS_DISCONNECT); break;
    case BA_EXPORT_INTERNAL: submit(BS_EXPORT_INTERNAL); break;
    case BA_EXPORT_USB: submit(BS_EXPORT_USB); break;
    case BA_EXPORT_SD: submit(BS_EXPORT_SD); break;
    default: break;
    }
}

static void snapshot(void) {
    const bs_snapshot *s = bs_control_snapshot(control);
    if (!s) return;
    static const char *names[] = {"not connected", "starting", "sign in on another device", "connected", "offline", "connection error"};
    data.connected = s->state == BS_CONNECTED;
    data.connecting = s->network_desired || s->state == BS_STARTING || s->state == BS_NEEDS_LOGIN;
    data.debug = s->debug_allowed;
    snprintf(data.status, sizeof(data.status), "%s", s->state <= BS_ERROR ? names[s->state] : "unknown status");
    snprintf(data.address, sizeof(data.address), "%s", s->address);
    if (gethostname(data.hostname, sizeof(data.hostname))) data.hostname[0] = 0;
    data.hostname[sizeof(data.hostname) - 1] = 0;
    snprintf(data.auth_url, sizeof(data.auth_url), "%s", s->auth_url);
    int finished = outstanding && !s->busy;
    if (finished) {
        outstanding = 0;
        bs_ui_wait(&ui, 0);
    }
    bs_ui_update(&ui, &data);
    if (finished) {
        if (s->message[0]) bs_ui_notice(&ui, s->message);
        else if (s->error) bs_ui_notice(&ui, "that did not work; try again");
    }
    if (sign_in_requested && s->state == BS_NEEDS_LOGIN && bs_ui_offer_sign_in(&ui, &data)) sign_in_requested = 0;
    if (data.connected) sign_in_requested = 0;
}

static int status_command(int shutdown) {
    if (geteuid() != 0) return 2;
    bs_control *client = bs_control_open(NULL);
    if (!client || bs_control_submit(client, shutdown ? BS_SHUTDOWN : BS_REFRESH)) return 1;
    int changed;
    while (!(changed = bs_control_poll(client))) usleep(20000);
    const bs_snapshot *s = bs_control_snapshot(client);
    int result = changed < 0 || !s || s->error;
    if (s) printf("state=%d ssh=%d error=%d\n", s->state, s->ssh_forwarded, s->error);
    bs_control_close(client);
    return result;
}

static void close_app(void) {
    while (app) {
        int closed = bread_app_close(app);
        if (!closed) { app = NULL; break; }
        if (closed < 0) { fprintf(stderr, "braillescale: %s\n", bread_app_error()); break; }
        BrtInput ignored = {0};
        (void)bread_app_poll(app, 20, &ignored);
    }
}

int main(int argc, char **argv) {
    umask(077);
    if (argc == 2 && (!strcmp(argv[1], "--status") || !strcmp(argv[1], "--shutdown")))
        return status_command(!strcmp(argv[1], "--shutdown"));
    if (argc == 2 && !strcmp(argv[1], "--probe")) {
        int cells = bread_app_cells();
        int good = cells > 0 && bread_app_abi_version() == BREAD_APP_ABI_VERSION && bread_app_probe();
        if (good) printf("braillescale: runtime probe passed, %d cells\n", cells);
        else fprintf(stderr, "braillescale: runtime probe failed: %s\n", bread_app_error());
        return good ? 0 : 3;
    }
    if (argc > 2 || (argc == 2 && strcmp(argv[1], "--daemon"))) {
        fputs("Usage: braillescale [--daemon | --probe | --status | --shutdown]\n", stderr);
        return 2;
    }
    if (argc == 2) {
        pid_t child = fork();
        if (child < 0) return 2;
        if (child) return 0;
        if (setsid() < 0) return 2;
        int null = open("/dev/null", O_RDWR), log = open(BS_LOG, O_WRONLY | O_APPEND | O_CREAT, 0600);
        if (null >= 0) { dup2(null, 0); dup2(null, 1); if (null > 2) close(null); }
        if (log >= 0) { dup2(log, 2); if (log > 2) close(log); }
    }
    signal(SIGINT, stop); signal(SIGTERM, stop); signal(SIGHUP, stop);
    int instance = open(BS_LOCK, O_CREAT | O_RDWR | O_CLOEXEC, 0600);
    if (instance < 0 || flock(instance, LOCK_EX | LOCK_NB)) return 1;
    int cells = bread_app_cells();
    if (cells <= 0 || bread_app_abi_version() != BREAD_APP_ABI_VERSION) return 3;
    BreadAppOptions options = {.name = "braillescale", .service_name = BS_SERVICE,
        .activity = BS_ACTIVITY, .width = (size_t)cells, .flags = BREAD_APP_WIDGETS};
    app = bread_app_open(&options);
    if (!app) { fprintf(stderr, "braillescale: %s\n", bread_app_error()); return 3; }
    snprintf(data.status, sizeof(data.status), "not connected");
    if (bs_ui_open(&ui, app, (size_t)cells, &data)) {
        fprintf(stderr, "braillescale: %s\n", bread_app_error());
        close_app();
        return 3;
    }
    FILE *pid = fopen(BS_PID, "w");
    if (pid) { fprintf(pid, "%ld\n", (long)getpid()); fclose(pid); }
    fprintf(stderr, "braillescale started, %d cells\n", cells);
    /* Opening the app starts only an idle controller, never Tailscale. */
    control = bs_control_open(NULL);
    long long refresh = 0;
    while (!stopping) {
        BrtInput input = {0};
        int ready = bread_app_poll(app, 20, &input);
        if (ready < 0) { fprintf(stderr, "braillescale: %s\n", bread_app_error()); break; }
        if (ready) bs_ui_input(&ui, &input);
        BreadEvent event;
        while (bread_app_event(app, &event) == 1) request(bs_ui_event(&ui, &event, &data));
        if (control) {
            if (bs_control_poll(control)) snapshot();
            long long now = bs_monotonic_ms();
            if (now >= refresh && !outstanding)
                refresh = now + (bs_control_submit(control, BS_REFRESH) ? 500 : 2000);
        }
        bs_ui_draw(&ui, &data);
    }
    bs_control_close(control);
    close_app();
    unlink(BS_PID);
    close(instance);
    return 0;
}

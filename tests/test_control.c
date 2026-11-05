#define _GNU_SOURCE
#include "control.h"
#include "policy.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/wait.h>
#include "compat.h"
static void client(int malformed) {
    char path[100];
    snprintf(path, sizeof path, "/tmp/bs-client-%ld.sock", (long)getpid());
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    assert(fd >= 0);
    struct sockaddr_un a = {.sun_family = AF_UNIX};
    strcpy(a.sun_path, path);
    assert(!bind(fd, (void *)&a, sizeof a));
    assert(!listen(fd, 2));
    pid_t pid = fork();
    assert(pid >= 0);
    if (!pid) {
        int s = accept(fd, 0, 0);
        bs_request r;
        assert(read(s, &r, sizeof r) == sizeof r);
        bs_sleep_ms(50);
        bs_response reply = {.magic = BS_WIRE_MAGIC};
        reply.snapshot.state = BS_CONNECTED;
        if (malformed)
            memset(reply.snapshot.auth_url, 'x', sizeof reply.snapshot.auth_url);
        assert(write(s, &reply, 17) == 17);
        bs_sleep_ms(10);
        assert(write(s, (char *)&reply + 17, sizeof reply - 17) == sizeof reply - 17);
        close(s);
        close(fd);
        _exit(0);
    }
    close(fd);
    bs_control *c = bs_control_open(path);
    assert(c);
    long long started = bs_monotonic_ms();
    assert(!bs_control_submit(c, BS_REFRESH, 0, NULL));
    assert(bs_monotonic_ms() - started < 50);
    assert(bs_control_snapshot(c)->busy);
    assert(bs_control_submit(c, BS_REFRESH, 0, NULL) < 0 && errno == EBUSY);
    int result = 0;
    while (!result && bs_monotonic_ms() - started < 1000) {
        result = bs_control_poll(c);
        bs_sleep_ms(1);
    }
    if (malformed)
        assert(result == -1);
    else {
        assert(result == 1);
        assert(bs_control_snapshot(c)->state == BS_CONNECTED);
        assert(!bs_control_snapshot(c)->busy);
    }
    bs_control_close(c);
    int status;
    waitpid(pid, &status, 0);
    assert(WIFEXITED(status) && !WEXITSTATUS(status));
    unlink(path);
}
static void urls(void) {
    assert(bs_auth_url_valid("https://login.tailscale.com/a/123abcdef"));
    const char *bad[] = {
        "http://login.tailscale.com/a/a",       "https://evil.com/a/a",
        "https://login.tailscale.com.evil/a/a", "https://login.tailscale.com@evil/a/a",
        "https://login.tailscale.com:443/a/a",  "https://login.tailscale.com/a/a?x=1",
        "https://login.tailscale.com/a/../a",   "https://login.tailscale.com/a/a\n",
        "https://login.tailscale.com/",         "https://login.tailscale.com/a/"};
    for (size_t i = 0; i < sizeof bad / sizeof *bad; i++)
        assert(!bs_auth_url_valid(bad[i]));
}
static void statuses(void) {
    bs_snapshot s = {0};
    const char *j = "{\"BackendState\":\"Running\",\"AuthURL\":\"\",\"TailscaleIPs\":[\"100.70.2."
                    "3\",\"fd7a:115c:a1e0::1\"]}";
    assert(bs_status_decode(j, strlen(j), &s) == 0);
    assert(s.state == BS_CONNECTED);
    assert(!strcmp(s.address, "100.70.2.3"));
    j = "{\"BackendState\":\"NeedsLogin\",\"AuthURL\":\"https://login.tailscale.com/a/ab123\"}";
    assert(!bs_status_decode(j, strlen(j), &s));
    assert(s.state == BS_NEEDS_LOGIN);
    assert(s.auth_url[0]);
    j = "{\"BackendState\":\"Stopped\",\"AuthURL\":\"\"}";
    assert(!bs_status_decode(j, strlen(j), &s));
    assert(s.state == BS_STOPPED && !s.auth_url[0] && !s.address[0]);
    const char *bad[] = {"{}",
                         "{\"BackendState\":\"Running\"",
                         "{\"BackendState\":\"Running\",\"BackendState\":\"Stopped\"}",
                         "{\"BackendState\":2}",
                         "{\"BackendState\":\"NeedsLogin\",\"AuthURL\":\"https://evil.com/a/a\"}",
                         "{\"BackendState\":\"Running\",\"TailscaleIPs\":[\"BAD\\nIP\"]}",
                         "{\"BackendState\":\"Running\"} garbage"};
    for (size_t i = 0; i < sizeof bad / sizeof *bad; i++)
        assert(bs_status_decode(bad[i], strlen(bad[i]), &s) < 0);
    char huge[800];
    snprintf(
        huge, sizeof huge,
        "{\"BackendState\":\"NeedsLogin\",\"AuthURL\":\"https://login.tailscale.com/a/%0600d\"}",
        0);
    assert(bs_status_decode(huge, strlen(huge), &s) < 0);
}
static void fake_http(void) {
    char path[100];
    snprintf(path, sizeof path, "/tmp/bs-test-%ld.sock", (long)getpid());
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    assert(fd >= 0);
    struct sockaddr_un a = {.sun_family = AF_UNIX};
    strcpy(a.sun_path, path);
    assert(!bind(fd, (void *)&a, sizeof a));
    assert(!listen(fd, 2));
    pid_t pid = fork();
    assert(pid >= 0);
    if (!pid) {
        int c = accept(fd, 0, 0);
        char r[2048];
        assert(read(c, r, sizeof r) > 0);
        const char msg[] = "HTTP/1.1 200 OK\r\nContent-Length: 26\r\nETag: "
                           "\"abc\"\r\n\r\n{\"BackendState\":\"Stopped\"}";
        assert(write(c, msg, sizeof msg - 1) == sizeof msg - 1);
        close(c);
        close(fd);
        _exit(0);
    }
    close(fd);
    char out[1024], tag[64];
    assert(bs_localapi(path, "GET", "/localapi/v0/status?peers=false", NULL, NULL, out, sizeof out,
                       tag, sizeof tag) == 200);
    assert(!strcmp(tag, "\"abc\""));
    assert(strstr(out, "Stopped"));
    int status;
    waitpid(pid, &status, 0);
    assert(WIFEXITED(status) && !WEXITSTATUS(status));
    unlink(path);
}
int main(void) {
    urls();
    statuses();
    fake_http();
    client(0);
    client(1);
    puts("control: URL/status bounds and fake LocalAPI passed");
    return 0;
}

#define _GNU_SOURCE
#include "control.h"
#include "json.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <ctype.h>
#include <unistd.h>
#include <fcntl.h>
#include <poll.h>
#include <time.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <arpa/inet.h>
#include "compat.h"
int bs_auth_url_valid(const char *s) {
    if (!s)
        return 0;
    const char prefix[] = "https://login.tailscale.com/a/";
    size_t n = strnlen(s, BS_URL_MAX);
    if (n >= BS_URL_MAX || strncmp(s, prefix, sizeof prefix - 1) || n <= sizeof prefix - 1)
        return 0;
    for (size_t i = sizeof prefix - 1; i < n; i++)
        if (!isalnum((unsigned char)s[i]) && s[i] != '-' && s[i] != '_')
            return 0;
    return 1;
}
int bs_status_decode(const char *text, size_t n, bs_snapshot *s) {
    bs_json j;
    char state[64], url[BS_URL_MAX] = {0}, ip[64] = {0};
    if (bs_json_parse(&j, text, n) ||
        bs_json_string(&j, bs_json_get(&j, 0, "BackendState"), state, sizeof state) < 0)
        return -1;
    int u = bs_json_get(&j, 0, "AuthURL");
    if (u >= 0 && bs_json_string(&j, u, url, sizeof url) < 0)
        return -1;
    if (url[0] && !bs_auth_url_valid(url))
        return -1;
    int ips = bs_json_get(&j, 0, "TailscaleIPs");
    if (ips >= 0 && !bs_json_equal(&j, ips, "null")) {
        if (j.t[ips].type != BS_J_ARRAY)
            return -1;
        for (int k = ips + 1; k < j.t[ips].next; k = j.t[k].next) {
            char v[64];
            unsigned char raw[16];
            if (bs_json_string(&j, k, v, sizeof v) < 0 ||
                (!inet_pton(AF_INET, v, raw) && !inet_pton(AF_INET6, v, raw)))
                return -1;
            if (!ip[0])
                strcpy(ip, v);
        }
    }
    bs_state st = !strcmp(state, "Running")   ? BS_CONNECTED
                  : !strcmp(state, "Stopped") ? BS_STOPPED
                  : (!strcmp(state, "NeedsLogin") || !strcmp(state, "NeedsMachineAuth"))
                      ? BS_NEEDS_LOGIN
                  : !strcmp(state, "Starting") ? BS_STARTING
                                               : BS_OFFLINE;
    s->state = st;
    strcpy(s->address, st == BS_CONNECTED ? ip : "");
    strcpy(s->auth_url, st == BS_NEEDS_LOGIN ? url : "");
    return 0;
}
static long long milliseconds(void) { return bs_monotonic_ms(); }
static int wait_io(int fd, short event, long long end) {
    for (;;) {
        long long left = end - milliseconds();
        if (left <= 0) {
            errno = ETIMEDOUT;
            return -1;
        }
        struct pollfd p = {fd, event, 0};
        int n = poll(&p, 1, (int)left);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0) {
            if (!n)
                errno = ETIMEDOUT;
            return -1;
        }
        if (p.revents & (event | POLLHUP))
            return 0;
        errno = EIO;
        return -1;
    }
}
int bs_localapi(const char *socket_path, const char *method, const char *path, const char *body,
                const char *etag, char *out, size_t cap, char *newtag, size_t tagcap) {
    if (!out || cap < 2 || !socket_path ||
        strlen(socket_path) >= sizeof(((struct sockaddr_un *)0)->sun_path) ||
        strpbrk(method, "\r\n ") || strpbrk(path, "\r\n ") || (etag && strpbrk(etag, "\r\n"))) {
        errno = EINVAL;
        return -1;
    }
    if (newtag && tagcap)
        newtag[0] = 0;
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (fd < 0)
        return -1;
    struct sockaddr_un a = {.sun_family = AF_UNIX};
    strcpy(a.sun_path, socket_path);
    long long end = milliseconds() + 2000;
    int rc = -1;
    char request[4096];
    int len =
        snprintf(request, sizeof request,
                 "%s %s HTTP/1.0\r\nHost: local-tailscaled.sock\r\nConnection: "
                 "close\r\nContent-Type: application/json\r\n%s%s%sContent-Length: %zu\r\n\r\n%s",
                 method, path, etag ? "If-Match: " : "", etag ? etag : "", etag ? "\r\n" : "",
                 body ? strlen(body) : 0, body ? body : "");
    if (len < 0 || (size_t)len >= sizeof request) {
        errno = EOVERFLOW;
        goto done;
    }
    if (connect(fd, (void *)&a, sizeof a) < 0 && errno != EINPROGRESS)
        goto done;
    if (wait_io(fd, POLLOUT, end))
        goto done;
    int err = 0;
    socklen_t elen = sizeof err;
    if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen) || err) {
        errno = err ? err : EIO;
        goto done;
    }
    size_t sent = 0;
    while (sent < (size_t)len) {
        ssize_t n = send(fd, request + sent, (size_t)len - sent, MSG_NOSIGNAL);
        if (n < 0 && (errno == EAGAIN || errno == EINTR)) {
            if (wait_io(fd, POLLOUT, end))
                goto done;
            continue;
        }
        if (n <= 0)
            goto done;
        sent += (size_t)n;
    }
    size_t used = 0, header = 0, need = 0;
    int code = 0, close_body = 0;
    char *buf = malloc(cap + 4096);
    if (!buf)
        goto done;
    for (;;) {
        if (used >= cap + 4095) {
            errno = EOVERFLOW;
            break;
        }
        if (wait_io(fd, POLLIN, end))
            break;
        ssize_t n = read(fd, buf + used, cap + 4095 - used);
        if (n < 0 && (errno == EAGAIN || errno == EINTR))
            continue;
        if (n < 0)
            break;
        if (!n) {
            if (header && (close_body || used - header == need)) {
                if (close_body)
                    need = used - header;
                if (need >= cap) {
                    errno = EOVERFLOW;
                    break;
                }
                memcpy(out, buf + header, need);
                out[need] = 0;
                rc = code;
            } else
                errno = EPROTO;
            break;
        }
        used += (size_t)n;
        buf[used] = 0;
        if (!header) {
            char *h = strstr(buf, "\r\n\r\n");
            if (!h) {
                if (used > 4096) {
                    errno = EOVERFLOW;
                    break;
                }
                continue;
            }
            header = (size_t)(h - buf) + 4;
            if (header > 4096 || sscanf(buf, "HTTP/1.%*d %d", &code) != 1) {
                errno = EPROTO;
                break;
            }
            int have_len = 0;
            char *p = strstr(buf, "\r\n") + 2;
            while (p < h) {
                char *e = strstr(p, "\r\n");
                if (!e || e > h) {
                    errno = EPROTO;
                    goto parsed_error;
                }
                if (!strncasecmp(p, "Content-Length:", 15)) {
                    char *tail;
                    unsigned long long v = strtoull(p + 15, &tail, 10);
                    if (tail != e || have_len || v >= cap) {
                        errno = EOVERFLOW;
                        goto parsed_error;
                    }
                    need = (size_t)v;
                    have_len = 1;
                } else if (!strncasecmp(p, "Transfer-Encoding:", 18)) {
                    errno = EPROTO;
                    goto parsed_error;
                } else if (!strncasecmp(p, "ETag:", 5) && newtag && tagcap) {
                    char *v = p + 5;
                    while (v < e && *v == ' ')
                        v++;
                    size_t z = (size_t)(e - v);
                    if (z >= tagcap) {
                        errno = EOVERFLOW;
                        goto parsed_error;
                    }
                    memcpy(newtag, v, z);
                    newtag[z] = 0;
                }
                p = e + 2;
            }
            if (!have_len) {
                if (code == 204)
                    need = 0;
                else
                    close_body = 1;
            }
        }
        if (header && !close_body && used - header >= need) {
            if (used - header != need) {
                errno = EPROTO;
                break;
            }
            memcpy(out, buf + header, need);
            out[need] = 0;
            rc = code;
            break;
        }
    }
parsed_error:
    free(buf);
done:
    close(fd);
    return rc;
}
struct bs_control {
    char path[108];
    int fd, busy;
    pid_t launcher;
    size_t sent, received;
    bs_request request;
    bs_response response;
    bs_snapshot snapshot;
    long long deadline;
};
bs_control *bs_control_open(const char *path) {
    bs_control *c = calloc(1, sizeof *c);
    if (!c)
        return NULL;
    if (!path)
        path = BS_CONTROL_SOCKET;
    if (strlen(path) >= sizeof c->path) {
        free(c);
        errno = ENAMETOOLONG;
        return NULL;
    }
    strcpy(c->path, path);
    c->fd = -1;
    c->snapshot.read_only = 1;
    c->snapshot.state = BS_STOPPED;
    return c;
}
void bs_control_close(bs_control *c) {
    if (c) {
        if (c->fd >= 0)
            close(c->fd);
        memset(c, 0, sizeof *c);
        free(c);
    }
}
static int client_connect(bs_control *c) {
    c->fd = socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (c->fd < 0)
        return -1;
    struct sockaddr_un a = {.sun_family = AF_UNIX};
    strcpy(a.sun_path, c->path);
    if (!connect(c->fd, (void *)&a, sizeof a) || errno == EINPROGRESS)
        return 0;
    close(c->fd);
    c->fd = -1;
    return -1;
}
int bs_control_submit(bs_control *c, bs_action action, int value, const char *secret) {
    if (!c || action < BS_REFRESH || action > BS_SHUTDOWN ||
        (secret && strnlen(secret, BS_PASSWORD_MAX + 1) > BS_PASSWORD_MAX)) {
        errno = EINVAL;
        return -1;
    }
    if (c->busy) {
        errno = EBUSY;
        return -1;
    }
    if (c->fd >= 0)
        close(c->fd);
    c->fd = -1;
    memset(&c->request, 0, sizeof c->request);
    c->request.magic = BS_WIRE_MAGIC;
    c->request.action = action;
    c->request.value = !!value;
    if (secret)
        strcpy(c->request.secret, secret);
    c->sent = c->received = 0;
    c->busy = c->snapshot.busy = 1;
    c->deadline = milliseconds() + 90000;
    if (client_connect(c) && !strcmp(c->path, BS_CONTROL_SOCKET)) {
        pid_t p = fork();
        if (p == 0) {
            int d = open("/dev/null", O_RDWR);
            if (d >= 0) {
                dup2(d, 0);
                dup2(d, 1);
                dup2(d, 2);
                if (d > 2)
                    close(d);
            }
            /* The persistent controller must not inherit native UI D-Bus or
             * display descriptors when the menu closes. */
            for (int fd = 3; fd < 256; fd++)
                close(fd);
            execl(BS_CONTROLLER, BS_CONTROLLER, "--daemon", (char *)NULL);
            _exit(127);
        }
        c->launcher = p > 0 ? p : 0;
    }
    return 0;
}
int bs_control_poll(bs_control *c) {
    if (!c) {
        errno = EINVAL;
        return -1;
    }
    if (!c->busy)
        return 0;
    if (milliseconds() > c->deadline) {
        errno = ETIMEDOUT;
        goto fail;
    }
    if (c->fd < 0) {
        if (client_connect(c))
            return 0;
    }
    if (c->sent < sizeof c->request) {
        ssize_t n =
            send(c->fd, (char *)&c->request + c->sent, sizeof c->request - c->sent, MSG_NOSIGNAL);
        if (n < 0 && (errno == EAGAIN || errno == EINTR || errno == ENOTCONN))
            return 0;
        if (n <= 0)
            goto fail;
        c->sent += (size_t)n;
        if (c->sent < sizeof c->request)
            return 0;
        memset(c->request.secret, 0, sizeof c->request.secret);
    }
    ssize_t n = read(c->fd, (char *)&c->response + c->received, sizeof c->response - c->received);
    if (n < 0 && (errno == EAGAIN || errno == EINTR))
        return 0;
    if (n <= 0)
        goto fail;
    c->received += (size_t)n;
    if (c->received < sizeof c->response)
        return 0;
    bs_snapshot *received = &c->response.snapshot;
    if (c->response.magic != BS_WIRE_MAGIC || received->state < BS_STOPPED ||
        received->state > BS_ERROR || !memchr(received->address, 0, sizeof received->address) ||
        !memchr(received->auth_url, 0, sizeof received->auth_url) ||
        !memchr(received->message, 0, sizeof received->message) ||
        !memchr(received->export_path, 0, sizeof received->export_path) ||
        (received->auth_url[0] && !bs_auth_url_valid(received->auth_url))) {
        errno = EPROTO;
        goto fail;
    }
    c->snapshot = c->response.snapshot;
    c->busy = c->snapshot.busy = 0;
    close(c->fd);
    c->fd = -1;
    if (c->launcher > 0 && waitpid(c->launcher, NULL, WNOHANG) == c->launcher)
        c->launcher = 0;
    return 1;
fail:
    c->snapshot.error = errno;
    c->snapshot.state = BS_ERROR;
    c->snapshot.busy = c->busy = 0;
    snprintf(c->snapshot.message, sizeof c->snapshot.message, "Controller unavailable (%d)", errno);
    if (c->fd >= 0)
        close(c->fd);
    c->fd = -1;
    memset(c->request.secret, 0, sizeof c->request.secret);
    return -1;
}
const bs_snapshot *bs_control_snapshot(const bs_control *c) { return c ? &c->snapshot : NULL; }
